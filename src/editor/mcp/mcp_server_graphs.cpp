// Mcp_server graph tools (geometry graph, graph textures / meshes, texture graph).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "prefabs/instance_structure.hpp"
#include "preview/preview_texture_pool.hpp"
#include "level/kit_leaf_arc.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"
#include "level/kit_layout.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "geometry_graph/geometry_graph_residency.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/mesh_reports.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "geometry_graph/nodes/selection_consumer_node.hpp"
#include "graph/node_properties.hpp"
#include "graph_editor/graph_link_routing.hpp"
#include "graph_editor/graph_serialization.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/generated/graph_bake_encoder.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_properties.hpp"
#include "schematic/schematic_window.hpp"
#include "scene/item_lookup.hpp"
#include "texture_graph/bake_profile.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/material_maker_import_window.hpp"
#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_compose.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "texture_graph/texture_group_library.hpp"
#include "texture_graph/nodes/texture_descriptor_node.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_iterate_node.hpp"
#include "texture_graph/texture_payload.hpp"
#include "texture_graph/texture_renderer.hpp"

#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_node_descriptors.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"
#include "texture_graph/nodes/texture_sdf_render_node.hpp"
#include "windows/editor_windows.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/region_2d.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_node_editor.h"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_texgen/composer.hpp"
#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"
#include "erhe_texgen/shader_code.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <unordered_set>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   include "erhe_voxel/voxel.hpp"
#endif

namespace editor {

using namespace mcp_server_detail;

namespace {

[[nodiscard]] auto geometry_graph_pin_json(const erhe::graph::Pin& pin) -> json
{
    return json{
        {"slot",        pin.get_slot()},
        {"key",         pin.get_key()},
        {"name",        std::string{pin.get_name()}},
        {"link_count",  pin.get_links().size()},
        {"multi_link",  pin.allows_multiple_links()}
    };
}

[[nodiscard]] auto mesh_report_json(const erhe::geometry::Mesh_report& report) -> json
{
    json components = json::array();
    for (const erhe::geometry::Mesh_report_component& component : report.components) {
        json entry{
            {"closed",       component.closed},
            {"facet_count",  component.facet_count},
            {"vertex_count", component.vertex_count},
            {"edge_count",   component.edge_count}
        };
        if (component.genus.has_value()) {
            entry["genus"] = component.genus.value();
        }
        components.push_back(std::move(entry));
    }
    json result{
        {"closed",                   report.closed},
        {"boundary_edge_count",      report.boundary_edge_count},
        {"non_manifold_edge_count",  report.non_manifold_edge_count},
        {"inconsistent_edge_count",  report.inconsistent_edge_count},
        {"facet_without_area_count", report.facet_without_area_count},
        {"component_count",          report.components.size()},
        {"components",               std::move(components)},
        {"area",                     report.area}
    };
    if (report.facet_count > 0) {
        result["bounds_min"] = {report.bounds_min.x, report.bounds_min.y, report.bounds_min.z};
        result["bounds_max"] = {report.bounds_max.x, report.bounds_max.y, report.bounds_max.z};
    }
    if (report.genus.has_value()) {
        result["genus"] = report.genus.value();
    }
    if (report.volume.has_value()) {
        result["volume"] = report.volume.value();
    }
    return result;
}

// Summary of a pin payload: type tag plus the stats that matter for
// scripted verification (vertex / facet counts, point / instance counts,
// scalar values).
enum class Facet_tag_report : unsigned int { none = 0, facet_counts };

class Geometry_payload_options
{
public:
    Mesh_reports*    mesh_reports{nullptr}; // when given, geometry payloads carry their mesh report
    Facet_tag_report facet_tags  {Facet_tag_report::none};
};

// Each tag of the mesh, in the order of its bits, with the number of facets that have it.
[[nodiscard]] auto facet_tags_json(const erhe::geometry::Geometry& geometry) -> json
{
    const erhe::geometry::Facet_tag_names& names = geometry.get_facet_tag_names();
    json result = json::array();
    for (const std::string& name : names.get_names()) {
        const uint64_t mask = names.get_mask(name);
        result.push_back({
            {"name",        name},
            {"facet_count", std::ranges::count_if(geometry.get_facet_tags(), [mask](const uint64_t tags) { return (tags & mask) != 0; })}
        });
    }
    return result;
}

[[nodiscard]] auto geometry_payload_json(const Geometry_payload& payload, const Geometry_payload_options& options) -> json
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        json result{{"type", "geometry"}, {"vertex_count", mesh.vertices.nb()}, {"facet_count", mesh.facets.nb()}};
        if (options.mesh_reports != nullptr) {
            result["mesh_report"] = mesh_report_json(*options.mesh_reports->get(geometry));
        }
        if (options.facet_tags == Facet_tag_report::facet_counts) {
            result["facet_tags"] = facet_tags_json(*geometry);
        }
        return result;
    }
    const std::shared_ptr<Point_cloud> points = payload.get_points();
    if (points) {
        return json{{"type", "points"}, {"point_count", points->positions.size()}};
    }
    const std::shared_ptr<Geometry_instances> instances = payload.get_instances();
    if (instances) {
        return json{{"type", "instances"}, {"instance_count", instances->instance_count()}};
    }
    if (std::holds_alternative<float>(payload.value)) {
        return json{{"type", "float"}, {"value", payload.get_float()}};
    }
    if (std::holds_alternative<int>(payload.value)) {
        return json{{"type", "int"}, {"value", payload.get_int()}};
    }
    if (std::holds_alternative<bool>(payload.value)) {
        return json{{"type", "bool"}, {"value", payload.get_bool()}};
    }
    if (std::holds_alternative<glm::vec3>(payload.value)) {
        const glm::vec3 v = payload.get_vec3();
        return json{{"type", "vec3"}, {"value", {v.x, v.y, v.z}}};
    }
    if (std::holds_alternative<glm::vec4>(payload.value)) {
        const glm::vec4 v = payload.get_vec4();
        return json{{"type", "vec4"}, {"value", {v.x, v.y, v.z, v.w}}};
    }
    if (std::holds_alternative<glm::mat4>(payload.value)) {
        const glm::mat4 m = payload.get_mat4();
        return json{{"type", "mat4"}, {"value", std::vector<float>(&m[0][0], &m[0][0] + 16)}}; // column after column
    }
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
    const std::shared_ptr<erhe::voxel::Grid> sdf = payload.get_sdf();
    if (sdf) {
        return json{
            {"type",               "sdf"},
            {"active_voxel_count", sdf->get_active_voxel_count()},
            {"voxel_size",         sdf->get_voxel_size()}
        };
    }
#endif
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = payload.get_sdf_function();
    if (function) {
        // Distances at fixed probe points fingerprint the function, so a script sees an edit take effect.
        static constexpr glm::vec3 c_probe_points[] = {
            glm::vec3{ 0.0f,   0.0f,  0.0f},
            glm::vec3{ 0.25f,  0.15f, 0.1f},
            glm::vec3{-0.2f,   0.3f, -0.1f},
            glm::vec3{ 0.1f,  -0.25f, 0.3f},
            glm::vec3{ 0.7f,   0.05f, 0.05f}  // outside deformations that keep a slab around an axis plane fixed
        };
        erhe::sdf::Sdf_scratch scratch;
        json probe_distances = json::array();
        json probe_ids       = json::array(); // the material id at each probe point
        for (const glm::vec3& point : c_probe_points) {
            const glm::vec2 sample = function->evaluate_point(point, scratch);
            probe_distances.push_back(sample.x);
            probe_ids.push_back(sample.y);
        }
        const erhe::math::Aabb bounds = function->get_bounds();
        json result{
            {"type",            "sdf_function"},
            {"dimension",       function->get_dimension()},
            {"exact",           function->is_exact()},
            {"bounded",         !erhe::sdf::is_unbounded(bounds)},
            {"probe_distances", probe_distances},
            {"probe_ids",       probe_ids}
        };
        const float clamp_distance = function->get_clamp_distance();
        if (std::isfinite(clamp_distance)) {
            result["clamp_distance"] = clamp_distance; // the trusted band below a grid function (doc/erhe/sdf.md)
        }
        if (!erhe::sdf::is_unbounded(bounds)) {
            result["bounds_min"] = {bounds.min.x, bounds.min.y, bounds.min.z};
            result["bounds_max"] = {bounds.max.x, bounds.max.y, bounds.max.z};
        }
        return result;
    }
    if (std::holds_alternative<std::shared_ptr<erhe::primitive::Material>>(payload.value)) {
        const std::shared_ptr<erhe::primitive::Material> material = payload.get_material();
        return json{{"type", "material"}, {"name", material ? json(material->get_name()) : json(nullptr)}};
    }
    if (const std::shared_ptr<const Kit_part_list> part = payload.get_part(); part) {
        return json{{"type", "part"}, {"part_count", part->get_part_count()}};
    }
    if (const std::shared_ptr<const Kit_profile> profile = payload.get_profile(); profile) {
        return json{{"type", "profile"}, {"point_count", profile->points.size()}};
    }
    if (const std::shared_ptr<const Kit_leaf_arc> arc = payload.get_leaf_arc(); arc) {
        return json{{"type", "leaf_arc"}, {"length", arc->length}};
    }
    if (const std::shared_ptr<const erhe::geometry::Region_2d> region = payload.get_region(); region) {
        const std::span<const erhe::geometry::Region_loop> loops = region->get_loops();
        json result{
            {"type",        "region"},
            {"loop_count",  loops.size()}, // the holes too
            {"hole_count",  std::ranges::count(loops, erhe::geometry::Region_loop_kind::hole, &erhe::geometry::Region_loop::kind)},
            {"point_count", region->get_points().size()},
            {"area",        erhe::geometry::region_area(*region)},
            {"edge_names",  std::vector<std::string>(region->get_names().begin(), region->get_names().end())}
        };
        glm::dvec2 bounds_min{0.0};
        glm::dvec2 bounds_max{0.0};
        if (erhe::geometry::region_bounds(*region, bounds_min, bounds_max)) {
            result["bounds_min"] = {bounds_min.x, bounds_min.y};
            result["bounds_max"] = {bounds_max.x, bounds_max.y};
        }
        return result;
    }
    if (const erhe::geometry::Selection_rule_ptr selection = payload.get_selection(); selection) {
        return json{{"type", "selection"}, {"rule", erhe::geometry::describe_selection_rule(*selection, 1000)}};
    }
    if (!payload.has_value()) {
        return json{{"type", "empty"}};
    }
    return json{{"type", "other"}};
}

// What a group node is an instance of; the inputs carry the definition's defaults.
[[nodiscard]] auto geometry_group_json(const Group_node& group) -> json
{
    json interface_json = geometry_group_interface_json(group.get_group_pins());
    for (std::size_t i = 0, end = group.get_group_pins().inputs.size(); i < end; ++i) {
        const json& default_value = group.get_group_pins().inputs[i].default_value;
        if (!default_value.is_null()) {
            interface_json["inputs"][i]["default"] = default_value;
        }
    }
    const bool        is_entry = group.is_entry_instance();
    const std::string error    = group.get_definition_error().empty() ? group.get_nested_error() : group.get_definition_error();
    return json{
        {"entry",     is_entry ? json(group.get_factory_type_name()) : json(nullptr)},
        {"path",      is_entry ? json(nullptr) : json(group.get_path())},
        {"label",     group.get_label().empty() ? json(nullptr) : json(group.get_label())},
        {"interface", std::move(interface_json)},
        {"for_each",      group.get_run() == Group_run::for_each_index},
        {"entered",       group.is_open()},
        {"unsaved_edits", group.has_unsaved_edits()},
        {"outdated",  group.get_outdated_reason().empty() ? json(nullptr) : json(group.get_outdated_reason())},
        {"failed",    !group.get_definition_error().empty()},
        {"error",     error.empty() ? json(nullptr) : json(error)}
    };
}

[[nodiscard]] auto geometry_graph_node_json(const Geometry_graph_node& node, const Geometry_payload_options& options = {}) -> json
{
    json inputs  = json::array();
    json outputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_input_pins()) {
        inputs.push_back(geometry_graph_pin_json(pin));
    }
    json output_payloads = json::array();
    std::size_t output_slot = 0;
    for (const erhe::graph::Pin& pin : node.get_output_pins()) {
        outputs.push_back(geometry_graph_pin_json(pin));
        output_payloads.push_back(geometry_payload_json(node.get_output(output_slot), options));
        ++output_slot;
    }
    json parameters = json::object();
    node.write_parameters(parameters);
    json result{
        {"id",              node.get_id()},
        {"name",            node.get_name()},
        {"type",            node.get_factory_type_name()},
        {"parameters",      parameters},
        {"inputs",          inputs},
        {"outputs",         outputs},
        {"output_payloads", output_payloads}
    };
    // Canvas position now lives on the node (shared by every editor window,
    // persisted with the graph).
    if (node.has_canvas_position()) {
        result["position"] = {node.get_canvas_x(), node.get_canvas_y()};
    }
    std::vector<std::string> warnings = node.get_warnings();
    if (!node.get_use_problem().empty()) {
        warnings.push_back(node.get_use_problem());
    }
    if (!node.get_refused_parameters().empty()) {
        warnings.push_back(node.get_refused_parameters());
    }
    if (!node.get_mesh_problem().empty()) {
        warnings.push_back(node.get_mesh_problem());
    }
    if (!warnings.empty()) {
        result["warnings"] = warnings;
    }
    const Selection_consumer_node* selection_consumer = dynamic_cast<const Selection_consumer_node*>(&node);
    if ((selection_consumer != nullptr) && !selection_consumer->get_notes().empty()) {
        result["notes"] = selection_consumer->get_notes();
    }
    // Milliseconds of the last evaluation; absent while the node never ran (doc/editor/geometry_nodes.md "Profile").
    if (node.get_evaluate_ms().has_value()) {
        result["evaluate_ms"] = node.get_evaluate_ms().value();
    }
    if (node.get_preview_ms().has_value()) {
        result["preview_ms"] = node.get_preview_ms().value();
    }
    // The material each id of the sink shades with (doc/editor/geometry_nodes.md "Viewport preview").
    const Sdf_raymarch_node* raymarch_node = dynamic_cast<const Sdf_raymarch_node*>(&node);
    if (raymarch_node != nullptr) {
        result["material_names"] = raymarch_node->get_material_names();
    }
    const Group_node* group_node = dynamic_cast<const Group_node*>(&node);
    if (group_node != nullptr) {
        result["group"] = geometry_group_json(*group_node);
    }
    return result;
}

[[nodiscard]] auto find_geometry_graph_node(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::size_t                                        id
) -> Geometry_graph_node*
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (node->get_id() == id) {
            return node.get();
        }
    }
    return nullptr;
}

[[nodiscard]] auto parse_node_edge(const json& value, int& out_edge) -> bool
{
    if (value.is_string()) {
        const std::string name = value.get<std::string>();
        if (name == "left") {
            out_edge = Node_edge::left;
            return true;
        }
        if (name == "right") {
            out_edge = Node_edge::right;
            return true;
        }
    }
    return false;
}

// Empty, or why the operation was refused.
[[nodiscard]] auto execute_graph_layout(
    App_context&                                       context,
    std::vector<Graph_layout_operation::Node_change>&& nodes,
    std::vector<Graph_layout_operation::Link_change>&& links
) -> std::string
{
    const std::shared_ptr<Graph_layout_operation> operation = std::make_shared<Graph_layout_operation>(std::move(nodes), std::move(links));
    return (context.operation_stack->execute_now(operation) == Operation_outcome::refused) ? operation->get_error() : std::string{};
}

// Records the routing a tool has just written to a link; empty, or why it was refused (the link has its routing back).
[[nodiscard]] auto record_link_routing(App_context& context, erhe::graph::Link& link, const Graph_link_routing& before) -> std::string
{
    Graph_link_routing after = get_graph_link_routing(link);
    if (after == before) {
        return {};
    }
    erhe::graph::Pin* const source_pin = link.get_source();
    erhe::graph::Pin* const sink_pin   = link.get_sink();
    std::vector<Graph_layout_operation::Link_change> links;
    links.push_back(
        Graph_layout_operation::Link_change{
            .link = make_graph_link_record<erhe::graph::Node>(source_pin, sink_pin), .before = before, .after = std::move(after)
        }
    );
    const std::string refusal = execute_graph_layout(context, {}, std::move(links));
    if (!refusal.empty()) {
        set_graph_link_routing(source_pin, sink_pin, before);
    }
    return refusal;
}

// Shared implementation of the *_graph_set_node_layout tools: applies the
// optional layout arguments (canvas position, ui scale, pin edges) to a
// graph editor node and reports the resulting layout, one undo entry.
template <typename Window, typename Node>
[[nodiscard]] auto apply_node_layout(App_context& context, Window& window, Node& node, const json& args) -> std::string
{
    const Graph_node_layout before = get_graph_node_layout(node);
    Graph_node_layout       after  = before;
    if (args.contains("position")) {
        if (!args["position"].is_array() || (args["position"].size() != 2)) {
            return make_error_content("'position' must be an array of two numbers");
        }
        after.position = glm::vec2{args["position"][0].get<float>(), args["position"][1].get<float>()};
    }
    if (args.contains("width")) {
        if (!args["width"].is_number()) {
            return make_error_content("'width' must be a number (canvas units; 0 = automatic)");
        }
        after.size.x = args["width"].get<float>();
    }
    if (args.contains("height")) {
        if (!args["height"].is_number()) {
            return make_error_content("'height' must be a number (canvas units; 0 = automatic)");
        }
        after.size.y = args["height"].get<float>();
    }
    if (args.contains("pin_label_width")) {
        if (!args["pin_label_width"].is_number()) {
            return make_error_content("'pin_label_width' must be a number (canvas units; 0 = labels on pin hover only)");
        }
        after.pin_label_width = args["pin_label_width"].get<float>();
    }
    if (args.contains("input_edge") && !parse_node_edge(args["input_edge"], after.input_pin_edge)) {
        return make_error_content("'input_edge' must be \"left\" or \"right\"");
    }
    if (args.contains("output_edge") && !parse_node_edge(args["output_edge"], after.output_pin_edge)) {
        return make_error_content("'output_edge' must be \"left\" or \"right\"");
    }
    if (after != before) {
        std::vector<Graph_layout_operation::Node_change> nodes;
        nodes.push_back(
            Graph_layout_operation::Node_change{
                .node = std::dynamic_pointer_cast<Graph_editor_node>(node.node_from_this()), .before = before, .after = after
            }
        );
        const std::string refusal = execute_graph_layout(context, std::move(nodes), {});
        if (!refusal.empty()) {
            return make_error_content(refusal);
        }
    }
    const ImVec2 position = window.get_node_position(node);
    json result;
    result["node_id"]     = node.get_id();
    result["position"]    = json::array({position.x, position.y});
    result["width"]           = node.get_ui_width();  // 0 = automatic
    result["height"]          = node.get_ui_height(); // 0 = automatic
    result["pin_label_width"] = node.get_pin_label_width();
    result["input_edge"]  = (node.get_input_pin_edge()  == Node_edge::right) ? "right" : "left";
    result["output_edge"] = (node.get_output_pin_edge() == Node_edge::right) ? "right" : "left";
    return make_json_content(result).dump();
}

// The node and link tools of a graph of Geometry_graph_node nodes, one instantiation per owner of such graphs. Tools states:
//   Window                        what has the undoable edits these bodies call
//   prefix                        of the tool names
//   find_window(context, args, out_error), has_target(window), no_target
//   refuse_remove(node)           empty: the node may go
//   on_structure_edited(window)   after a node or a link came or went
class Geometry_graph_tools
{
public:
    using Window = Geometry_graph_window;
    static constexpr const char* prefix    = "geometry_graph";
    static constexpr const char* no_target = "No target Graph Mesh - create one (create_graph_mesh) or set the target (set_geometry_graph_target) first";

