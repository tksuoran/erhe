#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/preview_highlight.hpp"
#include "geometry_graph/render_geometries.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/json_number.hpp"
#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "operations/operation.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "time.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_asset_store/key.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/operation_timing.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_geometry/region_triangulate.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>

namespace editor {

// Pin fill color per Geometry_pin_key payload type; are_geometry_pin_keys_compatible() tells which types link.
auto Geometry_graph_node::pin_key_color(const std::size_t key) const -> ImU32
{
    return get_geometry_pin_color(key);
}

auto get_geometry_pin_color(const std::size_t key) -> ImU32
{
    switch (key) {
        case Geometry_pin_key::geometry:    return IM_COL32( 54, 192, 154, 255); // teal
        case Geometry_pin_key::float_value: return IM_COL32(160, 160, 160, 255); // grey
        case Geometry_pin_key::int_value:   return IM_COL32( 89, 140,  92, 255); // muted green
        case Geometry_pin_key::bool_value:  return IM_COL32(204, 166, 214, 255); // pink
        case Geometry_pin_key::vec3_value:  return IM_COL32( 99,  99, 199, 255); // indigo
        case Geometry_pin_key::vec4_value:  return IM_COL32(199, 199,  41, 255); // yellow
        case Geometry_pin_key::mat4_value:  return IM_COL32( 70, 120, 190, 255); // steel blue
        case Geometry_pin_key::material:    return IM_COL32(235, 122,  82, 255); // orange
        case Geometry_pin_key::points:      return IM_COL32(110, 205, 230, 255); // light cyan
        case Geometry_pin_key::instances:   return IM_COL32(130, 215, 120, 255); // spring green
        case Geometry_pin_key::sdf:         return IM_COL32(186,  85, 211, 255); // medium orchid
        case Geometry_pin_key::sdf_function: return IM_COL32(222,  82, 120, 255); // raspberry
        case Geometry_pin_key::part:        return IM_COL32(196, 148,  84, 255); // timber
        case Geometry_pin_key::profile:     return IM_COL32(150, 176, 118, 255); // sage
        case Geometry_pin_key::leaf_arc:    return IM_COL32( 74, 150,  58, 255); // fern
        case Geometry_pin_key::kit_connector:    return IM_COL32(240, 176,  48, 255); // amber
        case Geometry_pin_key::kit_handle:       return IM_COL32( 64, 170, 255, 255); // sky blue
        case Geometry_pin_key::kit_supply:       return IM_COL32(172, 124,  92, 255); // clay
        case Geometry_pin_key::kit_property:     return IM_COL32(228, 128, 190, 255); // rose
        case Geometry_pin_key::kit_detail_count: return IM_COL32(120, 210, 170, 255); // mint
        case Geometry_pin_key::kit_seed:         return IM_COL32(178, 214,  90, 255); // lime
        case Geometry_pin_key::kit_check:        return IM_COL32(232, 100,  96, 255); // coral
        case Geometry_pin_key::kit_light_frame:  return IM_COL32(255, 232, 140, 255); // candle
        case Geometry_pin_key::region:      return IM_COL32(226, 226, 232, 255); // chalk
        case Geometry_pin_key::selection:   return IM_COL32(255, 112, 176, 255); // neon pink
        default:                            return IM_COL32( 68,  68,  68, 255);
    }
}

void Geometry_graph_node::commit_parameter_operation(App_context& app_context, std::string&& before_parameters, std::string&& after_parameters)
{
    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    if (IParameter_preview* const preview = owner ? owner->get_parameter_preview() : nullptr; preview != nullptr) {
        preview->commit(std::dynamic_pointer_cast<Geometry_graph_node>(node_from_this()), std::move(before_parameters), std::move(after_parameters));
        return;
    }
    static_cast<void>(
        app_context.geometry_graph_services->record_applied(make_parameter_operation(std::move(before_parameters), std::move(after_parameters)))
    );
}

void Geometry_graph_node::on_parameter_step(App_context&)
{
    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    if (IParameter_preview* const preview = owner ? owner->get_parameter_preview() : nullptr; preview != nullptr) {
        preview->step(std::dynamic_pointer_cast<Geometry_graph_node>(node_from_this()));
    }
}

void Geometry_graph_node::on_parameter_gesture_end(App_context&)
{
    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    if (IParameter_preview* const preview = owner ? owner->get_parameter_preview() : nullptr; preview != nullptr) {
        preview->end(std::dynamic_pointer_cast<Geometry_graph_node>(node_from_this()));
    }
}

auto Geometry_graph_node::make_parameter_operation(std::string&& before_parameters, std::string&& after_parameters) -> std::shared_ptr<Operation>
{
    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    ERHE_VERIFY(owner); // a node in no graph is not edited
    return owner->make_parameter_operation(
        std::dynamic_pointer_cast<Geometry_graph_node>(node_from_this()), std::move(before_parameters), std::move(after_parameters)
    );
}

void process_for_graph(erhe::geometry::Geometry& geometry)
{
    geometry.process(
        {
            .flags =
                erhe::geometry::Geometry::process_flag_connect |
                erhe::geometry::Geometry::process_flag_build_edges
        }
    );
}

void graph_show_warnings(const Geometry_graph_node& node)
{
    graph_show_warnings(node.get_warnings());
}

void graph_show_warnings(const std::span<const std::string> warnings)
{
    for (const std::string& warning : warnings) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, warning.c_str());
    }
}

void add_part_refusal(const std::shared_ptr<const Kit_part_list>& part, std::vector<std::string>& out_warnings)
{
    if (part && (part->get_refusal() != nullptr)) {
        out_warnings.push_back(*part->get_refusal());
    }
}

