#include "geometry_graph/nodes/sdf_curve_profile_node.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "windows/item_reference.hpp"
#include "scene/scene_root.hpp"

#include "erhe_asset_store/key.hpp"
#include "erhe_math/curve_path.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <span>

namespace editor {

namespace {

constexpr const char* c_descriptor_name = "sdf2d_from_curve";
constexpr const char* c_points_name     = "points";
const ImVec4          c_warning_color{1.0f, 0.5f, 0.2f, 1.0f};

// Out-of-plane tolerance relative to the xy extent (at least 1 unit).
constexpr float c_plane_tolerance = 1.0e-4f;

}

Sdf_curve_profile_node::Sdf_curve_profile_node(App_context& context)
    : Geometry_graph_node{"SDF Function from Curve (2D)"}
    , m_context          {context}
    , m_descriptor       {erhe::sdf::find_sdf_function_descriptor(c_descriptor_name)}
{
    ERHE_VERIFY(m_descriptor != nullptr);
    make_output_pin(Geometry_pin_key::sdf_function, "function");
    m_curve_reference.set_user_label("graph sdf2d_from_curve node");
}

void Sdf_curve_profile_node::subscribe()
{
    if (m_subscribed || (m_context.app_message_bus == nullptr)) {
        return;
    }
    m_subscribed = true;
    m_curve_changed_subscription = m_context.app_message_bus->curve_changed.subscribe(
        [this](Curve_changed_message& message) {
            on_curve_changed(message);
        }
    );
    m_items_removed_subscription = m_context.app_message_bus->items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
}

void Sdf_curve_profile_node::set_curve(const std::shared_ptr<erhe::scene::Curve>& curve)
{
    m_curve_reference.adopt(*m_context.asset_manager, curve);
    if (curve) {
        subscribe();
    }
    capture_profile();
    mark_dirty();
}

void Sdf_curve_profile_node::resolve_reference()
{
    if (m_curve_reference.get() || m_curve_reference.get_key().name.empty()) {
        return;
    }
    m_curve_reference.resolve(*m_context.asset_manager, get_owning_scene_root().get());
    if (m_curve_reference.get()) {
        subscribe();
        capture_profile();
        mark_dirty();
    }
}

void Sdf_curve_profile_node::on_curve_changed(const Curve_changed_message& message)
{
    if (!message.curve) {
        return;
    }
    const std::shared_ptr<erhe::Item_base>& bound = m_curve_reference.get();
    if (!bound) {
        // A curve that returns under the bound name (the undo of its delete) binds again.
        if (!m_curve_reference.get_key().name.empty() && (message.curve->get_name() == m_curve_reference.get_key().name)) {
            resolve_reference();
        }
        return;
    }
    // The profile is in the curve's local frame: a transform change leaves it as it is.
    if (message.shape && (bound.get() == message.curve.get())) {
        capture_profile();
        mark_dirty();
    }
}

void Sdf_curve_profile_node::on_items_removed(const Removed_items& removed)
{
    const std::shared_ptr<erhe::Item_base>& bound = m_curve_reference.get();
    if (!bound || !removed.lookup.contains(bound.get())) {
        return;
    }
    // The key stays: the node shows the missing curve, and the name binds again if it returns.
    m_curve_reference.reset_resolution();
    capture_profile();
    mark_dirty();
}

void Sdf_curve_profile_node::capture_profile()
{
    m_polyline.clear();
    m_plane_deviation = 0.0f;
    const std::shared_ptr<erhe::scene::Curve> curve = m_curve_reference.get_as<erhe::scene::Curve>();
    if (!curve) {
        if (m_curve_reference.get_key().name.empty()) {
            m_capture_state = Capture_state::no_curve;
        } else {
            m_capture_state = m_curve_reference.get() ? Capture_state::not_a_curve : Capture_state::missing;
        }
        return;
    }
    if (curve->get_path().closure != erhe::math::Curve_closure::closed) {
        m_capture_state = Capture_state::open;
        return;
    }

    // A closed curve's draw points end with the first point again.
    const std::span<const glm::vec3> draw_points = curve->get_draw_points();
    std::size_t count = draw_points.size();
    if ((count >= 2) && (draw_points.front() == draw_points[count - 1])) {
        --count;
    }
    if (count < 3) {
        m_capture_state = Capture_state::too_few_points;
        return;
    }

    float     max_abs_z = 0.0f;
    glm::vec2 xy_min{draw_points.front()};
    glm::vec2 xy_max{draw_points.front()};
    for (std::size_t i = 0; i < count; ++i) {
        max_abs_z = std::max(max_abs_z, std::abs(draw_points[i].z));
        xy_min    = glm::min(xy_min, glm::vec2{draw_points[i]});
        xy_max    = glm::max(xy_max, glm::vec2{draw_points[i]});
    }

    if (count <= erhe::sdf::sdf_polyline_max_points) {
        m_polyline.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            m_polyline.push_back(glm::vec2{draw_points[i]});
        }
    } else {
        // Equal arc length samples; the last one stops a step short of the start.
        const erhe::math::Curve_path_table& table  = curve->get_table();
        const float                         length = table.get_length();
        const std::size_t                   n      = erhe::sdf::sdf_polyline_max_points;
        m_polyline.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const float distance = (length * static_cast<float>(i)) / static_cast<float>(n);
            m_polyline.push_back(glm::vec2{table.sample_at_distance(distance).position});
        }
    }

    const glm::vec2 extent    = xy_max - xy_min;
    const float     tolerance = c_plane_tolerance * std::max(1.0f, std::max(extent.x, extent.y));
    m_plane_deviation = max_abs_z;
    m_capture_state   = (max_abs_z > tolerance) ? Capture_state::out_of_plane : Capture_state::ok;
}