    [[nodiscard]] static auto find_window(App_context& context, const json&, std::string& out_error) -> Window*
    {
        if (context.geometry_graph_window == nullptr) {
            out_error = "Geometry graph window not available";
        }
        return context.geometry_graph_window;
    }
    [[nodiscard]] static auto has_target(Window& window) -> bool { return static_cast<bool>(window.get_current_graph_mesh()); }
    [[nodiscard]] static auto refuse_remove(const Geometry_graph_node&) -> std::string { return {}; }
    // Structural MCP edits schedule the shared DAG auto layout: scripted
    // graph construction never places nodes, so without this the canvas
    // ends up a spawn-grid pile. Applied deferred, once the window has
    // drawn every node with a stable measured size.
    // An entered group is laid out by its author: what is there keeps its place.
    static void on_structure_edited(Window& window)
    {
        if (const std::shared_ptr<Geometry_graph_level>& level = window.get_level(); level && !level->get_group()) {
            window.request_automatic_layout(Graph_editor_window_base::Layout_origin::graph_build);
        }
    }
};

// The schematic of the scene args name; its edits need no window.
class Schematic_tools
{
public:
    using Window = Scene_schematic;
    static constexpr const char* prefix    = "schematic";
    static constexpr const char* no_target = "";

    [[nodiscard]] static auto find_window(App_context& context, const json& args, std::string& out_error) -> Window*
    {
        const std::string scene_name = args.value("scene_name", "");
        for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
            if (scene_root->get_name() == scene_name) {
                Scene_schematic& schematic = scene_root->get_schematic(context);
                schematic.update(); // the ids the arguments name are those of the scene as it is
                return &schematic;
            }
        }
        out_error = "Scene not found: " + scene_name;
        return nullptr;
    }
    [[nodiscard]] static auto has_target(Window&) -> bool { return true; }
    [[nodiscard]] static auto refuse_remove(const Geometry_graph_node& node) -> std::string
    {
        const bool is_piece = dynamic_cast<const Schematic_piece_node*>(&node) != nullptr;
        return is_piece ? std::string{"the node of a scene node goes when Schematic.shown of that node is false (set_item_property)"} : std::string{};
    }
    static void on_structure_edited(Window&) {}
};

template <typename Tools>
[[nodiscard]] auto graph_tool_add_node(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    if (!Tools::has_target(*window)) {
        return make_error_content(Tools::no_target);
    }
    const std::string type_name = args.value("type", "");
    std::string refusal;
    Geometry_graph_node* node = window->add_node_of_type(type_name, nullptr, refusal);
    if (node == nullptr) {
        return make_error_content(fmt::format("{}_add_node: refused: {}; nothing was added", Tools::prefix, refusal));
    }
    Tools::on_structure_edited(*window);
    return make_json_content(geometry_graph_node_json(*node)).dump();
}

template <typename Tools>
[[nodiscard]] auto graph_tool_remove_node(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Geometry_graph_node* node = find_geometry_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (const std::string refusal = Tools::refuse_remove(*node); !refusal.empty()) {
        return make_error_content(fmt::format("{}_remove_node: refused: {}", Tools::prefix, refusal));
    }
    window->remove_node(std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()));
    Tools::on_structure_edited(*window);

    json result;
    result["removed"] = true;
    return make_json_content(result).dump();
}

template <typename Tools>
[[nodiscard]] auto graph_tool_set_parameter(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Geometry_graph_node* node = find_geometry_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (!args.contains("parameters") || !args["parameters"].is_object()) {
        return make_error_content("Missing 'parameters' object");
    }
    std::string refusal;
    const Operation_outcome outcome = window->set_node_parameters(
        std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()),
        args["parameters"],
        refusal
    );
    if (outcome == Operation_outcome::refused) {
        return make_error_content(fmt::format("{}_set_parameter: refused: {}; nothing was changed", Tools::prefix, refusal));
    }
    return make_json_content(geometry_graph_node_json(*node)).dump();
}

template <typename Tools>
[[nodiscard]] auto graph_tool_connect(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Geometry_graph_node* source_node = find_geometry_graph_node(window->get_nodes(), source_node_id);
    Geometry_graph_node* sink_node   = find_geometry_graph_node(window->get_nodes(), sink_node_id);
    if (source_node == nullptr) {
        return make_error_content("Source node not found");
    }
    if (sink_node == nullptr) {
        return make_error_content("Sink node not found");
    }
    if (source_slot >= source_node->get_output_pins().size()) {
        return make_error_content("Source slot out of range");
    }
    if (sink_slot >= sink_node->get_input_pins().size()) {
        return make_error_content("Sink slot out of range");
    }
    erhe::graph::Pin* source_pin = &source_node->get_output_pins().at(source_slot);
    erhe::graph::Pin* sink_pin   = &sink_node->get_input_pins().at(sink_slot);
    if constexpr (requires { window->refuse_link(*source_pin, *sink_pin); }) {
        if (const std::string refusal = window->refuse_link(*source_pin, *sink_pin); !refusal.empty()) {
            return make_error_content(fmt::format("{}_connect: refused: {}", Tools::prefix, refusal));
        }
    }
    const bool connected = window->connect(source_pin, sink_pin);
    if (!connected) {
        return make_error_content("Connect failed (pin key mismatch, or the link would create a cycle)");
    }
    Tools::on_structure_edited(*window);

    json result;
    result["connected"] = true;
    return make_json_content(result).dump();
}

template <typename Tools>
[[nodiscard]] auto graph_tool_disconnect(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Geometry_graph_node* source_node = find_geometry_graph_node(window->get_nodes(), source_node_id);
    Geometry_graph_node* sink_node   = find_geometry_graph_node(window->get_nodes(), sink_node_id);
    if ((source_node == nullptr) || (sink_node == nullptr)) {
        return make_error_content("Node not found");
    }
    if ((source_slot >= source_node->get_output_pins().size()) || (sink_slot >= sink_node->get_input_pins().size())) {
        return make_error_content("Pin slot out of range");
    }
    window->disconnect(&source_node->get_output_pins().at(source_slot), &sink_node->get_input_pins().at(sink_slot));
    Tools::on_structure_edited(*window);

    json result;
    result["disconnected"] = true;
    return make_json_content(result).dump();
}

template <typename Tools>
[[nodiscard]] auto graph_tool_set_node_layout(App_context& context, const json& args) -> std::string
{
    std::string error;
    typename Tools::Window* const window = Tools::find_window(context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Geometry_graph_node* node = find_geometry_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    return apply_node_layout(context, *window, *node, args);
}

[[nodiscard]] auto geometry_group_reload_json(const std::vector<Geometry_group_reload_result>& results) -> json
{
    json instances = json::array();
    for (const Geometry_group_reload_result& result : results) {
        instances.push_back(json{
            {"graph_mesh", result.graph_mesh},
            {"node_id",    result.node_id},
            {"nested",     result.is_nested},
            {"reloaded",   result.refusal.empty()},
            {"refusal",    result.refusal.empty() ? json(nullptr) : json(result.refusal)}
        });
    }
    return instances;
}

// The groups the window is in, outermost first; empty: it shows the graph of the Graph Mesh.
[[nodiscard]] auto geometry_graph_level_json(Geometry_graph_window& window) -> json
{
    std::vector<std::shared_ptr<Group_node>> groups;
    window.get_entered_groups(groups);
    json level = json::array();
    for (const std::shared_ptr<Group_node>& group : groups) {
        level.push_back(json{
            {"name",          group->get_name()},
            {"node_id",       group->get_id()},
            {"entry",         group->is_entry_instance() ? json(group->get_factory_type_name()) : json(nullptr)},
            {"path",          group->is_entry_instance() ? json(nullptr) : json(group->get_path())},
            {"unsaved_edits", group->has_unsaved_edits()}
        });
    }
    return level;
}

} // anonymous namespace

namespace {

[[nodiscard]] auto geometry_graph_links_json(Geometry_graph& graph) -> json
{
    json links = json::array();
    for (const std::unique_ptr<erhe::graph::Link>& link : graph.get_links()) {
        json link_json{
            {"source_node_id", link->get_source()->get_owner_node()->get_id()},
            {"source_slot",    link->get_source()->get_slot()},
            {"sink_node_id",   link->get_sink()->get_owner_node()->get_id()},
            {"sink_slot",      link->get_sink()->get_slot()}
        };
        // Wire routing mid points, [x, y] pairs or pen-tool tangent objects
        // (see geometry_graph_set_link_mid_points / graph_link_routing.hpp).
        // Read from the MODEL (erhe::graph::Link) - the shared, serialized
        // authority every window canvas syncs against.
        json mid_points = link_routing_to_json(*link);
        if (!mid_points.empty()) {
            link_json["mid_points"] = std::move(mid_points);
        }
        // Per-link curve shape (see geometry_graph_set_link_curve); omitted
        // at the all-zero default.
        const erhe::graph::Link_curve_params& curve = link->get_curve_params();
        if ((curve.tension != 0.0f) || (curve.continuity != 0.0f) || (curve.bias != 0.0f)) {
            link_json["curve"] = {curve.tension, curve.continuity, curve.bias};
        }
        links.push_back(link_json);
    }
    return links;
}

} // anonymous namespace

auto Mcp_server::query_geometry_graph(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }

    // The reply reports payloads and preview states, which a graph no window shows has released.
    m_context.geometry_graph_residency->hold(window->get_current_graph_mesh());

    // The evaluation barrier (mutation tools return without waiting): defer
    // until every graph is evaluated; an in-flight run counts as progress.
    const Evaluation_state evaluation = window->advance_evaluation();
    if (evaluation == Evaluation_state::in_flight) {
        mark_current_request_progress();
        m_defer_current_request = true;
        return {};
    }

    // Which graph the geometry_graph_* tools currently target (the
    // selected Graph_mesh asset; none selected = empty state).
    const std::shared_ptr<Graph_mesh>& graph_mesh = window->get_current_graph_mesh();
    if (!graph_mesh) {
        json result;
        result["selected"] = false;
        result["nodes"]    = json::array();
        result["links"]    = json::array();
        return make_json_content(result).dump();
    }

    const Geometry_payload_options options{
        .mesh_reports = args.value("mesh_report", false) ? &window->get_mesh_reports() : nullptr,
        .facet_tags   = args.value("facet_tags",  false) ? Facet_tag_report::facet_counts : Facet_tag_report::none
    };
    json nodes = json::array();
    for (const std::shared_ptr<Geometry_graph_node>& node : window->get_nodes()) {
        nodes.push_back(geometry_graph_node_json(*node.get(), options));
    }

    json result;
    result["selected"]        = true;
    result["nodes"]           = nodes;
    result["links"]           = geometry_graph_links_json(window->get_level()->graph());
    result["graph_mesh_name"] = graph_mesh->get_name();
    result["graph_mesh_id"]   = graph_mesh->get_id();
    result["level"]           = geometry_graph_level_json(*window);
    result["display_node_id"] = graph_mesh->graph().get_display_node_id();
    result["ghost_node_id"]   = graph_mesh->graph().get_ghost_node_id();
    result["layout_pending"]  = window->is_layout_pending();
    result["evaluation_held"] = (evaluation == Evaluation_state::held); // a scene plays: the payloads may be older than the graph
    return make_json_content(result).dump();
}

namespace {

[[nodiscard]] auto preview_pool_json(Preview_texture_pool& pool) -> json
{
    const Preview_texture_pool_statistics statistics = pool.get_statistics();
    return json{
        {"used_count",      statistics.used_count},
        {"used_bytes",      statistics.used_byte_count},
        {"free_count",      statistics.free_count},
        {"free_bytes",      statistics.free_byte_count},
        {"free_byte_limit", pool.get_free_byte_limit()},
        {"created_count",   statistics.created_count}
    };
}

// CPU bytes of the geometry a primitive was built from, once per geometry.
void add_primitive_geometry_bytes(
    const erhe::primitive::Primitive&                    primitive,
    std::unordered_set<const erhe::geometry::Geometry*>& counted,
    std::size_t&                                         byte_count
)
{
    if (!primitive.render_shape) {
        return;
    }
    const std::shared_ptr<erhe::geometry::Geometry>& geometry = primitive.render_shape->get_geometry_const();
    if (geometry && counted.insert(geometry.get()).second) {
        byte_count += geometry->get_byte_count();
    }
}

// GPU buffer bytes of the original and the optimized build of a primitive.
[[nodiscard]] auto get_primitive_gpu_bytes(const erhe::primitive::Primitive& primitive) -> std::size_t
{
    std::size_t byte_count = 0;
    if (primitive.render_shape) {
        byte_count += primitive.render_shape->get_renderable_mesh().get_allocated_byte_count();
    }
    if (primitive.optimized_render_shape) {
        byte_count += primitive.optimized_render_shape->get_renderable_mesh().get_allocated_byte_count();
    }
    return byte_count;
}

// Of a node of either graph editor.
template <typename Node>
[[nodiscard]] auto preview_json(const Node& node) -> json
{
    return json{
        {"node_id",        node.get_id()},
        {"displayed_size", node.get_preview_draw().display_size},
        {"requested_size", node.get_preview_desired_texture_size()},
        {"texture_size",   node.get_preview_texture() ? node.get_preview_texture()->get_width() : 0},
        {"visible",        node.get_preview_draw().visibility == Preview_visibility::visible}
    };
}

} // anonymous namespace

auto Mcp_server::query_geometry_graph_memory(const json& args) -> std::string
{
    static_cast<void>(args);
    Geometry_graph_window* const window = m_context.geometry_graph_window;
    if ((window == nullptr) || (m_context.app_scenes == nullptr)) {
        return make_error_content("Geometry graph window not available");
    }
    json graphs = json::array();
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (!library) {
            continue;
        }
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
            std::set<const erhe::geometry::Geometry*> geometries; // payloads share them
            std::size_t payload_count         = 0;
            std::size_t vertex_count          = 0;
            std::size_t preview_count         = 0;
            std::size_t preview_texture_count = 0;
            const auto add_payload = [&](const Geometry_payload& payload) {
                if (!payload.is_intermediate()) {
                    return;
                }
                ++payload_count;
                const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
                if (geometry && geometries.insert(geometry.get()).second) {
                    vertex_count += geometry->get_mesh().vertices.nb();
                }
            };
            std::size_t inner_payload_count = 0;
            std::unordered_set<const erhe::geometry::Geometry*> counted_geometries;
            std::unordered_set<const erhe::geometry::Geometry*> counted_preview_geometries;
            std::unordered_set<const erhe::primitive::Primitive*> counted_previews;
            std::size_t geometry_bytes         = 0;
            std::size_t preview_geometry_bytes = 0;
            std::size_t preview_buffer_bytes   = 0;
            const bool  is_shown = m_context.geometry_graph_residency->is_shown(*graph_mesh);
            json        previews = json::array();
            visit_geometry_graph_nodes(graph_mesh->nodes(), [&](const Geometry_graph_node& node) {
                const std::size_t count_before = payload_count;
                for (std::size_t slot = 0, end = node.get_input_pins().size(); slot < end; ++slot) {
                    add_payload(node.get_input(slot));
                }
                for (std::size_t slot = 0, end = node.get_output_pins().size(); slot < end; ++slot) {
                    add_payload(node.get_output(slot));
                }
                if (node.get_enclosing_group() != nullptr) {
                    inner_payload_count += payload_count - count_before;
                }
                node.add_payload_bytes(counted_geometries, geometry_bytes);
                const std::shared_ptr<erhe::primitive::Primitive>& preview_primitive = node.get_preview_primitive();
                if (const std::shared_ptr<erhe::primitive::Primitive>& highlight = node.get_preview_highlight_primitive(); highlight) {
                    preview_buffer_bytes += get_primitive_gpu_bytes(*highlight);
                }
                if (preview_primitive && counted_previews.insert(preview_primitive.get()).second) {
                    add_primitive_geometry_bytes(*preview_primitive, counted_preview_geometries, preview_geometry_bytes);
                    preview_buffer_bytes += get_primitive_gpu_bytes(*preview_primitive);
                }
                preview_count         += node.has_preview() ? 1 : 0;
                preview_texture_count += node.get_preview_texture() ? 1 : 0;
                if (is_shown && node.has_preview() && (node.get_preview_draw().display_size > 0.0f)) {
                    json preview = preview_json(node);
                    preview["highlighted_count"] = node.get_preview_highlight_count(); // elements of its selection
                    previews.push_back(std::move(preview));
                }
            });
            // The published products: CPU geometry, GPU buffers, ray tracing. The collision shape is not counted.
            const Graph_mesh_baked_products& products = graph_mesh->get_baked_products();
            std::unordered_set<const erhe::geometry::Geometry*>   counted_product_geometries;
            std::unordered_set<const void*>                       counted_raytrace;
            erhe::primitive::Shape_memory_statistics              raytrace_statistics;
            std::size_t                                           product_geometry_bytes = 0;
            std::size_t                                           product_gpu_bytes      = 0;
            for (const std::shared_ptr<erhe::geometry::Geometry>& geometry : {products.geometry, products.ghost_geometry}) {
                if (geometry && counted_product_geometries.insert(geometry.get()).second) {
                    product_geometry_bytes += geometry->get_byte_count();
                }
            }
            for (const std::shared_ptr<erhe::primitive::Primitive>& primitive : {products.primitive, products.ghost_primitive}) {
                if (!primitive) {
                    continue;
                }
                add_primitive_geometry_bytes(*primitive, counted_product_geometries, product_geometry_bytes);
                product_gpu_bytes += get_primitive_gpu_bytes(*primitive);
                const std::shared_ptr<erhe::primitive::Primitive_shape> raytrace_shape = primitive->get_shape_for_raytrace();
                if (raytrace_shape) {
                    raytrace_shape->add_memory_statistics(raytrace_statistics, counted_raytrace);
                }
            }
            const std::size_t product_raytrace_bytes =
                raytrace_statistics.raytrace_buffer_bytes +
                raytrace_statistics.raytrace_facet_map_bytes +
                raytrace_statistics.raytrace_bvh_node_bytes +
                raytrace_statistics.raytrace_primitive_id_bytes +
                raytrace_statistics.raytrace_precomputed_triangle_bytes +
                raytrace_statistics.raytrace_pending_prebuilt_bvh_bytes;
            graphs.push_back(json{
                {"graph_mesh",            graph_mesh->get_name()},
                {"graph_mesh_id",         graph_mesh->get_id()},
                {"scene",                 scene_root->get_name()},
                {"shown",                 is_shown},
                {"resident",              m_context.geometry_graph_residency->is_resident(*graph_mesh)},
                {"evaluation_pending",    window->is_evaluation_pending(*graph_mesh) || graph_mesh->is_restore_requested()},
                {"baked_revision",        graph_mesh->get_baked_revision()},
                {"payload_count",         payload_count},
                {"inner_payload_count",   inner_payload_count}, // those of payload_count in the subgraphs of groups
                {"geometry_count",        geometries.size()},
                {"vertex_count",          vertex_count},
                {"geometry_bytes",         geometry_bytes},         // distinct payload geometries
                {"preview_geometry_bytes", preview_geometry_bytes}, // 0: a preview has only its buffers
                {"preview_buffer_bytes",   preview_buffer_bytes},   // their vertex and index buffers
                {"product_bytes",          product_geometry_bytes + product_gpu_bytes + product_raytrace_bytes},
                {"product_geometry_bytes", product_geometry_bytes},
                {"product_gpu_bytes",      product_gpu_bytes},
                {"product_raytrace_bytes", product_raytrace_bytes},
                {"run_peak_bytes",         graph_mesh->get_run_peak_bytes()}, // geometries of the live and shadow graph when the last run ended
                {"preview_count",         preview_count},
                {"preview_primitive_count", counted_previews.size()}, // nodes with the same payload geometry share one
                {"preview_texture_count", preview_texture_count},
                {"previews",              previews}
            });
        }
    }
    json result;
    result["graphs"]       = graphs;
    result["preview_pool"] = preview_pool_json(*m_context.preview_texture_pool);
    return make_json_content(result).dump();
}