auto make_part_geometry(const Kit_part_list& part, const float hard_edge_degrees) -> std::shared_ptr<erhe::geometry::Geometry>
{
    if ((part.get_part_count() == 0) || (part.get_part_count() > c_max_kit_part_count)) {
        return {};
    }
    Kit_mesh_builder builder{hard_edge_degrees};
    run_kit_part_list(part, builder);
    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("part");
    builder.write(geometry->get_mesh());
    builder.write_facet_tags(*geometry, 0);
    process_for_graph(*geometry);
    set_crease_corner_normals(*geometry, hard_edge_degrees); // as a piece of a shape with that crease angle has them
    return geometry;
}

auto make_region_geometry(const erhe::geometry::Region_2d& region, std::shared_ptr<erhe::geometry::Geometry>& out_geometry) -> erhe::geometry::Region_status
{
    std::vector<erhe::geometry::Region_triangle> triangles;
    const erhe::geometry::Region_status          status = erhe::geometry::region_triangulate(region, triangles);
    if (status != erhe::geometry::Region_status::ok) {
        return status;
    }
    const std::span<const erhe::geometry::Region_point> points      = region.get_points();
    const GEO::index_t                                  point_count = static_cast<GEO::index_t>(points.size());
    const GEO::index_t                                  facet_count = static_cast<GEO::index_t>(triangles.size());
    const std::shared_ptr<erhe::geometry::Geometry>     geometry    = std::make_shared<erhe::geometry::Geometry>("region");
    GEO::Mesh&                                          mesh        = geometry->get_mesh();
    mesh.vertices.create_vertices(2 * point_count); // each side has its own, for its normals
    for (GEO::index_t i = 0; i < point_count; ++i) {
        const glm::vec2  position{erhe::geometry::region_to_meters(points[i])};
        const GEO::vec3f vertex{position.x, position.y, 0.0f};
        erhe::geometry::set_pointf(mesh.vertices, i,               vertex);
        erhe::geometry::set_pointf(mesh.vertices, point_count + i, vertex);
    }
    mesh.facets.create_triangles(2 * facet_count);
    for (GEO::index_t i = 0; i < facet_count; ++i) {
        for (GEO::index_t corner = 0; corner < 3; ++corner) {
            mesh.facets.set_vertex(i,               corner, triangles[i][corner]);
            mesh.facets.set_vertex(facet_count + i, corner, point_count + triangles[i][2 - corner]);
        }
    }
    process_for_graph(*geometry);
    out_geometry = geometry;
    return status;
}

void write_vec3(nlohmann::json& out, const char* key, const glm::vec3& value)
{
    out[key] = { value.x, value.y, value.z };
}

void write_vec4(nlohmann::json& out, const char* key, const glm::vec4& value)
{
    out[key] = { value.x, value.y, value.z, value.w };
}

void write_ivec3(nlohmann::json& out, const char* key, const glm::ivec3& value)
{
    out[key] = { value.x, value.y, value.z };
}

auto read_index(const nlohmann::json& in, const char* const key, const int fallback, const int last) -> int
{
    const int value = read_json_number(in, key, fallback);
    return ((value >= 0) && (value <= last)) ? value : fallback;
}

auto read_vec3(const nlohmann::json& in, const char* key, const glm::vec3& fallback) -> glm::vec3
{
    if (in.contains(key) && in[key].is_array() && (in[key].size() == 3)) {
        return glm::vec3{get_json_number<float>(in[key][0]), get_json_number<float>(in[key][1]), get_json_number<float>(in[key][2])};
    }
    return fallback;
}

auto read_vec4(const nlohmann::json& in, const char* key, const glm::vec4& fallback) -> glm::vec4
{
    if (in.contains(key) && in[key].is_array() && (in[key].size() == 4)) {
        return glm::vec4{get_json_number<float>(in[key][0]), get_json_number<float>(in[key][1]), get_json_number<float>(in[key][2]), get_json_number<float>(in[key][3])};
    }
    return fallback;
}

auto read_ivec3(const nlohmann::json& in, const char* key, const glm::ivec3& fallback) -> glm::ivec3
{
    if (in.contains(key) && in[key].is_array() && (in[key].size() == 3)) {
        return glm::ivec3{get_json_number<int>(in[key][0]), get_json_number<int>(in[key][1]), get_json_number<int>(in[key][2])};
    }
    return fallback;
}

Geometry_graph_node::Geometry_graph_node(const char* label)
    : Graph_editor_node{label}
{
}

void Geometry_graph_node::append_bake_transform(erhe::asset_store::Key_builder& builder, const glm::mat4& transform)
{
    for (glm::length_t column = 0; column < transform.length(); ++column) {
        for (glm::length_t row = 0; row < transform[column].length(); ++row) {
            builder.add_uint_setting("matrix_component", std::bit_cast<std::uint32_t>(transform[column][row]));
        }
    }
}

auto Geometry_graph_node::accumulate_input_from_links(const std::size_t i) const -> Geometry_payload
{
    const erhe::graph::Pin& input_pin = get_input_pins().at(i);
    Geometry_payload accumulated{};
    for (erhe::graph::Link* link : input_pin.get_links()) {
        erhe::graph::Pin*    source_pin  = link->get_source();
        const std::size_t    slot        = source_pin->get_slot();
        erhe::graph::Node*   source_node = source_pin->get_owner_node();
        Geometry_graph_node* source_geometry_graph_node = dynamic_cast<Geometry_graph_node*>(source_node);
        if (source_geometry_graph_node != nullptr) {
            const Geometry_payload& output = source_geometry_graph_node->get_output(slot);
            if (source_pin->get_key() == input_pin.get_key()) {
                accumulated += output;
            } else {
                accumulated += convert_geometry_payload(output, input_pin.get_key());
            }
        }
    }
    return accumulated;
}