void Sdf_curve_profile_node::prepare_for_evaluation()
{
    resolve_reference();
    if (!m_curve_reference.get() && !m_curve_reference.get_key().name.empty()) {
        log_graph_editor->warn("Sdf_curve_profile_node: curve '{}' not found (unresolved asset reference)", m_curve_reference.get_key().name);
    }
}

auto Sdf_curve_profile_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    if ((m_capture_state == Capture_state::missing) || (m_capture_state == Capture_state::not_a_curve)) {
        return false;
    }
    erhe::asset_store::Key_builder& builder = inputs.fields();
    builder.add_uint_setting("profile_state", static_cast<unsigned int>(m_capture_state));
    builder.add_uint_setting("plane_deviation", std::bit_cast<std::uint32_t>(m_plane_deviation));
    builder.add_uint_setting("point_count", m_polyline.size());
    for (const glm::vec2& point : m_polyline) {
        builder.add_uint_setting("x", std::bit_cast<std::uint32_t>(point.x));
        builder.add_uint_setting("y", std::bit_cast<std::uint32_t>(point.y));
    }
    return true;
}

void Sdf_curve_profile_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    const Sdf_curve_profile_node* live = dynamic_cast<const Sdf_curve_profile_node*>(&live_node);
    if (live != nullptr) {
        m_polyline        = live->m_polyline;
        m_capture_state   = live->m_capture_state;
        m_plane_deviation = live->m_plane_deviation;
    }
}

void Sdf_curve_profile_node::evaluate(Geometry_graph&)
{
    if ((m_capture_state != Capture_state::ok) && (m_capture_state != Capture_state::out_of_plane)) {
        set_output(0, Geometry_payload{});
        return;
    }
    erhe::sdf::Sdf_parameter_values parameters{*m_descriptor};
    parameters.set_value(c_points_name, erhe::sdf::Sdf_parameter_value{.polyline_value = m_polyline});
    set_output(0, Geometry_payload{.value = m_descriptor->make({}, parameters)});
}

auto Sdf_curve_profile_node::get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node>
{
    return m_curve_reference.get_as<erhe::scene::Node>();
}