auto Mcp_server::query_geometry_graph_palette(const json& args) -> std::string
{
    static_cast<void>(args);
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    json categories = json::array();
    for (const Graph_editor_window_base::Palette_category& category : window->get_palette_categories()) {
        json entries = json::array();
        for (const Graph_editor_window_base::Palette_entry& entry : category.entries) {
            json item{{"type", entry.type_name}, {"label", entry.label}};
            if (!entry.menu_group.empty()) {
                item["menu_group"] = entry.menu_group;
            }
            entries.push_back(std::move(item));
        }
        categories.push_back(json{{"name", category.name}, {"entries", entries}});
    }
    json result;
    result["categories"] = categories;
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_geometry_graph_target(const json& args) -> std::string
{
    // Issue #252: point the Geometry Graph window at a named Graph_mesh asset
    // (or clear its target with an empty / omitted name). This is the explicit
    // replacement for the old "select the asset to edit it" idiom - the window
    // no longer follows the global selection.
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const std::string name = args.value("graph_mesh", "");
    if (name.empty()) {
        window->set_target(std::shared_ptr<Graph_mesh>{});
        return make_json_content({{"target_cleared", true}}).dump();
    }
    const std::string scene_name = args.value("scene_name", "");
    std::shared_ptr<Graph_mesh> found;
    const auto search = [&found, &name](Scene_root& scene_root) {
        if (found) {
            return;
        }
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (library) {
            found = find_library_item<Graph_mesh>(library, name);
        }
    };
    if (!scene_name.empty()) {
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        search(*sr);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& sr : m_context.app_scenes->get_scene_roots()) {
            search(*sr);
        }
    }
    if (!found) {
        return make_error_content("Graph mesh not found: " + name);
    }
    window->set_target(found);
    return make_json_content({{"target", name}, {"id", found->get_id()}}).dump();
}

auto Mcp_server::action_geometry_graph_add_node(const json& args) -> std::string
{
    return graph_tool_add_node<Geometry_graph_tools>(m_context, args);
}

auto Mcp_server::action_geometry_graph_add_group(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    if (!args.contains("asset") || !args["asset"].is_object()) {
        return make_error_content("geometry_graph_add_group: missing 'asset' object; nothing was added");
    }
    if (args.contains("name") && !args["name"].is_string()) {
        return make_error_content("geometry_graph_add_group: 'name' must be a string; nothing was added");
    }
    std::string refusal;
    const std::shared_ptr<Geometry_graph_node> node = window->add_group(args["asset"], args.value("name", std::string{}), args.value("groups", json{}), refusal);
    if (!node) {
        return make_error_content("geometry_graph_add_group: refused: " + refusal + "; nothing was added");
    }
    Geometry_graph_tools::on_structure_edited(*window);
    return make_json_content(geometry_graph_node_json(*node)).dump();
}

auto Mcp_server::action_geometry_graph_embed_group(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    Geometry_graph_node* node = find_geometry_graph_node(window->get_nodes(), get_integer(args, "node_id", std::size_t{0}));
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    std::string refusal;
    if (!window->embed_group(std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()), refusal)) {
        return make_error_content("geometry_graph_embed_group: refused: " + refusal + "; nothing was changed");
    }
    return make_json_content(geometry_graph_node_json(*node)).dump();
}

auto Mcp_server::action_geometry_graph_group(const json& args) -> std::string
{
    Geometry_graph_window* const window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = window->get_current_graph_mesh();
    if (!graph_mesh) {
        return make_error_content("No target Graph Mesh - create one (create_graph_mesh) or set the target (set_geometry_graph_target) first");
    }
    const std::string                        action  = args.value("action", "");
    const std::size_t                        node_id = get_integer(args, "node_id", std::size_t{0});
    std::vector<std::shared_ptr<Group_node>> groups;
    window->get_entered_groups(groups);
    std::string refusal;
    if ((action == "make_unique") || (action == "update_interface")) {
        Geometry_graph_node* const found = find_geometry_graph_node(window->get_nodes(), node_id);
        if (found == nullptr) {
            return make_error_content("geometry_graph_group: " + action + " needs the 'node_id' of a group node of the shown graph");
        }
        const std::shared_ptr<Geometry_graph_node> node = std::dynamic_pointer_cast<Geometry_graph_node>(found->node_from_this());
        const bool is_done = (action == "make_unique") ? window->make_group_unique(node, refusal) : window->update_group_interface(node, refusal);
        if (!is_done) {
            return make_error_content("geometry_graph_group: " + action + " refused: " + refusal + "; nothing was changed");
        }
        return make_json_content(geometry_graph_node_json(*node)).dump();
    }
    if (action == "save_as") {
        const std::string                         path = args.value("path", std::string{});
        std::vector<Geometry_group_reload_result> results;
        refusal = window->save_group_as(path, results);
        if (!refusal.empty()) {
            return make_error_content("geometry_graph_group: save_as refused: " + refusal + "; nothing was written");
        }
        return make_json_content({{"path", path}, {"instances", geometry_group_reload_json(results)}}).dump();
    }
    if (action == "enter") {
        Geometry_graph_node* const node = find_geometry_graph_node(window->get_nodes(), node_id);
        if (node == nullptr) {
            return make_error_content("geometry_graph_group: enter needs the 'node_id' of a group node of the shown graph");
        }
        refusal = window->enter_group(std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()));
    } else if (action == "leave") {
        if (groups.empty()) {
            return make_error_content("geometry_graph_group: no group is entered");
        }
        std::size_t depth = groups.size() - 1;
        if (args.contains("node_id")) { // that group and those entered through it
            const std::vector<std::shared_ptr<Group_node>>::iterator i = std::find_if(
                groups.begin(), groups.end(), [node_id](const std::shared_ptr<Group_node>& group) { return group->get_id() == node_id; }
            );
            if (i == groups.end()) {
                return make_error_content("geometry_graph_group: 'node_id' is no entered group");
            }
            depth = static_cast<std::size_t>(i - groups.begin());
        }
        refusal = window->leave_groups(depth);
    } else if (action == "save") {
        refusal = window->save_group();
    } else if (action == "discard") {
        refusal = window->discard_group();
    } else if (action != "status") {
        return make_error_content("geometry_graph_group: 'action' must be enter, leave, save, save_as, discard, make_unique, update_interface or status");
    }
    if (!refusal.empty()) {
        return make_error_content("geometry_graph_group: " + action + " refused: " + refusal);
    }
    json reply{{"graph_mesh_name", graph_mesh->get_name()}, {"level", geometry_graph_level_json(*window)}};
    if (!groups.empty() && (m_context.level_kits != nullptr)) {
        // The file is written, but the kit shape of it is not the one in use.
        const Kit_shape_file_problem* const problem = m_context.level_kits->get_shape_edits().find_file_problem(groups.front()->get_path());
        if (problem != nullptr) {
            reply["kit_shape_problem"] = problem->message;
        }
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::action_geometry_graph_group_selected(const json& args) -> std::string
{
    Geometry_graph_window* const window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    if (!args.contains("node_ids") || !args["node_ids"].is_array()) {
        return make_error_content("geometry_graph_group_selected: missing 'node_ids' array; nothing was changed");
    }
    if (args.contains("label") && !args["label"].is_string()) {
        return make_error_content("geometry_graph_group_selected: 'label' must be a string; nothing was changed");
    }
    // The inputs of the group default to the values of the links, so the earlier edits are evaluated first.
    if (window->advance_evaluation() == Evaluation_state::in_flight) {
        mark_current_request_progress();
        m_defer_current_request = true;
        return {};
    }
    std::vector<std::shared_ptr<Geometry_graph_node>> nodes;
    for (const json& id : args["node_ids"]) {
        Geometry_graph_node* const node = id.is_number_unsigned() ? find_geometry_graph_node(window->get_nodes(), id.get<std::size_t>()) : nullptr;
        if (node == nullptr) {
            return make_error_content("geometry_graph_group_selected: the shown graph has no node " + id.dump() + "; nothing was changed");
        }
        nodes.push_back(std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()));
    }
    std::vector<std::size_t> left_out;
    std::string              refusal;
    const std::shared_ptr<Geometry_graph_node> instance = window->group_nodes(nodes, args.value("label", std::string{}), left_out, refusal);
    if (!instance) {
        return make_error_content("geometry_graph_group_selected: refused: " + refusal + "; nothing was changed");
    }
    json result = geometry_graph_node_json(*instance);
    result["left_out"] = left_out;
    return make_json_content(result).dump();
}

auto Mcp_server::action_geometry_graph_ungroup(const json& args) -> std::string
{
    Geometry_graph_window* const window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    Geometry_graph_node* const node = find_geometry_graph_node(window->get_nodes(), get_integer(args, "node_id", std::size_t{0}));
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    std::vector<std::size_t> node_ids;
    std::string              refusal;
    if (!window->ungroup_node(std::dynamic_pointer_cast<Geometry_graph_node>(node->node_from_this()), node_ids, refusal)) {
        return make_error_content("geometry_graph_ungroup: refused: " + refusal + "; nothing was changed");
    }
    return make_json_content({{"node_ids", node_ids}}).dump();
}

auto Mcp_server::action_geometry_graph_save_group_file(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if ((window == nullptr) || (m_context.app_scenes == nullptr)) {
        return make_error_content("Geometry graph window not available");
    }
    if (!args.contains("path") || !args["path"].is_string() || !args.contains("asset") || !args["asset"].is_object()) {
        return make_error_content("geometry_graph_save_group_file: needs 'path' (string) and 'asset' (object); nothing was written");
    }
    const std::string                         path = args["path"].get<std::string>();
    std::vector<Geometry_group_reload_result> results;
    if (const std::string refusal = save_geometry_group_file(m_context, path, args["asset"], results); !refusal.empty()) {
        return make_error_content("geometry_graph_save_group_file: refused: " + refusal + "; the file and its instances are unchanged");
    }
    return make_json_content({{"path", path}, {"instances", geometry_group_reload_json(results)}}).dump();
}

auto Mcp_server::action_geometry_graph_remove_node(const json& args) -> std::string
{
    return graph_tool_remove_node<Geometry_graph_tools>(m_context, args);
}