void Geometry_graph_node::pull_inputs()
{
    for (std::size_t i = 0, end = m_input_payloads.size(); i < end; ++i) {
        m_input_payloads[i] = accumulate_input_from_links(i);
    }
    m_input_released = false;
}

auto Geometry_graph_node::find_linked_property_value(
    const erhe::property::Dependency_property&  property,
    const std::initializer_list<Property_input> inputs
) const -> std::optional<Linked_property_value>
{
    const Property_input* const input = std::ranges::find_if(inputs, [&property](const Property_input& i) { return &i.property == &property; });
    if (input == inputs.end()) {
        return {};
    }
    std::size_t pin_count = 1;
    if (input->pins == Property_pins::per_component) {
        pin_count = std::holds_alternative<glm::vec2>(input->used) ? 2 : 3;
    }
    uint32_t components = 0;
    for (std::size_t i = 0; i < pin_count; ++i) {
        if (!get_input_pins().at(input->slot + i).get_links().empty()) {
            components |= (input->pins == Property_pins::per_component) ? (1u << i) : ~0u;
        }
    }
    return (components != 0) ? std::optional<Linked_property_value>{Linked_property_value{.value = input->used, .components = components}} : std::nullopt;
}

auto Geometry_graph_node::get_input(const std::size_t i) const -> const Geometry_payload&
{
    return m_input_payloads.at(i);
}

auto Geometry_graph_node::get_output(const std::size_t i) const -> const Geometry_payload&
{
    return m_output_payloads.at(i);
}

void Geometry_graph_node::set_input(const std::size_t i, const Geometry_payload& payload)
{
    m_input_payloads.at(i) = payload;
}

void Geometry_graph_node::set_output(const std::size_t i, const Geometry_payload& payload)
{
    m_output_payloads.at(i) = payload;
}

void Geometry_graph_node::make_input_pin(const std::size_t key, const std::string_view name, const bool multi_link)
{
    m_input_payloads.emplace_back();
    base_make_input_pin(key, name);
    get_input_pins().back().set_multi_link(multi_link);
}

void Geometry_graph_node::make_output_pin(const std::size_t key, const std::string_view name)
{
    m_output_payloads.emplace_back();
    base_make_output_pin(key, name);
}

void Geometry_graph_node::clear_input_pins()
{
    ERHE_VERIFY(std::ranges::all_of(m_input_pins, [](const erhe::graph::Pin& pin) { return pin.get_links().empty(); }));
    base_clear_input_pins();
    m_input_payloads.clear();
}

void Geometry_graph_node::clear_pins()
{
    ERHE_VERIFY(!has_links());
    base_clear_input_pins();
    base_clear_output_pins();
    m_input_payloads.clear();
    m_output_payloads.clear();
}

void Geometry_graph_node::remake_pins(const New_slots& input_slots, const New_slots& output_slots, const std::function<void()>& make_pins)
{
    class Held_link
    {
    public:
        erhe::graph::Link* link;
        std::size_t        slot; // of the new pin
    };
    const auto hold = [](etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins, const New_slots& new_slots) -> std::vector<Held_link> {
        std::vector<Held_link> held;
        for (erhe::graph::Pin& pin : pins) {
            const std::vector<erhe::graph::Link*> links = pin.get_links();
            for (erhe::graph::Link* const link : links) {
                held.push_back(Held_link{.link = link, .slot = new_slots.at(pin.get_slot()).value()});
                pin.remove_link(link);
            }
        }
        return held;
    };
    const std::vector<Held_link> inputs  = hold(get_input_pins(),  input_slots);
    const std::vector<Held_link> outputs = hold(get_output_pins(), output_slots);
    clear_pins();
    make_pins();
    for (const Held_link& held : inputs) {
        erhe::graph::Pin& pin = get_input_pins().at(held.slot);
        pin.add_link(held.link);
        held.link->set_sink(&pin);
    }
    for (const Held_link& held : outputs) {
        erhe::graph::Pin& pin = get_output_pins().at(held.slot);
        pin.add_link(held.link);
        held.link->set_source(&pin);
    }
}

auto Geometry_graph_node::has_links() const -> bool
{
    const auto is_linked = [](const erhe::graph::Pin& pin) { return !pin.get_links().empty(); };
    return
        std::any_of(get_input_pins ().begin(), get_input_pins ().end(), is_linked) ||
        std::any_of(get_output_pins().begin(), get_output_pins().end(), is_linked);
}

void Geometry_graph_node::evaluate(Geometry_graph&)
{
    // Overridden in derived classes
}

void Geometry_graph_node::set_use_problem(const std::string& problem)
{
    m_use_problem = problem;
}

auto Geometry_graph_node::get_use_problem() const -> const std::string&
{
    return m_use_problem;
}

void Geometry_graph_node::note_refused_parameters(const std::string& refusal)
{
    log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
    m_refused_parameters = fmt::format("Not changed: {}", refusal);
}

auto Geometry_graph_node::get_refused_parameters() const -> const std::string&
{
    return m_refused_parameters;
}