auto Sdf_curve_profile_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    const std::string& name = m_curve_reference.get_key().name;
    switch (m_capture_state) {
        case Capture_state::missing:        warnings.push_back(fmt::format("Curve '{}' not found", name)); break;
        case Capture_state::not_a_curve:    warnings.push_back(fmt::format("'{}' is not a curve", name)); break;
        case Capture_state::open:           warnings.push_back(fmt::format("Curve '{}' is open; a profile needs a closed curve", name)); break;
        case Capture_state::too_few_points: warnings.push_back(fmt::format("Curve '{}' has fewer than 3 points", name)); break;
        case Capture_state::out_of_plane: {
            warnings.push_back(fmt::format("Curve '{}' leaves its local xy plane by {:.4f}; the profile is its projection", name, m_plane_deviation));
            break;
        }
        default: break;
    }
    return warnings;
}

void Sdf_curve_profile_node::imgui()
{
    // Per-frame retry of a deferred reference while the node is visible (the R2 slot-resolve cadence).
    resolve_reference();
    graph_text_line();
    ImGui::TextUnformatted("Curve");
    std::shared_ptr<erhe::Item_base> value = m_curve_reference.get();
    // A stack buffer: the text is built every frame the node is drawn (a long name is truncated).
    const std::string&    key_name = m_curve_reference.get_key().name;
    std::array<char, 160> unresolved_text{};
    const char*           none_text = "(drop a curve)";
    if (!key_name.empty()) {
        const fmt::format_to_n_result<char*> written = fmt::format_to_n(unresolved_text.data(), unresolved_text.size() - 1, "(unresolved: {})", key_name);
        *written.out = '\0';
        none_text = unresolved_text.data();
    }
    Item_reference_options options;
    options.none_text          = none_text;
    options.show_select_button = false; // node-editor content stays out of the global selection (issue #252)
    graph_line();
    if (item_reference_imgui(m_context, "##sdf_curve", value, erhe::Item_type::curve, options)) {
        set_curve(std::dynamic_pointer_cast<erhe::scene::Curve>(value));
    }
    if (!value && !m_curve_reference.get_key().name.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("x##clear_unresolved")) {
            set_curve({});
        }
    }
    if (!m_polyline.empty()) {
        graph_text_line();
        ImGui::Text("Points: %zu", m_polyline.size());
    }
    const char* name = m_curve_reference.get_key().name.c_str();
    switch (m_capture_state) {
        case Capture_state::missing:        graph_text_line(); ImGui::TextColored(c_warning_color, "Curve '%s' not found", name); break;
        case Capture_state::not_a_curve:    graph_text_line(); ImGui::TextColored(c_warning_color, "'%s' is not a curve", name); break;
        case Capture_state::open:           graph_text_line(); ImGui::TextColored(c_warning_color, "Curve '%s' is open; a profile needs a closed curve", name); break;
        case Capture_state::too_few_points: graph_text_line(); ImGui::TextColored(c_warning_color, "Curve '%s' has fewer than 3 points", name); break;
        case Capture_state::out_of_plane: {
            graph_text_line();
            ImGui::TextColored(c_warning_color, "Curve '%s' leaves its local xy plane by %.4f; the profile is its projection", name, m_plane_deviation);
            break;
        }
        default: break;
    }
}

void Sdf_curve_profile_node::write_parameters(nlohmann::json& out) const
{
    // Written even while unresolved or empty, so an undo to the unbound state clears the binding.
    out["curve"] = m_curve_reference.get_key().name;
}

void Sdf_curve_profile_node::read_parameters(const nlohmann::json& in)
{
    // Store the key only; resolution and capture wait for the main thread (prepare_for_evaluation).
    const nlohmann::json::const_iterator entry = in.find("curve");
    if ((entry != in.end()) && entry->is_string()) {
        const std::string name = entry->get<std::string>();
        if (name != m_curve_reference.get_key().name) {
            Asset_key key;
            key.scope = Asset_scope::scene_local;
            key.type  = Asset_type::node;
            key.name  = name;
            m_curve_reference.set_key(key);
            m_polyline.clear();
            m_plane_deviation = 0.0f;
            m_capture_state   = name.empty() ? Capture_state::no_curve : Capture_state::missing;
        }
    }
    mark_dirty();
}

}