auto Mcp_server::action_debug_fail_geometry_graph_node(const json& args) -> std::string
{
    Geometry_graph_window* const window = m_context.geometry_graph_window;
    if ((window == nullptr) || !window->get_current_graph_mesh()) {
        return make_error_content("No target Graph Mesh - create one (create_graph_mesh) or set the target (set_geometry_graph_target) first");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    if (find_geometry_graph_node(window->get_current_graph_mesh()->nodes(), node_id) == nullptr) {
        return make_error_content("The Graph Mesh has no such node at its top level");
    }
    window->debug_fail_node(node_id);
    return make_json_content({{"node_id", node_id}}).dump();
}

auto Mcp_server::action_geometry_graph_set_parameter(const json& args) -> std::string
{
    return graph_tool_set_parameter<Geometry_graph_tools>(m_context, args);
}

auto Mcp_server::action_geometry_graph_set_display_flags(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = window->get_current_graph_mesh();
    if (!graph_mesh) {
        return make_error_content("No target Graph Mesh - create one (create_graph_mesh) or set the target (set_geometry_graph_target) first");
    }
    if (window->get_level()->get_group()) {
        return make_error_content("The display and ghost flags name nodes of the Graph Mesh, not of an entered group");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Geometry_graph_node* node = find_geometry_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (node->is_scene_output()) {
        return make_error_content("Cannot set display/ghost flags on an output node");
    }
    const bool has_display = args.contains("display") && args["display"].is_boolean();
    const bool has_ghost   = args.contains("ghost")   && args["ghost"].is_boolean();
    if (!has_display && !has_ghost) {
        return make_error_content("Provide 'display' and/or 'ghost' (bool)");
    }

    Geometry_graph&   graph          = graph_mesh->graph();
    const std::size_t before_display = graph.get_display_node_id();
    const std::size_t before_ghost   = graph.get_ghost_node_id();
    std::size_t       after_display  = before_display;
    std::size_t       after_ghost    = before_ghost;
    if (has_display) {
        // true: this node becomes the display node; false: clears the flag
        // only when this node holds it (another holder is left alone).
        after_display = args["display"].get<bool>() ? node_id : ((before_display == node_id) ? 0 : before_display);
    }
    if (has_ghost) {
        after_ghost = args["ghost"].get<bool>() ? node_id : ((before_ghost == node_id) ? 0 : before_ghost);
    }
    if ((after_display != before_display) || (after_ghost != before_ghost)) {
        m_context.operation_stack->execute_now(
            std::make_shared<Geometry_graph_display_designation_operation>(
                graph_mesh, node->get_name(), before_display, before_ghost, after_display, after_ghost
            )
        );
    }

    json result;
    result["display_node_id"] = after_display;
    result["ghost_node_id"]   = after_ghost;
    return make_json_content(result).dump();
}

auto Mcp_server::action_geometry_graph_set_node_previews(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    // Editor-global setting now (Editor_settings_config::graph_node_previews,
    // persistent, on by default); enabling re-evaluates every graph.
    const bool enabled = args.value("enabled", true);
    window->set_node_previews_enabled(enabled);
    json result;
    result["node_previews_enabled"] = enabled;
    return make_json_content(result).dump();
}

auto Mcp_server::action_geometry_graph_connect(const json& args) -> std::string
{
    return graph_tool_connect<Geometry_graph_tools>(m_context, args);
}

auto Mcp_server::action_geometry_graph_disconnect(const json& args) -> std::string
{
    return graph_tool_disconnect<Geometry_graph_tools>(m_context, args);
}

namespace {

// One entry per connection record of the scene, by owner.
[[nodiscard]] auto schematic_connections_json(const Scene_schematic& schematic) -> json
{
    std::vector<std::size_t> owner_ids;
    for (const auto& [owner_id, owner] : schematic.get_connections().get_owners()) {
        owner_ids.push_back(owner_id);
    }
    std::ranges::sort(owner_ids);
    json connections = json::array();
    for (const std::size_t owner_id : owner_ids) {
        const Schematic_connections::Owner&      owner = *schematic.get_connections().find_owner(owner_id);
        const std::shared_ptr<erhe::scene::Node> node  = owner.node.lock();
        for (const Schematic_connection& record : owner.records) {
            const std::shared_ptr<erhe::scene::Node> target      = record.target.lock();
            const bool                               shows_owner  = schematic.find_canvas_piece(owner_id) != nullptr;
            const bool                               shows_target = schematic.find_canvas_piece(record.target_id) != nullptr;
            connections.push_back({
                {"kind",             (record.kind == Schematic_connection_kind::surface) ? "surface" : "connector"},
                {"state",            (record.state == Schematic_connection_state::dormant) ? "dormant" : "active"},
                {"reason",           record.reason},
                {"owner_id",         owner_id},
                {"owner_name",       node ? json(node->get_name()) : json(nullptr)},
                {"connector",        record.connector},
                {"target_id",        target ? json(record.target_id) : json(nullptr)},
                {"target_name",      target ? json(target->get_name()) : json(nullptr)},
                {"target_connector", record.target_connector},
                {"drawn",            (shows_owner && shows_target) ? "link" : (shows_owner || shows_target) ? "stub" : "none"}
            });
        }
    }
    return connections;
}

// The connector pins the canvas has, with their places in window pixels.
[[nodiscard]] auto schematic_connector_pins_json(const Scene_schematic& schematic, ax::NodeEditor::EditorContext& node_editor) -> json
{
    json pins = json::array();
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic.get_nodes()) {
        const Schematic_piece_node* const        piece      = dynamic_cast<const Schematic_piece_node*>(node.get());
        const std::shared_ptr<erhe::scene::Node> scene_node = (piece != nullptr) ? piece->get_referenced_scene_node() : std::shared_ptr<erhe::scene::Node>{};
        if (!scene_node) {
            continue;
        }
        for (const std::string& name : piece->get_connector_rows().get_pin_names()) {
            for (const Schematic_side side : {Schematic_side::left, Schematic_side::right}) {
                ImVec2 position{};
                if (!node_editor.GetPinCenter(ax::NodeEditor::PinId{make_connector_pin_id(scene_node->get_id(), name, side)}, position)) {
                    continue;
                }
                const ImVec2 screen = node_editor.CanvasToScreen(position);
                pins.push_back({
                    {"scene_node_id", scene_node->get_id()},
                    {"connector",     (name.front() == '\x01') ? name.substr(1) : name},
                    {"side",          (side == Schematic_side::left) ? "left" : "right"},
                    {"position",      {screen.x, screen.y}}
                });
            }
        }
    }
    return pins;
}

} // anonymous namespace

auto Mcp_server::query_schematic(const json& args) -> std::string
{
    std::string error;
    Scene_schematic* const schematic = Schematic_tools::find_window(m_context, args, error);
    if (schematic == nullptr) {
        return make_error_content(error);
    }
    schematic->update_connections();
    std::size_t piece_count   = 0;
    std::size_t dormant_count = 0;
    const bool  include_nodes = args.value("include_nodes", true);
    json        nodes         = json::array();
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic->get_nodes()) {
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(node.get());
        if (piece != nullptr) {
            ++piece_count;
            dormant_count += piece->is_dormant() ? 1 : 0;
        }
        if (!include_nodes) {
            continue;
        }
        json node_json = geometry_graph_node_json(*node);
        if (piece != nullptr) {
            const std::shared_ptr<erhe::scene::Node> scene_node = piece->get_referenced_scene_node();
            node_json["name"]          = piece->get_title();
            node_json["state"]         = c_str(piece->get_state());
            node_json["scene_node_id"] = scene_node ? json(scene_node->get_id()) : json(nullptr);
            node_json["scene_type"]    = scene_node ? json(scene_node->get_type_name()) : json(nullptr);
            node_json["shape"]         = piece->get_shape_id();
            node_json["problem"]       = piece->get_problem();
            node_json["layout_edited"] = piece->has_layout_edit();
            node_json["hidden"]        = piece->is_hidden();
        }
        nodes.push_back(std::move(node_json));
    }
    const Scene_schematic::Update_statistics& statistics = schematic->get_update_statistics();
    json result{
        {"scene_name",    args.value("scene_name", "")},
        {"node_count",    schematic->get_nodes().size()},
        {"piece_count",   piece_count},
        {"dormant_count", dormant_count},
        {"links",         geometry_graph_links_json(schematic->graph())},
        {"waiting_links", schematic->describe_waiting_links()},
        {"last_update",   {{"change_count", statistics.change_count}, {"apply_ms", statistics.apply_ms}, {"evaluate_ms", statistics.evaluate_ms},
                           {"connection_change_count", statistics.connection_change_count}, {"connections_ms", statistics.connections_ms}}}
    };
    result["connections"] = schematic_connections_json(*schematic);
    std::size_t link_index = 0;
    for (const std::unique_ptr<erhe::graph::Link>& link : schematic->graph().get_links()) { // in the order of the links above
        const Schematic_piece_node* const piece = dynamic_cast<const Schematic_piece_node*>(link->get_sink()->get_owner_node());
        if ((piece != nullptr) && !piece->get_refusal(link->get_sink()->get_slot()).empty()) {
            result["links"][link_index]["refusal"] = piece->get_refusal(link->get_sink()->get_slot());
        }
        ++link_index;
    }
    if (include_nodes) {
        result["nodes"] = std::move(nodes);
    }
    if ((m_context.schematic_window != nullptr) && (m_context.schematic_window->get_schematic().get() == schematic)) {
        std::vector<std::shared_ptr<Graph_editor_node>> selected;
        m_context.schematic_window->collect_selected_nodes(selected);
        json& selected_ids = result["window"]["selected_node_ids"] = json::array();
        for (const std::shared_ptr<Graph_editor_node>& node : selected) {
            selected_ids.push_back(node->get_id());
        }
        result["window"]["layout_pending"] = m_context.schematic_window->is_layout_pending();
        if (!m_context.schematic_window->get_connect_tip().empty()) {
            result["window"]["connect_tip"] = m_context.schematic_window->get_connect_tip();
        }
        if (args.value("include_connector_pins", false)) {
            result["window"]["connector_pins"] = schematic_connector_pins_json(*schematic, *m_context.schematic_window->get_node_editor());
        }
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_schematic_add_node(const json& args) -> std::string
{
    return graph_tool_add_node<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_schematic_remove_node(const json& args) -> std::string
{
    return graph_tool_remove_node<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_schematic_set_parameter(const json& args) -> std::string
{
    return graph_tool_set_parameter<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_schematic_connect(const json& args) -> std::string
{
    return graph_tool_connect<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_schematic_disconnect(const json& args) -> std::string
{
    return graph_tool_disconnect<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_schematic_set_node_layout(const json& args) -> std::string
{
    return graph_tool_set_node_layout<Schematic_tools>(m_context, args);
}

auto Mcp_server::action_geometry_graph_set_link_mid_points(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Geometry_graph_node* source_node = find_geometry_graph_node(window->get_nodes(), source_node_id);
    Geometry_graph_node* sink_node   = find_geometry_graph_node(window->get_nodes(), sink_node_id);
    if ((source_node == nullptr) || (sink_node == nullptr)) {
        return make_error_content("Node not found");
    }
    if ((source_slot >= source_node->get_output_pins().size()) || (sink_slot >= sink_node->get_input_pins().size())) {
        return make_error_content("Pin slot out of range");
    }
    erhe::graph::Pin* source_pin = &source_node->get_output_pins().at(source_slot);
    erhe::graph::Pin* sink_pin   = &sink_node->get_input_pins().at(sink_slot);
    erhe::graph::Link* graph_link = nullptr;
    for (erhe::graph::Link* link : sink_pin->get_links()) {
        if (link->get_source() == source_pin) {
            graph_link = link;
            break;
        }
    }
    if (graph_link == nullptr) {
        return make_error_content("No link between the given pins");
    }

    const json mid_points_json = args.value("mid_points", json::array());
    // Write the MODEL (erhe::graph::Link); every window canvas adopts it on
    // its next sync pass - works with the window hidden, and the routing is
    // serialized with the graph.
    const Graph_link_routing before = get_graph_link_routing(*graph_link);
    const bool applied = link_routing_from_json(*graph_link, mid_points_json);
    if (!applied) {
        return make_error_content("'mid_points' entries must be [x, y] pairs or {pos, mode, in, out} objects (see graph_link_routing.hpp)");
    }
    const std::string refusal = record_link_routing(m_context, *graph_link, before);
    if (!refusal.empty()) {
        return make_error_content(refusal);
    }
    // Make the routing observable in the next capture_screenshot.
    window->request_window_focus();

    json result;
    result["mid_point_count"] = mid_points_json.size();
    return make_json_content(result).dump();
}

auto Mcp_server::action_geometry_graph_set_link_curve(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Geometry_graph_node* source_node = find_geometry_graph_node(window->get_nodes(), source_node_id);
    Geometry_graph_node* sink_node   = find_geometry_graph_node(window->get_nodes(), sink_node_id);
    if ((source_node == nullptr) || (sink_node == nullptr)) {
        return make_error_content("Node not found");
    }
    if ((source_slot >= source_node->get_output_pins().size()) || (sink_slot >= sink_node->get_input_pins().size())) {
        return make_error_content("Pin slot out of range");
    }
    erhe::graph::Pin* source_pin = &source_node->get_output_pins().at(source_slot);
    erhe::graph::Pin* sink_pin   = &sink_node->get_input_pins().at(sink_slot);
    erhe::graph::Link* graph_link = nullptr;
    for (erhe::graph::Link* link : sink_pin->get_links()) {
        if (link->get_source() == source_pin) {
            graph_link = link;
            break;
        }
    }
    if (graph_link == nullptr) {
        return make_error_content("No link between the given pins");
    }

    // Write the MODEL (erhe::graph::Link), clamped like the canvas clamps;
    // every window canvas adopts it on its next sync pass.
    const erhe::graph::Link_curve_params curve_params{
        .tension    = std::clamp(args.value("tension",    0.0f), -1.0f, 1.0f),
        .continuity = std::clamp(args.value("continuity", 0.0f), -1.0f, 1.0f),
        .bias       = std::clamp(args.value("bias",       0.0f), -1.0f, 1.0f)
    };
    const Graph_link_routing before = get_graph_link_routing(*graph_link);
    graph_link->set_curve_params(curve_params);
    const std::string refusal = record_link_routing(m_context, *graph_link, before);
    if (!refusal.empty()) {
        return make_error_content(refusal);
    }
    // Make the curve change observable in the next capture_screenshot.
    window->request_window_focus();

    // Echo back the applied (clamped) values.
    json result;
    result["tension"]    = curve_params.tension;
    result["continuity"] = curve_params.continuity;
    result["bias"]       = curve_params.bias;
    return make_json_content(result).dump();
}

namespace {

// The pin kinds part of the set_view tools; adds to the result what the canvas shows.
[[nodiscard]] auto set_pin_kinds(Graph_editor_window_base& window, const json& args, json&& result) -> std::string
{
    if (args.contains("hidden_pin_kinds")) {
        const json& names = args["hidden_pin_kinds"];
        if (!names.is_array() || !std::ranges::all_of(names, [](const json& name) { return name.is_string(); })) {
            return make_error_content("'hidden_pin_kinds' must be a list of strings");
        }
        if (const std::string refusal = window.set_hidden_pin_kinds(names.get<std::vector<std::string>>()); !refusal.empty()) {
            return make_error_content(refusal);
        }
    }
    std::vector<Graph_editor_window_base::Pin_kind> kinds;
    window.collect_pin_kinds(kinds);
    result["pin_kinds"] = json::array();
    for (const Graph_editor_window_base::Pin_kind& kind : kinds) {
        result["pin_kinds"].push_back({{"name", kind.name}, {"shown", !window.get_pin_filter().is_hidden(kind.key)}});
    }
    result["hidden_node_ids"] = window.get_hidden_nodes();
    return make_json_content(result).dump();
}

} // anonymous namespace

auto Mcp_server::action_geometry_graph_set_view(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    const float zoom = args.value("zoom", 1.0f);
    if (!(zoom > 0.0f)) {
        return make_error_content("'zoom' must be > 0");
    }
    // Shows the window and sets the node editor zoom immediately. The new zoom
    // takes effect on the next rendered frame; capture a screenshot afterwards.
    window->set_node_editor_zoom(zoom);
    return set_pin_kinds(*window, args, json{{"zoom", zoom}});
}

auto Mcp_server::action_texture_graph_add_all(const json&) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    if (!window->get_target()) {
        return make_error_content("No target Graph Texture (create_graph_texture first)");
    }
    // Same path as the canvas background context menu's "Add all": one node of
    // every palette type, one compound undo entry, grid-laid once the canvas
    // has measured them (so the positions settle a few frames later).
    const std::size_t before = window->get_nodes().size();
    window->add_all_palette_nodes();

    json result;
    result["added"] = window->get_nodes().size() - before;
    result["total"] = window->get_nodes().size();
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_set_view(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const float zoom = args.value("zoom", 1.0f);
    if (!(zoom > 0.0f)) {
        return make_error_content("'zoom' must be > 0");
    }
    // Shows the window and sets the node editor zoom immediately. The new zoom
    // takes effect on the next rendered frame; capture a screenshot afterwards.
    window->set_node_editor_zoom(zoom);
    return set_pin_kinds(*window, args, json{{"zoom", zoom}});
}

auto Mcp_server::action_geometry_graph_select_nodes(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    std::vector<std::size_t> node_ids;
    if (args.contains("node_ids") && args["node_ids"].is_array()) {
        for (const json& value : args["node_ids"]) {
            if (!value.is_number()) {
                return make_error_content("'node_ids' entries must be node ids (integers)");
            }
            const std::size_t node_id = to_integer<std::size_t>(value, "node_ids");
            if (find_geometry_graph_node(window->get_nodes(), node_id) == nullptr) {
                return make_error_content("Node not found: " + std::to_string(node_id));
            }
            node_ids.push_back(node_id);
        }
    }
    window->select_canvas_nodes(node_ids);

    // Optional canvas link selection (a selected link shows its pen-tool
    // tangent dots and a Node Properties section). The link is identified by
    // its endpoint pins, like geometry_graph_set_link_mid_points.
    std::size_t selected_link_count = 0;
    if (args.contains("link") && args["link"].is_object()) {
        const json&       link_args      = args["link"];
        const std::size_t source_node_id = get_integer(link_args, "source_node_id", std::size_t{0});
        const std::size_t source_slot    = get_integer(link_args, "source_slot",    std::size_t{0});
        const std::size_t sink_node_id   = get_integer(link_args, "sink_node_id",   std::size_t{0});
        const std::size_t sink_slot      = get_integer(link_args, "sink_slot",      std::size_t{0});
        Geometry_graph_node* source_node = find_geometry_graph_node(window->get_nodes(), source_node_id);
        Geometry_graph_node* sink_node   = find_geometry_graph_node(window->get_nodes(), sink_node_id);
        if ((source_node == nullptr) || (sink_node == nullptr)) {
            return make_error_content("Link node not found");
        }
        if ((source_slot >= source_node->get_output_pins().size()) || (sink_slot >= sink_node->get_input_pins().size())) {
            return make_error_content("Link pin slot out of range");
        }
        erhe::graph::Pin* source_pin = &source_node->get_output_pins().at(source_slot);
        erhe::graph::Pin* sink_pin   = &sink_node->get_input_pins().at(sink_slot);
        erhe::graph::Link* graph_link = nullptr;
        for (erhe::graph::Link* link : sink_pin->get_links()) {
            if (link->get_source() == source_pin) {
                graph_link = link;
                break;
            }
        }
        if (graph_link == nullptr) {
            return make_error_content("No link between the given pins");
        }
        window->add_link_to_canvas_selection(*graph_link);
        selected_link_count = 1;
    }

    // Make the result observable in a screenshot: the canvas showing the
    // selection (focus raises the window's tab when it is docked behind
    // another) and the Node Properties window showing the selected nodes /
    // link (focus, not just show: its tab is docked behind Transform in the
    // default layout).
    window->request_window_focus();
    if (m_context.node_properties_window != nullptr) {
        m_context.node_properties_window->request_window_focus();
    }
    json result;
    result["selected_count"]      = node_ids.size();
    result["selected_link_count"] = selected_link_count;
    return make_json_content(result).dump();
}

auto Mcp_server::action_geometry_graph_set_node_layout(const json& args) -> std::string
{
    return graph_tool_set_node_layout<Geometry_graph_tools>(m_context, args);
}

namespace {

[[nodiscard]] auto texture_pin_value_type_name(const std::size_t key) -> const char*
{
    switch (key) {
        case Texture_pin_key::grayscale: return "f";
        case Texture_pin_key::rgb:       return "rgb";
        case Texture_pin_key::rgba:      return "rgba";
        case Texture_pin_key::sdf2d:     return "sdf2d";
        case Texture_pin_key::fill:      return "fill";
        default:                         return "unknown";
    }
}

[[nodiscard]] auto find_texture_graph_node(
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes,
    const std::size_t                                       id
) -> Texture_graph_node*
{
    for (const std::shared_ptr<Texture_graph_node>& node : nodes) {
        if (node->get_id() == id) {
            return node.get();
        }
    }
    return nullptr;
}

[[nodiscard]] auto texture_input_pin_json(const erhe::graph::Pin& pin) -> json
{
    json j{
        {"slot",       pin.get_slot()},
        {"key",        pin.get_key()},
        {"value_type", texture_pin_value_type_name(pin.get_key())},
        {"name",       std::string{pin.get_name()}},
        {"connected",  !pin.get_links().empty()}
    };
    const std::vector<erhe::graph::Link*>& links = pin.get_links();
    if (!links.empty()) {
        // MVP inputs take a single link; report the last connected source.
        erhe::graph::Pin* source_pin = links.back()->get_source();
        j["source_node_id"] = source_pin->get_owner_node()->get_id();
        j["source_slot"]    = source_pin->get_slot();
    }
    return j;
}

[[nodiscard]] auto texture_output_pin_json(const erhe::graph::Pin& pin) -> json
{
    return json{
        {"slot",       pin.get_slot()},
        {"key",        pin.get_key()},
        {"value_type", texture_pin_value_type_name(pin.get_key())},
        {"name",       std::string{pin.get_name()}},
        {"link_count", pin.get_links().size()}
    };
}

// Builds the compose DAG for exporting a node's output. A descriptor-driven node
// composes its own output slot; a sink node without a descriptor (the Output
// node) composes the highest-channel connected input's source subtree, matching
// how the Output node bakes its result.
[[nodiscard]] auto build_texture_export_dag(Texture_graph_node& node, const std::size_t output_slot) -> Texture_compose_dag
{
    const std::size_t input_count = node.get_input_pins().size();
    if (!node.exports_input()) {
        return build_texture_compose_dag(node, output_slot);
    }
    for (std::size_t i = input_count; i-- > 0; ) {
        const Texture_input input = node.typed_input_from_links(i);
        if (input.source.source_node != nullptr) {
            return build_texture_input_dag(input);
        }
    }
    return Texture_compose_dag{};
}

// A descriptor node's parameter expressions (doc/editor/texture_graph.md "Parameter expressions"):
// {parameter: {expression, value, error}}, empty when no expression drives the node.
[[nodiscard]] auto texture_node_expressions_json(const Texture_graph_node& node) -> json
{
    json result = json::object();
    const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(&node);
    if (descriptor_node == nullptr) {
        return result;
    }
    json parameters = json::object();
    descriptor_node->write_parameters(parameters);
    if (!parameters.contains(texture_expressions_key)) {
        return result;
    }
    for (const auto& [name, text] : parameters[texture_expressions_key].items()) {
        json entry{{"expression", text}, {"value", parameters.value(name, json{})}};
        const erhe::property::Dependency_property* property = descriptor_node->find_parameter_property(name);
        if (property != nullptr) {
            const std::string_view error = descriptor_node->get_expression_error(*property);
            if (!error.empty()) {
                entry["error"] = std::string{error};
            }
        }
        result[name] = std::move(entry);
    }
    return result;
}

// Appends the buffers and iteration zones inside group: path holds the node index at each group level.
void add_inner_targets_json(const Texture_group_node& group, const json& path, json& out)
{
    if (!group.get_subgraph()) {
        return;
    }
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = group.get_subgraph()->nodes();
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        json inner_path = path;
        inner_path.push_back(i);
        if (const Texture_group_node* inner_group = dynamic_cast<const Texture_group_node*>(nodes[i].get()); inner_group != nullptr) {
            add_inner_targets_json(*inner_group, inner_path, out);
        } else if (nodes[i]->get_target_size() != nullptr) {
            json parameters = json::object();
            nodes[i]->get_target_size()->write(parameters);
            out.push_back({
                {"path",        std::move(inner_path)},
                {"type",        nodes[i]->get_factory_type_name()},
                {"parameters",  std::move(parameters)},
                {"target_size", nodes[i]->render_target_size()}
            });
        }
    }
}

[[nodiscard]] auto texture_graph_node_json(Texture_graph_window& window, Texture_graph_node& node) -> json
{
    json inputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_input_pins()) {
        inputs.push_back(texture_input_pin_json(pin));
    }
    json outputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_output_pins()) {
        outputs.push_back(texture_output_pin_json(pin));
    }
    json parameters = json::object();
    node.write_parameters(parameters);

    // 'composable' reflects whether the node's primary output currently
    // assembles to a fragment shader without an error marker. Pure string
    // composition (no GPU), so it is cheap enough to compute per query.
    bool composable = false;
    const Texture_compose_dag dag = build_texture_export_dag(node, 0);
    if (dag.ok && (dag.sink != nullptr)) {
        const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
        const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
        const std::string               fragment    = composer.assemble_fragment(shader_code);
        composable = (fragment.find("(error:") == std::string::npos);
    }

    const ImVec2 position = window.get_node_position(node);
    json result{
        {"id",         node.get_id()},
        {"name",       node.get_name()},
        {"type",       node.get_factory_type_name()},
        {"position",   {position.x, position.y}},
        {"parameters", parameters},
        {"inputs",     inputs},
        {"outputs",    outputs},
        {"composable", composable}
    };
    if (!node.get_link_error().empty()) {
        result["link_error"] = node.get_link_error();
    }
    if (const Graph_node_source& source = node.get_source(); !source.node.empty()) {
        result["source"] = {{"node", source.node}, {"type", source.type}, {"ports", source.ports}};
    }
    if (json expressions = texture_node_expressions_json(node); !expressions.empty()) {
        result["expressions"] = std::move(expressions);
    }
    // Grows at each render of an output node's bakes.
    if (const Texture_output_node* output_node = dynamic_cast<const Texture_output_node*>(&node); output_node != nullptr) {
        result["bake_serial"] = output_node->get_bake_serial();
    } else if (const Texture_material_output_node* material_node = dynamic_cast<const Texture_material_output_node*>(&node); material_node != nullptr) {
        result["bake_serial"] = material_node->get_bake_serial();
    }
    // Ports that grow (doc/editor/texture_graph.md).
    if (const Texture_descriptor_node* descriptor_node = dynamic_cast<const Texture_descriptor_node*>(&node); (descriptor_node != nullptr) && (descriptor_node->get_max_arity() > 1)) {
        result["arity"]     = descriptor_node->get_arity();
        result["max_arity"] = descriptor_node->get_max_arity();
    }
    // The function an sdf_render node renders (doc/editor/texture_graph.md "SDF render node").
    if (const Texture_sdf_render_node* sdf_render = dynamic_cast<const Texture_sdf_render_node*>(&node); sdf_render != nullptr) {
        result["sdf_render"] = json{
            {"state",               c_str(sdf_render->get_state())},
            {"error",               sdf_render->get_error()},
            {"graph_mesh_resolved", sdf_render->is_graph_mesh_resolved()},
            {"source_hash",         fmt::format("{:016x}", sdf_render->get_source_hash())},
            {"slot_count",          sdf_render->get_slot_count()}
        };
    }
    // A group's asset state and its exposed parameters (doc/editor/texture_graph.md "Groups").
    if (const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(&node); group != nullptr) {
        static constexpr const char* c_state_names[] = {"empty", "loaded", "failed"};
        json group_parameters = json::array();
        for (const Texture_group_parameter& parameter : group->get_parameters()) {
            json entry{
                {"name",  parameter.name},
                {"label", parameter.label},
                {"value", parameter.value}
            };
            if (parameter.kind == Texture_group_parameter_kind::linked) {
                entry["kind"] = "linked";
                json targets = json::array();
                for (const Texture_group_parameter_target& target : parameter.targets) {
                    json target_json{{"node", target.node}, {"parameter", target.parameter}};
                    if (target.map != Texture_group_target_map::none) {
                        target_json["map"] = texture_group_target_map_name(target.map);
                    }
                    // The value the target holds, after its map.
                    if (group->get_subgraph() && (target.node < group->get_subgraph()->nodes().size())) {
                        json inner_parameters = json::object();
                        group->get_subgraph()->nodes()[target.node]->write_parameters(inner_parameters);
                        target_json["value"] = inner_parameters.value(target.parameter, json{});
                    }
                    targets.push_back(std::move(target_json));
                }
                entry["targets"] = targets;
                if (parameter.statement.is_object()) {
                    entry["statement"] = parameter.statement;
                }
            } else {
                entry["kind"]           = "configuration";
                entry["configurations"] = parameter.configuration_labels;
            }
            group_parameters.push_back(entry);
        }
        // The inner nodes' expressions, by node index in the asset.
        json inner_expressions = json::array();
        if (group->get_subgraph()) {
            const std::vector<std::shared_ptr<Texture_graph_node>>& inner_nodes = group->get_subgraph()->nodes();
            for (std::size_t i = 0, end = inner_nodes.size(); i < end; ++i) {
                const json expressions = texture_node_expressions_json(*inner_nodes[i]);
                for (const auto& [name, entry] : expressions.items()) {
                    json inner = entry;
                    inner["node"]      = i;
                    inner["node_name"] = inner_nodes[i]->get_name();
                    inner["parameter"] = name;
                    inner_expressions.push_back(std::move(inner));
                }
            }
        }
        json inner_targets = json::array();
        add_inner_targets_json(*group, json::array(), inner_targets);
        result["group"] = json{
            {"state",             c_state_names[static_cast<std::size_t>(group->get_state())]},
            {"error",             group->get_error()},
            {"asset",             group->get_asset_key()},
            {"node_count",        group->get_subgraph() ? group->get_subgraph()->nodes().size() : std::size_t{0}},
            {"parameters",        group_parameters},
            {"inner_expressions", inner_expressions},
            {"inner_targets",     std::move(inner_targets)}
        };
    }
    if (const Texture_iterate_end_node* zone = dynamic_cast<const Texture_iterate_end_node*>(&node); zone != nullptr) {
        const Texture_iteration_run_status run = zone->get_run_status();
        result["iteration_run"] = json{
            {"active",           run.active},
            {"next_iteration",   run.next_iteration},
            {"runs_started",     run.runs_started},
            {"runs_completed",   run.runs_completed},
            {"last_run_renders", run.last_run_renders}
        };
    }
    // The size a buffer or iteration zone renders at, as of the last evaluation; "size" of its parameters is the absolute choice.
    if (node.get_target_size() != nullptr) {
        result["target_size"] = node.render_target_size();
    }
    // The texture a sampler source (buffer, image, iteration zone) binds downstream.
    const erhe::graphics::Texture* sampled_texture = node.is_sampler_source() ? node.get_sampled_texture() : nullptr;
    if (sampled_texture != nullptr) {
        result["sampled_texture"] = json{
            {"width",  sampled_texture->get_width()},
            {"height", sampled_texture->get_height()},
            {"format", erhe::dataformat::c_str(sampled_texture->get_pixelformat())}
        };
    }
    return result;
}

// Find a content-library asset by name across scenes (or one scene when
// scene_name is non-empty). The asset class names its kind. Returns null when
// name is empty or no match.
template <typename T>
[[nodiscard]] auto find_content_library_asset(
    App_context&       context,
    const std::string& scene_name,
    const std::string& name
) -> std::shared_ptr<T>
{
    if ((context.app_scenes == nullptr) || name.empty()) {
        return {};
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        if (!scene_name.empty() && (scene_root->get_name() != scene_name)) {
            continue;
        }
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (library) {
            std::shared_ptr<T> found = find_library_item<T>(library, name);
            if (found) {
                return found;
            }
        }
    }
    return {};
}

} // anonymous namespace

auto Mcp_server::action_create_graph_texture(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    if (name.empty()) {
        return make_error_content("name is required");
    }
    if (find_library_item<Graph_texture>(library, name)) {
        return make_error_content("Graph texture already exists: " + name);
    }

    std::shared_ptr<erhe::Hierarchy> parent{};
    const std::optional<std::string> parent_error = find_resource_parent(*sr, args, parent);
    if (parent_error.has_value()) {
        return make_error_content(parent_error.value());
    }

    const std::shared_ptr<Graph_texture> item = std::make_shared<Graph_texture>(name);
    // execute_now so the asset is live this frame and selectable immediately.
    m_context.operation_stack->execute_now(
        make_resource_insert_operation(m_context, library, item, parent)
    );
    // Issue #252: point the Texture Graph window at the new asset explicitly,
    // so the texture_graph_* tools (which operate on the window's target) act
    // on it - no longer via the global selection.
    if (m_context.texture_graph_window != nullptr) {
        m_context.texture_graph_window->set_target(item);
    }
    return make_json_content({
        {"created", true},
        {"name",    name},
        {"id",      item->get_id()}
    }).dump();
}

// doc/plans/material_maker_import.md D11: one undo entry; the reply serves the survey (D12).
auto Mcp_server::action_texture_graph_import_material_maker(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string path = args.value("path", "");
    if (path.empty()) {
        return make_error_content("path is required");
    }
    Material_maker_import_request request{
        .path = erhe::file::get_configuration_path(erhe::file::from_string(path)),
        .name = args.value("name", "")
    };
    if (args.contains("attribution")) {
        if (!args["attribution"].is_object()) {
            return make_error_content("attribution must be an object {name, author, license, url}");
        }
        request.attribution = Graph_attribution::from_json(args["attribution"]);
    }
    const std::string material = args.value("material", "none");
    if (material == "create") {
        request.material = Material_maker_import_material::create;
    } else if (material != "none") {
        return make_error_content("material must be \"none\" or \"create\"");
    }
    const std::string groups = args.value("groups", "keep");
    if (groups == "flatten") {
        request.groups = Material_maker_group_mode::flatten;
    } else if (groups != "keep") {
        return make_error_content("groups must be \"keep\" or \"flatten\"");
    }
    if (args.contains("assign_to") && !args["assign_to"].is_null()) {
        const json& assign_to = args["assign_to"];
        if (!assign_to.is_object() || !assign_to.contains("node") || !assign_to.contains("primitive")) {
            return make_error_content("assign_to must be an object {node, primitive}");
        }
        const json& node_key = assign_to["node"];
        json node_args = json::object();
        if (node_key.is_number_unsigned()) {
            node_args["id"] = node_key;
        } else if (node_key.is_string()) {
            node_args["name"] = node_key;
        } else {
            return make_error_content("assign_to.node must be a node name or id");
        }
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, node_args, "id", "name");
        if (!node) {
            return make_error_content("assign_to.node not found in scene: " + node_key.dump());
        }
        request.assign_mesh = erhe::scene::get_mesh(node.get());
        if (!request.assign_mesh) {
            return make_error_content("assign_to.node has no mesh: " + node->get_name());
        }
        if (const std::optional<std::string> refusal = read_only_part_refusal(*request.assign_mesh); refusal.has_value()) {
            return make_error_content("texture_graph_import_material_maker: " + refusal.value() + "; nothing was imported");
        }
        const json& primitive = assign_to["primitive"];
        if (primitive.is_number_unsigned()) {
            const std::size_t primitive_index = primitive.get<std::size_t>();
            const std::size_t primitive_count = request.assign_mesh->get_primitives().size();
            if (primitive_index >= primitive_count) {
                return make_error_content(fmt::format("assign_to.primitive {} out of range for mesh '{}' ({} primitives)", primitive_index, request.assign_mesh->get_name(), primitive_count));
            }
            request.assign_primitive = primitive_index;
        } else if (!(primitive.is_string() && (primitive.get<std::string>() == "all"))) {
            return make_error_content("assign_to.primitive must be an index or \"all\"");
        }
    }
    const Material_maker_import_outcome outcome = import_material_maker_file(m_context, *sr, request);
    if (!outcome.graph_texture) {
        return make_error_content("texture_graph_import_material_maker: " + outcome.error);
    }
    json material_output_node_id = nullptr;
    for (const std::shared_ptr<Texture_graph_node>& node : outcome.graph_texture->nodes()) {
        if (dynamic_cast<const Texture_material_output_node*>(node.get()) != nullptr) {
            material_output_node_id = node->get_id();
            break;
        }
    }
    return make_json_content({
        {"imported",                true},
        {"status",                  outcome.report.is_complete() ? "complete" : "partial"},
        {"path",                    path},
        {"scene_name",              sr->get_name()},
        {"name",                    outcome.graph_texture->get_name()},
        {"id",                      outcome.graph_texture->get_id()},
        {"node_count",              outcome.graph_texture->nodes().size()},
        {"link_count",              outcome.graph_texture->graph().get_links().size()},
        {"material_output_node_id", material_output_node_id},
        {"graph_mesh",              outcome.graph_mesh ? json{{"name", outcome.graph_mesh->get_name()}, {"id", outcome.graph_mesh->get_id()}} : json(nullptr)},
        {"material",                outcome.material ? json{{"name", outcome.material->get_name()}, {"id", outcome.material->get_id()}} : json(nullptr)},
        {"assigned",                outcome.assigned},
        {"report",                  outcome.report.to_json()}
    }).dump();
}

auto Mcp_server::action_set_material_texture_source(const json& args) -> std::string
{
    const std::string scene_name         = args.value("scene_name", "");
    const std::string material_name       = args.value("material_name", "");
    const std::string slot_name           = args.value("slot", "base_color");
    const std::string graph_texture_name  = args.value("graph_texture", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::shared_ptr<erhe::primitive::Material> material =
        find_library_item<erhe::primitive::Material>(library, material_name);
    if (!material) {
        return make_error_content("Material not found: " + material_name);
    }

    const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
    const erhe::primitive::Material_texture_sampler*  sampler  = nullptr;
    if      (slot_name == "base_color")         sampler = &samplers.base_color;
    else if (slot_name == "metallic_roughness") sampler = &samplers.metallic_roughness;
    else if (slot_name == "normal")             sampler = &samplers.normal;
    else if (slot_name == "occlusion")          sampler = &samplers.occlusion;
    else if (slot_name == "emissive")           sampler = &samplers.emissive;
    else if (slot_name == "detail_blend")       sampler = &samplers.detail_blend;
    else {
        return make_error_content("Unknown material slot: " + slot_name + " (base_color|metallic_roughness|normal|occlusion|emissive|detail_blend)");
    }

    if (graph_texture_name.empty()) {
        material->set_slot_texture(*sampler, {});
        return make_json_content({
            {"cleared",  true},
            {"material", material_name},
            {"slot",     slot_name}
        }).dump();
    }

    const std::shared_ptr<Graph_texture> graph_texture =
        find_library_item<Graph_texture>(library, graph_texture_name);
    if (!graph_texture) {
        return make_error_content("Graph texture not found: " + graph_texture_name);
    }
    // Graph_texture is-a erhe::graphics::Texture_reference; the shared_ptr upcasts.
    // The slot has a single reference, so this replaces any previous binding.
    material->set_slot_texture(*sampler, graph_texture);
    return make_json_content({
        {"bound",            true},
        {"material",         material_name},
        {"slot",             slot_name},
        {"graph_texture",    graph_texture_name},
        {"graph_texture_id", graph_texture->get_id()}
    }).dump();
}

auto Mcp_server::query_graph_textures(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    json graph_textures = json::array();
    const auto append_from = [&graph_textures](Scene_root& scene_root) {
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (!library) {
            return;
        }
        for (const std::shared_ptr<Graph_texture>& graph_texture : library->get_all<Graph_texture>()) {
            graph_textures.push_back({
                {"name",       graph_texture->get_name()},
                {"id",         graph_texture->get_id()},
                {"scene",      scene_root.get_name()},
                {"node_count", graph_texture->nodes().size()},
                {"has_output", graph_texture->get_referenced_texture() != nullptr},
                {"time",       graph_texture->get_time()}
            });
            if (!graph_texture->get_attribution().is_empty()) {
                graph_textures.back()["attribution"] = graph_texture->get_attribution().to_json();
            }
            json descriptors = json::array();
            for (const std::shared_ptr<const Embedded_descriptor>& entry : graph_texture->get_embedded_descriptors().get_entries()) {
                descriptors.push_back(entry->name);
            }
            if (!descriptors.empty()) {
                graph_textures.back()["embedded_descriptors"] = std::move(descriptors);
            }
            json groups = json::array();
            for (const std::shared_ptr<const Embedded_group>& entry : graph_texture->get_embedded_groups().get_entries()) {
                groups.push_back(entry->name);
            }
            if (!groups.empty()) {
                graph_textures.back()["embedded_groups"] = std::move(groups);
            }
        }
    };
    if (!scene_name.empty()) {
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        append_from(*sr);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& sr : m_context.app_scenes->get_scene_roots()) {
            append_from(*sr);
        }
    }
    json result;
    result["graph_textures"] = graph_textures;
    return make_json_content(result).dump();
}

namespace {

// The nodes and the links of one graph asset, by name: what a reload has to
// reproduce. Shared by the two graph kinds, which differ in their node type
// and in nothing this reports. The asset is non-const because
// erhe::graph::Graph::get_links() is.
template <typename AssetT, typename NodeT>
void describe_graph_asset(AssetT& asset, json& out_nodes, json& out_links)
{
    std::map<const erhe::graph::Node*, std::string> names_by_node;
    out_nodes = json::array();
    for (const std::shared_ptr<NodeT>& node : asset.nodes()) {
        names_by_node[node.get()] = std::string{node->get_name()};
        json parameters = json::object();
        node->write_parameters(parameters);
        json node_json{
            {"name",       std::string{node->get_name()}},
            {"type",       node->get_factory_type_name()},
            {"parameters", parameters}
        };
        if (node->has_canvas_position()) {
            node_json["x"] = node->get_canvas_x();
            node_json["y"] = node->get_canvas_y();
        }
        out_nodes.push_back(std::move(node_json));
    }
    out_links = json::array();
    for (const std::unique_ptr<erhe::graph::Link>& link : asset.graph().get_links()) {
        const erhe::graph::Pin* const source = link->get_source();
        const erhe::graph::Pin* const sink   = link->get_sink();
        if ((source == nullptr) || (sink == nullptr)) {
            continue;
        }
        const std::map<const erhe::graph::Node*, std::string>::const_iterator source_node =
            names_by_node.find(source->get_owner_node());
        const std::map<const erhe::graph::Node*, std::string>::const_iterator sink_node =
            names_by_node.find(sink->get_owner_node());
        if ((source_node == names_by_node.end()) || (sink_node == names_by_node.end())) {
            continue;
        }
        out_links.push_back({
            {"source_node", source_node->second},
            {"source_pin",  std::string{source->get_name()}},
            {"sink_node",   sink_node->second},
            {"sink_pin",    std::string{sink->get_name()}}
        });
    }
}

} // anonymous namespace

// The node graphs a scene's content library holds, as the file carries them
// (doc/erhe/usd_node_graphs.md): every graph asset with its nodes, the
// links between them by name, the material slots fed from a texture graph and
// the prims bound to a geometry graph. This is what the scene round-trip
// harness diffs a saved and reloaded file with, so it names nodes, pins and
// prims rather than ids, which a reload reshuffles.
auto Mcp_server::query_scene_node_graphs(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    json              node_graphs = json::array();

    const auto append_from = [&node_graphs](Scene_root& scene_root) {
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (!library) {
            return;
        }
        for (const std::shared_ptr<Graph_texture>& graph_texture : library->get_all<Graph_texture>()) {
            if (!graph_texture) {
                continue;
            }
            json nodes;
            json links;
            describe_graph_asset<Graph_texture, Texture_graph_node>(*graph_texture.get(), nodes, links);
            json material_bindings = json::array();
            for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
                if (!material) {
                    continue;
                }
                const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
                const std::pair<const char*, const erhe::primitive::Material_texture_sampler*> slots[] = {
                    {"base_color",         &samplers.base_color        },
                    {"metallic_roughness", &samplers.metallic_roughness},
                    {"normal",             &samplers.normal            },
                    {"occlusion",          &samplers.occlusion         },
                    {"emissive",           &samplers.emissive          },
                    {"detail_blend",       &samplers.detail_blend      }
                };
                for (const std::pair<const char*, const erhe::primitive::Material_texture_sampler*>& slot : slots) {
                    if (slot.second->texture_reference.get() != static_cast<const erhe::graphics::Texture_reference*>(graph_texture.get())) {
                        continue;
                    }
                    material_bindings.push_back({
                        {"material", material->get_name()},
                        {"slot",     slot.first}
                    });
                }
            }
            node_graphs.push_back({
                {"name",              graph_texture->get_name()},
                {"path",              std::string{graph_texture->get_reference_path()}},
                {"scene",             scene_root.get_name()},
                {"format",            std::string{"erhe_texture_graph"}},
                {"nodes",             nodes},
                {"links",             links},
                {"material_bindings", material_bindings}
            });
        }
        // A geometry graph reports the same shape, with the prims bound to it
        // in place of the material slots fed from it
        // (doc/erhe/usd_node_graphs.md section 4).
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
            if (!graph_mesh) {
                continue;
            }
            json nodes;
            json links;
            describe_graph_asset<Graph_mesh, Geometry_graph_node>(*graph_mesh.get(), nodes, links);
            json node_bindings = json::array();
            scene_root.get_scene().for_each_node(
                [&graph_mesh, &node_bindings](const std::shared_ptr<erhe::scene::Node>& node) -> bool {
                    const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(*node.get());
                    if (data.has_value() && (data.value().graph_mesh == graph_mesh)) {
                        node_bindings.push_back({{"prim", node->get_reference_path()}});
                    }
                    return true;
                }
            );
            node_graphs.push_back({
                {"name",          graph_mesh->get_name()},
                {"path",          std::string{graph_mesh->get_reference_path()}},
                {"scene",         scene_root.get_name()},
                {"format",        std::string{"erhe_geometry_graph"}},
                {"nodes",         nodes},
                {"links",         links},
                {"node_bindings", node_bindings}
            });
        }
    };

    if (!scene_name.empty()) {
        Scene_root* scene_root = find_scene(scene_name);
        if (scene_root == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        append_from(*scene_root);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
            append_from(*scene_root);
        }
    }

    json result;
    result["node_graphs"] = node_graphs;
    return make_json_content(result).dump();
}

auto Mcp_server::action_create_graph_mesh(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::string name = args.value("name", "");
    if (name.empty()) {
        return make_error_content("name is required");
    }
    if (find_library_item<Graph_mesh>(library, name)) {
        return make_error_content("Graph mesh already exists: " + name);
    }

    std::shared_ptr<erhe::Hierarchy> parent{};
    const std::optional<std::string> parent_error = find_resource_parent(*sr, args, parent);
    if (parent_error.has_value()) {
        return make_error_content(parent_error.value());
    }

    const std::shared_ptr<Graph_mesh> item = std::make_shared<Graph_mesh>(name);
    // execute_now so the asset is live this frame and selectable immediately.
    m_context.operation_stack->execute_now(
        make_resource_insert_operation(m_context, library, item, parent)
    );
    // Issue #252: point the Geometry Graph window at the new asset explicitly,
    // so the geometry_graph_* tools (which operate on the window's target) act
    // on it - no longer via the global selection.
    if (m_context.geometry_graph_window != nullptr) {
        m_context.geometry_graph_window->set_target(item);
    }
    return make_json_content({
        {"created", true},
        {"name",    name},
        {"id",      item->get_id()}
    }).dump();
}

auto Mcp_server::action_set_node_graph_mesh(const json& args) -> std::string
{
    const std::string scene_name      = args.value("scene_name", "");
    const std::string node_name       = args.value("node_name", "");
    const std::string graph_mesh_name = args.value("graph_mesh", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    std::shared_ptr<erhe::scene::Node> node;
    sr->get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& entry) {
        if (entry->get_name() == node_name) {
            node = entry;
            return false;
        }
        return true;
    });
    if (!node) {
        return make_error_content("Node not found: " + node_name);
    }
    if (const std::optional<std::string> refusal = read_only_part_refusal(*node); refusal.has_value()) {
        return make_error_content("set_node_graph_mesh: " + refusal.value() + "; nothing was changed");
    }

    if (graph_mesh_name.empty()) {
        // Clearing the value releases the controlled mesh / physics through
        // the scene's geometry-graph-mesh system.
        set_geometry_graph_mesh(*node.get(), {});
        return make_json_content({
            {"cleared", true},
            {"node",    node_name}
        }).dump();
    }

    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_error_content("Scene has no content library: " + scene_name);
    }
    const std::shared_ptr<Graph_mesh> graph_mesh = find_library_item<Graph_mesh>(library, graph_mesh_name);
    if (!graph_mesh) {
        return make_error_content("Graph mesh not found: " + graph_mesh_name);
    }

    // Writing the value materializes the asset's latest bake immediately; a
    // never-baked asset applies on its first evaluation push
    // (get_geometry_graph barrier).
    set_geometry_graph_mesh(*node.get(), graph_mesh);
    return make_json_content({
        {"bound",         true},
        {"node",          node_name},
        {"graph_mesh",    graph_mesh_name},
        {"graph_mesh_id", graph_mesh->get_id()}
    }).dump();
}