auto Geometry_graph_node::check_drawable(const Geometry_payload& payload) -> bool
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
    const GEO::index_t vertex = geometry ? erhe::geometry::find_non_finite_vertex(geometry->get_mesh()) : GEO::NO_INDEX;
    if (vertex == GEO::NO_INDEX) {
        return true;
    }
    m_mesh_problem = fmt::format("Not drawn: the mesh has a point that is not finite (vertex {})", vertex);
    log_graph_editor->warn("{} node: {}", get_name(), m_mesh_problem);
    return false;
}

void Geometry_graph_node::find_mesh_problem()
{
    m_mesh_problem.clear();
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins = get_output_pins();
    for (std::size_t slot = 0, end = pins.size(); slot < end; ++slot) {
        if ((pins[slot].get_key() == Geometry_pin_key::geometry) && !check_drawable(get_output(slot))) {
            return;
        }
    }
}

auto Geometry_graph_node::get_mesh_problem() const -> const std::string&
{
    return m_mesh_problem;
}

auto Geometry_graph_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings;
    if (m_preview_sdf.input && (m_preview_sdf_status != Sdf_raymarch_status::ready) && (m_preview_sdf_status != Sdf_raymarch_status::pending)) {
        warnings.emplace_back(get_sdf_raymarch_status_text(m_preview_sdf_status, *m_preview_sdf.input));
    }
    for (std::size_t slot = 0; slot < get_output_pins().size(); ++slot) {
        if (const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(slot).get_geometry(); geometry) {
            if (std::string left_out = erhe::geometry::describe_left_out_facet_tags(geometry->get_facet_tag_names()); !left_out.empty()) {
                warnings.push_back(std::move(left_out));
            }
        }
    }
    return warnings;
}

auto Geometry_graph_node::is_scene_output() const -> bool
{
    return false;
}

auto Geometry_graph_node::tells_use_problem() -> bool
{
    return std::ranges::any_of(get_warnings(), [this](const std::string& warning) { return m_use_problem.ends_with(warning); });
}

void Geometry_graph_node::after_node_content(App_context& context)
{
    if (!m_use_problem.empty() && !tells_use_problem()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_use_problem.c_str());
    }
    if (!m_refused_parameters.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_refused_parameters.c_str());
    }
    if (!m_mesh_problem.empty()) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, m_mesh_problem.c_str());
    }
    // Houdini-style display ("D") / ghost ("G") designation badges. Hidden
    // for scene outputs (designating the output is a no-op), for nodes
    // without a geometry output (value / math nodes have nothing to show)
    // and for nodes outside an asset graph (scratch / shadow nodes have no
    // owning Graph_mesh).
    if (is_scene_output()) {
        return;
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = get_owning_graph_mesh();
    if (!graph_mesh) {
        return;
    }
    bool has_geometry_output = false;
    for (const erhe::graph::Pin& pin : get_output_pins()) {
        if (pin.get_key() == Geometry_pin_key::geometry) {
            has_geometry_output = true;
            break;
        }
    }
    if (!has_geometry_output) {
        // No badges: a function's thumbnail is the raymarched function, a part's the mesh its list makes.
        if ((m_preview_sdf.input || m_preview_primitive) && (context.editor_settings != nullptr) && context.editor_settings->graph_node_previews.enabled) {
            draw_preview(context);
        }
        return;
    }

    const bool shows_preview = (context.editor_settings != nullptr) && context.editor_settings->graph_node_previews.enabled;
    if (m_enclosing_group != nullptr) {
        if (shows_preview) {
            draw_preview(context); // no badges: the Graph Mesh publishes nodes of its own graph alone
        }
        return;
    }

    Geometry_graph&   graph      = graph_mesh->graph();
    const std::size_t node_id    = get_id();
    const std::size_t display_id = graph.get_display_node_id();
    const std::size_t ghost_id   = graph.get_ghost_node_id();
    const bool        is_display = (display_id == node_id);
    const bool        is_ghost   = (ghost_id   == node_id);

    const ImVec2 badge_size{18.0f * m_content_scale, 18.0f * m_content_scale};
    graph_line(18.0f);

    bool toggle_display = false;
    bool toggle_ghost   = false;

    if (is_display) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.20f, 0.45f, 0.85f, 1.0f});
    }
    if (ImGui::Button("D", badge_size)) {
        toggle_display = true;
    }
    if (is_display) {
        ImGui::PopStyleColor();
    }

    ImGui::SameLine();

    if (is_ghost) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{0.60f, 0.35f, 0.75f, 1.0f});
    }
    if (ImGui::Button("G", badge_size)) {
        toggle_ghost = true;
    }
    if (is_ghost) {
        ImGui::PopStyleColor();
    }

    if (toggle_display || toggle_ghost) {
        // Toggle off on the current holder, move otherwise; one operation
        // covers the implicit un-badge of the previous holder.
        std::size_t new_display_id = display_id;
        std::size_t new_ghost_id   = ghost_id;
        if (toggle_display) {
            new_display_id = is_display ? 0 : node_id;
        }
        if (toggle_ghost) {
            new_ghost_id = is_ghost ? 0 : node_id;
        }
        // Nothing is applied before the record: a refused one (a live edit is open; the stack logs it) changes no badge.
        context.geometry_graph_services->record_designation(*this, new_display_id, new_ghost_id);
    }

    if (shows_preview) {
        draw_preview(context);
    }
}

void Geometry_graph_node::on_removed_from_graph()
{
    // The node object may stay alive in the undo stack; its preview and its
    // payloads must not stay alive with it (texture-graph precedent).
    // Re-insertion re-marks the node dirty, so both are made again.
    release_intermediates();
}

