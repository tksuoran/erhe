#include "geometry_graph/nodes/curve_outline_node.hpp"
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

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace editor {

namespace {

// Out-of-plane tolerance relative to the xy extent (at least 1 unit).
constexpr float c_plane_tolerance = 1.0e-4f;

}

Curve_outline_node::Curve_outline_node(App_context& context, const char* const label, const char* const user_label, const char* const result_name)
    : Geometry_graph_node{label}
    , m_context          {context}
    , m_result_name      {result_name}
{
    m_curve_reference.set_user_label(user_label);
}

void Curve_outline_node::subscribe()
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

void Curve_outline_node::set_curve(const std::shared_ptr<erhe::scene::Curve>& curve)
{
    m_curve_reference.adopt(*m_context.asset_manager, curve);
    if (curve) {
        subscribe();
    }
    capture_curve();
    mark_dirty();
}

void Curve_outline_node::resolve_reference()
{
    if (m_curve_reference.get() || m_curve_reference.get_key().name.empty()) {
        return;
    }
    m_curve_reference.resolve(*m_context.asset_manager, get_owning_scene_root().get());
    if (m_curve_reference.get()) {
        subscribe();
        capture_curve();
        mark_dirty();
    }
}

void Curve_outline_node::on_curve_changed(const Curve_changed_message& message)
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
    // The outline is in the curve's local frame: a transform change leaves it as it is.
    if (message.shape && (bound.get() == message.curve.get())) {
        capture_curve();
        mark_dirty();
    }
}

void Curve_outline_node::on_items_removed(const Removed_items& removed)
{
    const std::shared_ptr<erhe::Item_base>& bound = m_curve_reference.get();
    if (!bound || !removed.lookup.contains(bound.get())) {
        return;
    }
    // The key stays: the node shows the missing curve, and the name binds again if it returns.
    m_curve_reference.reset_resolution();
    capture_curve();
    mark_dirty();
}

void Curve_outline_node::set_capture_state(const Capture_state state)
{
    m_capture_state = state;
    const std::string& name = m_curve_reference.get_key().name;
    switch (state) {
        case Capture_state::missing:        m_capture_warning = fmt::format("Curve '{}' not found", name); break;
        case Capture_state::not_a_curve:    m_capture_warning = fmt::format("'{}' is not a curve", name); break;
        case Capture_state::open:           m_capture_warning = fmt::format("Curve '{}' is open; a {} needs a closed curve", name, m_result_name); break;
        case Capture_state::too_few_points: m_capture_warning = fmt::format("Curve '{}' has fewer than 3 points", name); break;
        case Capture_state::out_of_plane:   m_capture_warning = fmt::format("Curve '{}' leaves its local xy plane by {:.4f}; the {} is its projection", name, m_plane_deviation, m_result_name); break;
        default:                            m_capture_warning.clear(); break;
    }
}

void Curve_outline_node::capture_curve()
{
    clear_outline();
    m_plane_deviation = 0.0f;
    const std::shared_ptr<erhe::scene::Curve> curve = m_curve_reference.get_as<erhe::scene::Curve>();
    if (!curve) {
        if (m_curve_reference.get_key().name.empty()) {
            set_capture_state(Capture_state::no_curve);
        } else {
            set_capture_state(m_curve_reference.get() ? Capture_state::not_a_curve : Capture_state::missing);
        }
        return;
    }
    if (curve->get_path().closure != erhe::math::Curve_closure::closed) {
        set_capture_state(Capture_state::open);
        return;
    }

    // A closed curve's draw points end with the first point again.
    std::span<const glm::vec3> draw_points = curve->get_draw_points();
    if ((draw_points.size() >= 2) && (draw_points.front() == draw_points.back())) {
        draw_points = draw_points.first(draw_points.size() - 1);
    }
    if (draw_points.size() < 3) {
        set_capture_state(Capture_state::too_few_points);
        return;
    }

    glm::vec2 xy_min{draw_points.front()};
    glm::vec2 xy_max{draw_points.front()};
    for (const glm::vec3& point : draw_points) {
        m_plane_deviation = std::max(m_plane_deviation, std::abs(point.z));
        xy_min            = glm::min(xy_min, glm::vec2{point});
        xy_max            = glm::max(xy_max, glm::vec2{point});
    }
    take_outline(*curve, draw_points);

    const glm::vec2 extent    = xy_max - xy_min;
    const float     tolerance = c_plane_tolerance * std::max(1.0f, std::max(extent.x, extent.y));
    set_capture_state((m_plane_deviation > tolerance) ? Capture_state::out_of_plane : Capture_state::ok);
}

void Curve_outline_node::prepare_for_evaluation()
{
    resolve_reference();
    if (!m_curve_reference.get() && !m_curve_reference.get_key().name.empty()) {
        log_graph_editor->warn("{} node: curve '{}' not found (unresolved asset reference)", get_name(), m_curve_reference.get_key().name);
    }
}

auto Curve_outline_node::append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool
{
    if ((m_capture_state == Capture_state::missing) || (m_capture_state == Capture_state::not_a_curve)) {
        return false;
    }
    erhe::asset_store::Key_builder& builder = inputs.fields();
    builder.add_uint_setting("profile_state", static_cast<unsigned int>(m_capture_state));
    builder.add_uint_setting("plane_deviation", std::bit_cast<std::uint32_t>(m_plane_deviation));
    append_outline(builder);
    return true;
}

void Curve_outline_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    Geometry_graph_node::capture_evaluation_state(live_node);
    const Curve_outline_node& live = static_cast<const Curve_outline_node&>(live_node);
    m_capture_state   = live.m_capture_state;
    m_plane_deviation = live.m_plane_deviation;
}

auto Curve_outline_node::has_outline() const -> bool
{
    return (m_capture_state == Capture_state::ok) || (m_capture_state == Capture_state::out_of_plane);
}

auto Curve_outline_node::get_referenced_scene_node() const -> std::shared_ptr<erhe::scene::Node>
{
    return m_curve_reference.get_as<erhe::scene::Node>();
}

auto Curve_outline_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_capture_warning.empty()) {
        warnings.push_back(m_capture_warning);
    }
    return warnings;
}

void Curve_outline_node::curve_imgui()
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
    if (item_reference_imgui(m_context, "##curve_outline", value, erhe::Item_type::curve, options)) {
        set_curve(std::dynamic_pointer_cast<erhe::scene::Curve>(value));
    }
    if (!value && !m_curve_reference.get_key().name.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("x##clear_unresolved")) {
            set_curve({});
        }
    }
}

void Curve_outline_node::capture_warning_imgui() const
{
    if (!m_capture_warning.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_capture_warning.c_str());
    }
}

void Curve_outline_node::write_parameters(nlohmann::json& out) const
{
    // Written even while unresolved or empty, so an undo to the unbound state clears the binding.
    out["curve"] = m_curve_reference.get_key().name;
}

void Curve_outline_node::read_parameters(const nlohmann::json& in)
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
            clear_outline();
            m_plane_deviation = 0.0f;
            set_capture_state(name.empty() ? Capture_state::no_curve : Capture_state::missing);
        }
    }
    mark_dirty();
}

}