auto Mcp_server::query_graph_meshes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    json graph_meshes = json::array();
    const auto append_from = [&graph_meshes](Scene_root& scene_root) {
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (!library) {
            return;
        }
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
            // The trees the sdf_function_output nodes publish (doc/editor/geometry_nodes.md "SDF").
            json sdf_function_outputs = json::array();
            for (const Graph_mesh_sdf_function_output& output : graph_mesh->get_sdf_function_outputs()) {
                sdf_function_outputs.push_back({
                    {"name",     output.name},
                    {"node_id",  output.node_id},
                    {"function", geometry_payload_json(Geometry_payload{.value = output.function}, {})}
                });
            }
            graph_meshes.push_back({
                {"name",           graph_mesh->get_name()},
                {"id",             graph_mesh->get_id()},
                {"scene",          scene_root.get_name()},
                {"node_count",     graph_mesh->nodes().size()},
                {"baked_revision", graph_mesh->get_baked_revision()},
                {"baked_input_key", graph_mesh->get_baked_input_key().has_value()
                    ? json(graph_mesh->get_baked_input_key()->to_hex())
                    : json(nullptr)},
                {"restored_from_bake", graph_mesh->is_restored_from_bake()},
                {"has_bake",       static_cast<bool>(graph_mesh->get_baked_products().primitive)},
                {"baked_material", graph_mesh->get_baked_products().material ? graph_mesh->get_baked_products().material->get_name() : std::string{}},
                {"sdf_function_outputs",         sdf_function_outputs},
                {"sdf_function_output_revision", graph_mesh->get_sdf_function_output_revision()}
            });
            json groups = json::array();
            for (const std::shared_ptr<const Embedded_group>& entry : graph_mesh->get_embedded_groups().get_entries()) {
                groups.push_back(entry->name);
            }
            if (!groups.empty()) {
                graph_meshes.back()["embedded_groups"] = std::move(groups);
            }
        }
    };
    if (!scene_name.empty()) {
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        append_from(*sr);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& sr : m_context.app_scenes->get_scene_roots()) {
            append_from(*sr);
        }
    }
    json result;
    result["graph_meshes"] = graph_meshes;
    return make_json_content(result).dump();
}