namespace {

[[nodiscard]] auto release_payloads(std::vector<Geometry_payload>& payloads) -> bool
{
    bool released = false;
    for (Geometry_payload& payload : payloads) {
        if (payload.is_intermediate()) {
            payload  = Geometry_payload{};
            released = true;
        }
    }
    return released;
}

}

void Geometry_graph_node::release_intermediates()
{
    m_input_released  = release_payloads(m_input_payloads ) || m_input_released;
    m_output_released = release_payloads(m_output_payloads) || m_output_released;
    if (has_preview() || m_preview_elements) {
        mark_preview_missing();
    }
}

void Geometry_graph_node::start_with_released_intermediates()
{
    std::fill(m_input_payloads.begin(), m_input_payloads.end(), Geometry_payload{});
    std::fill(m_output_payloads.begin(), m_output_payloads.end(), Geometry_payload{});
    m_input_released  = !m_input_payloads.empty();
    m_output_released = !m_output_payloads.empty();
    if (m_output_released && !is_scene_output()) {
        mark_preview_missing();
    }
}

auto Geometry_graph_node::has_released_input() const -> bool
{
    return m_input_released;
}

auto Geometry_graph_node::has_released_output() const -> bool
{
    return m_output_released;
}

auto Geometry_graph_node::is_preview_missing() const -> bool
{
    return m_preview_missing;
}

void Geometry_graph_node::mark_preview_missing()
{
    m_preview_missing = true;
    m_preview_primitive.reset();
    m_preview_highlight_primitive.reset();
    m_preview_highlight_count = 0;
    m_preview_elements.reset();
    m_preview_sdf = Sdf_raymarch_source{};
    m_preview_texture.reset();
    m_preview_needs_render     = false;
    m_preview_wait_frame_count = 0;
}

auto Geometry_graph_node::get_output_revision() const -> std::uint64_t
{
    return m_output_revision;
}

void Geometry_graph_node::mark_all_dirty()
{
    mark_dirty();
}

void Geometry_graph_node::copy_residency(const Geometry_graph_node& from)
{
    m_output_revision = from.m_output_revision;
    m_input_released  = from.m_input_released;
    m_output_released = from.m_output_released;
    m_mesh_problem    = from.m_mesh_problem;
    if (from.m_preview_missing) {
        mark_preview_missing();
    } else {
        m_preview_missing = false;
    }
}

void Geometry_graph_node::set_restoring(const bool restoring)
{
    m_restoring = restoring;
}

auto Geometry_graph_node::is_restoring() const -> bool
{
    return m_restoring;
}

auto Geometry_graph_node::make_preview_payload() -> Geometry_payload
{
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins = get_output_pins();
    for (std::size_t slot = 0, end = pins.size(); slot < end; ++slot) {
        if (pins[slot].get_key() == Geometry_pin_key::geometry) {
            return get_output(slot);
        }
        if (pins[slot].get_key() == Geometry_pin_key::part) {
            const std::shared_ptr<const Kit_part_list> part = get_output(slot).get_part();
            return part
                ? Geometry_payload{.value = make_part_geometry(*part, c_kit_default_hard_edge_degrees), .normal_style = erhe::primitive::Normal_style::corner_normals}
                : Geometry_payload{};
        }
        if (pins[slot].get_key() == Geometry_pin_key::region) {
            const std::shared_ptr<const erhe::geometry::Region_2d> region = get_output(slot).get_region();
            std::shared_ptr<erhe::geometry::Geometry>              geometry;
            if (region) {
                const erhe::geometry::Region_status status = make_region_geometry(*region, geometry);
                if (status != erhe::geometry::Region_status::ok) {
                    m_mesh_problem = fmt::format("Not drawn: {}", erhe::geometry::c_str(status));
                    log_graph_editor->warn("{} node: {}", get_name(), m_mesh_problem);
                }
            }
            return geometry ? Geometry_payload{.value = geometry} : Geometry_payload{};
        }
    }
    return {}; // value and math nodes
}

auto Geometry_graph_node::make_preview_highlight() const -> Preview_highlight
{
    return {};
}

namespace {

enum class Preview_edge_lines : unsigned int {
    left_out = 0,
    drawn
};

[[nodiscard]] auto make_preview_primitive(
    erhe::scene_renderer::Mesh_memory&  mesh_memory,
    const erhe::geometry::Geometry&     render_geometry,
    const erhe::primitive::Normal_style normal_style,
    const Preview_edge_lines            edge_lines,
    const erhe::primitive::Primitive*   framed = nullptr // the primitive whose center the picture keeps
) -> std::shared_ptr<erhe::primitive::Primitive>
{
    erhe::primitive::Build_info build_info{
        .primitive_types = {
            .fill_triangles          = true,
            // Expanded fill soup for the preview's solid-wireframe edge-line
            // overlay (see Brush_preview / Preview_edge_lines_config).
            .fill_triangles_expanded = (edge_lines == Preview_edge_lines::drawn)
        },
        .buffer_info     = mesh_memory.make_primitive_buffer_info()
    };
    // The fill must have the exact positions of the edge-line overlay; the optimized variant quantizes them.
    build_info.buffer_info.optimize_meshes = false;
    // Built aside: the primitive has only the buffers, so the render geometry belongs to the product alone.
    erhe::primitive::Buffer_mesh                  buffer_mesh;
    erhe::primitive::Element_mappings             element_mappings;
    erhe::geometry::operation::Scoped_phase_timer phase_timer{"preview_renderable_mesh"};
    const bool is_built = erhe::primitive::build_buffer_mesh(
        buffer_mesh, render_geometry.get_mesh(), build_info, element_mappings, normal_style, nullptr, render_geometry.get_name()
    );
    if (!is_built) {
        return {};
    }
    if (framed != nullptr) {
        const glm::vec3 center = framed->get_renderable_mesh(erhe::primitive::Mesh_variant::original)->bounding_sphere.center;
        float           radius = 0.0f;
        for (const GEO::index_t vertex : render_geometry.get_mesh().vertices) {
            const GEO::vec3f p = erhe::geometry::get_pointf(render_geometry.get_mesh().vertices, vertex);
            radius = std::max(radius, glm::distance(center, glm::vec3{p.x, p.y, p.z}));
        }
        buffer_mesh.bounding_sphere = erhe::math::Sphere{.center = center, .radius = radius};
    }
    return std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh));
}

} // anonymous namespace

void Geometry_graph_node::build_preview_primitive(
    erhe::scene_renderer::Mesh_memory& mesh_memory,
    Render_geometries&                 render_geometries,
    Sdf_raymarch_renderer* const       renderer
)
{
    m_preview_primitive.reset();
    m_preview_highlight_primitive.reset();
    m_preview_highlight_count = 0;
    m_preview_sdf             = Sdf_raymarch_source{};
    // Even when the node evaluated to no / empty geometry and the primitive
    // stays null: take_preview() must adopt that emptiness (clearing the
    // stale thumbnail), which only the flag can distinguish from a shadow
    // that never evaluated.
    m_preview_built   = true;
    m_preview_missing = false;

    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins = get_output_pins();
    if (!pins.empty() && (pins.front().get_key() == Geometry_pin_key::sdf_function)) {
        const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_output(0).get_sdf_function();
        if (function) {
            m_preview_sdf = Sdf_raymarch_source{.input = make_sdf_raymarch_input(function)};
            if (renderer != nullptr) {
                renderer->compile_thumbnail(*m_preview_sdf.input);
            }
        }
        return;
    }

    const Geometry_payload                          shown        = make_preview_payload();
    const std::shared_ptr<erhe::geometry::Geometry> source       = shown.get_geometry();
    const erhe::primitive::Normal_style             normal_style = shown.normal_style;
    if (!source || (source->get_mesh().facets.nb() == 0) || (erhe::geometry::find_non_finite_vertex(source->get_mesh()) != GEO::NO_INDEX)) {
        return;
    }

    const Preview_highlight highlight = make_preview_highlight();
    const bool              is_shared = highlight.facets.empty(); // tinted faces are of this node alone
    if (is_shared) {
        m_preview_primitive = render_geometries.get_preview_primitives().find(source);
    }
    if (!m_preview_primitive) {
        std::shared_ptr<erhe::geometry::Geometry> render_geometry = render_geometries.get(source);
        if (!is_shared) {
            render_geometry = make_tinted_geometry(*render_geometry, highlight.facets);
        }
        m_preview_primitive = make_preview_primitive(mesh_memory, *render_geometry, normal_style, Preview_edge_lines::drawn);
        if (!m_preview_primitive) {
            log_graph_editor->warn("Geometry_graph_node: failed to build preview mesh for '{}'", get_name());
            return;
        }
        if (is_shared) {
            render_geometries.get_preview_primitives().set(source, m_preview_primitive);
        }
    }
    m_preview_highlight_count = highlight.taken_count;
    if (!highlight.edges.empty()) {
        if (const std::shared_ptr<erhe::geometry::Geometry> bars = make_edge_bars(*highlight.edge_geometry, highlight.edges); bars) {
            m_preview_highlight_primitive = make_preview_primitive(
                mesh_memory, *bars, erhe::primitive::Normal_style::polygon_normals, Preview_edge_lines::left_out, m_preview_primitive.get()
            );
        }
    }
}

void Geometry_graph_node::mark_evaluated()
{
    if (is_dirty()) {
        ++m_output_revision;
    }
    m_evaluated_in_run = true;
    m_output_released  = false;
}

void Geometry_graph_node::add_payload_bytes(std::unordered_set<const erhe::geometry::Geometry*>& counted, std::size_t& byte_count) const
{
    const auto add = [&](const Geometry_payload& payload) {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
        if (geometry && counted.insert(geometry.get()).second) {
            byte_count += geometry->get_byte_count();
        }
    };
    for (std::size_t slot = 0, end = get_input_pins().size(); slot < end; ++slot) {
        add(get_input(slot));
    }
    for (std::size_t slot = 0, end = get_output_pins().size(); slot < end; ++slot) {
        add(get_output(slot));
    }
}

void Geometry_graph_node::set_evaluate_ms(const double milliseconds)
{
    m_evaluate_ms = milliseconds;
}

void Geometry_graph_node::set_preview_ms(const double milliseconds)
{
    m_preview_ms = milliseconds;
}

auto Geometry_graph_node::get_evaluate_ms() const -> const std::optional<double>&
{
    return m_evaluate_ms;
}

auto Geometry_graph_node::get_preview_ms() const -> const std::optional<double>&
{
    return m_preview_ms;
}

void Geometry_graph_node::adopt_evaluation_state(Geometry_graph_node& from)
{
    if (from.m_evaluated_in_run || from.m_preview_ms.has_value()) {
        m_preview_ms = from.m_preview_ms; // empty after an evaluation that built no preview
        from.m_preview_ms.reset();
    }
    if (!from.m_evaluated_in_run) {
        take_back_dirty_state(from);
        return; // a clean shadow holds default state, not the live node's
    }
    m_evaluate_ms = from.m_evaluate_ms;
    from.m_evaluated_in_run = false;
    take_evaluation_state(from);
}