auto Mcp_server::query_texture_graph(const json& args) -> std::string
{
    static_cast<void>(args);
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }

    const std::shared_ptr<Graph_texture>& current = window->get_current_graph_texture();
    if (!current) {
        json result;
        result["selected"] = false;
        result["nodes"]    = json::array();
        result["links"]    = json::array();
        return make_json_content(result).dump();
    }

    // Texture graph evaluation is synchronous (decision 8), so no wait is needed.
    json nodes = json::array();
    for (const std::shared_ptr<Texture_graph_node>& node : window->get_nodes()) {
        nodes.push_back(texture_graph_node_json(*window, *node.get()));
    }

    json links = json::array();
    for (const std::unique_ptr<erhe::graph::Link>& link : current->graph().get_links()) {
        json link_json{
            {"source_node_id", link->get_source()->get_owner_node()->get_id()},
            {"source_slot",    link->get_source()->get_slot()},
            {"sink_node_id",   link->get_sink()->get_owner_node()->get_id()},
            {"sink_slot",      link->get_sink()->get_slot()}
        };
        write_graph_link_layout(*link, link_json);
        links.push_back(std::move(link_json));
    }

    json result;
    result["selected"]           = true;
    result["graph_texture_name"] = current->get_name();
    result["graph_texture_id"]   = current->get_id();
    result["layout_pending"]     = window->is_layout_pending();
    // Programs the renderer holds, built or failed: a uniform value edit adds none.
    const Texture_renderer* renderer = m_context.texture_graph_baker->get_renderer();
    result["program_count"] = (renderer != nullptr) ? renderer->get_program_count() : std::size_t{0};
    result["nodes"] = nodes;
    result["links"] = links;
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_texture_graph_target(const json& args) -> std::string
{
    // Issue #252: point the Texture Graph window at a named Graph_texture asset
    // (or clear its target with an empty / omitted name). Explicit replacement
    // for the old selection-driven targeting.
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::string name = args.value("graph_texture", "");
    if (name.empty()) {
        window->set_target(std::shared_ptr<Graph_texture>{});
        return make_json_content({{"target_cleared", true}}).dump();
    }
    const std::string scene_name = args.value("scene_name", "");
    std::shared_ptr<Graph_texture> found;
    const auto search = [&found, &name](Scene_root& scene_root) {
        if (found) {
            return;
        }
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (library) {
            found = find_library_item<Graph_texture>(library, name);
        }
    };
    if (!scene_name.empty()) {
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        search(*sr);
    } else if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& sr : m_context.app_scenes->get_scene_roots()) {
            search(*sr);
        }
    }
    if (!found) {
        return make_error_content("Graph texture not found: " + name);
    }
    window->set_target(found);
    return make_json_content({{"target", name}, {"id", found->get_id()}}).dump();
}

auto Mcp_server::action_open_geometry_graph_window(const json& args) -> std::string
{
    // Issue #252: open a NEW Geometry Graph window, optionally targeting a
    // named Graph Mesh asset (empty name -> empty editor). Complements the
    // primary window; closed by the user via its X button.
    if (m_context.editor_windows == nullptr) {
        return make_error_content("Editor windows manager not available");
    }
    const std::string name       = args.value("graph_mesh", "");
    const std::string scene_name = args.value("scene_name", "");
    std::shared_ptr<Graph_mesh> target = find_content_library_asset<Graph_mesh>(
        m_context, scene_name, name
    );
    if (!name.empty() && !target) {
        return make_error_content("Graph mesh not found: " + name);
    }
    m_context.editor_windows->open_geometry_graph_window(target);
    return make_json_content({{"opened", true}, {"target", name}}).dump();
}

auto Mcp_server::action_open_texture_graph_window(const json& args) -> std::string
{
    // Issue #252: open a NEW Texture Graph window, optionally targeting a
    // named Graph Texture asset (empty name -> empty editor).
    if (m_context.editor_windows == nullptr) {
        return make_error_content("Editor windows manager not available");
    }
    const std::string name       = args.value("graph_texture", "");
    const std::string scene_name = args.value("scene_name", "");
    std::shared_ptr<Graph_texture> target = find_content_library_asset<Graph_texture>(
        m_context, scene_name, name
    );
    if (!name.empty() && !target) {
        return make_error_content("Graph texture not found: " + name);
    }
    m_context.editor_windows->open_texture_graph_window(target);
    return make_json_content({{"opened", true}, {"target", name}}).dump();
}

auto Mcp_server::action_open_properties_window(const json& args) -> std::string
{
    // Issue #252: open a NEW Properties window pinned to a named material
    // (empty -> pinned to nothing, i.e. it follows the global selection).
    if (m_context.editor_windows == nullptr) {
        return make_error_content("Editor windows manager not available");
    }
    const std::string name       = args.value("material", "");
    const std::string scene_name = args.value("scene_name", "");
    std::shared_ptr<erhe::primitive::Material> target = find_content_library_asset<erhe::primitive::Material>(
        m_context, scene_name, name
    );
    if (!name.empty() && !target) {
        return make_error_content("Material not found: " + name);
    }
    m_context.editor_windows->open_properties_window(target);
    return make_json_content({{"opened", true}, {"target", name}}).dump();
}

auto Mcp_server::action_texture_graph_add_node(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    if (!window->get_current_graph_texture()) {
        return make_error_content("No target Graph Texture - create one (create_graph_texture) or set the target (set_texture_graph_target) first");
    }
    const std::string type_name = args.value("type", "");
    Texture_graph_node* node = window->add_node_of_type(type_name);
    if (node == nullptr) {
        return make_error_content("Unknown texture graph node type: " + type_name);
    }
    if (args.contains("position") && args["position"].is_array() && (args["position"].size() == 2)) {
        const float x = args["position"][0].get<float>();
        const float y = args["position"][1].get<float>();
        window->set_node_position(*node, ImVec2{x, y});
    } else {
        window->request_automatic_layout(Graph_editor_window_base::Layout_origin::graph_build);
    }
    return make_json_content(texture_graph_node_json(*window, *node)).dump();
}