void Geometry_graph_node::take_preview(Geometry_graph_node& from)
{
    if (!from.m_preview_built) {
        return; // shadow did not evaluate - keep the cached preview
    }
    from.m_preview_built = false;
    m_preview_primitive           = std::move(from.m_preview_primitive);
    m_preview_highlight_primitive = std::move(from.m_preview_highlight_primitive);
    m_preview_highlight_count     = from.m_preview_highlight_count;
    m_preview_elements            = std::move(from.m_preview_elements);
    m_preview_sdf                 = std::move(from.m_preview_sdf);
    m_preview_sdf_status          = Sdf_raymarch_status::pending;
    if (!m_preview_primitive && !m_preview_sdf.input) {
        // Evaluated to no / empty geometry (e.g. an operation node whose
        // input link was cut): drop the stale thumbnail too, or the canvas
        // keeps drawing the old geometry.
        m_preview_texture.reset();
        m_preview_needs_render = false;
        return;
    }
    m_preview_needs_render = true;
}

auto Geometry_graph_node::get_preview_primitive() const -> const std::shared_ptr<erhe::primitive::Primitive>&
{
    return m_preview_primitive;
}

auto Geometry_graph_node::get_preview_highlight_primitive() const -> const std::shared_ptr<erhe::primitive::Primitive>&
{
    return m_preview_highlight_primitive;
}

auto Geometry_graph_node::get_preview_highlight_count() const -> std::size_t
{
    return m_preview_highlight_count;
}

auto Geometry_graph_node::get_preview_elements() const -> const std::shared_ptr<const Taken_elements>&
{
    return m_preview_elements;
}

auto Geometry_graph_node::get_preview_sdf() const -> const Sdf_raymarch_source&
{
    return m_preview_sdf;
}

auto Geometry_graph_node::get_preview_sdf_status() const -> Sdf_raymarch_status
{
    return m_preview_sdf_status;
}

void Geometry_graph_node::prepare_preview_sdf(Sdf_raymarch_renderer& renderer)
{
    m_preview_sdf_status = renderer.prepare(m_preview_sdf);
}

auto Geometry_graph_node::has_preview() const -> bool
{
    return m_preview_primitive || m_preview_sdf.input;
}

auto Geometry_graph_node::preview_needs_render() const -> bool
{
    // The edge line width in texels follows the line reference size; small differences are not worth a render.
    constexpr float line_width_tolerance = 1.2f;
    const float     line_size            = get_preview_line_reference_size();
    const bool      is_line_width_outdated =
        m_preview_primitive &&
        (m_preview_draw_state.get_draw().visibility == Preview_visibility::visible) &&
        (
            (line_size > m_preview_rendered_line_size * line_width_tolerance) ||
            (m_preview_rendered_line_size > line_size * line_width_tolerance)
        );
    return m_preview_needs_render || is_line_width_outdated;
}

void Geometry_graph_node::mark_preview_needs_render()
{
    m_preview_needs_render = true;
}

auto Geometry_graph_node::get_preview_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    return m_preview_texture;
}

void Geometry_graph_node::take_rendered_preview(const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    m_preview_texture            = texture;
    m_preview_rendered_line_size = get_preview_line_reference_size();
    m_preview_needs_render       = false;
}

auto Geometry_graph_node::get_preview_orientation() const -> const glm::quat&
{
    return m_preview_orientation;
}

auto Geometry_graph_node::get_preview_desired_texture_size() const -> int
{
    return m_preview_draw_state.choose_texture_size(m_preview_texture ? m_preview_texture->get_width() : 0);
}

auto Geometry_graph_node::get_preview_line_reference_size() const -> float
{
    const Preview_draw& draw = m_preview_draw_state.get_draw();
    return std::max(draw.display_size, draw.canvas_size);
}

auto Geometry_graph_node::get_preview_draw() const -> const Preview_draw&
{
    return m_preview_draw_state.get_draw();
}

void Geometry_graph_node::note_preview_hidden()
{
    m_preview_draw_state.note_hidden();
}

auto Geometry_graph_node::get_preview_wait_frame_count() const -> int
{
    return m_preview_wait_frame_count;
}

void Geometry_graph_node::set_preview_wait_frame_count(const int frame_count)
{
    m_preview_wait_frame_count = frame_count;
}

void Geometry_graph_node::draw_preview(App_context& context)
{
    // Display geometry laid out in the zoomed node content, so the
    // on-screen size scales with the view (issue #251), fitted to the node's
    // available content space (center-column width, remaining height when
    // the node has a requested Size). The render-target resolution follows
    // it too (quantized; see get_preview_desired_texture_size), so a
    // zoomed-in or enlarged node is not upscaled from a low-resolution
    // render.
    if (m_preview_sdf.input && (m_preview_sdf_status != Sdf_raymarch_status::ready) && (m_preview_sdf_status != Sdf_raymarch_status::pending)) {
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, get_sdf_raymarch_status_text(m_preview_sdf_status, *m_preview_sdf.input));
        return;
    }
    const float  canvas_size = graph_fit_square();
    const ImRect box         = graph_box(ImVec2{canvas_size, canvas_size});
    const float  size        = box.GetWidth();
    m_preview_draw_state.note_draw(
        context.time->get_frame_number(),
        graph_make_preview_draw(box, canvas_size),
        (context.graphics_device != nullptr) ? context.graphics_device->get_info().max_texture_size : preview_max_texture_size
    );
    if (!m_preview_texture || (context.imgui_renderer == nullptr)) {
        ImGui::Dummy(box.GetSize()); // the reserved preview area is an item even before the first render
        return;
    }
    const ImVec2 image_top_left = box.Min;
    context.imgui_renderer->image(
        erhe::imgui::Draw_texture_parameters{
            .texture_reference = m_preview_texture,
            .width             = static_cast<int>(size),
            .height            = static_cast<int>(size),
            .uv0               = context.imgui_renderer->get_rtt_uv0(),
            .uv1               = context.imgui_renderer->get_rtt_uv1(),
            .filter            = erhe::graphics::Filter::linear,
            .mipmap_mode       = erhe::graphics::Sampler_mipmap_mode::linear,
            .debug_label       = "Geometry_graph_node preview"
        }
    );

    // Arcball tumble: an invisible button overlaid on the image captures the
    // left drag (an active ImGui item also keeps the node editor from
    // interpreting the drag as a node move). World-Y yaw for horizontal
    // motion, camera-right (world X - the preview camera has no roll and no
    // sideways offset) pitch for vertical, composed in world space so it
    // behaves like grabbing the surface. Sensitivity is per screen pixel.
    ImGui::SetCursorScreenPos(image_top_left);
    ImGui::InvisibleButton("##preview_arcball", ImVec2{size, size});
    const bool arcball_active = ImGui::IsItemActive();
    if (arcball_active && has_preview()) {
        const ImVec2 mouse_delta = ImGui::GetIO().MouseDelta;
        if ((mouse_delta.x != 0.0f) || (mouse_delta.y != 0.0f)) {
            constexpr float radians_per_pixel = 0.012f;
            const glm::quat yaw   = glm::angleAxis(radians_per_pixel * mouse_delta.x, glm::vec3{0.0f, 1.0f, 0.0f});
            const glm::quat pitch = glm::angleAxis(radians_per_pixel * mouse_delta.y, glm::vec3{1.0f, 0.0f, 0.0f});
            m_preview_orientation = glm::normalize(yaw * pitch * m_preview_orientation);
            m_preview_needs_render = true;
        }
    }

    // Auto-rotation (optional; graph_node_previews.auto_rotate): hovering
    // the node spins the preview around world Y. Paused while the arcball
    // drag is active - it resumes when the drag ends. The orientation
    // persists so the model stops in place when the interaction ends.
    // Re-rendering goes through the normal budgeted path
    // (update_node_previews).
    const bool auto_rotate =
        (context.editor_settings != nullptr) &&
        context.editor_settings->graph_node_previews.auto_rotate;
    if (auto_rotate && !arcball_active && (m_is_hovered || ImGui::IsItemHovered()) && has_preview()) {
        const glm::quat spin = glm::angleAxis(1.5f * ImGui::GetIO().DeltaTime, glm::vec3{0.0f, 1.0f, 0.0f});
        m_preview_orientation = glm::normalize(spin * m_preview_orientation);
        m_preview_needs_render = true;
    }
}

auto Geometry_graph_node::get_log_id() const -> std::size_t
{
    return (m_log_source_id != 0) ? m_log_source_id : get_id();
}

void Geometry_graph_node::set_log_source_id(const std::size_t id)
{
    m_log_source_id = id;
}

void Geometry_graph_node::on_dirty()
{
    const bool was_dirty = is_dirty();
    Graph_editor_node::on_dirty();
    m_refused_parameters.clear(); // the change may be what the refusal asks for
    if (m_enclosing_group != nullptr) {
        m_enclosing_group->on_inner_node_dirty(*this);
        m_enclosing_group->mark_dirty();
        return;
    }
    if (const std::shared_ptr<IGeometry_graph_owner> owner = was_dirty ? std::shared_ptr<IGeometry_graph_owner>{} : get_owner(); owner) {
        owner->note_dirty(*this);
    }
}

void Geometry_graph_node::note_layout_changed()
{
    if (m_enclosing_group != nullptr) {
        m_enclosing_group->on_inner_layout_changed();
    }
}

void Geometry_graph_node::note_layout_built()
{
    if (m_enclosing_group != nullptr) {
        m_enclosing_group->on_inner_layout_built(*this);
    }
}

auto Geometry_graph_node::get_edit_scope() const -> const std::shared_ptr<Group_edit_scope>&
{
    return m_edit_scope;
}

auto Geometry_graph_node::get_content_key() const -> const std::string&
{
    return m_content_key;
}

void Geometry_graph_node::set_content_key(const std::string& key)
{
    m_content_key = key;
}

void Geometry_graph_node::set_edit_scope(const std::shared_ptr<Group_edit_scope>& scope)
{
    m_edit_scope = scope;
}

auto Geometry_graph_node::get_enclosing_group() const -> Geometry_graph_node*
{
    return m_enclosing_group;
}

void Geometry_graph_node::set_enclosing_group(Geometry_graph_node* const group)
{
    m_enclosing_group = group;
}

auto Geometry_graph_node::get_owner() const -> std::shared_ptr<IGeometry_graph_owner>
{
    return m_owner.lock();
}

auto Geometry_graph_node::get_owning_graph_mesh() const -> std::shared_ptr<Graph_mesh>
{
    return std::dynamic_pointer_cast<Graph_mesh>(get_owner());
}

void Geometry_graph_node::set_owner(const std::shared_ptr<IGeometry_graph_owner>& owner)
{
    m_owner = owner;
    // The node shares the asset's host (see Graph_asset::set_item_host);
    // this covers a node added after the asset was hosted.
    set_item_host(owner ? owner->get_owner_item().get_item_host() : nullptr);
}

}