auto Mcp_server::action_texture_graph_remove_node(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    window->remove_node(std::dynamic_pointer_cast<Texture_graph_node>(node->node_from_this()));
    window->request_automatic_layout(Graph_editor_window_base::Layout_origin::graph_build);

    json result;
    result["removed"] = true;
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_set_parameter(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (!args.contains("parameters") || !args["parameters"].is_object()) {
        return make_error_content("Missing 'parameters' object");
    }
    std::string refusal;
    const Operation_outcome outcome = window->set_node_parameters(
        std::dynamic_pointer_cast<Texture_graph_node>(node->node_from_this()),
        args["parameters"],
        refusal
    );
    if (outcome == Operation_outcome::refused) {
        return make_error_content("texture_graph_set_parameter: refused: " + refusal + "; nothing was changed");
    }
    return make_json_content(texture_graph_node_json(*window, *node)).dump();
}

auto Mcp_server::action_texture_graph_set_arity(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (!args.contains("arity") || !args["arity"].is_number_integer()) {
        return make_error_content("Missing integer 'arity'");
    }
    const std::int64_t arity = args["arity"].get<std::int64_t>();
    std::string refusal;
    const Operation_outcome outcome = (arity < 1)
        ? Operation_outcome::refused
        : window->set_node_arity(std::dynamic_pointer_cast<Texture_graph_node>(node->node_from_this()), static_cast<std::size_t>(arity), refusal);
    if (outcome == Operation_outcome::refused) {
        return make_error_content(fmt::format("texture_graph_set_arity: refused: {}; nothing was changed", refusal.empty() ? fmt::format("arity {} is below 1", arity) : refusal));
    }
    return make_json_content(texture_graph_node_json(*window, *node)).dump();
}

auto Mcp_server::action_texture_graph_set_expression(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    if (!args.contains("parameter") || !args["parameter"].is_string()) {
        return make_error_content("Missing string 'parameter'");
    }
    const json expression = args.value("expression", json{});
    if (!expression.is_string() && !expression.is_null()) {
        return make_error_content("'expression' must be a string, or null or empty to clear the parameter's expression");
    }
    json parameters = json::object();
    parameters[texture_expressions_key][args["parameter"].get<std::string>()] = expression;
    std::string refusal;
    const Operation_outcome outcome = window->set_node_parameters(
        std::dynamic_pointer_cast<Texture_graph_node>(node->node_from_this()),
        parameters,
        refusal
    );
    if (outcome == Operation_outcome::refused) {
        return make_error_content("texture_graph_set_expression: refused: " + refusal + "; nothing was changed");
    }
    return make_json_content(texture_graph_node_json(*window, *node)).dump();
}

auto Mcp_server::action_texture_graph_ungroup(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    if (!args.contains("node_id") || !args["node_id"].is_number_integer()) {
        return make_error_content("Missing integer 'node_id'");
    }
    std::vector<std::size_t> node_ids;
    const std::string refusal = window->ungroup_node(to_integer<std::size_t>(args["node_id"], "node_id"), node_ids);
    if (!refusal.empty()) {
        return make_error_content(fmt::format("texture_graph_ungroup: refused: {}; nothing was changed", refusal));
    }
    json result;
    result["node_ids"] = node_ids;
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_connect(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Texture_graph_node* source_node = find_texture_graph_node(window->get_nodes(), source_node_id);
    Texture_graph_node* sink_node   = find_texture_graph_node(window->get_nodes(), sink_node_id);
    if (source_node == nullptr) {
        return make_error_content("Source node not found");
    }
    if (sink_node == nullptr) {
        return make_error_content("Sink node not found");
    }
    if (source_slot >= source_node->get_output_pins().size()) {
        return make_error_content("Source slot out of range");
    }
    if (sink_slot >= sink_node->get_input_pins().size()) {
        return make_error_content("Sink slot out of range");
    }
    erhe::graph::Pin* source_pin = &source_node->get_output_pins().at(source_slot);
    erhe::graph::Pin* sink_pin   = &sink_node->get_input_pins().at(sink_slot);
    const bool connected = window->connect(source_pin, sink_pin);
    if (!connected) {
        return make_error_content("Connect failed (incompatible pin types, or the link would create a cycle)");
    }
    window->request_automatic_layout(Graph_editor_window_base::Layout_origin::graph_build);

    json result;
    result["connected"] = true;
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_disconnect(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t source_node_id = get_integer(args, "source_node_id", std::size_t{0});
    const std::size_t source_slot    = get_integer(args, "source_slot",    std::size_t{0});
    const std::size_t sink_node_id   = get_integer(args, "sink_node_id",   std::size_t{0});
    const std::size_t sink_slot      = get_integer(args, "sink_slot",      std::size_t{0});

    Texture_graph_node* source_node = find_texture_graph_node(window->get_nodes(), source_node_id);
    Texture_graph_node* sink_node   = find_texture_graph_node(window->get_nodes(), sink_node_id);
    if ((source_node == nullptr) || (sink_node == nullptr)) {
        return make_error_content("Node not found");
    }
    if ((source_slot >= source_node->get_output_pins().size()) || (sink_slot >= sink_node->get_input_pins().size())) {
        return make_error_content("Pin slot out of range");
    }
    window->disconnect(&source_node->get_output_pins().at(source_slot), &sink_node->get_input_pins().at(sink_slot));
    window->request_automatic_layout(Graph_editor_window_base::Layout_origin::graph_build);

    json result;
    result["disconnected"] = true;
    return make_json_content(result).dump();
}

namespace {

// Returns an empty string when 'width' and 'height' are valid, else the reason.
[[nodiscard]] auto texture_parameter_kind_name(const erhe::texgen::Parameter_descriptor& parameter) -> const char*
{
    switch (parameter.kind) {
        case erhe::texgen::Parameter_kind::float_parameter:    return "float";
        case erhe::texgen::Parameter_kind::color_parameter:    return "color";
        case erhe::texgen::Parameter_kind::enum_parameter:     return "enum";
        case erhe::texgen::Parameter_kind::bool_parameter:     return "bool";
        case erhe::texgen::Parameter_kind::size_parameter:     return "size";
        case erhe::texgen::Parameter_kind::gradient_parameter: return "gradient";
        case erhe::texgen::Parameter_kind::curve_parameter:    return "curve";
        case erhe::texgen::Parameter_kind::polygon_parameter:  return parameter.polygon_closed ? "polygon" : "polyline";
        case erhe::texgen::Parameter_kind::splines_parameter:  return "splines";
        case erhe::texgen::Parameter_kind::lattice_parameter:  return "lattice";
        default:                                               return "unknown";
    }
}

[[nodiscard]] auto texture_parameter_json(const erhe::texgen::Parameter_descriptor& parameter) -> json
{
    json j{
        {"name",  parameter.name},
        {"label", parameter.label},
        {"kind",  texture_parameter_kind_name(parameter)}
    };
    switch (parameter.kind) {
        case erhe::texgen::Parameter_kind::float_parameter: {
            j["default"] = parameter.default_float;
            j["min"]     = parameter.min_value;
            j["max"]     = parameter.max_value;
            j["step"]    = parameter.step;
            break;
        }
        case erhe::texgen::Parameter_kind::color_parameter: {
            j["default"] = parameter.default_color;
            break;
        }
        case erhe::texgen::Parameter_kind::enum_parameter: {
            json labels = json::array();
            for (const erhe::texgen::Enum_value& value : parameter.enum_values) {
                labels.push_back(value.label);
            }
            j["default"]     = parameter.default_enum_index;
            j["enum_labels"] = labels;
            break;
        }
        case erhe::texgen::Parameter_kind::bool_parameter: {
            j["default"] = parameter.default_bool;
            break;
        }
        case erhe::texgen::Parameter_kind::size_parameter: {
            j["default"] = parameter.default_size_exponent;
            j["min"]     = parameter.min_size_exponent;
            j["max"]     = parameter.max_size_exponent;
            break;
        }
        case erhe::texgen::Parameter_kind::gradient_parameter: {
            json stops = json::array();
            for (const erhe::texgen::Gradient_stop& stop : parameter.default_gradient_stops) {
                stops.push_back({{"pos", stop.position}, {"color", stop.color}});
            }
            j["default"] = {
                {"interpolation", static_cast<int>(parameter.default_gradient_interpolation)},
                {"stops",         stops}
            };
            break;
        }
        case erhe::texgen::Parameter_kind::curve_parameter: {
            json points = json::array();
            for (const erhe::texgen::Curve_point& point : parameter.default_curve_points) {
                points.push_back({{"x", point.x}, {"y", point.y}, {"l", point.left_slope}, {"r", point.right_slope}});
            }
            j["default"] = points;
            break;
        }
        // The descriptor's own defaults, as --check of scripts/mmg_convert.py compares them.
        case erhe::texgen::Parameter_kind::polygon_parameter: {
            j["default"] = texture_points_json(parameter.default_polygon_points);
            break;
        }
        case erhe::texgen::Parameter_kind::splines_parameter: {
            j["default"] = texture_splines_json(parameter.default_splines_points);
            break;
        }
        case erhe::texgen::Parameter_kind::lattice_parameter: {
            j["default"] = texture_lattice_json(parameter.default_lattice_size_x, parameter.default_lattice_size_y, parameter.default_lattice_points);
            break;
        }
        default: {
            break;
        }
    }
    return j;
}

[[nodiscard]] auto texture_node_type_json(const Texture_node_type& type) -> json
{
    const erhe::texgen::Node_descriptor& descriptor = *type.descriptor;
    json inputs = json::array();
    for (const erhe::texgen::Input_descriptor& input : descriptor.inputs) {
        inputs.push_back({
            {"name",     input.name},
            {"type",     erhe::texgen::value_type_name(input.type)},
            {"function", input.function},
            {"default",  input.default_expression}
        });
    }
    json outputs = json::array();
    for (const erhe::texgen::Output_descriptor& output : descriptor.outputs) {
        outputs.push_back({{"type", erhe::texgen::value_type_name(output.type)}});
    }
    json parameters = json::array();
    for (const erhe::texgen::Parameter_descriptor& parameter : descriptor.parameters) {
        parameters.push_back(texture_parameter_json(parameter));
    }
    json result{
        {"type",       descriptor.name},
        {"label",      descriptor.label},
        {"category",   descriptor.category},
        {"stem",       std::string{type.stem}},
        {"palette",    (type.visibility == Palette_visibility::visible) ? "visible" : "hidden"},
        {"descriptor", true},
        {"seeded",     descriptor.uses_seed()},
        {"inputs",     inputs},
        {"outputs",    outputs},
        {"parameters", parameters}
    };
    // A generic type: its pins and parameters above are those of arity 1.
    if (const Texture_node_generic_info* generic_info = get_texture_node_generic_info(descriptor.name); generic_info != nullptr) {
        result["max_arity"] = generic_info->get_max_arity();
    }
    return result;
}

// A node without a descriptor (output, material_output, buffer): pins from an instance.
[[nodiscard]] auto bespoke_texture_node_type_json(Texture_graph_node& node, const std::string& label, const std::string& category) -> json
{
    json inputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_input_pins()) {
        inputs.push_back({
            {"name",     std::string{pin.get_name()}},
            {"type",     texture_pin_value_type_name(pin.get_key())},
            {"function", false}
        });
    }
    json outputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_output_pins()) {
        outputs.push_back({{"type", texture_pin_value_type_name(pin.get_key())}});
    }
    json defaults = json::object();
    node.write_parameters(defaults);
    json parameters = json::array();
    for (const auto& [name, value] : defaults.items()) {
        parameters.push_back({{"name", name}, {"default", value}});
    }
    return json{
        {"type",       node.get_factory_type_name()},
        {"label",      label},
        {"category",   category},
        {"stem",       ""},
        {"palette",    "visible"},
        {"descriptor", false},
        {"seeded",     false},
        {"inputs",     inputs},
        {"outputs",    outputs},
        {"parameters", parameters}
    };
}

// A library group (doc/editor/texture_graph.md "Library groups"): pins and exposed parameters from an instance.
[[nodiscard]] auto library_group_type_json(const Texture_group_node& node, const Texture_group_library_entry& entry) -> json
{
    // An unlinked group input reads as the default expressions of the inner inputs it feeds.
    const std::vector<Texture_group_input_node*>& input_nodes = node.get_input_nodes();
    json inputs = json::array();
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& input_pins = node.get_input_pins();
    for (std::size_t i = 0, end = input_pins.size(); i < end; ++i) {
        std::string default_expression;
        if ((i < input_nodes.size()) && !input_nodes[i]->get_output_pins().empty()) {
            for (const erhe::graph::Link* link : input_nodes[i]->get_output_pins().front().get_links()) {
                const Texture_graph_node* consumer = dynamic_cast<const Texture_graph_node*>(link->get_sink()->get_owner_node());
                const erhe::texgen::Node_descriptor* descriptor = (consumer != nullptr) ? consumer->descriptor() : nullptr;
                const std::size_t slot = link->get_sink()->get_slot();
                if ((descriptor != nullptr) && (slot < descriptor->inputs.size())) {
                    const std::string& expression = descriptor->inputs[slot].default_expression;
                    if (default_expression.find(expression) == std::string::npos) {
                        default_expression += default_expression.empty() ? expression : (" " + expression);
                    }
                }
            }
        }
        inputs.push_back({
            {"name",     std::string{input_pins[i].get_name()}},
            {"type",     texture_pin_value_type_name(input_pins[i].get_key())},
            {"function", false},
            {"default",  default_expression}
        });
    }
    json outputs = json::array();
    for (const erhe::graph::Pin& pin : node.get_output_pins()) {
        outputs.push_back({{"type", texture_pin_value_type_name(pin.get_key())}});
    }
    json parameters = json::array();
    for (const Texture_group_parameter& parameter : node.get_parameters()) {
        json j;
        if (parameter.kind == Texture_group_parameter_kind::configuration) {
            j = json{{"kind", "enum"}, {"enum_labels", parameter.configuration_labels}};
        } else if (parameter.statement.is_object()) {
            j = parameter.statement;
            j.erase("default");
        } else if (parameter.widget.has_value()) {
            j = texture_parameter_json(parameter.widget.value());
        } else {
            j = json{{"kind", parameter.value.is_boolean() ? "bool" : "other"}};
        }
        j["name"]    = parameter.name;
        j["label"]   = parameter.label;
        j["default"] = parameter.value; // the asset's value, not the inner node's default
        parameters.push_back(j);
    }
    return json{
        {"type",       entry.name},
        {"label",      entry.label},
        {"category",   entry.category},
        {"stem",       entry.stem},
        {"palette",    (entry.visibility == Palette_visibility::visible) ? "visible" : "hidden"},
        {"descriptor", false},
        {"library",    true},
        {"state",      (node.get_state() == Texture_group_state::loaded) ? "loaded" : "failed"},
        {"error",      node.get_error()},
        {"seeded",     false},
        {"inputs",     inputs},
        {"outputs",    outputs},
        {"parameters", parameters}
    };
}

[[nodiscard]] auto parse_texture_export_size(const json& args, int& width, int& height) -> std::string
{
    constexpr int c_max_size = 4096;
    if (args.contains("size")) {
        return "'size' was replaced by 'width' and 'height'";
    }
    if (!args.contains("width") || !args.contains("height")) {
        return "'width' and 'height' are required";
    }
    const std::string width_error = read_integer(args, "width", 1, c_max_size, width);
    return width_error.empty() ? read_integer(args, "height", 1, c_max_size, height) : width_error;
}

} // anonymous namespace

auto Mcp_server::query_texture_graph_list_node_types(const json& args) -> std::string
{
    static_cast<void>(args);
    json types = json::array();
    for (const Texture_node_type& type : all_texture_node_types()) {
        types.push_back(texture_node_type_json(type));
    }
    // The descriptor-less nodes, as the window's palette lists them.
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window != nullptr) {
        for (const Graph_editor_window_base::Palette_category& category : window->get_palette_categories()) {
            for (const Graph_editor_window_base::Palette_entry& entry : category.entries) {
                if (get_texture_node_descriptor(entry.type_name) != nullptr) {
                    continue;
                }
                if (const Texture_group_library_entry* library_entry = find_texture_group_library_entry(entry.type_name); library_entry != nullptr) {
                    const std::shared_ptr<Texture_graph_node> node = make_texture_graph_node(m_context, entry.type_name);
                    const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node.get());
                    if (group != nullptr) {
                        types.push_back(library_group_type_json(*group, *library_entry));
                    }
                    continue;
                }
                if (entry.type_name == texture_iterate_palette_type) {
                    // The entry creates a zone of two nodes; both are node types.
                    for (const std::string_view zone_type : {texture_iterate_begin_type, texture_iterate_end_type}) {
                        const std::shared_ptr<Texture_graph_node> node = make_texture_graph_node(m_context, std::string{zone_type});
                        types.push_back(bespoke_texture_node_type_json(*node, node->get_name(), category.name));
                    }
                    continue;
                }
                const std::shared_ptr<Texture_graph_node> node = make_texture_graph_node(m_context, entry.type_name);
                if (!node) {
                    continue;
                }
                types.push_back(bespoke_texture_node_type_json(*node, entry.label, category.name));
            }
        }
        // The hidden library groups, which the palette leaves out.
        for (const Texture_group_library_entry& library_entry : texture_group_library_entries()) {
            if (library_entry.visibility != Palette_visibility::hidden) {
                continue;
            }
            const std::shared_ptr<Texture_graph_node> node = make_texture_graph_node(m_context, library_entry.name);
            const Texture_group_node* group = dynamic_cast<const Texture_group_node*>(node.get());
            if (group != nullptr) {
                types.push_back(library_group_type_json(*group, library_entry));
            }
        }
    }
    json self_check_failures = json::array();
    for (const std::string& failure : check_texture_node_descriptors()) {
        self_check_failures.push_back(failure);
    }
    json result;
    result["types"]               = types;
    result["self_check_failures"] = self_check_failures;
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_export_png(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    if (m_context.graphics_device == nullptr) {
        return make_error_content("Graphics device not available");
    }
    const std::size_t node_id     = get_integer(args, "node_id",     std::size_t{0});
    const std::size_t output_slot = get_integer(args, "output_slot", std::size_t{0});
    int width  = 0;
    int height = 0;
    if (const std::string error = parse_texture_export_size(args, width, height); !error.empty()) {
        return make_error_content("texture_graph_export_png: " + error);
    }
    const std::string path        = args.value("path", "");
    if (path.empty()) {
        return make_error_content("Missing 'path'");
    }
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }

    // Compose the node's output subtree into a fragment shader (pure string
    // logic - see decision 1). A sink node (Output) with no descriptor composes
    // its connected input's source instead.
    const Texture_compose_dag dag = build_texture_export_dag(*node, output_slot);
    if (!dag.ok || (dag.sink == nullptr)) {
        return make_error_content("Node has no composable output (unconnected sink or no descriptor)");
    }
    const erhe::texgen::Composer    composer{texture_graph_compose_options(dag)};
    const erhe::texgen::Shader_code shader_code = composer.compose(*dag.sink, dag.sink_output_index);
    const std::string               fragment    = composer.assemble_fragment(shader_code);
    if (fragment.find("(error:") != std::string::npos) {
        return make_error_content("Composition failed (cycle / depth / error marker)");
    }

    Texture_renderer* renderer = m_context.texture_graph_baker->get_renderer();
    if (renderer == nullptr) {
        return make_error_content("Texture renderer not available");
    }
    // A sampled texture that waits for a program or a render is a previous image: answer once it renders.
    if (texture_dag_samples_pending_texture(dag)) {
        m_context.texture_graph_baker->hold_for_readback(*node);
        if ((renderer->get_pending_program_count() != 0) || (m_context.texture_graph_baker->get_iteration_run_count() != 0)) {
            mark_current_request_progress(); // a compile running or an iteration run continuing is progress
        }
        m_defer_current_request = true;
        return {};
    }

    // The sampled targets rendered in a frame whose render phase may still be in flight (frame pipelining).
    if (m_context.join_render_phase) {
        m_context.join_render_phase();
    }
    // Current, yet without an image: the sampled node's own render failed.
    if (const std::string sampled_error = describe_missing_sampled_texture(dag); !sampled_error.empty()) {
        return make_error_content("Sampled texture failed: " + sampled_error);
    }
    std::vector<Texture_sample_binding> sampler_bindings;
    make_texture_sample_bindings(dag, sampler_bindings); // the buffers' rendered textures, as the editor binds them
    std::vector<std::uint8_t> pixels;
    if (!renderer->render_and_read(width, height, fragment, shader_code.get_uniforms(), pixels, shader_code.get_samplers(), sampler_bindings)) {
        const std::string compile_error = renderer->get_compile_error(fragment, shader_code.get_uniforms(), shader_code.get_samplers());
        if (!compile_error.empty()) {
            return make_error_content("Shader compile failed: " + compile_error);
        }
        return make_error_content("Render / readback failed");
    }

    std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
    const int                  row_stride = width * 4;
    std::span<const std::byte> data{reinterpret_cast<const std::byte*>(pixels.data()), pixels.size()};
    if (!writer->write_png(std::filesystem::path{path}, width, height, row_stride, Texture_renderer::color_format(), data)) {
        return make_error_content("Failed to write PNG '" + path + "' (image writer backend may be disabled)");
    }

    json result{
        {"path",   path},
        {"width",  width},
        {"height", height}
    };
    if (const std::string glsl_path = args.value("glsl_path", ""); !glsl_path.empty()) {
        // The fragment as compiled, preceded by the uniform values it is rendered with (hexfloat, bit exact).
        std::string text = "// texture_graph_export_png: uniforms\n";
        for (const erhe::texgen::Uniform& uniform : shader_code.get_uniforms()) {
            if (uniform.kind == erhe::texgen::Uniform_kind::vec4_array_uniform) {
                text += fmt::format("// {} = vec4[{}]\n", uniform.name, uniform.array_value.size());
                for (const std::array<float, 4>& v : uniform.array_value) {
                    text += fmt::format("//   ({:a}, {:a}, {:a}, {:a}) = ({}, {}, {}, {})\n", v[0], v[1], v[2], v[3], v[0], v[1], v[2], v[3]);
                }
            } else {
                const std::array<float, 4>& v = uniform.value;
                text += fmt::format("// {} = ({:a}, {:a}, {:a}, {:a}) = ({}, {}, {}, {})\n", uniform.name, v[0], v[1], v[2], v[3], v[0], v[1], v[2], v[3]);
            }
        }
        text += fragment;
        if (!erhe::file::write_file_via_temp(std::filesystem::path{glsl_path}, text)) {
            return make_error_content("Failed to write GLSL '" + glsl_path + "'");
        }
        result["glsl_path"] = glsl_path;
    }
    if (args.value("count_nonfinite", false)) {
        // The unorm target clamps NaN / Inf away, so a second render writes the float values. They are
        // tested here: a shader compiler may assume finite values and remove the test (NVIDIA does).
        constexpr std::size_t     channel_count = 4;
        std::vector<std::uint8_t> value_bytes;
        if (!renderer->render_and_read(
            width, height, fragment, shader_code.get_uniforms(), value_bytes, shader_code.get_samplers(), sampler_bindings, Texture_target_format::float32
        )) {
            return make_error_content("Render / readback of the float values failed");
        }
        std::vector<float> values(value_bytes.size() / sizeof(float));
        std::memcpy(values.data(), value_bytes.data(), value_bytes.size());
        std::size_t nonfinite_texels = 0;
        for (std::size_t i = 0, end = values.size(); i < end; i += channel_count) {
            const std::span<const float> texel{values.data() + i, channel_count};
            if (!std::all_of(texel.begin(), texel.end(), [](const float value) { return std::isfinite(value); })) {
                ++nonfinite_texels;
            }
        }
        result["nonfinite_texels"] = nonfinite_texels;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_bake_profile(const json& args) -> std::string
{
    const std::string action = args.value("action", std::string{});
    if (action == "start") {
        bake_profile::start();
        return make_json_content(json{{"recording", true}}).dump();
    }
    if (action == "stop") {
        bake_profile::stop();
        return make_json_content(bake_profile::to_json()).dump();
    }
    return make_error_content("action is 'start' or 'stop'");
}

auto Mcp_server::query_texture_graph_memory(const json& args) -> std::string
{
    if (m_context.texture_graph_baker == nullptr) {
        return make_error_content("Texture graph baker not available");
    }
    std::vector<Texture_graph_memory> entries;
    m_context.texture_graph_baker->get_memory(entries);
    const bool  with_bake_keys     = args.value("bake_keys", false);
    json        graphs             = json::array();
    std::size_t final_bytes        = 0;
    std::size_t intermediate_bytes = 0;
    for (const Texture_graph_memory& entry : entries) {
        const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(entry.graph_texture.get());
        const std::optional<Block_family> family     = m_context.texture_graph_baker->get_block_family(*entry.graph_texture);
        json graph{
            {"graph_texture",      entry.graph_texture->get_name()},
            {"graph_texture_id",   entry.graph_texture->get_id()},
            {"scene",              scene_root ? scene_root->get_name() : std::string{}},
            {"shown",              entry.residency == Graph_residency::shown},
            {"bake_pending",       entry.bake_pending},
            {"compressed",         entry.compressed},
            {"block_family",       family.has_value() ? json(c_str(family.value())) : json(nullptr)}, // of compressed bakes
            {"bake_encoder",       std::string{to_string(entry.graph_texture->get_bake_encoder())}}, // the choice
            {"final_count",        entry.final_count},
            {"final_bytes",        entry.final_bytes},
            {"intermediate_count", entry.intermediate_count},
            {"intermediate_bytes", entry.intermediate_bytes}
        };
        json previews = json::array();
        for (const std::shared_ptr<Texture_graph_node>& node : entry.graph_texture->nodes()) {
            const bool is_drawn = (entry.residency == Graph_residency::shown) && (node->get_preview_draw().display_size > 0.0f);
            if (is_drawn && node->uses_display_scaled_preview()) {
                previews.push_back(preview_json(*node));
            }
        }
        graph["previews"] = std::move(previews);
        if (with_bake_keys) {
            entry.graph_texture->graph().evaluate_if_dirty();
            json                   bake_keys = json::array();
            std::vector<Node_bake> bakes;
            for (const std::shared_ptr<Texture_graph_node>& node : entry.graph_texture->nodes()) {
                bakes.clear();
                node->collect_bakes(bakes);
                for (const Node_bake& bake : bakes) {
                    const Bake_key& key = bake.key;
                    bake_keys.push_back({
                        {"node_id", node->get_id()},
                        {"channel", key.channel},
                        {"size",    key.size},
                        {"format",  erhe::dataformat::c_str(to_dataformat(key.format))},
                        {"key",     key.key.has_value() ? json(key.key.value().to_hex()) : json(nullptr)}
                    });
                }
            }
            graph["bake_keys"] = std::move(bake_keys);
        }
        graphs.push_back(std::move(graph));
        final_bytes        += entry.final_bytes;
        intermediate_bytes += entry.intermediate_bytes;
    }
    const Sampled_block_families& sampled = m_context.texture_graph_baker->get_sampled_block_families();
    json sampled_families = json::array();
    if (sampled.bc) {
        sampled_families.push_back(c_str(Block_family::bc));
    }
    if (sampled.astc_4x4) {
        sampled_families.push_back(c_str(Block_family::astc_4x4));
    }
    const Texture_renderer* const renderer = m_context.texture_graph_baker->get_renderer();
    return make_json_content({
        {"graphs",             graphs},
        {"program_count",          (renderer != nullptr) ? renderer->get_program_count() : 0},
        {"prepared_program_count", (renderer != nullptr) ? renderer->get_prepared_program_count() : 0}, // their SPIR-V is a prepared asset's
        {"sampled_block_families", sampled_families},
        {"gpu_block_encoder",  m_context.texture_graph_baker->has_gpu_block_encoder()},
        {"final_bytes",        final_bytes},
        {"intermediate_bytes", intermediate_bytes},
        {"preview_pool",       preview_pool_json(*m_context.preview_texture_pool)},
        {"render_count",       (renderer != nullptr) ? renderer->get_render_count() : 0},
        {"peak_released_intermediate_bytes", m_context.texture_graph_baker->get_peak_released_bytes()}
    }).dump();
}

auto Mcp_server::action_compress_graph_texture(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::string name       = args.value("graph_texture", "");
    const std::string scene_name = args.value("scene_name", "");
    if (name.empty()) {
        return make_error_content("Missing 'graph_texture'");
    }
    const std::shared_ptr<Graph_texture> graph_texture = find_content_library_asset<Graph_texture>(m_context, scene_name, name);
    if (!graph_texture) {
        return make_error_content("Graph texture not found: " + name);
    }
    // The dispatch runs before this frame's bakes, so every bake it reads was submitted with an earlier frame.
    Bake_compression_report report{};
    m_context.texture_graph_baker->compress_graph_texture(*graph_texture, report);
    if (!report.error.empty()) {
        // Every bound slot refused: the reasons are what the caller needs.
        std::string message = "compress_graph_texture: " + report.error;
        for (const Refused_bake& bake : report.refused) {
            message += fmt::format("; refused {} ({}): {}", c_str(bake.slot), bake.texture_name, bake.reason);
        }
        return make_error_content(message);
    }
    json compressed = json::array();
    for (const Compressed_bake& bake : report.compressed) {
        compressed.push_back({
            {"slot",    c_str(bake.slot)},
            {"format",  erhe::dataformat::c_str(bake.format)},
            {"texture", bake.texture_name}
        });
    }
    json refused = json::array();
    for (const Refused_bake& bake : report.refused) {
        refused.push_back({
            {"slot",    c_str(bake.slot)},
            {"texture", bake.texture_name},
            {"reason",  bake.reason}
        });
    }
    return make_json_content({
        {"graph_texture", name},
        {"family",        c_str(report.family)},
        {"encoder",       std::string{to_string(graph_texture->get_bake_encoder())}}, // the choice
        {"compressed",    compressed},
        {"refused",       refused}
    }).dump();
}

auto Mcp_server::action_texture_graph_export_material(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    if (m_context.graphics_device == nullptr) {
        return make_error_content("Graphics device not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    int width  = 0;
    int height = 0;
    if (const std::string error = parse_texture_export_size(args, width, height); !error.empty()) {
        return make_error_content("texture_graph_export_material: " + error);
    }
    const std::string dir     = args.value("dir", "");
    if (dir.empty()) {
        return make_error_content("Missing 'dir'");
    }
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    Texture_material_output_node* material_node = dynamic_cast<Texture_material_output_node*>(node);
    if (material_node == nullptr) {
        return make_error_content("Node is not a Material Output node");
    }

    const std::vector<Material_channel_export> exports = material_node->build_channel_exports();
    if (exports.empty()) {
        return make_error_content("Material Output node has no connected channels to export");
    }

    Texture_renderer* renderer = m_context.texture_graph_baker->get_renderer();
    if (renderer == nullptr) {
        return make_error_content("Texture renderer not available");
    }
    // As texture_graph_export_png: a channel sampling a texture that waits for a program or a render answers once it renders.
    const bool sampled_texture_pending = std::any_of(
        exports.begin(), exports.end(),
        [](const Material_channel_export& channel) -> bool { return channel.sampled_texture_pending; }
    );
    if (sampled_texture_pending) {
        m_context.texture_graph_baker->hold_for_readback(*node);
        if ((renderer->get_pending_program_count() != 0) || (m_context.texture_graph_baker->get_iteration_run_count() != 0)) {
            mark_current_request_progress(); // a compile running or an iteration run continuing is progress
        }
        m_defer_current_request = true;
        return {};
    }

    // As texture_graph_export_png: the sampled targets' render phase may still be in flight.
    if (m_context.join_render_phase) {
        m_context.join_render_phase();
    }

    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{dir}, ec);

    const std::string base_name = material_node->get_base_name();
    json written = json::array();
    // Current, yet without an image: the sampled node's own render failed.
    for (const Material_channel_export& channel : exports) {
        if (!channel.sampled_texture_error.empty()) {
            return make_error_content("Sampled texture failed for channel '" + channel.suffix + "': " + channel.sampled_texture_error);
        }
    }
    for (const Material_channel_export& channel : exports) {
        std::vector<std::uint8_t> pixels;
        if (!renderer->render_and_read(width, height, channel.fragment, channel.uniforms, pixels, channel.sampler_decls, channel.sampler_bindings)) {
            const std::string compile_error = renderer->get_compile_error(channel.fragment, channel.uniforms, channel.sampler_decls);
            if (!compile_error.empty()) {
                return make_error_content("Shader compile failed for channel '" + channel.suffix + "': " + compile_error);
            }
            return make_error_content("Render / readback failed for channel '" + channel.suffix + "'");
        }
        const std::filesystem::path path = std::filesystem::path{dir} / (base_name + "_" + channel.suffix + ".png");
        std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
        const int                  row_stride = width * 4;
        std::span<const std::byte> data{reinterpret_cast<const std::byte*>(pixels.data()), pixels.size()};
        if (!writer->write_png(path, width, height, row_stride, Texture_renderer::color_format(), data)) {
            return make_error_content("Failed to write PNG '" + path.string() + "'");
        }
        written.push_back(path.string());
    }

    json result{
        {"files",  written},
        {"width",  width},
        {"height", height}
    };
    // D10: the attribution travels beside the exported images.
    const std::shared_ptr<Graph_texture>& graph_texture = window->get_current_graph_texture();
    if (graph_texture && !graph_texture->get_attribution().is_empty()) {
        const Graph_attribution& attribution = graph_texture->get_attribution();
        const std::filesystem::path path = std::filesystem::path{dir} / (base_name + "_attribution.txt");
        const std::string text = fmt::format(
            "Name: {}\nAuthor: {}\nLicense: {}\nURL: {}\n",
            attribution.name, attribution.author, attribution.license, attribution.url
        );
        if (!erhe::file::write_file_via_temp(path, text)) {
            return make_error_content("Failed to write '" + path.string() + "'");
        }
        result["attribution_file"] = path.string();
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_texture_graph_select_nodes(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    std::vector<std::size_t> node_ids;
    if (args.contains("node_ids") && args["node_ids"].is_array()) {
        for (const json& value : args["node_ids"]) {
            if (!value.is_number()) {
                return make_error_content("'node_ids' entries must be node ids (integers)");
            }
            const std::size_t node_id = to_integer<std::size_t>(value, "node_ids");
            if (find_texture_graph_node(window->get_nodes(), node_id) == nullptr) {
                return make_error_content("Node not found: " + std::to_string(node_id));
            }
            node_ids.push_back(node_id);
        }
    }
    window->select_canvas_nodes(node_ids);
    // Make the result observable in a screenshot: the canvas showing the
    // selection (focus raises the window's tab when it is docked behind
    // another) and the Node Properties window showing the selected nodes.
    window->request_window_focus();
    if (m_context.node_properties_window != nullptr) {
        m_context.node_properties_window->show_window();
    }
    json result;
    result["selected_count"] = node_ids.size();
    return make_json_content(result).dump();
}

// The Delete key of a graph editor, with the graph named instead of focused: every window showing the graph
// deletes its own canvas selection.
auto Mcp_server::action_delete_selected_graph_items(const json& args) -> std::string
{
    const std::string graph_mesh_name    = args.value("graph_mesh", "");
    const std::string graph_texture_name = args.value("graph_texture", "");
    const std::string scene_name         = args.value("scene_name", "");
    if (graph_mesh_name.empty() == graph_texture_name.empty()) {
        return make_error_content("delete_selected_graph_items needs exactly one of graph_mesh / graph_texture");
    }
    erhe::graph::Graph*                    graph = nullptr;
    std::vector<Graph_editor_window_base*> windows;
    if (!graph_mesh_name.empty()) {
        const std::shared_ptr<Graph_mesh> graph_mesh = find_content_library_asset<Graph_mesh>(m_context, scene_name, graph_mesh_name);
        if (!graph_mesh) {
            return make_error_content("Graph mesh not found: " + graph_mesh_name);
        }
        // The level the windows of the graph show: that of the first one when they show several.
        const auto add_window = [&graph, &windows, &graph_mesh](Geometry_graph_window* const window) {
            if ((window != nullptr) && (window->get_current_graph_mesh() == graph_mesh)) {
                graph = (graph == nullptr) ? &window->get_level()->graph() : graph;
                windows.push_back(window);
            }
        };
        add_window(m_context.geometry_graph_window);
        if (m_context.editor_windows != nullptr) {
            for (const std::shared_ptr<Geometry_graph_window>& window : m_context.editor_windows->get_extra_geometry_graph_windows()) {
                add_window(window.get());
            }
        }
        if (graph == nullptr) {
            return make_error_content("No graph editor window shows this graph; target one first (set_geometry_graph_target / set_texture_graph_target)");
        }
    } else {
        const std::shared_ptr<Graph_texture> graph_texture = find_content_library_asset<Graph_texture>(m_context, scene_name, graph_texture_name);
        if (!graph_texture) {
            return make_error_content("Graph texture not found: " + graph_texture_name);
        }
        graph = &graph_texture->graph();
        windows.push_back(m_context.texture_graph_window);
        if (m_context.editor_windows != nullptr) {
            for (const std::shared_ptr<Texture_graph_window>& window : m_context.editor_windows->get_extra_texture_graph_windows()) {
                windows.push_back(window.get());
            }
        }
    }
    const std::size_t node_count_before = graph->get_nodes().size();
    const std::size_t link_count_before = graph->get_links().size();
    std::size_t showing_window_count = 0;
    bool        deleted              = false;
    for (Graph_editor_window_base* window : windows) {
        if ((window == nullptr) || (window->get_current_graph() != graph)) {
            continue;
        }
        ++showing_window_count;
        if (window->delete_selected_items()) {
            deleted = true;
        }
    }
    if (showing_window_count == 0) {
        return make_error_content("No graph editor window shows this graph; target one first (set_geometry_graph_target / set_texture_graph_target)");
    }
    json result;
    result["deleted"]       = deleted;
    result["nodes_removed"] = node_count_before - graph->get_nodes().size();
    result["links_removed"] = link_count_before - graph->get_links().size();
    return make_json_content(result).dump();
}

namespace {

// The *_graph_clipboard tools: find_node maps a node id to a node of the window's graph, or null.
template <typename Window, typename FindNodeFn>
[[nodiscard]] auto apply_graph_clipboard(Window& window, const json& args, const std::string_view tool, const FindNodeFn& find_node) -> std::string
{
    const std::string action = args.value("action", "");
    if (action == "copy") {
        std::vector<std::shared_ptr<Graph_editor_node>> nodes;
        if (args.contains("node_ids") && args["node_ids"].is_array()) {
            for (const json& value : args["node_ids"]) {
                if (!value.is_number_integer()) {
                    return make_error_content(fmt::format("{}: 'node_ids' entries must be node ids (integers); nothing was copied", tool));
                }
                Graph_editor_node* const node = find_node(to_integer<std::size_t>(value, "node_ids"));
                if (node == nullptr) {
                    return make_error_content(fmt::format("{}: node not found: {}; nothing was copied", tool, value.get<std::size_t>()));
                }
                nodes.push_back(std::dynamic_pointer_cast<Graph_editor_node>(node->node_from_this()));
            }
        }
        if (nodes.empty()) {
            return make_error_content(fmt::format("{}: copy needs 'node_ids'; nothing was copied", tool));
        }
        window.copy_nodes_to_clipboard(nodes);
        json result;
        result["copied_count"] = nodes.size();
        return make_json_content(result).dump();
    }
    if (action == "paste") {
        ImVec2 position{0.0f, 0.0f};
        if (args.contains("position") && args["position"].is_array() && (args["position"].size() == 2) &&
            args["position"][0].is_number() && args["position"][1].is_number())
        {
            position = ImVec2{args["position"][0].get<float>(), args["position"][1].get<float>()};
        }
        const std::vector<std::size_t> pasted = window.paste_clipboard_nodes(position);
        if (pasted.empty()) {
            return make_error_content(
                fmt::format("{}: nothing was pasted (no target graph, no content of this graph kind on the clipboard, or the paste was refused; see the log)", tool)
            );
        }
        json result;
        result["node_ids"] = pasted;
        return make_json_content(result).dump();
    }
    return make_error_content(fmt::format("{}: 'action' must be copy or paste", tool));
}

} // anonymous namespace

auto Mcp_server::action_texture_graph_clipboard(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    return apply_graph_clipboard(*window, args, "texture_graph_clipboard", [window](const std::size_t id) -> Graph_editor_node* {
        return find_texture_graph_node(window->get_nodes(), id);
    });
}

auto Mcp_server::action_geometry_graph_clipboard(const json& args) -> std::string
{
    Geometry_graph_window* window = m_context.geometry_graph_window;
    if (window == nullptr) {
        return make_error_content("Geometry graph window not available");
    }
    return apply_graph_clipboard(*window, args, "geometry_graph_clipboard", [window](const std::size_t id) -> Graph_editor_node* {
        return find_geometry_graph_node(window->get_nodes(), id);
    });
}

namespace {

// The window, showing the schematic of the scene args name; else null with the error.
[[nodiscard]] auto find_schematic_window(App_context& context, const json& args, std::string& out_error) -> Schematic_window*
{
    const Scene_schematic* const schematic = Schematic_tools::find_window(context, args, out_error);
    if (schematic == nullptr) {
        return nullptr;
    }
    if (context.schematic_window->get_schematic().get() != schematic) {
        out_error = "The Schematic window does not show this scene (open_schematic_window, then let a frame pass)";
        return nullptr;
    }
    return context.schematic_window;
}

} // anonymous namespace

auto Mcp_server::action_open_schematic_window(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (scene_root->get_name() != scene_name) {
            continue;
        }
        if (!args.contains("scene_node_id")) {
            m_context.schematic_window->open(scene_root);
            return make_json_content({{"opened", true}}).dump();
        }
        const std::size_t                        id   = get_integer(args, "scene_node_id", std::size_t{0});
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(find_item_in_scene_by_id(*scene_root, id));
        if (!node) {
            return make_error_content("Scene node not found: " + std::to_string(id));
        }
        const bool was_shown = node->get_value(Schematic::shown_property);
        if (const std::optional<std::string> refusal = read_only_part_refusal(*node); !was_shown && refusal.has_value()) {
            return make_error_content(refusal.value());
        }
        m_context.schematic_window->show_node(node);
        if (!node->get_value(Schematic::shown_property)) {
            return make_error_content(m_context.operation_stack->get_execute_now_refusal());
        }
        return make_json_content({{"opened", true}, {"made_shown", !was_shown}}).dump();
    }
    return make_error_content("Scene not found: " + scene_name);
}

auto Mcp_server::action_schematic_select_nodes(const json& args) -> std::string
{
    std::string error;
    Schematic_window* const window = find_schematic_window(m_context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    std::vector<std::size_t> node_ids;
    for (const json& value : args.value("node_ids", json::array())) {
        if (!value.is_number_integer() || !window->find_graph_editor_node(to_integer<std::size_t>(value, "node_ids"))) {
            return make_error_content("Node not found: " + value.dump());
        }
        node_ids.push_back(to_integer<std::size_t>(value, "node_ids"));
    }
    window->select_nodes(node_ids);
    return make_json_content({{"selected_count", node_ids.size()}}).dump();
}

auto Mcp_server::action_schematic_set_view(const json& args) -> std::string
{
    std::string error;
    Schematic_window* const window = find_schematic_window(m_context, args, error);
    const float             zoom   = args.value("zoom", 1.0f);
    if ((window == nullptr) || !(zoom > 0.0f)) {
        return make_error_content((window == nullptr) ? error : std::string{"'zoom' must be > 0"});
    }
    window->set_node_editor_zoom(zoom);
    return set_pin_kinds(*window, args, json{{"zoom", zoom}});
}

auto Mcp_server::action_schematic_delete_selected(const json& args) -> std::string
{
    std::string error;
    Schematic_window* const window = find_schematic_window(m_context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    return make_json_content({{"deleted", window->delete_selected_items()}}).dump();
}

auto Mcp_server::action_schematic_clipboard(const json& args) -> std::string
{
    std::string error;
    Schematic_window* const window = find_schematic_window(m_context, args, error);
    if (window == nullptr) {
        return make_error_content(error);
    }
    const std::string action = args.value("action", "");
    if ((action == "cut") || (action == "duplicate") || (action == "copy_selected")) {
        const bool done = (action == "cut") ? window->cut_selected_items() : (action == "duplicate") ? window->duplicate_selected_items() : window->copy_selected_items();
        return make_json_content({{"done", done}}).dump();
    }
    if (action != "paste") {
        return make_error_content("schematic_clipboard: 'action' must be copy_selected, cut, duplicate or paste");
    }
    return apply_graph_clipboard(*window, args, "schematic_clipboard", [window](const std::size_t id) -> Graph_editor_node* { return window->find_graph_editor_node(id).get(); });
}

auto Mcp_server::action_texture_graph_set_node_layout(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
    Texture_graph_node* node = find_texture_graph_node(window->get_nodes(), node_id);
    if (node == nullptr) {
        return make_error_content("Node not found");
    }
    return apply_node_layout(m_context, *window, *node, args);
}

auto Mcp_server::action_texture_graph_group_asset(const json& args) -> std::string
{
    Texture_graph_window* window = m_context.texture_graph_window;
    if (window == nullptr) {
        return make_error_content("Texture graph window not available");
    }
    // The same window functions the toolbar, the parameter panel and the node context menu call.
    const std::string action    = args.value("action", std::string{"status"});
    const std::string path      = args.value("path", std::string{});
    const std::size_t node_id   = get_integer(args, "node_id", std::size_t{0});
    const std::string parameter = args.value("parameter", std::string{});
    const std::string into      = args.value("into", std::string{});
    std::string error;
    if (action == "new") {
        window->new_group_asset();
    } else if (action == "open") {
        error = args.contains("node_id") ? window->open_group_asset_of_node(node_id) : window->open_group_asset(path);
    } else if (action == "save") {
        error = window->save_group_asset(path);
    } else if (action == "save_as") {
        error = path.empty() ? std::string{"save_as needs 'path'"} : window->save_group_asset(path);
    } else if (action == "close") {
        window->close_group_asset();
    } else if (action == "expose") {
        error = window->expose_parameter(node_id, parameter, into);
    } else if (action == "new_configuration_parameter") {
        error = window->new_configuration_parameter();
    } else if (action == "add_configuration_value") {
        error = window->add_configuration_value(node_id, parameter, into, get_integer(args, "configuration", std::size_t{0}));
    } else if (action != "status") {
        error = "unknown action '" + action + "'";
    }
    if (!error.empty()) {
        return make_error_content("texture_graph_group_asset: " + error);
    }

    json result;
    const std::shared_ptr<Texture_group_document>& document = window->get_group_document();
    result["open"] = static_cast<bool>(document);
    if (document) {
        result["path"]       = document->path;
        result["label"]      = document->label;
        result["node_count"] = document->graph->nodes().size();
        if (document->embedded) {
            const std::shared_ptr<Graph_texture> owner = document->owner.lock();
            result["embedded"] = json{{"graph", owner ? owner->get_name() : std::string{}}, {"entry", document->embedded->name}};
        } else {
            result["embedded"] = nullptr;
        }
        json interface_json = json::array();
        for (const std::shared_ptr<Texture_graph_node>& node : document->graph->nodes()) {
            const Texture_group_interface_node* interface_node = dynamic_cast<const Texture_group_interface_node*>(node.get());
            if (interface_node == nullptr) {
                continue;
            }
            interface_json.push_back(json{
                {"node_id",   node->get_id()},
                {"direction", (dynamic_cast<const Texture_group_input_node*>(interface_node) != nullptr) ? "input" : "output"},
                {"name",      interface_node->get_interface_name()},
                {"type",      erhe::texgen::value_type_name(interface_node->get_value_type())},
                {"order",     interface_node->get_order()}
            });
        }
        result["interface"] = std::move(interface_json);
        json parameters_json = json::array();
        for (const Texture_group_document_parameter& entry : document->parameters) {
            json parameter_json{{"name", entry.name}, {"label", entry.label}};
            if (entry.kind == Texture_group_parameter_kind::linked) {
                parameter_json["kind"] = "linked";
                json targets = json::array();
                for (const Texture_group_document_target& target : entry.targets) {
                    json target_json{{"node_id", target.node_id}, {"parameter", target.parameter}};
                    if (target.map != Texture_group_target_map::none) {
                        target_json["map"] = texture_group_target_map_name(target.map);
                    }
                    targets.push_back(std::move(target_json));
                }
                parameter_json["targets"] = std::move(targets);
                if (entry.statement.is_object()) {
                    parameter_json["statement"] = entry.statement;
                }
            } else {
                parameter_json["kind"]    = "configuration";
                parameter_json["default"] = entry.default_index;
                json configurations = json::array();
                for (const Texture_group_document_configuration& configuration : entry.configurations) {
                    json values = json::array();
                    for (const Texture_group_document_value& value : configuration.values) {
                        values.push_back(json{{"node_id", value.node_id}, {"parameter", value.parameter}, {"value", value.value}});
                    }
                    configurations.push_back(json{{"label", configuration.label}, {"values", std::move(values)}});
                }
                parameter_json["configurations"] = std::move(configurations);
            }
            parameters_json.push_back(std::move(parameter_json));
        }
        result["parameters"] = std::move(parameters_json);
    }
    json reloads = json::array();
    for (const Texture_group_reload_result& reload : window->get_last_reload_results()) {
        reloads.push_back(json{{"graph", reload.graph}, {"node_id", reload.node_id}, {"reloaded", reload.error.empty()}, {"error", reload.error}});
    }
    result["reloads"] = std::move(reloads);
    return make_json_content(result).dump();
}

} // namespace editor
