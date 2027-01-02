// Mcp_server mesh component tools (component selection, geometry ops, transform modes).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "prefabs/instance_structure.hpp"
#include "level/kit_layout.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"
#include "geometry_graph/nodes/lattice_node.hpp"
#include "operations/corner_frame_edit.hpp"
#include "parsers/gltf_extensions_names.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/item_placement_mode.hpp"
#include "config/generated/geometry_edit_mode.hpp"
#include "config/generated/mesh_transform_mode.hpp"
#include "config/generated/mesh_vector_elements.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/operations_window.hpp"
#include "operations/separate_operation.hpp"
#include "operations/set_edge_sharpness_operation.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "renderers/id_renderer.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"
#include "tools/channel_paint.hpp"
#include "tools/paint_tool.hpp"
#include "scene/viewport_scene_view.hpp"
#include "config/generated/paint_brush_blend.hpp"
#include "config/generated/paint_brush_channel.hpp"
#include "config/generated/paint_brush_config.hpp"
#include "config/generated/paint_brush_target.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/mesh_frame_gizmo_tool.hpp"
#include "tools/mesh_frame_tip_tool.hpp"
#include "tools/selection_tool.hpp"
#include "transform/handle_enums.hpp"
#include "transform/transform_tool.hpp"
#include "transform/transform_tool_settings.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/lattice_deform.hpp"
#include "erhe_geometry/operation/merge_vertices.hpp"
#include "erhe_geometry/operation/project_texcoords.hpp"
#include "erhe_geometry/operation/split_components.hpp"
#include "erhe_geometry/operation/bridge_loops.hpp"
#include "erhe_geometry/operation/flip_facets.hpp"
#include "erhe_geometry/operation/smooth_vertices.hpp"
#include "erhe_geometry/operation/subdivide_edges.hpp"
#include "erhe_item/item.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string_view>
#include <string>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

namespace {

// Reads a byte range out of a mesh pool buffer. The pools are device-local, so
// the bytes have to come back through a host-visible staging buffer: record one
// buffer-to-buffer copy on the readback thread slot, submit, wait, map. Same
// shape as Texture_renderer::render_and_read, minus the layout
// transitions only a texture needs. No pool usage bit has to be widened for
// this - every Vulkan buffer is created with TRANSFER_SRC (vulkan_buffer.cpp).
//
// This runs on the main thread inside the MCP request tick and wait_idle()
// stalls the device, which is why the caller caps how much it reads. It is a
// debugging surface, not a per-frame one. A self-contained submit + wait
// beside a render phase that may be recording (frame pipelining): it touches
// nothing that phase's open frame writes - the pools are written only by the
// upload command buffers the prepare phases record and the render phases
// submit, so the copy sees the uploads submitted before it, and the queue
// submit is serialized with the render phase's under the device queue mutex.
[[nodiscard]] auto read_gpu_buffer_bytes(
    erhe::graphics::Device&       graphics_device,
    const erhe::graphics::Buffer& source_buffer,
    const std::size_t             byte_offset,
    const std::size_t             byte_count,
    std::vector<uint8_t>&         out_bytes
) -> bool
{
    using namespace erhe::graphics;

    Buffer readback{
        graphics_device,
        Buffer_create_info{
            .capacity_byte_count                    = byte_count,
            .memory_allocation_create_flag_bit_mask = Memory_allocation_create_flag_bit_mask::mapped,
            .usage                                  = Buffer_usage::transfer_dst | Buffer_usage::storage,
            .required_memory_property_bit_mask      = Memory_property_flag_bit_mask::host_read | Memory_property_flag_bit_mask::host_write,
            .preferred_memory_property_bit_mask     = Memory_property_flag_bit_mask::host_coherent | Memory_property_flag_bit_mask::host_persistent,
            .debug_label                            = erhe::utility::Debug_label{"MCP mesh buffer readback"}
        }
    };

    constexpr unsigned int readback_thread_slot = 7;
    Command_buffer& command_buffer = graphics_device.get_command_buffer(readback_thread_slot);
    command_buffer.begin();
    {
        Blit_command_encoder blit = graphics_device.make_blit_command_encoder(command_buffer);
        blit.copy_from_buffer(
            &source_buffer,
            static_cast<std::uintptr_t>(byte_offset),
            &readback,
            0,
            static_cast<std::uintptr_t>(byte_count)
        );
    }
    command_buffer.end();

    Command_buffer* command_buffers[] = { &command_buffer };
    graphics_device.submit_command_buffers(std::span<Command_buffer* const>{command_buffers});
    graphics_device.wait_idle();

    const std::span<std::byte> mapped = readback.map_bytes(0, byte_count);
    if (mapped.size() < byte_count) {
        return false;
    }
    out_bytes.resize(byte_count);
    std::memcpy(out_bytes.data(), mapped.data(), byte_count);
    readback.unmap();
    return true;
}

[[nodiscard]] auto encode_base64(const std::vector<uint8_t>& bytes) -> std::string
{
    static constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    std::size_t i = 0;
    while ((i + 2) < bytes.size()) {
        const uint32_t triple = (uint32_t{bytes[i]} << 16) | (uint32_t{bytes[i + 1]} << 8) | uint32_t{bytes[i + 2]};
        out += alphabet[(triple >> 18) & 0x3fu];
        out += alphabet[(triple >> 12) & 0x3fu];
        out += alphabet[(triple >>  6) & 0x3fu];
        out += alphabet[ triple        & 0x3fu];
        i += 3;
    }
    const std::size_t remainder = bytes.size() - i;
    if (remainder == 1) {
        const uint32_t triple = uint32_t{bytes[i]} << 16;
        out += alphabet[(triple >> 18) & 0x3fu];
        out += alphabet[(triple >> 12) & 0x3fu];
        out += "==";
    } else if (remainder == 2) {
        const uint32_t triple = (uint32_t{bytes[i]} << 16) | (uint32_t{bytes[i + 1]} << 8);
        out += alphabet[(triple >> 18) & 0x3fu];
        out += alphabet[(triple >> 12) & 0x3fu];
        out += alphabet[(triple >>  6) & 0x3fu];
        out += '=';
    }
    return out;
}

[[nodiscard]] auto encode_hex(const std::vector<uint8_t>& bytes) -> std::string
{
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t byte : bytes) {
        out += digits[(byte >> 4) & 0x0fu];
        out += digits[ byte       & 0x0fu];
    }
    return out;
}

[[nodiscard]] auto parse_mesh_variant(const std::string& text, erhe::primitive::Mesh_variant& out_variant) -> bool
{
    if (text == "original") {
        out_variant = erhe::primitive::Mesh_variant::original;
        return true;
    }
    if (text == "optimized") {
        out_variant = erhe::primitive::Mesh_variant::optimized;
        return true;
    }
    return false;
}

[[nodiscard]] auto buffer_range_json(const erhe::primitive::Buffer_range& range) -> json
{
    return json{
        {"pool_id",      range.pool_id},
        {"buffer_id",    range.buffer_id},
        {"byte_offset",  range.byte_offset},
        {"count",        range.count},
        {"element_size", range.element_size},
        {"byte_size",    range.get_byte_size()}
    };
}

[[nodiscard]] auto index_range_json(const erhe::primitive::Index_range& range) -> json
{
    return json{
        {"first_index", range.first_index},
        {"index_count", range.index_count}
    };
}

// Node -> the Buffer_mesh of one build of one primitive. Deliberately uses
// get_renderable_mesh(), not get_resolved_renderable_mesh(): these tools report
// what a named build actually holds, so a silent fallback to the other one
// would defeat the purpose.
// The primitive comes back too: it owns the returned Buffer_mesh, and holding
// it keeps that pointer valid for the rest of the call.
[[nodiscard]] auto resolve_buffer_mesh(
    App_context&                                 context,
    const std::shared_ptr<erhe::scene::Node>&    node,
    const std::size_t                            primitive_index,
    const erhe::primitive::Mesh_variant          variant,
    const std::string&                           variant_name,
    std::shared_ptr<erhe::primitive::Primitive>& out_primitive,
    std::string&                                 out_error
) -> const erhe::primitive::Buffer_mesh*
{
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    if (!mesh) {
        out_error = "Node has no mesh: " + node->get_name();
        return nullptr;
    }
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (primitive_index >= primitives.size()) {
        out_error = "primitive_index out of range (mesh has " + std::to_string(primitives.size()) + ")";
        return nullptr;
    }
    const std::shared_ptr<erhe::primitive::Primitive>& primitive = primitives[primitive_index].primitive;
    if (!primitive) {
        out_error = "Primitive is null at primitive_index " + std::to_string(primitive_index);
        return nullptr;
    }
    const erhe::primitive::Buffer_mesh* buffer_mesh = primitive->get_renderable_mesh(variant);
    if (buffer_mesh == nullptr) {
        out_error = "Primitive has no " + variant_name + " renderable mesh";
        return nullptr;
    }
    // A deferred base variant (load.base_variant on_demand) has no buffers:
    // its build is requested here, the change site of this read.
    if ((variant == erhe::primitive::Mesh_variant::original) && primitive->render_shape && primitive->render_shape->is_base_deferred()) {
        request_deferred_base_build(context, mesh, Deferred_base_build::base_only);
        out_error = "The base variant of this primitive is deferred (load.base_variant on_demand); its build is queued - retry once it has committed";
        return nullptr;
    }
    out_primitive = primitive;
    return buffer_mesh;
}

} // anonymous namespace

auto Mcp_server::action_set_mesh_component_mode(const json& args) -> std::string
{
    if (m_context.mesh_component_selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    const std::string mode_str = args.value("mode", "");
    if (!is_valid_mesh_component_mode(mode_str)) {
        return make_error_content("mode is required (object, vertex, corner, edge, face, bone)");
    }
    const std::string conversion_str = args.value("conversion", "flush");
    Mode_conversion conversion = Mode_conversion::flush;
    if (conversion_str == "expand") {
        conversion = Mode_conversion::expand;
    } else if (conversion_str != "flush") {
        return make_error_content("conversion must be flush or expand: " + conversion_str);
    }
    m_context.mesh_component_selection->set_mode(parse_mesh_component_mode(mode_str, Mesh_component_mode::object), conversion);
    return make_json_content({{"mode", mesh_component_mode_lc(m_context.mesh_component_selection->get_mode())}, {"conversion", conversion_str}}).dump();
}

auto Mcp_server::action_select_mesh_components(const json& args) -> std::string
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("select_mesh_components: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }

    // Only scene content is component-selectable; tool / brush / controller /
    // rendertarget / id meshes are not. This mirrors the interactive pick path
    // (Mesh_component_selection_tool::pick / apply_scan_hits_to_selection) so the
    // selection store only ever holds content meshes.
    if ((mesh->get_flag_bits() & erhe::Item_flags::content) == 0) {
        return make_error_content("Mesh is not scene content (Item_flags::content not set); not component-selectable: " + node->get_name());
    }

    if (args.contains("mode")) {
        const std::string mode_str = args.value("mode", "");
        if (!is_valid_mesh_component_mode(mode_str)) {
            return make_error_content("Invalid mode: " + mode_str + " (object, vertex, corner, edge, face, bone)");
        }
        selection->set_mode(parse_mesh_component_mode(mode_str, Mesh_component_mode::object));
    }

    const bool extend = args.value("extend", false);
    if (!extend) {
        selection->clear_all();
    }

    const GEO::Mesh&   geo_mesh     = geometry->get_mesh();
    const GEO::index_t vertex_count = geo_mesh.vertices.nb();
    const GEO::index_t facet_count  = geo_mesh.facets.nb();

    Mesh_component_entry& entry = selection->find_or_create_entry(mesh, primitive_index, geometry);

    if (args.contains("vertices") && args["vertices"].is_array()) {
        for (const auto& v : args["vertices"]) {
            const GEO::index_t vertex = to_integer<GEO::index_t>(v, "vertices");
            if (vertex >= vertex_count) {
                return make_error_content("Vertex index out of range: " + std::to_string(vertex) + " >= " + std::to_string(vertex_count));
            }
            entry.add_vertex(vertex);
        }
    }
    if (args.contains("edges") && args["edges"].is_array()) {
        for (const auto& e : args["edges"]) {
            if (!e.is_array() || (e.size() != 2)) {
                return make_error_content("Each edge must be a [v0, v1] vertex-index pair");
            }
            const GEO::index_t v0 = to_integer<GEO::index_t>(e[0], "edges");
            const GEO::index_t v1 = to_integer<GEO::index_t>(e[1], "edges");
            if ((v0 >= vertex_count) || (v1 >= vertex_count)) {
                return make_error_content("Edge vertex index out of range (vertex_count " + std::to_string(vertex_count) + ")");
            }
            entry.add_edge(v0, v1);
        }
    }
    if (args.contains("facets") && args["facets"].is_array()) {
        for (const auto& f : args["facets"]) {
            const GEO::index_t facet = to_integer<GEO::index_t>(f, "facets");
            if (facet >= facet_count) {
                return make_error_content("Facet index out of range: " + std::to_string(facet) + " >= " + std::to_string(facet_count));
            }
            entry.add_facet(facet);
        }
    }
    if (args.contains("corners") && args["corners"].is_array()) {
        const GEO::index_t corner_count = geo_mesh.facet_corners.nb();
        for (const auto& c : args["corners"]) {
            const GEO::index_t corner = to_integer<GEO::index_t>(c, "corners");
            if (corner >= corner_count) {
                return make_error_content("Corner index out of range: " + std::to_string(corner) + " >= " + std::to_string(corner_count));
            }
            entry.add_corner(corner);
        }
    }
    // As every selection command: derive the other sets from the current mode's.
    selection->flush();

    return make_json_content({
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"mode",            mesh_component_mode_lc(selection->get_mode())},
        {"vertices",        entry.vertices.size()},
        {"edges",           entry.edges.size()},
        {"facets",          entry.facets.size()},
        {"corners",         entry.corners.size()}
    }).dump();
}

namespace {

// The get_mesh_component_selection payload: the mode and every entry's sets.
[[nodiscard]] auto mesh_component_selection_json(const Mesh_component_selection& selection) -> json
{
    json entries = json::array();
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        json vertices = json::array();
        for (const GEO::index_t v : entry.vertices) {
            vertices.push_back(v);
        }
        json facets = json::array();
        for (const GEO::index_t f : entry.facets) {
            facets.push_back(f);
        }
        json edges = json::array();
        for (const Mesh_edge_key& e : entry.edges) {
            edges.push_back(json::array({e.first, e.second}));
        }
        json corners = json::array();
        for (const GEO::index_t corner : entry.corners) {
            corners.push_back(corner);
        }
        std::vector<GEO::index_t> selected_corners;
        selection.get_selected_corners(entry, selected_corners);
        json entry_json = {
            {"primitive_index",  entry.primitive_index},
            {"live",             selection.is_live(entry)},
            {"vertices",         vertices},
            {"edges",            edges},
            {"facets",           facets},
            {"corners",          corners},
            {"selected_corners", selected_corners}
        };
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (mesh) {
            entry_json["mesh_name"] = mesh->get_name();
            const erhe::scene::Node* node = mesh.get();
            if (node != nullptr) {
                entry_json["node_name"] = node->get_name();
                entry_json["node_id"]   = node->get_id();
            }
        }
        entries.push_back(entry_json);
    }
    return json{
        {"mode",    mesh_component_mode_lc(selection.get_mode())},
        {"entries", entries}
    };
}

} // anonymous namespace

auto Mcp_server::query_mesh_component_selection(const json& args) -> std::string
{
    static_cast<void>(args);
    const Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return make_json_content({{"mode", "object"}, {"entries", json::array()}}).dump();
    }
    return make_json_content(mesh_component_selection_json(*selection)).dump();
}

auto Mcp_server::action_grow_mesh_selection(const json& args) -> std::string
{
    if (m_context.mesh_component_selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    // Blender Select More. No-op in object mode (see Mesh_component_selection::grow).
    // Returns the resulting selection so the caller can read the grown set back.
    m_context.mesh_component_selection->grow();
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_shrink_mesh_selection(const json& args) -> std::string
{
    if (m_context.mesh_component_selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    // Blender Select Less. No-op in object mode (see Mesh_component_selection::shrink).
    m_context.mesh_component_selection->shrink();
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_select_all_mesh_components(const json& args) -> std::string
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if ((selection == nullptr) || (m_context.mesh_component_selection_tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_mesh_component_mode(selection->get_mode())) {
        return make_error_content("select_all_mesh_components needs a vertex, corner, edge or face mode (set_mesh_component_mode)");
    }
    std::vector<Mesh_component_target> targets;
    if (args.contains("node_id") || args.contains("node_name")) {
        const std::string scene_name = args.value("scene_name", "");
        Scene_root* sr = find_scene(scene_name);
        if (sr == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
        if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
            return make_error_content("select_all_mesh_components: " + layout_refusal.value() + "; nothing was changed");
        }
        if (!node) {
            return make_error_content("Node not found (give node_id or node_name)");
        }
        if (append_mesh_component_targets(erhe::scene::get_mesh(node.get()), targets) == 0) {
            return make_error_content("Node has no component-selectable mesh primitive (content, not skinned, not lock_edit): " + node->get_name());
        }
    } else {
        m_context.mesh_component_selection_tool->collect_select_all_targets(targets);
    }
    selection->select_all(targets);
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_invert_mesh_selection(const json& args) -> std::string
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_mesh_component_mode(selection->get_mode())) {
        return make_error_content("invert_mesh_selection needs a vertex, corner, edge or face mode (set_mesh_component_mode)");
    }
    selection->invert();
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_select_mesh_outline(const json& args) -> std::string
{
    Mesh_component_selection*            selection = m_context.mesh_component_selection;
    const Mesh_component_selection_tool* tool      = m_context.mesh_component_selection_tool;
    if ((selection == nullptr) || (tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_mesh_component_mode(selection->get_mode())) {
        return make_error_content("select_mesh_outline needs a vertex, corner, edge or face mode (set_mesh_component_mode)");
    }
    if (tool->is_modal_active()) {
        return make_error_content("select_mesh_outline: a modal mesh edit is running");
    }
    if (selection->select_outline() == 0) {
        return make_error_content("select_mesh_outline: no edge lies between a selected and an unselected face; nothing was changed");
    }
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_select_linked_mesh_components(const json& args) -> std::string
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_mesh_component_mode(selection->get_mode())) {
        return make_error_content("select_linked_mesh_components needs a vertex, corner, edge or face mode (set_mesh_component_mode)");
    }
    const erhe::geometry::Region_delimit delimit = args.value("delimit_crease", false)
        ? erhe::geometry::Region_delimit::crease
        : erhe::geometry::Region_delimit::none;

    if (args.value("from_selection", false)) {
        selection->select_linked_from_selection(delimit);
        return query_mesh_component_selection(args);
    }

    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Give from_selection=true, or scene_name + node + vertices. Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("select_linked_mesh_components: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::vector<Mesh_component_target> targets;
    append_mesh_component_targets(erhe::scene::get_mesh(node.get()), targets);
    const Mesh_component_target* target = nullptr;
    for (const Mesh_component_target& candidate : targets) {
        if (candidate.primitive_index == primitive_index) {
            target = &candidate;
            break;
        }
    }
    if (target == nullptr) {
        return make_error_content("Node has no component-selectable mesh primitive at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    if (!args.contains("vertices") || !args["vertices"].is_array() || args["vertices"].empty()) {
        return make_error_content("vertices (a non-empty seed vertex index list) is required unless from_selection is true");
    }
    const GEO::index_t vertex_count = target->geometry->get_mesh().vertices.nb();
    std::vector<GEO::index_t> seed_vertices;
    for (const json& v : args["vertices"]) {
        const GEO::index_t vertex = to_integer<GEO::index_t>(v, "vertices");
        if (vertex >= vertex_count) {
            return make_error_content("Vertex index out of range: " + std::to_string(vertex) + " >= " + std::to_string(vertex_count));
        }
        seed_vertices.push_back(vertex);
    }
    if (!selection->select_linked(*target, seed_vertices, delimit)) {
        return make_error_content("Select linked needs the geometry's connectivity, which is not built: " + node->get_name());
    }
    return query_mesh_component_selection(args);
}

auto Mcp_server::action_select_mesh_loop(const json& args) -> std::string
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    if (!has_loop_select(selection->get_mode())) {
        return make_error_content("select_mesh_loop needs edge or face mode (set_mesh_component_mode)");
    }
    const std::string kind_str = args.value("kind", "edge_loop");
    Loop_kind kind = Loop_kind::edge_loop;
    if      (kind_str == "edge_loop")     { kind = Loop_kind::edge_loop; }
    else if (kind_str == "edge_ring")     { kind = Loop_kind::edge_ring; }
    else if (kind_str == "boundary_loop") { kind = Loop_kind::boundary_loop; }
    else if (kind_str == "face_loop")     { kind = Loop_kind::face_loop; }
    else {
        return make_error_content("Invalid kind: " + kind_str + " (edge_loop, edge_ring, boundary_loop, face_loop)");
    }
    const bool face_mode = (selection->get_mode() == Mesh_component_mode::face);
    if ((kind == Loop_kind::face_loop) != face_mode) {
        return make_error_content("kind " + kind_str + " does not apply in " + mesh_component_mode_lc(selection->get_mode()) + " mode (face_loop: face mode; the edge kinds: edge mode)");
    }
    const std::string action_str = args.value("action", "replace");
    Select_action action = Select_action::replace;
    if      (action_str == "replace")  { action = Select_action::replace; }
    else if (action_str == "extend")   { action = Select_action::extend; }
    else if (action_str == "deselect") { action = Select_action::deselect; }
    else {
        return make_error_content("Invalid action: " + action_str + " (replace, extend, deselect)");
    }
    const erhe::geometry::Edge_loop_delimit delimit = args.value("delimit_crease", true)
        ? (erhe::geometry::Edge_loop_delimit::outer_corners | erhe::geometry::Edge_loop_delimit::crease)
        : erhe::geometry::Edge_loop_delimit::outer_corners;

    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("select_mesh_loop: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::vector<Mesh_component_target> targets;
    append_mesh_component_targets(erhe::scene::get_mesh(node.get()), targets);
    const Mesh_component_target* target = nullptr;
    for (const Mesh_component_target& candidate : targets) {
        if (candidate.primitive_index == primitive_index) {
            target = &candidate;
            break;
        }
    }
    if (target == nullptr) {
        return make_error_content("Node has no component-selectable mesh primitive at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    if (!args.contains("edge") || !args["edge"].is_array() || (args["edge"].size() != 2)) {
        return make_error_content("edge (a [v0, v1] vertex-index pair) is required");
    }
    const GEO::index_t v0 = to_integer<GEO::index_t>(args["edge"][0], "edge");
    const GEO::index_t v1 = to_integer<GEO::index_t>(args["edge"][1], "edge");
    const erhe::geometry::Geometry& geometry     = *target->geometry;
    const GEO::index_t              vertex_count = geometry.get_mesh().vertices.nb();
    if ((v0 >= vertex_count) || (v1 >= vertex_count) || (v0 == v1)) {
        return make_error_content("edge vertices must be two distinct indices below vertex_count " + std::to_string(vertex_count));
    }
    if (!geometry.has_connectivity() || !geometry.has_edge_connectivity()) {
        return make_error_content("Loop select needs the geometry's connectivity, which is not built: " + node->get_name());
    }
    if (geometry.get_edge(v0, v1) == GEO::NO_EDGE) {
        return make_error_content("(" + std::to_string(v0) + ", " + std::to_string(v1) + ") is not an edge of " + node->get_name());
    }
    const std::size_t count = selection->select_loop(*target, make_edge_key(v0, v1), kind, action, delimit);
    json result = mesh_component_selection_json(*selection);
    result["walked"] = count;
    return make_json_content(result).dump();
}

auto Mcp_server::query_id_range_mapping(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.id_renderer == nullptr) {
        return make_error_content("Id_renderer not available");
    }
    // The id-range table is rebuilt every frame and is only meaningful right after
    // an ID render; report the snapshot captured by the most recently resolved
    // region scan. Run a box/paint select (or debug_region_select) first to populate it.
    const std::vector<erhe::scene_renderer::Primitive_buffer::Id_range>& ranges =
        m_context.id_renderer->get_last_scan_id_ranges();
    json range_array = json::array();
    for (const erhe::scene_renderer::Primitive_buffer::Id_range& range : ranges) {
        // A decoded pixel id in [offset, offset+length) selects this primitive;
        // (id - offset) is the GEO facet index directly (the id pass emits the
        // facet id per vertex). length is the index count, so the fill triangle
        // count is length / 3 (facet ids are <= triangle count).
        json entry = {
            {"id_offset",      range.offset},
            {"length",         range.length},
            {"triangle_count", range.length / 3u},
            {"primitive_index", range.index_of_gltf_primitive_in_mesh}
        };
        const std::shared_ptr<erhe::scene::Mesh> mesh = range.lock_mesh();
        if (mesh) {
            entry["mesh_name"] = mesh->get_name();
            entry["node_id"]   = mesh->get_id();
            entry["node_name"] = mesh->get_name();
            // The per-primitive base vertex in the shared pool: the ID shader
            // subtracts this from gl_VertexID so the packed triangle id is the
            // 0-based local facet index. Surfaced so the encoding can be verified.
            const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
            if (range.index_of_gltf_primitive_in_mesh < primitives.size()) {
                const erhe::primitive::Primitive* primitive = primitives[range.index_of_gltf_primitive_in_mesh].primitive.get();
                if (primitive != nullptr) {
                    // ID ranges describe the ID renderer's draw, which is always
                    // the original variant (it is the one with valid facet ids).
                    const erhe::primitive::Buffer_mesh* buffer_mesh = primitive->get_renderable_mesh(erhe::primitive::Mesh_variant::original);
                    // A deferred base variant has no vertex ranges.
                    if ((buffer_mesh != nullptr) && !buffer_mesh->vertex_buffer_ranges.empty()) {
                        entry["base_vertex"] = buffer_mesh->base_vertex();
                    }
                }
            }
        }
        range_array.push_back(entry);
    }
    return make_json_content({
        {"note",   "Snapshot from the most recently resolved region scan. id = id_offset + local_facet_index; a pixel id in [id_offset, id_offset+length) maps to (mesh, primitive_index) and facet (id - id_offset)."},
        {"count",  range_array.size()},
        {"ranges", range_array}
    }).dump();
}

auto Mcp_server::action_debug_region_select(const json& args) -> std::string
{
    if ((m_context.mesh_component_selection == nullptr) || (m_context.mesh_component_selection_tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    // The range keeps the far edge of the rectangle an int.
    constexpr int c_max_viewport_pixels = 1 << 16;
    int x      = 0;
    int y      = 0;
    int width  = 0;
    int height = 0;
    for (const std::string& error : {
        read_integer(args, "x",      -c_max_viewport_pixels, c_max_viewport_pixels, x),
        read_integer(args, "y",      -c_max_viewport_pixels, c_max_viewport_pixels, y),
        read_integer(args, "width",  1,                      c_max_viewport_pixels, width),
        read_integer(args, "height", 1,                      c_max_viewport_pixels, height)
    }) {
        if (!error.empty()) {
            return make_error_content(error);
        }
    }
    const bool  is_brush     = args.value("is_brush", false);
    const float brush_radius = args.value("brush_radius", 0.0f);
    const bool  replace      = args.value("replace", true);
    const bool  subtract     = args.value("subtract", false);
    const std::string mode_str = args.value("mode", "face");
    if (!is_mesh_component_mode(parse_mesh_component_mode(mode_str, Mesh_component_mode::object))) {
        return make_error_content("mode must be vertex, corner, edge or face: " + mode_str);
    }
    if ((width <= 0) || (height <= 0)) {
        return make_error_content("width and height (viewport pixels) are required and must be > 0");
    }
    // Face mode resolves the id-buffer scan to facets; the other modes
    // project the vertices or corner marks on the CPU (doc/editor/mesh_component_selection.md
    // section 7).
    m_context.mesh_component_selection->set_mode(parse_mesh_component_mode(mode_str, Mesh_component_mode::face));
    m_context.mesh_component_selection_tool->debug_region_select(x, y, width, height, is_brush, brush_radius, replace, subtract);
    return make_json_content({
        {"status", "region select requested; poll get_mesh_component_selection in a few frames"},
        {"mode", mode_str},
        {"x", x}, {"y", y}, {"width", width}, {"height", height},
        {"is_brush", is_brush}, {"replace", replace}, {"subtract", subtract}
    }).dump();
}

auto Mcp_server::action_clear_mesh_component_selection(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.mesh_component_selection == nullptr) {
        return make_error_content("Mesh component selection not available");
    }
    m_context.mesh_component_selection->clear_all();
    return make_json_content({{"cleared", true}}).dump();
}

auto Mcp_server::query_mesh_geometry_info(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }

    const GEO::Mesh&                 geo_mesh     = geometry->get_mesh();
    erhe::geometry::Mesh_attributes& attributes   = geometry->get_attributes();
    const GEO::index_t               vertex_count = geo_mesh.vertices.nb();
    const GEO::index_t               edge_count   = geo_mesh.edges.nb();
    const GEO::index_t               facet_count  = geo_mesh.facets.nb();
    const GEO::index_t               corner_count = geo_mesh.facet_corners.nb();

    return make_json_content({
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"geometry_name",   geometry->get_name()},
        {"counts", {
            {"vertices", vertex_count},
            {"edges",    edge_count},
            {"facets",   facet_count},
            {"corners",  corner_count}
        }},
        {"attributes", {
            {"facet",  attribute_presence_summary(attributes, facet_count,  [](erhe::geometry::Mesh_attributes& a, auto&& f){ a.for_each_facet_attribute(f); })},
            {"vertex", attribute_presence_summary(attributes, vertex_count, [](erhe::geometry::Mesh_attributes& a, auto&& f){ a.for_each_vertex_attribute(f); })},
            {"corner", attribute_presence_summary(attributes, corner_count, [](erhe::geometry::Mesh_attributes& a, auto&& f){ a.for_each_corner_attribute(f); })}
        }}
    }).dump();
}

auto Mcp_server::query_mesh_attribute_values(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }

    const std::string domain = args.value("domain", "");
    if ((domain != "vertex") && (domain != "corner") && (domain != "facet") && (domain != "edge")) {
        return make_error_content("domain is required (vertex, corner, facet, edge)");
    }
    if (!args.contains("indices") || !args["indices"].is_array()) {
        return make_error_content("indices array is required");
    }
    if (args["indices"].size() > 4096) {
        return make_error_content("too many indices (max 4096 per call)");
    }

    // Optional attribute-name filter; empty means "all attributes in the domain".
    std::set<std::string> filter;
    if (args.contains("attributes") && args["attributes"].is_array()) {
        for (const auto& a : args["attributes"]) {
            filter.insert(a.get<std::string>());
        }
    }
    const auto wanted = [&](const char* name) -> bool {
        return filter.empty() || (filter.count(name) != 0);
    };

    const GEO::Mesh&                 geo_mesh   = geometry->get_mesh();
    erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();

    json elements = json::array();
    for (const auto& idx_j : args["indices"]) {
        const GEO::index_t idx = to_integer<GEO::index_t>(idx_j, "indices");
        json elem;
        elem["index"] = idx;
        json attrs = json::object();
        if (domain == "vertex") {
            if (idx >= geo_mesh.vertices.nb()) {
                return make_error_content("vertex index out of range: " + std::to_string(idx) + " >= " + std::to_string(geo_mesh.vertices.nb()));
            }
            elem["position"] = geo_vec_to_json(erhe::geometry::get_pointf(geo_mesh.vertices, idx));
            attributes.for_each_vertex_attribute([&](const char* name, auto& ap){ if (wanted(name)) { attrs[name] = attribute_value_json(ap, idx); } });
        } else if (domain == "corner") {
            if (idx >= geo_mesh.facet_corners.nb()) {
                return make_error_content("corner index out of range: " + std::to_string(idx) + " >= " + std::to_string(geo_mesh.facet_corners.nb()));
            }
            elem["vertex"] = geo_mesh.facet_corners.vertex(idx);
            elem["facet"]  = geometry->get_corner_facet(idx);
            attributes.for_each_corner_attribute([&](const char* name, auto& ap){ if (wanted(name)) { attrs[name] = attribute_value_json(ap, idx); } });
        } else if (domain == "facet") {
            if (idx >= geo_mesh.facets.nb()) {
                return make_error_content("facet index out of range: " + std::to_string(idx) + " >= " + std::to_string(geo_mesh.facets.nb()));
            }
            json corners  = json::array();
            json vertices = json::array();
            for (const GEO::index_t corner : geo_mesh.facets.corners(idx)) {
                corners.push_back(corner);
                vertices.push_back(geo_mesh.facet_corners.vertex(corner));
            }
            elem["corners"]  = corners;
            elem["vertices"] = vertices;
            if (geometry->has_facet_tags()) {
                const std::span<const std::string> names = geometry->get_facet_tag_names().get_names();
                const uint64_t                     bits  = geometry->get_facet_tags()[idx];
                json tags = json::array();
                for (std::size_t i = 0; i < names.size(); ++i) {
                    if ((bits & (uint64_t{1} << i)) != 0) {
                        tags.push_back(names[i]);
                    }
                }
                elem["tags"] = tags;
            }
            attributes.for_each_facet_attribute([&](const char* name, auto& ap){ if (wanted(name)) { attrs[name] = attribute_value_json(ap, idx); } });
        } else { // edge
            if (idx >= geo_mesh.edges.nb()) {
                return make_error_content("edge index out of range: " + std::to_string(idx) + " >= " + std::to_string(geo_mesh.edges.nb()));
            }
            elem["vertices"] = json::array({geo_mesh.edges.vertex(idx, 0), geo_mesh.edges.vertex(idx, 1)});
            json facets = json::array();
            for (const GEO::index_t facet : geometry->get_edge_facets(idx)) {
                facets.push_back(facet);
            }
            elem["facets"] = facets;
            if (wanted(erhe::geometry::c_edge_sharpness)) {
                const std::optional<float> sharpness = attributes.edge_sharpness.try_get(idx);
                if (sharpness.has_value()) {
                    attrs[erhe::geometry::c_edge_sharpness] = std::isinf(sharpness.value()) ? json("infinity") : json(sharpness.value());
                }
            }
        }
        elem["attributes"] = attrs;
        elements.push_back(elem);
    }

    return make_json_content({
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"domain",          domain},
        {"elements",        elements}
    }).dump();
}

namespace {

// A held edit writes the Geometry in place, so what an operation read from it would not be the committed state.
constexpr const char* c_held_edit_refusal = "a mesh component edit is in progress (finish or cancel it first)";

} // anonymous namespace

auto Mcp_server::action_set_mesh_attribute_values(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("set_mesh_attribute_values: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    if (!mesh) {
        return make_error_content("Node has no mesh: " + node->get_name());
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    const std::string attribute       = args.value("attribute", "");
    if (attribute.empty()) {
        return make_error_content("attribute is required (a Mesh_attributes member name such as corner_color_0, or position)");
    }
    if (!args.contains("elements") || !args["elements"].is_array() || args["elements"].empty()) {
        return make_error_content("elements array is required");
    }
    std::vector<GEO::index_t> elements;
    for (const json& element : args["elements"]) {
        elements.push_back(to_integer<GEO::index_t>(element, "elements"));
    }

    // One value for all elements (value), one per element (values), or clear.
    const auto parse_value = [](const json& value_json, Geometry_attribute_value& out) -> bool {
        if (!value_json.is_array() || value_json.empty() || (value_json.size() > 4)) {
            return false;
        }
        for (std::size_t i = 0; i < value_json.size(); ++i) {
            if (!value_json[i].is_number()) {
                return false;
            }
            out.components[i] = value_json[i].get<double>();
        }
        out.present = true;
        return true;
    };
    std::vector<Geometry_attribute_value> values;
    if (args.value("clear", false)) {
        values.push_back(Geometry_attribute_value{});
    } else if (args.contains("values")) {
        for (const json& value_json : args["values"]) {
            Geometry_attribute_value value{};
            if (!parse_value(value_json, value)) {
                return make_error_content("values: each entry must be an array of 1..4 numbers");
            }
            values.push_back(value);
        }
    } else if (args.contains("value")) {
        Geometry_attribute_value value{};
        if (!parse_value(args["value"], value)) {
            return make_error_content("value must be an array of 1..4 numbers");
        }
        values.push_back(value);
    } else {
        return make_error_content("give value, values or clear");
    }

    if (m_context.transform_tool->is_component_edit_active()) {
        return make_error_content(std::string{"set_mesh_attribute_values: "} + c_held_edit_refusal + "; nothing was changed");
    }
    std::string error;
    const std::shared_ptr<Operation> operation = make_geometry_attribute_operation(m_context, mesh, primitive_index, attribute, elements, values, error);
    if (!operation) {
        return make_error_content(error);
    }
    const std::string description = operation->describe();
    m_context.operation_stack->queue(operation);
    return make_json_content({
        {"queued",    true},
        {"operation", description},
        {"elements",  elements.size()}
    }).dump();
}

namespace {

constexpr std::size_t c_max_addressed_corners = 4096;

[[nodiscard]] auto parse_index(const json& value, const GEO::index_t count, const char* what, GEO::index_t& out_index, std::string& out_error) -> bool
{
    if (!value.is_number_unsigned() || (value.get<uint64_t>() >= count)) {
        out_error = fmt::format("{} index {} out of range ({} count {})", what, value.dump(), what, count);
        return false;
    }
    out_index = value.get<GEO::index_t>();
    return true;
}

// The corners named by exactly one of corners / vertices / facets / edges; a corner named twice by elements is listed once.
[[nodiscard]] auto parse_addressed_corners(
    const json&                     args,
    const erhe::geometry::Geometry& geometry,
    std::vector<GEO::index_t>&      out_corners,
    std::string&                    out_error
) -> bool
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    const char* key       = nullptr;
    int         key_count = 0;
    for (const char* candidate : {"corners", "vertices", "facets", "edges"}) {
        if (args.contains(candidate)) {
            key = candidate;
            ++key_count;
        }
    }
    if ((key_count != 1) || !args[key].is_array() || args[key].empty()) {
        out_error = "give exactly one non-empty array of corners, vertices, facets or edges ([v0, v1] pairs)";
        return false;
    }
    const std::string_view kind{key};
    if (!geometry.has_connectivity() || ((kind == "edges") && !geometry.has_edge_connectivity())) {
        out_error = "the geometry has no connectivity";
        return false;
    }
    const json& elements = args[key];
    if (elements.size() > c_max_addressed_corners) {
        out_error = fmt::format("too many {} (max {} per call)", kind, c_max_addressed_corners);
        return false;
    }

    std::vector<bool>         is_listed(mesh.facet_corners.nb(), false);
    std::vector<GEO::index_t> element_corners;
    for (const json& element : elements) {
        GEO::index_t index{0};
        if (kind == "corners") {
            if (!parse_index(element, mesh.facet_corners.nb(), "corner", index, out_error)) {
                return false;
            }
            out_corners.push_back(index);
            continue;
        }
        if (kind == "vertices") {
            if (!parse_index(element, mesh.vertices.nb(), "vertex", index, out_error)) {
                return false;
            }
            erhe::geometry::get_corners_of_vertex(geometry, index, element_corners);
        } else if (kind == "facets") {
            if (!parse_index(element, mesh.facets.nb(), "facet", index, out_error)) {
                return false;
            }
            erhe::geometry::get_corners_of_facet(geometry, index, element_corners);
        } else {
            GEO::index_t v0{0};
            GEO::index_t v1{0};
            if (!element.is_array() || (element.size() != 2)) {
                out_error = "each edge must be a [v0, v1] vertex-index pair";
                return false;
            }
            if (!parse_index(element[0], mesh.vertices.nb(), "vertex", v0, out_error) || !parse_index(element[1], mesh.vertices.nb(), "vertex", v1, out_error)) {
                return false;
            }
            const GEO::index_t edge = (v0 != v1) ? geometry.get_edge(v0, v1) : GEO::NO_EDGE;
            if (edge == GEO::NO_EDGE) {
                out_error = fmt::format("no such edge: [{}, {}]", v0, v1);
                return false;
            }
            erhe::geometry::get_corners_of_edge(geometry, edge, element_corners);
        }
        for (const GEO::index_t corner : element_corners) {
            if (!is_listed[corner]) {
                is_listed[corner] = true;
                out_corners.push_back(corner);
            }
        }
    }
    if (out_corners.empty()) {
        out_error = fmt::format("the {} have no corners", kind);
        return false;
    }
    return true;
}

[[nodiscard]] auto parse_vec3f(const json& object, const char* key, GEO::vec3f& out_value) -> bool
{
    const json& value = object[key];
    if (!value.is_array() || (value.size() != 3) || !value[0].is_number() || !value[1].is_number() || !value[2].is_number()) {
        return false;
    }
    out_value = GEO::vec3f{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

[[nodiscard]] auto parse_corner_frame_request(const json& object, Corner_frame_edit& out_request, std::string& out_error) -> bool
{
    if (!object.is_object() || !object.contains("normal") || !parse_vec3f(object, "normal", out_request.normal)) {
        out_error = "normal is required, an array of 3 numbers";
        return false;
    }
    const float normal_length = GEO::length(out_request.normal);
    if (!(normal_length > 0.0f) || !std::isfinite(normal_length)) {
        out_error = "normal must be a finite, non-zero vector";
        return false;
    }
    if (!object.contains("tangent") && !object.contains("handedness")) {
        out_request.frame.reset();
        return true;
    }
    GEO::vec3f tangent{};
    if (!object.contains("tangent") || !object.contains("handedness") || !parse_vec3f(object, "tangent", tangent) || !object["handedness"].is_number()) {
        out_error = "a frame takes both tangent (3 numbers) and handedness (+1 or -1)";
        return false;
    }
    const double handedness = object["handedness"].get<double>();
    out_request.frame = ((handedness == 1.0) || (handedness == -1.0))
        ? make_corner_frame(out_request.normal, tangent, static_cast<float>(handedness))
        : std::nullopt;
    if (!out_request.frame.has_value()) {
        out_error = "tangent must be a finite, non-zero vector not parallel to the normal, and handedness +1 or -1";
        return false;
    }
    return true;
}

} // anonymous namespace

auto Mcp_server::query_mesh_corner_frames(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    std::vector<GEO::index_t> corners;
    std::string               error;
    if (!parse_addressed_corners(args, *geometry, corners, error)) {
        return make_error_content("get_mesh_corner_frames: " + error);
    }
    if (corners.size() > c_max_addressed_corners) {
        return make_error_content(fmt::format("get_mesh_corner_frames: {} corners addressed (max {} per call)", corners.size(), c_max_addressed_corners));
    }

    const erhe::primitive::Normal_style     normal_style = mesh->get_primitives()[primitive_index].primitive->render_shape->get_normal_style();
    const GEO::Mesh&                        geo_mesh     = geometry->get_mesh();
    const erhe::geometry::Mesh_attributes&  attributes   = geometry->get_attributes();
    const auto vec3_json = [](const GEO::vec3f& v) -> json { return json::array({v.x, v.y, v.z}); };

    json entries = json::array();
    for (const GEO::index_t corner : corners) {
        const erhe::geometry::Corner_frame frame = erhe::geometry::resolve_corner_frame(*geometry, corner, normal_style);
        entries.push_back({
            {"corner",     corner},
            {"vertex",     geo_mesh.facet_corners.vertex(corner)},
            {"facet",      geometry->get_corner_facet(corner)},
            {"normal",     vec3_json(frame.normal)},
            {"tangent",    vec3_json(frame.tangent)},
            {"handedness", frame.handedness},
            {"bitangent",  vec3_json(frame.get_bitangent())},
            {"stored", {
                {"normal",    attributes.corner_normal   .has(corner)},
                {"tangent",   attributes.corner_tangent  .has(corner)},
                {"bitangent", attributes.corner_bitangent.has(corner)}
            }}
        });
    }

    return make_json_content({
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"normal_style",    normal_style_name(normal_style)},
        {"corners",         entries}
    }).dump();
}

auto Mcp_server::action_set_mesh_corner_frames(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }

    const auto refuse = [](const std::string& reason) -> std::string {
        return make_error_content("set_mesh_corner_frames: " + reason + "; nothing was changed");
    };
    std::vector<GEO::index_t> corners;
    std::string               error;
    if (!parse_addressed_corners(args, *geometry, corners, error)) {
        return refuse(error);
    }

    const bool per_corner = args.contains("frames");
    if (per_corner && (args.contains("normal") || args.contains("tangent") || args.contains("handedness"))) {
        return refuse("give either frames or normal / tangent / handedness");
    }
    std::vector<Corner_frame_edit> requests;
    if (per_corner) {
        if (!args["frames"].is_array() || (args["frames"].size() != corners.size())) {
            return refuse(fmt::format("frames must be an array with one entry per addressed corner ({})", corners.size()));
        }
        requests.resize(corners.size());
        for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
            if (!parse_corner_frame_request(args["frames"][i], requests[i], error)) {
                return refuse(fmt::format("frames[{}]: {}", i, error));
            }
        }
    } else {
        Corner_frame_edit request{};
        if (!parse_corner_frame_request(args, request, error)) {
            return refuse(error);
        }
        requests.assign(corners.size(), request);
    }

    for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
        requests[i].corner = corners[i];
    }

    if (m_context.transform_tool->is_component_edit_active()) {
        return refuse(c_held_edit_refusal);
    }
    const std::shared_ptr<Operation> operation = make_set_corner_frames_operation(m_context, mesh, primitive_index, requests, Shared_geometry_edit::geometry_edit_mode, {}, error);
    if (!operation) {
        return refuse(error);
    }
    const std::string description = operation->describe();
    m_context.operation_stack->queue(operation);
    return make_json_content({
        {"queued",    true},
        {"operation", description},
        {"corners",   corners.size()}
    }).dump();
}

namespace {

// The channel mask of a channel argument "r", "g", "b" or "a"; 0 when it names none.
[[nodiscard]] auto parse_channel_mask(const json& args) -> unsigned int
{
    const std::string channel = args.value("channel", "");
    if (channel == "r") { return c_channel_mask_r; }
    if (channel == "g") { return c_channel_mask_g; }
    if (channel == "b") { return c_channel_mask_b; }
    if (channel == "a") { return c_channel_mask_a; }
    return 0u;
}

[[nodiscard]] auto read_unit_float(const json& args, const char* key, const float fallback, float& out_value) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    if (!args[key].is_number()) {
        return false;
    }
    out_value = args[key].get<float>();
    return (out_value >= 0.0f) && (out_value <= 1.0f);
}

} // anonymous namespace

auto Mcp_server::action_paint_vertex_channel(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    if (const std::optional<std::string> layout_refusal = read_only_part_refusal(*node); layout_refusal.has_value()) {
        return make_error_content("paint_vertex_channel: " + layout_refusal.value() + "; nothing was changed");
    }
    const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
    if (!mesh) {
        return make_error_content("Node has no mesh: " + node->get_name());
    }

    Channel_brush_settings settings;
    settings.channel_mask = parse_channel_mask(args);
    if (settings.channel_mask == 0u) {
        return make_error_content("channel must be one of r, g, b, a");
    }
    if (!args.contains("radius") || !args["radius"].is_number() || (args["radius"].get<float>() <= 0.0f)) {
        return make_error_content("radius (meters, > 0) is required");
    }
    settings.radius = args["radius"].get<float>();
    float target = 1.0f;
    if (!read_unit_float(args, "strength", 1.0f, settings.strength)) {
        return make_error_content("strength must be a number in [0, 1]");
    }
    if (!read_unit_float(args, "target", 1.0f, target)) {
        return make_error_content("target must be a number in [0, 1]");
    }
    settings.target = glm::vec4{target};
    const std::string blend = args.value("blend", "mix");
    if      (blend == "mix")      { settings.blend = Channel_brush_blend::mix; }
    else if (blend == "add")      { settings.blend = Channel_brush_blend::add; }
    else if (blend == "subtract") { settings.blend = Channel_brush_blend::subtract; }
    else {
        return make_error_content("blend must be one of mix, add, subtract: " + blend);
    }
    if (!args.contains("centers") || !args["centers"].is_array() || args["centers"].empty() || (args["centers"].size() > 4096)) {
        return make_error_content("centers (1 - 4096 world-space [x, y, z] points) is required");
    }
    std::vector<glm::vec3> centers;
    for (const json& center : args["centers"]) {
        if (!center.is_array() || (center.size() != 3) || !center[0].is_number() || !center[1].is_number() || !center[2].is_number()) {
            return make_error_content("centers: each entry must be an array of 3 numbers");
        }
        centers.emplace_back(center[0].get<float>(), center[1].get<float>(), center[2].get<float>());
    }

    const std::size_t    primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    Channel_paint_stroke stroke{m_context};
    const std::optional<std::string> refusal = stroke.begin(mesh, primitive_index, settings);
    if (refusal.has_value()) {
        return make_error_content("paint_vertex_channel: " + refusal.value() + "; nothing was changed");
    }
    for (const glm::vec3& center : centers) {
        stroke.dab(center);
    }
    const std::size_t                changed_vertices = stroke.get_changed_vertex_count();
    const std::shared_ptr<Operation> operation        = stroke.end();
    if (operation) {
        m_context.operation_stack->queue(operation);
    }
    return make_json_content({
        {"queued",           static_cast<bool>(operation)},
        {"changed_vertices", changed_vertices},
        {"dabs",             centers.size()}
    }).dump();
}

auto Mcp_server::fill_or_invert_vertex_channel(const json& args, const Channel_fill_mode mode) -> std::string
{
    const std::string tool_name = (mode == Channel_fill_mode::fill) ? "fill_vertex_channel" : "invert_vertex_channel";
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const unsigned int channel_mask = parse_channel_mask(args);
    if (channel_mask == 0u) {
        return make_error_content("channel must be one of r, g, b, a");
    }
    float value = 0.0f;
    if (mode == Channel_fill_mode::fill) {
        if (!args.contains("value") || !read_unit_float(args, "value", 0.0f, value)) {
            return make_error_content("value (a number in [0, 1]) is required");
        }
    }
    std::vector<json> node_keys;
    for (const json& id : args.value("node_ids", json::array())) {
        node_keys.push_back(json{{"node_id", id}});
    }
    for (const json& name : args.value("node_names", json::array())) {
        node_keys.push_back(json{{"node_name", name}});
    }
    if (node_keys.empty()) {
        return make_error_content("give node_ids or node_names (at least one mesh node)");
    }
    std::vector<std::shared_ptr<erhe::scene::Mesh>> meshes;
    for (const json& key : node_keys) {
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, key, "node_id", "node_name");
        if (!node) {
            return make_error_content(tool_name + ": node not found: " + key.dump());
        }
        if (const std::optional<std::string> layout_refusal = read_only_part_refusal(*node); layout_refusal.has_value()) {
            return make_error_content(tool_name + ": " + layout_refusal.value() + "; nothing was changed");
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            return make_error_content(tool_name + ": node has no mesh: " + node->get_name());
        }
        meshes.push_back(mesh);
    }
    std::string error;
    const std::shared_ptr<Operation> operation = make_channel_fill_operation(m_context, meshes, channel_mask, mode, value, error);
    if (!operation) {
        return make_error_content(tool_name + ": " + error + "; nothing was changed");
    }
    const std::string description = operation->describe();
    m_context.operation_stack->queue(operation);
    return make_json_content({
        {"queued",    true},
        {"operation", description},
        {"meshes",    meshes.size()}
    }).dump();
}

auto Mcp_server::action_fill_vertex_channel(const json& args) -> std::string
{
    return fill_or_invert_vertex_channel(args, Channel_fill_mode::fill);
}

auto Mcp_server::action_invert_vertex_channel(const json& args) -> std::string
{
    return fill_or_invert_vertex_channel(args, Channel_fill_mode::invert);
}

auto Mcp_server::action_set_edge_sharpness(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("set_edge_sharpness: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }

    // Target value: "sharpness" number (or the string "infinity"), or
    // "clear": true to remove the values (back to smooth).
    std::optional<float> after;
    const bool clear = args.value("clear", false);
    if (!clear) {
        if (!args.contains("sharpness")) {
            return make_error_content("sharpness is required (number or \"infinity\"), or pass \"clear\": true");
        }
        if (args["sharpness"].is_string()) {
            if (args["sharpness"].get<std::string>() != "infinity") {
                return make_error_content("sharpness string value must be \"infinity\"");
            }
            after = std::numeric_limits<float>::infinity();
        } else {
            const float value = args["sharpness"].get<float>();
            if (value < 0.0f) {
                return make_error_content("sharpness must be >= 0");
            }
            after = value;
        }
    }

    // Target edges: explicit [v0, v1] pairs, or the current edge component
    // selection on this geometry when "edges" is omitted.
    Set_edge_sharpness_operation::Parameters parameters{};
    parameters.geometry = geometry;
    parameters.after    = after;
    const erhe::geometry::Mesh_attributes& attributes   = geometry->get_attributes();
    const GEO::index_t                     vertex_count = geometry->get_mesh().vertices.nb();
    const auto add_edge = [&](const GEO::index_t v0, const GEO::index_t v1) -> bool {
        const GEO::index_t edge = geometry->get_edge(v0, v1);
        if (edge == GEO::NO_EDGE) {
            return false;
        }
        parameters.edges .emplace_back(std::min(v0, v1), std::max(v0, v1));
        parameters.before.push_back(attributes.edge_sharpness.try_get(edge));
        return true;
    };
    if (args.contains("edges") && args["edges"].is_array()) {
        for (const auto& e : args["edges"]) {
            if (!e.is_array() || (e.size() != 2)) {
                return make_error_content("Each edge must be a [v0, v1] vertex-index pair");
            }
            const GEO::index_t v0 = to_integer<GEO::index_t>(e[0], "edges");
            const GEO::index_t v1 = to_integer<GEO::index_t>(e[1], "edges");
            if ((v0 >= vertex_count) || (v1 >= vertex_count)) {
                return make_error_content("Edge vertex index out of range (vertex_count " + std::to_string(vertex_count) + ")");
            }
            if (!add_edge(v0, v1)) {
                return make_error_content("No such edge: [" + std::to_string(v0) + ", " + std::to_string(v1) + "]");
            }
        }
    } else {
        Mesh_component_selection* selection = m_context.mesh_component_selection;
        if (selection != nullptr) {
            Mesh_component_entry* entry = selection->find_entry(mesh, primitive_index, geometry);
            if (entry != nullptr) {
                for (const Mesh_edge_key& key : entry->edges) {
                    add_edge(key.first, key.second); // stale selection keys are skipped
                }
            }
        }
        if (parameters.edges.empty()) {
            return make_error_content("No edges given and no edge component selection on this geometry");
        }
    }

    const std::size_t edge_count = parameters.edges.size();
    m_context.operation_stack->queue(std::make_shared<Set_edge_sharpness_operation>(std::move(parameters)));

    json result = {
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"edges",           edge_count}
    };
    if (clear) {
        result["cleared"] = true;
    } else {
        result["sharpness"] = std::isinf(after.value()) ? json("infinity") : json(after.value());
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_align_components(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const bool apply_scale = args.value("apply_scale", false);
    const bool aligned = m_context.operations->align_selection(apply_scale);
    if (!aligned) {
        return make_error_content("Align failed: requires exactly two components of the active mode (vertex/edge/face) selected on two distinct nodes");
    }
    return make_json_content({{"aligned", true}, {"apply_scale", apply_scale}}).dump();
}

auto Mcp_server::action_add_joint(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::string avoidance_str = args.value("avoidance", "joint_pair");
    Add_joint_avoidance avoidance = Add_joint_avoidance::joint_pair;
    if (avoidance_str == "whole_world") {
        avoidance = Add_joint_avoidance::whole_world;
    } else if (avoidance_str != "joint_pair") {
        return make_error_content("Invalid avoidance: " + avoidance_str + " (joint_pair, whole_world)");
    }
    const bool created = m_context.operations->add_joint(avoidance);
    if (!created) {
        return make_error_content("Add Joint failed: needs two aligned components on distinct rigid bodies and a non-intersecting orientation (see editor log for the specific reason)");
    }
    return make_json_content({{"created", true}, {"avoidance", avoidance_str}}).dump();
}

auto Mcp_server::action_flip_joint(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::string avoidance_str = args.value("avoidance", "joint_pair");
    Add_joint_avoidance avoidance = Add_joint_avoidance::joint_pair;
    if (avoidance_str == "whole_world") {
        avoidance = Add_joint_avoidance::whole_world;
    } else if (avoidance_str != "joint_pair") {
        return make_error_content("Invalid avoidance: " + avoidance_str + " (joint_pair, whole_world)");
    }
    const bool flipped = m_context.operations->flip_joint(avoidance);
    if (!flipped) {
        return make_error_content("Flip Joint failed: select a rigid-body party of a hinge joint (see editor log for the specific reason)");
    }
    return make_json_content({{"flipped", true}, {"avoidance", avoidance_str}}).dump();
}

auto Mcp_server::query_get_physics_state(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const erhe::physics::IRigid_body* rigid_body = get_node_rigid_body(*node.get());
    if (rigid_body == nullptr) {
        return make_error_content("Node has no live rigid body: " + node->get_name());
    }
    sr->update_stopped_bodies(); // an earlier call of the same frame may have moved the node
    const glm::vec3 lin = rigid_body->get_linear_velocity();
    const glm::vec3 ang = rigid_body->get_angular_velocity();
    const glm::vec3 pos = glm::vec3{rigid_body->get_world_transform()[3]};
#if defined(ERHE_PHYSICS_LIBRARY_JOLT)
    const char* const physics_library = "jolt";
#elif defined(ERHE_PHYSICS_LIBRARY_BOX3D)
    const char* const physics_library = "box3d";
#else
    const char* const physics_library = "none";
#endif
    return make_json_content({
        {"node",             node->get_name()},
        {"physics_library",  physics_library},
        {"motion_mode",      motion_mode_to_string(rigid_body->get_motion_mode())},
        {"is_active",        rigid_body->is_active()},
        {"position",         {pos.x, pos.y, pos.z}},
        {"linear_velocity",  {lin.x, lin.y, lin.z}},
        {"angular_velocity", {ang.x, ang.y, ang.z}},
        {"linear_speed",     glm::length(lin)},
        {"angular_speed",    glm::length(ang)}
    }).dump();
}

auto Mcp_server::run_geometry_op_with_target(const json& args, const std::function<void()>& op) -> std::string
{
    // No explicit target: the operation acts on the current selection, as
    // before.
    const bool has_target = args.contains("node_ids") || args.contains("node_id") || args.contains("node_name");
    if (!has_target) {
        return m_context.operations->run_reporting_refusal(op);
    }

    if (m_context.selection == nullptr) {
        return "Selection system not available";
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return "Scene not found: " + scene_name + " (scene_name is required with node targets)";
    }

    std::vector<std::shared_ptr<erhe::Item_base>> targets;
    if (args.contains("node_ids")) {
        const json& ids = args["node_ids"];
        if (!ids.is_array() || ids.empty()) {
            return "node_ids must be a non-empty array of node ids";
        }
        std::set<std::size_t> target_ids;
        for (const auto& id_val : ids) {
            if (!id_val.is_number_unsigned() && !id_val.is_number_integer()) {
                return "node_ids entries must be integers";
            }
            target_ids.insert(to_integer<std::size_t>(id_val, "node_ids"));
        }
        targets = find_items_by_ids(*sr, target_ids);
        if (targets.size() != target_ids.size()) {
            return "Some node_ids were not found in scene: " + sr->get_name();
        }
    } else {
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
        if (!node) {
            return "Node not found (give node_id or node_name)";
        }
        targets.push_back(node);
    }

    if (const std::optional<std::string> layout_refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{targets}); layout_refusal.has_value()) {
        return layout_refusal.value() + "; nothing was changed";
    }

    // Snapshot - retarget - run - restore. The geometry operations snapshot
    // the selection synchronously (Operations::resolve_operation_items) even
    // though the mesh work itself is async, so the caller-visible selection
    // is back to what it was when this returns.
    const std::vector<std::shared_ptr<erhe::Item_base>> saved = m_context.selection->get_selected_items();
    const std::shared_ptr<erhe::Item_base> saved_active = m_context.selection->get_active_item();
    {
        Scoped_selection_change change{*m_context.selection};
        m_context.selection->set_selection(targets, targets.front());
    }
    const std::string refusal = m_context.operations->run_reporting_refusal(op);
    {
        Scoped_selection_change change{*m_context.selection};
        m_context.selection->set_selection(saved, saved_active);
    }
    return refusal;
}

auto Mcp_server::action_remesh(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    int target_vertex_count = 2000; // the range of the Operations window, as in decimate and smooth
    if (const std::string error = read_integer(args, "target_vertex_count", 50, 100000, target_vertex_count); !error.empty()) {
        return make_error_content(error);
    }
    const unsigned int target     = static_cast<unsigned int>(target_vertex_count);
    const float        anisotropy = args.value("anisotropy", 0.0f);
    const bool         regen      = args.value("regenerate_attributes", true);
    const std::string  target_error = run_geometry_op_with_target(args, [&]() {
        if (anisotropy > 0.0f) {
            m_context.operations->anisotropic_remesh(target, anisotropy, regen);
        } else {
            m_context.operations->remesh(target, regen);
        }
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({
        {"queued",                true},
        {"target_vertex_count",   target},
        {"anisotropy",            anisotropy},
        {"regenerate_attributes", regen}
    }).dump();
}

auto Mcp_server::action_decimate(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    for (const char* const gone : {"bins", "regenerate_attributes"}) {
        if (args.contains(gone)) {
            return make_error_content(fmt::format("decimate: '{}' is not an argument; it takes ratio, the share of the triangles to keep", gone));
        }
    }
    float ratio = erhe::geometry::operation::Decimate_options{}.ratio;
    if (args.contains("ratio")) {
        if (!args["ratio"].is_number()) {
            return make_error_content("decimate: ratio must be a number");
        }
        ratio = args["ratio"].get<float>();
    }
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->decimate(ratio);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({{"queued", true}, {"ratio", ratio}}).dump();
}

auto Mcp_server::action_smooth(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    int iteration_count = 5;
    if (const std::string error = read_integer(args, "iterations", 1, 50, iteration_count); !error.empty()) {
        return make_error_content(error);
    }
    const unsigned int iterations = static_cast<unsigned int>(iteration_count);
    const float        strength   = args.value("strength", 0.5f);
    const bool         regen      = args.value("regenerate_attributes", true);
    const std::string  target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->smooth(iterations, strength, regen);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({{"queued", true}, {"iterations", iterations}, {"strength", strength}, {"regenerate_attributes", regen}}).dump();
}

auto Mcp_server::action_chamfer3(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const float bevel_ratio = args.value("bevel_ratio", 0.25f);
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->chamfer3(bevel_ratio);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({{"queued", true}, {"bevel_ratio", bevel_ratio}}).dump();
}

auto Mcp_server::action_csg(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    if (m_context.selection == nullptr) {
        return make_error_content("Selection system not available");
    }
    const std::string operation = args.value("operation", "");
    if ((operation != "union") && (operation != "intersection") && (operation != "difference")) {
        return make_error_content("Invalid operation: '" + operation + "' (union, intersection, difference)");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> target_node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = target_node ? read_only_part_refusal(*target_node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("csg: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!target_node) {
        return make_error_content("Target node not found (give node_id or node_name)");
    }
    std::vector<std::shared_ptr<erhe::scene::Node>> tool_nodes;
    if (args.contains("tool_node_ids")) {
        const json& ids = args["tool_node_ids"];
        if (!ids.is_array() || ids.empty()) {
            return make_error_content("tool_node_ids must be a non-empty array of node ids");
        }
        for (const auto& id_value : ids) {
            if (!id_value.is_number_unsigned() && !id_value.is_number_integer()) {
                return make_error_content("tool_node_ids entries must be integers");
            }
            json lookup = {{"tool_node_id", to_integer<std::size_t>(id_value, "tool_node_ids")}};
            const std::shared_ptr<erhe::scene::Node> tool_node = find_node_in_scene(*sr, lookup, "tool_node_id", "tool_node_name");
            if (!tool_node) {
                return make_error_content("Tool node not found: " + id_value.dump());
            }
            tool_nodes.push_back(tool_node);
        }
    } else {
        const std::shared_ptr<erhe::scene::Node> tool_node = find_node_in_scene(*sr, args, "tool_node_id", "tool_node_name");
        if (!tool_node) {
            return make_error_content("Tool node not found (give tool_node_id / tool_node_name / tool_node_ids)");
        }
        tool_nodes.push_back(tool_node);
    }
    // A tool operand is consumed by the operation.
    if (const std::optional<std::string> layout_refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::scene::Node>>{tool_nodes}); layout_refusal.has_value()) {
        return make_error_content("csg: " + layout_refusal.value() + "; nothing was changed");
    }
    for (const std::shared_ptr<erhe::scene::Node>& tool_node : tool_nodes) {
        if (target_node == tool_node) {
            return make_error_content("Target and tool must be different nodes");
        }
    }

    // Snapshot - retarget - run - restore, like run_geometry_op_with_target,
    // but with explicit ordering: the boolean takes the FIRST item as the
    // target and the rest as tools. Binary_mesh_operation snapshots the items
    // synchronously (Operations::resolve_operation_items), so restoring the
    // selection here does not race the async operation. The boolean acts on
    // the active scene's selection bucket, so activate the target scene too.
    const std::vector<std::shared_ptr<erhe::Item_base>> saved = m_context.selection->get_selected_items();
    const std::shared_ptr<erhe::Item_base> saved_active = m_context.selection->get_active_item();
    m_context.selection->set_active_scene_root(sr->shared_from_this());
    {
        std::vector<std::shared_ptr<erhe::Item_base>> selection;
        selection.push_back(target_node);
        selection.insert(selection.end(), tool_nodes.begin(), tool_nodes.end());
        Scoped_selection_change change{*m_context.selection};
        // The target is named explicitly as the active item: the CSG target is
        // the active mesh (doc/editor/active_item.md D6), so an implicit active
        // item (the last listed) must not take the target's place here.
        m_context.selection->set_selection(selection, target_node);
    }
    const std::string refusal = m_context.operations->run_reporting_refusal([&]() {
        if      (operation == "union")        { m_context.operations->union_();       }
        else if (operation == "intersection") { m_context.operations->intersection(); }
        else                                  { m_context.operations->difference();   }
    });
    {
        Scoped_selection_change change{*m_context.selection};
        m_context.selection->set_selection(saved, saved_active);
    }
    if (!refusal.empty()) {
        return make_error_content("csg: " + refusal);
    }
    json tools = json::array();
    for (const std::shared_ptr<erhe::scene::Node>& tool_node : tool_nodes) {
        tools.push_back({{"id", tool_node->get_id()}, {"name", tool_node->get_name()}});
    }
    return make_json_content({
        {"queued",    true},
        {"operation", operation},
        {"target",    {{"id", target_node->get_id()}, {"name", target_node->get_name()}}},
        {"tools",     tools}
    }).dump();
}

auto Mcp_server::action_lattice_deform(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Lattice_deform_parameters parameters;
    bool auto_fit_cage = true;

    auto read_vec3 = [&args](const char* key, glm::vec3& out_value) -> bool {
        const json value = args.value(key, json());
        if (value.is_array() && (value.size() == 3)) {
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        }
        return false;
    };
    glm::vec3 cage_min{};
    glm::vec3 cage_max{};
    const bool has_min = read_vec3("cage_min", cage_min);
    const bool has_max = read_vec3("cage_max", cage_max);
    if (has_min != has_max) {
        return make_error_content("Give both cage_min and cage_max, or neither (auto fit)");
    }
    if (has_min) {
        parameters.cage_min = cage_min;
        parameters.cage_max = cage_max;
        auto_fit_cage = false;
    }

    if (args.contains("divisions")) {
        const json& divisions = args["divisions"];
        if (!divisions.is_array() || (divisions.size() != 3)) {
            return make_error_content("divisions must be an array of 3 integers");
        }
        for (int axis = 0; axis < 3; ++axis) {
            const json division{{"divisions", divisions[static_cast<std::size_t>(axis)]}};
            if (const std::string error = read_integer(division, "divisions", 1, Lattice_node::max_divisions, parameters.divisions[axis]); !error.empty()) {
                return make_error_content("each of " + error);
            }
        }
    }

    const std::string interpolation = args.value("interpolation", "bezier");
    if (interpolation == "trilinear") {
        parameters.interpolation = erhe::geometry::operation::Lattice_interpolation::trilinear;
    } else if (interpolation == "bezier") {
        parameters.interpolation = erhe::geometry::operation::Lattice_interpolation::bezier;
    } else {
        return make_error_content("Invalid interpolation: " + interpolation + " (trilinear, bezier)");
    }
    parameters.regenerate_attributes = args.value("regenerate_attributes", true);

    parameters.control_point_offsets.assign(
        erhe::geometry::operation::lattice_control_point_count(parameters.divisions),
        glm::vec3{0.0f}
    );
    const json offsets_json = args.value("offsets", json::array());
    if (!offsets_json.is_array() || offsets_json.empty()) {
        return make_error_content("offsets is required: [[i, j, k, dx, dy, dz], ...] control point displacements");
    }
    for (const auto& entry : offsets_json) {
        if (!entry.is_array() || (entry.size() != 6)) {
            return make_error_content("offsets entries must be [i, j, k, dx, dy, dz]");
        }
        const std::optional<std::int64_t> i_opt = to_json_integer(entry[0], 0, parameters.divisions.x);
        const std::optional<std::int64_t> j_opt = to_json_integer(entry[1], 0, parameters.divisions.y);
        const std::optional<std::int64_t> k_opt = to_json_integer(entry[2], 0, parameters.divisions.z);
        if (!i_opt.has_value() || !j_opt.has_value() || !k_opt.has_value()) {
            return make_error_content(
                fmt::format(
                    "offset index ({}, {}, {}) out of range - lattice has {}x{}x{} control points",
                    entry[0].dump(), entry[1].dump(), entry[2].dump(),
                    parameters.divisions.x + 1, parameters.divisions.y + 1, parameters.divisions.z + 1
                )
            );
        }
        const std::size_t index = erhe::geometry::operation::lattice_offset_index(
            parameters.divisions, static_cast<int>(i_opt.value()), static_cast<int>(j_opt.value()), static_cast<int>(k_opt.value())
        );
        parameters.control_point_offsets[index] = glm::vec3{entry[3].get<float>(), entry[4].get<float>(), entry[5].get<float>()};
    }

    const glm::ivec3  divisions_echo = parameters.divisions;
    const std::string target_error   = run_geometry_op_with_target(args, [&]() {
        m_context.operations->lattice_deform(std::move(parameters), auto_fit_cage);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({
        {"queued",        true},
        {"divisions",     {divisions_echo.x, divisions_echo.y, divisions_echo.z}},
        {"interpolation", interpolation},
        {"auto_fit_cage", auto_fit_cage},
        {"offset_count",  offsets_json.size()}
    }).dump();
}

auto Mcp_server::action_project_texcoords(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Project_texcoords_parameters parameters{};
    // Explicit-state rule (doc/agents/mcp_api_guidelines.md): fixed defaults here,
    // never state read from any window.
    const std::string projection = args.value("projection", "planar");
    if      (projection == "planar")      parameters.projection = erhe::geometry::operation::Texcoord_projection::planar;
    else if (projection == "cylindrical") parameters.projection = erhe::geometry::operation::Texcoord_projection::cylindrical;
    else if (projection == "spherical")   parameters.projection = erhe::geometry::operation::Texcoord_projection::spherical;
    else {
        return make_error_content("Unknown projection: " + projection + " (planar|cylindrical|spherical)");
    }
    parameters.axis = std::clamp(get_integer(args, "axis", 2), 0, 2);
    const json scale_json = args.value("scale", json::array({1.0f, 1.0f}));
    const json offset_json = args.value("offset", json::array({0.0f, 0.0f}));
    if ((!scale_json.is_array()) || (scale_json.size() != 2) || (!offset_json.is_array()) || (offset_json.size() != 2)) {
        return make_error_content("scale and offset must be [u, v] arrays");
    }
    parameters.scale  = glm::vec2{scale_json [0].get<float>(), scale_json [1].get<float>()};
    parameters.offset = glm::vec2{offset_json[0].get<float>(), offset_json[1].get<float>()};

    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->project_texcoords(parameters);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({
        {"queued",     true},
        {"projection", projection},
        {"axis",       parameters.axis}
    }).dump();
}

auto Mcp_server::action_merge_faces(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->merge_faces();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({{"queued", true}}).dump();
}

auto Mcp_server::action_delete_mesh_components(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    std::optional<erhe::geometry::Delete_context> delete_context = m_context.operations->get_mode_delete_context();
    if (args.contains("context")) {
        const std::string context_str = args.value("context", "");
        if      (context_str == "vertices")             { delete_context = erhe::geometry::Delete_context::vertices; }
        else if (context_str == "edges")                { delete_context = erhe::geometry::Delete_context::edges; }
        else if (context_str == "faces")                { delete_context = erhe::geometry::Delete_context::faces; }
        else if (context_str == "only_edges_and_faces") { delete_context = erhe::geometry::Delete_context::only_edges_and_faces; }
        else if (context_str == "only_faces")           { delete_context = erhe::geometry::Delete_context::only_faces; }
        else {
            return make_error_content("Invalid context: " + context_str + " (vertices, edges, faces, only_edges_and_faces, only_faces)");
        }
    }
    if (!delete_context.has_value()) {
        return make_error_content("delete_mesh_components needs a mesh component mode (set_mesh_component_mode vertex / edge / face)");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->delete_components(delete_context.value());
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Delete needs a live selection in the component mode its context reads (vertices: vertex, edges / only_edges_and_faces: edge, faces / only_faces: face)");
    }
    return make_json_content({{"queued", true}, {"context", args.value("context", std::string{"by_mode"})}}).dump();
}

auto Mcp_server::action_dissolve_mesh_components(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    // Explicit-state rule (doc/agents/mcp_api_guidelines.md): the option
    // defaults are the library defaults, never the Operations window's widgets.
    std::string kind = args.value("kind", "");
    if (kind.empty() && (m_context.mesh_component_selection != nullptr)) {
        switch (m_context.mesh_component_selection->get_mode()) {
            case Mesh_component_mode::vertex: kind = "vertices"; break;
            case Mesh_component_mode::edge:   kind = "edges";    break;
            case Mesh_component_mode::face:   kind = "faces";    break;
            default:                                             break;
        }
    }
    bool queued = false;
    std::function<void()> op;
    json result = {{"queued", true}, {"kind", kind}};
    if (kind == "faces") {
        erhe::geometry::operation::Dissolve_faces_options options{};
        options.dissolve_vertices = args.value("dissolve_vertices", options.dissolve_vertices);
        result["dissolve_vertices"] = options.dissolve_vertices;
        op = [&, options]() { queued = m_context.operations->dissolve_faces(options); };
    } else if (kind == "edges") {
        erhe::geometry::operation::Dissolve_edges_options options{};
        options.dissolve_vertices       = args.value("dissolve_vertices",       options.dissolve_vertices);
        options.preserve_quads          = args.value("preserve_quads",          options.preserve_quads);
        options.angle_threshold_degrees = args.value("angle_threshold_degrees", options.angle_threshold_degrees);
        options.face_split              = args.value("face_split",              options.face_split);
        result["dissolve_vertices"]       = options.dissolve_vertices;
        result["preserve_quads"]          = options.preserve_quads;
        result["angle_threshold_degrees"] = options.angle_threshold_degrees;
        result["face_split"]              = options.face_split;
        op = [&, options]() { queued = m_context.operations->dissolve_edges(options); };
    } else if (kind == "vertices") {
        erhe::geometry::operation::Dissolve_vertices_options options{};
        options.face_split    = args.value("face_split",    options.face_split);
        options.boundary_tear = args.value("boundary_tear", options.boundary_tear);
        result["face_split"]    = options.face_split;
        result["boundary_tear"] = options.boundary_tear;
        op = [&, options]() { queued = m_context.operations->dissolve_vertices(options); };
    } else if (kind.empty()) {
        return make_error_content("dissolve_mesh_components needs a mesh component mode (set_mesh_component_mode vertex / edge / face) or kind");
    } else {
        return make_error_content("Invalid kind: " + kind + " (faces, edges, vertices)");
    }
    const std::string target_error = run_geometry_op_with_target(args, op);
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Dissolve " + kind + " needs a live selection in the matching component mode (faces: face, edges: edge, vertices: vertex)");
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_dissolve_limited(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Dissolve_limited_options options{};
    options.angle_limit_degrees = args.value("angle_limit_degrees", options.angle_limit_degrees);
    options.dissolve_boundaries = args.value("dissolve_boundaries", options.dissolve_boundaries);
    options.delimit_winding     = args.value("delimit_winding",     options.delimit_winding);
    options.delimit_crease      = args.value("delimit_crease",      options.delimit_crease);
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->dissolve_limited(options);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Limited dissolve: nothing selected (select mesh nodes, or components in a component mode)");
    }
    return make_json_content({
        {"queued",              true},
        {"angle_limit_degrees", options.angle_limit_degrees},
        {"dissolve_boundaries", options.dissolve_boundaries},
        {"delimit_winding",     options.delimit_winding},
        {"delimit_crease",      options.delimit_crease}
    }).dump();
}

auto Mcp_server::action_merge_mesh_vertices(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    // Explicit-state rule (doc/agents/mcp_api_guidelines.md): the option
    // defaults are the library defaults, never the Operations window's widgets.
    erhe::geometry::operation::Merge_vertices_options options{};
    const std::string type_str = args.value("type", std::string{"at_center"});
    if      (type_str == "at_center")   { options.type = erhe::geometry::operation::Merge_type::at_center; }
    else if (type_str == "at_position") { options.type = erhe::geometry::operation::Merge_type::at_position; }
    else if (type_str == "at_first")    { options.type = erhe::geometry::operation::Merge_type::at_first; }
    else if (type_str == "at_last")     { options.type = erhe::geometry::operation::Merge_type::at_last; }
    else if (type_str == "collapse")    { options.type = erhe::geometry::operation::Merge_type::collapse; }
    else {
        return make_error_content("Invalid type: " + type_str + " (at_center, at_position, at_first, at_last, collapse)");
    }
    if (options.type == erhe::geometry::operation::Merge_type::at_position) {
        if (!args.contains("position") || !args["position"].is_array() || (args["position"].size() != 3)) {
            return make_error_content("type at_position needs position [x, y, z] (mesh-local)");
        }
        const json& position = args["position"];
        options.position = GEO::vec3f{position[0].get<float>(), position[1].get<float>(), position[2].get<float>()};
    }
    options.merge_uvs = args.value("merge_uvs", options.merge_uvs);
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->merge_vertices(options, std::nullopt);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Merge needs a live selection in a mesh component mode (vertex, edge or face)");
    }
    json result = {{"queued", true}, {"type", type_str}, {"merge_uvs", options.merge_uvs}};
    if (options.type == erhe::geometry::operation::Merge_type::at_position) {
        result["position"] = {options.position.x, options.position.y, options.position.z};
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_merge_mesh_by_distance(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Merge_by_distance_options options{};
    options.threshold          = args.value("threshold",          options.threshold);
    options.use_centroid       = args.value("use_centroid",       options.use_centroid);
    options.include_unselected = args.value("include_unselected", options.include_unselected);
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->merge_by_distance(options);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Merge by distance: nothing selected (select mesh nodes, or components in a component mode)");
    }
    return make_json_content({
        {"queued",             true},
        {"threshold",          options.threshold},
        {"use_centroid",       options.use_centroid},
        {"include_unselected", options.include_unselected}
    }).dump();
}

auto Mcp_server::action_subdivide_mesh_edges(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    // Explicit-state rule (doc/agents/mcp_api_guidelines.md): the option
    // defaults are the library defaults, never the Operations window's widgets.
    erhe::geometry::operation::Subdivide_edges_options options{};
    options.cuts       = get_integer(args, "cuts",       options.cuts);
    options.smoothness = args.value("smoothness", options.smoothness);
    options.only_quads = args.value("only_quads", options.only_quads);
    if ((options.cuts < 1) || (options.cuts > 500)) {
        return make_error_content("cuts must be in [1, 500]");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->subdivide_edges(options);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Subdivide edges needs a live selection in a mesh component mode (vertex, edge or face)");
    }
    return make_json_content({
        {"queued",     true},
        {"cuts",       options.cuts},
        {"smoothness", options.smoothness},
        {"only_quads", options.only_quads}
    }).dump();
}

auto Mcp_server::action_catmull_clark(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    // Explicit-state rule (doc/agents/mcp_api_guidelines.md): the argument default is
    // fixed here, never read from the Operations window's Generate UVs checkbox.
    const bool generate_texcoords = args.value("generate_texcoords", true);
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        m_context.operations->catmull_clark(generate_texcoords);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    return make_json_content({{"queued", true}, {"generate_texcoords", generate_texcoords}}).dump();
}

auto Mcp_server::action_generate_texture_coordinates(const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::size_t texcoord_slot   = get_integer(args, "texcoord_slot", std::size_t{0});
    const float       hard_angles_deg = args.value("hard_angles_deg", 45.0f);
    const int         parameterizer   = get_integer(args, "parameterizer", 3);
    const int         packer          = get_integer(args, "packer", 2);
    const std::string refusal = m_context.operations->run_reporting_refusal([&]() {
        m_context.operations->make_atlas(texcoord_slot, hard_angles_deg, parameterizer, packer);
    });
    if (!refusal.empty()) {
        return make_error_content(refusal);
    }
    return make_json_content({
        {"queued",          true},
        {"texcoord_slot",   texcoord_slot},
        {"hard_angles_deg", hard_angles_deg},
        {"parameterizer",   parameterizer},
        {"packer",          packer}
    }).dump();
}

auto Mcp_server::action_set_transform_reference_mode(const json& args) -> std::string
{
    if (m_context.transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    const std::string mode_str = args.value("mode", "");
    Transform_reference_mode mode = Transform_reference_mode::global;
    if      (mode_str == "global")    { mode = Transform_reference_mode::global;    }
    else if (mode_str == "world")     { mode = Transform_reference_mode::global;    } // alias for global
    else if (mode_str == "local")     { mode = Transform_reference_mode::local;     }
    else if (mode_str == "reference") { mode = Transform_reference_mode::reference; }
    else if (mode_str == "selection") { mode = Transform_reference_mode::selection; }
    else if (mode_str == "bbox")      { mode = Transform_reference_mode::bbox;      }
    else {
        return make_error_content("Invalid mode: " + mode_str + " (global/world, local, reference, selection, bbox)");
    }

    Transform_tool_shared& shared = m_context.transform_tool->shared;
    shared.settings.reference_mode = mode;

    json result = {{"mode", mode_str}};

    if (mode == Transform_reference_mode::reference) {
        const std::string scene_name = args.value("scene_name", "");
        std::shared_ptr<erhe::scene::Node> ref_node;
        if (!scene_name.empty()) {
            Scene_root* sr = find_scene(scene_name);
            if (sr != nullptr) {
                ref_node = find_node_in_scene(*sr, args, "reference_node_id", "reference_node_name");
            }
        } else if (m_context.app_scenes != nullptr) {
            for (const auto& sr : m_context.app_scenes->get_scene_roots()) {
                ref_node = find_node_in_scene(*sr, args, "reference_node_id", "reference_node_name");
                if (ref_node) {
                    break;
                }
            }
        }
        if (ref_node) {
            shared.reference_node = ref_node;
            result["reference_node"] = ref_node->get_name();
        } else if (args.contains("reference_node_id") || args.contains("reference_node_name")) {
            return make_error_content("Reference node not found (give reference_node_id or reference_node_name)");
        }
    }

    if (args.contains("edge_normal_blend")) {
        shared.settings.edge_normal_blend = args.value("edge_normal_blend", 0.5f);
    }

    m_context.transform_tool->on_reference_settings_changed();
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_transform_mode(const json& args) -> std::string
{
    if (m_context.editor_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    if (!args.contains("mode") && !args.contains("geometry_edit_mode")) {
        return make_error_content("Give mode and / or geometry_edit_mode");
    }
    // The setting of the active component mode: corner mode has its own.
    const bool is_corner_mode =
        (m_context.mesh_component_selection != nullptr) &&
        (m_context.mesh_component_selection->get_mode() == Mesh_component_mode::corner);
    Mesh_transform_mode mode = get_component_transform_mode(m_context);
    if (args.contains("mode")) {
        const json& value = args.at("mode");
        if (!value.is_string() || !::from_string(value.get<std::string>(), mode)) {
            return make_error_content("Invalid mode: " + value.dump() + " (move, extrude, extrude_group_normal, extrude_vertex_normal, edge_slide, vertex_slide, rotate_normals, rotate_frames)");
        }
        if (is_corner_mode && !is_frame_transform_mode(mode)) {
            return make_error_content("Corner mode has the transform modes rotate_normals and rotate_frames, not " + value.dump());
        }
    }
    Geometry_edit_mode geometry_edit_mode = m_context.editor_settings->geometry_edit_mode;
    if (args.contains("geometry_edit_mode")) {
        const json& value = args.at("geometry_edit_mode");
        if (!value.is_string() || !::from_string(value.get<std::string>(), geometry_edit_mode)) {
            return make_error_content("Invalid geometry_edit_mode: " + value.dump() + " (shared, fork)");
        }
    }
    if (args.contains("mode")) {
        (is_corner_mode ? m_context.editor_settings->corner_transform_mode : m_context.editor_settings->transform_mode) = mode;
        if (m_context.transform_tool != nullptr) {
            m_context.transform_tool->on_component_transform_mode_changed();
        }
    }
    m_context.editor_settings->geometry_edit_mode = geometry_edit_mode;
    if (m_context.app_settings != nullptr) {
        m_context.app_settings->settings_store().touch();
    }
    return make_json_content(json{{"mode", std::string{::to_string(mode)}}, {"geometry_edit_mode", std::string{::to_string(geometry_edit_mode)}}}).dump();
}

auto Mcp_server::action_set_item_placement_mode(const json& args) -> std::string
{
    if (m_context.editor_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    // Without a mode the call reads the setting.
    if (args.contains("mode")) {
        const std::string   mode_str = args.value("mode", "");
        Item_placement_mode mode     = Item_placement_mode::avoid_intersection;
        if (!::from_string(mode_str, mode)) {
            return make_error_content("Invalid mode: " + mode_str + " (origin, avoid_intersection)");
        }
        m_context.editor_settings->item_placement.mode = mode;
        if (m_context.app_settings != nullptr) {
            m_context.app_settings->settings_store().touch();
        }
    }
    return make_json_content(json{{"mode", std::string{::to_string(m_context.editor_settings->item_placement.mode)}}}).dump();
}

auto Mcp_server::action_slide_mesh_components(const json& args) -> std::string
{
    // The numeric form of the slides (doc/plans/mesh_modeling.md D6, section
    // 4.6): begin, one step, commit - one undo entry. Explicit-state rule
    // (doc/agents/mcp_api_guidelines.md): the option defaults are fixed here.
    if (m_context.transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    if ((m_context.mesh_component_selection == nullptr) || !is_topology_edit_mode(m_context.mesh_component_selection->get_mode())) {
        return make_error_content("slide_mesh_components needs a mesh component mode (vertex, edge or face) with a live selection");
    }
    const std::string kind_str = args.value("kind", std::string{"edge"});
    Scalar_edit_kind  kind     = Scalar_edit_kind::edge_slide;
    if (kind_str == "edge") {
        kind = Scalar_edit_kind::edge_slide;
    } else if (kind_str == "vertex") {
        kind = Scalar_edit_kind::vertex_slide;
    } else {
        return make_error_content("Invalid kind: " + kind_str + " (edge, vertex)");
    }
    if (!args.contains("factor") || !args["factor"].is_number()) {
        return make_error_content("factor (number) is required");
    }
    Scalar_input input{};
    input.factor  = args["factor"].get<float>();
    input.even    = args.value("even",    false);
    input.flipped = args.value("flipped", false);
    input.clamp   = args.value("clamp",   true);
    if (args.contains("direction")) {
        const json& direction = args["direction"];
        if (!direction.is_array() || (direction.size() != 3)) {
            return make_error_content("direction must be [x, y, z] (world space)");
        }
        input.drag_direction_world = glm::vec3{direction[0].get<float>(), direction[1].get<float>(), direction[2].get<float>()};
    } else if (kind == Scalar_edit_kind::vertex_slide) {
        return make_error_content("kind vertex needs direction [x, y, z] (world space) for the neighbour pick");
    }

    Scalar_edit_result result{};
    std::string        error;
    if (!m_context.transform_tool->run_scalar_edit(kind, input, result, error)) {
        return make_error_content(error);
    }
    json out = {
        {"kind",           kind_str},
        {"factor",         input.factor},
        {"even",           input.even},
        {"flipped",        input.flipped},
        {"clamp",          input.clamp},
        {"slide_vertices", result.slide_vertices},
        {"moved_vertices", result.moved_vertices},
        {"queued",         result.moved_vertices > 0}
    };
    if (kind == Scalar_edit_kind::edge_slide) {
        out["loops"] = result.loops;
    }
    return make_json_content(out).dump();
}

auto Mcp_server::action_cancel_component_edit(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    // The knife mode edits nothing before its confirm; cancelling it ends it.
    const bool knife_cancelled = (m_context.mesh_component_selection_tool != nullptr) && m_context.mesh_component_selection_tool->cancel_knife();
    const bool cancelled       = knife_cancelled || m_context.transform_tool->cancel_component_edit();
    return make_json_content(json{{"cancelled", cancelled}}).dump();
}

auto Mcp_server::action_loop_cut_mesh(const json& args) -> std::string
{
    // The numeric loop cut (doc/plans/mesh_modeling.md D6, section 4.5;
    // doc/editor/mesh_modeling.md): cut the edge ring through edge, slide the
    // new loops by factor, commit - one undo entry. Explicit-state rule
    // (doc/agents/mcp_api_guidelines.md): the option defaults are fixed here.
    Mesh_component_selection*      selection = m_context.mesh_component_selection;
    Mesh_component_selection_tool* tool      = m_context.mesh_component_selection_tool;
    if ((selection == nullptr) || (tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_topology_edit_mode(selection->get_mode())) {
        return make_error_content("loop_cut_mesh needs a vertex, edge or face mode (set_mesh_component_mode)");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("loop_cut_mesh: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::vector<Mesh_component_target> targets;
    append_mesh_component_targets(erhe::scene::get_mesh(node.get()), targets);
    const Mesh_component_target* target = nullptr;
    for (const Mesh_component_target& candidate : targets) {
        if (candidate.primitive_index == primitive_index) {
            target = &candidate;
            break;
        }
    }
    if (target == nullptr) {
        return make_error_content("Node has no component-selectable mesh primitive at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    if (!args.contains("edge") || !args["edge"].is_array() || (args["edge"].size() != 2)) {
        return make_error_content("edge (a [v0, v1] vertex-index pair) is required");
    }
    const GEO::index_t v0           = to_integer<GEO::index_t>(args["edge"][0], "edge");
    const GEO::index_t v1           = to_integer<GEO::index_t>(args["edge"][1], "edge");
    const GEO::index_t vertex_count = target->geometry->get_mesh().vertices.nb();
    if ((v0 >= vertex_count) || (v1 >= vertex_count) || (v0 == v1)) {
        return make_error_content("edge vertices must be two distinct indices below vertex_count " + std::to_string(vertex_count));
    }
    const int cuts = get_integer(args, "cuts", 1);
    if ((cuts < 1) || (cuts > 500)) {
        return make_error_content("cuts must be in [1, 500]");
    }
    const float  smoothness = args.value("smoothness", 0.0f);
    Scalar_input slide{};
    slide.factor  = args.value("factor",  0.0f);
    slide.even    = args.value("even",    false);
    slide.flipped = args.value("flipped", false);
    slide.clamp   = true;
    if ((slide.factor < -1.0f) || (slide.factor > 1.0f)) {
        return make_error_content("factor must be in [-1, 1]");
    }

    Loop_cut_result result{};
    std::string     error;
    if (!tool->loop_cut(*target, make_edge_key(v0, v1), cuts, smoothness, slide, result, error)) {
        return make_error_content(error);
    }
    const GEO::Mesh& after_mesh = target->mesh->get_primitives()[primitive_index].primitive->render_shape->get_geometry_const()->get_mesh();
    json out = mesh_component_selection_json(*selection);
    out["cuts"]           = cuts;
    out["smoothness"]     = smoothness;
    out["factor"]         = slide.factor;
    out["even"]           = slide.even;
    out["flipped"]        = slide.flipped;
    out["ring_length"]    = result.ring_length;
    out["ring_closed"]    = (result.ring_shape == erhe::geometry::Walk_shape::closed);
    out["inner_edges"]    = result.inner_edges;
    out["slide_vertices"] = result.slide_vertices;
    out["moved_vertices"] = result.moved_vertices;
    out["loops"]          = result.loops;
    out["vertex_count"]   = after_mesh.vertices.nb();
    out["edge_count"]     = after_mesh.edges.nb();
    out["facet_count"]    = after_mesh.facets.nb();
    out["queued"]         = true;
    return make_json_content(out).dump();
}

auto Mcp_server::action_knife_cut_mesh(const json& args) -> std::string
{
    // The numeric knife (doc/plans/mesh_modeling.md D6, section 4.7;
    // doc/editor/mesh_modeling.md): one polyline of cut points in mesh space,
    // cut and committed as one undo entry. Explicit-state rule
    // (doc/agents/mcp_api_guidelines.md): the option defaults are fixed here.
    Mesh_component_selection*      selection = m_context.mesh_component_selection;
    Mesh_component_selection_tool* tool      = m_context.mesh_component_selection_tool;
    if ((selection == nullptr) || (tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    if (!is_topology_edit_mode(selection->get_mode())) {
        return make_error_content("knife_cut_mesh needs a vertex, edge or face mode (set_mesh_component_mode)");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("knife_cut_mesh: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::vector<Mesh_component_target> targets;
    append_mesh_component_targets(erhe::scene::get_mesh(node.get()), targets);
    const Mesh_component_target* target = nullptr;
    for (const Mesh_component_target& candidate : targets) {
        if (candidate.primitive_index == primitive_index) {
            target = &candidate;
            break;
        }
    }
    if (target == nullptr) {
        return make_error_content("Node has no component-selectable mesh primitive at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    const erhe::geometry::Geometry& geometry     = *target->geometry;
    const GEO::Mesh&                geo_mesh     = geometry.get_mesh();
    const GEO::index_t              vertex_count = geo_mesh.vertices.nb();

    const auto read_vec3 = [](const json& value, glm::vec3& out) -> bool {
        if (!value.is_array() || (value.size() != 3)) {
            return false;
        }
        out = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        return true;
    };
    const auto vertex_position = [&geo_mesh](const GEO::index_t vertex) -> glm::vec3 {
        return erhe::geometry::to_glm_vec3(erhe::geometry::get_pointf(geo_mesh.vertices, vertex));
    };

    if (!args.contains("points") || !args["points"].is_array() || args["points"].empty()) {
        return make_error_content("points (a list of cut points) is required");
    }
    std::vector<erhe::geometry::operation::Knife_point> points;
    for (std::size_t i = 0, end = args["points"].size(); i < end; ++i) {
        const json&       entry  = args["points"][i];
        const std::string prefix = "points[" + std::to_string(i) + "]: ";
        const std::string snap   = entry.value("snap", "facet");
        erhe::geometry::operation::Knife_point point{};
        glm::vec3  position{0.0f};
        const bool has_position = entry.contains("position") && read_vec3(entry["position"], position);
        if (entry.contains("position") && !has_position) {
            return make_error_content(prefix + "position must be [x, y, z]");
        }
        if (snap == "vertex") {
            const GEO::index_t vertex = get_integer(entry, "vertex", GEO::NO_INDEX);
            if (vertex >= vertex_count) {
                return make_error_content(prefix + "vertex must be below vertex_count " + std::to_string(vertex_count));
            }
            point.snap   = erhe::geometry::operation::Knife_snap::vertex;
            point.vertex = vertex;
            if (!has_position) {
                position = vertex_position(vertex);
            }
        } else if (snap == "edge") {
            if (!entry.contains("edge") || !entry["edge"].is_array() || (entry["edge"].size() != 2)) {
                return make_error_content(prefix + "edge (a [v0, v1] vertex-index pair) is required for an edge point");
            }
            const GEO::index_t v0 = to_integer<GEO::index_t>(entry["edge"][0], "edge");
            const GEO::index_t v1 = to_integer<GEO::index_t>(entry["edge"][1], "edge");
            if ((v0 >= vertex_count) || (v1 >= vertex_count) || (v0 == v1) || (geometry.get_edge(v0, v1) == GEO::NO_EDGE)) {
                return make_error_content(prefix + "(" + std::to_string(v0) + ", " + std::to_string(v1) + ") is not an edge");
            }
            point.snap    = erhe::geometry::operation::Knife_snap::edge;
            point.edge_v0 = v0;
            point.edge_v1 = v1;
            if (!has_position) {
                position = 0.5f * (vertex_position(v0) + vertex_position(v1));
            }
        } else if (snap == "facet") {
            const GEO::index_t facet = get_integer(entry, "facet", GEO::NO_INDEX);
            if (facet >= geo_mesh.facets.nb()) {
                return make_error_content(prefix + "facet must be below facet_count " + std::to_string(geo_mesh.facets.nb()));
            }
            if (!has_position) {
                return make_error_content(prefix + "position is required for a facet point");
            }
            point.snap  = erhe::geometry::operation::Knife_snap::facet;
            point.facet = facet;
        } else {
            return make_error_content(prefix + "snap must be vertex, edge or facet");
        }
        point.position = GEO::vec3f{position.x, position.y, position.z};
        points.push_back(point);
    }

    erhe::geometry::operation::Knife_options options{};
    options.cut_through    = args.value("cut_through", false);
    options.close_polyline = args.value("close",       false);

    std::optional<erhe::geometry::operation::Knife_view> view{};
    if (args.contains("view")) {
        const json& view_json = args["view"];
        glm::vec3 eye      {0.0f};
        glm::vec3 direction{0.0f};
        if (!view_json.contains("eye") || !read_vec3(view_json["eye"], eye)) {
            return make_error_content("view.eye ([x, y, z] world) is required");
        }
        if (!view_json.contains("direction") || !read_vec3(view_json["direction"], direction)) {
            return make_error_content("view.direction ([x, y, z] world) is required");
        }
        if (!view_json.contains("clip_from_world") || !view_json["clip_from_world"].is_array() || (view_json["clip_from_world"].size() != 16)) {
            return make_error_content("view.clip_from_world (16 floats, column-major) is required");
        }
        glm::mat4 clip_from_world{1.0f};
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                clip_from_world[column][row] = view_json["clip_from_world"][static_cast<std::size_t>((column * 4) + row)].get<float>();
            }
        }
        const float width  = view_json.value("viewport_width",  1.0f);
        const float height = view_json.value("viewport_height", 1.0f);
        if ((width <= 0.0f) || (height <= 0.0f)) {
            return make_error_content("view.viewport_width and view.viewport_height must be positive");
        }
        view = make_knife_view(
            clip_from_world,
            eye,
            direction,
            view_json.value("perspective", true) ? Knife_projection::perspective : Knife_projection::orthographic,
            width,
            height,
            *node
        );
    }

    Knife_cut_result result{};
    std::string      error;
    if (!tool->knife_cut(*target, view.has_value() ? &view.value() : nullptr, points, options, result, error)) {
        return make_error_content(error);
    }
    const GEO::Mesh& after_mesh = target->mesh->get_primitives()[primitive_index].primitive->render_shape->get_geometry_const()->get_mesh();
    json out = mesh_component_selection_json(*selection);
    out["changed"]      = result.changed;
    out["cut_vertices"] = result.cut_vertices;
    out["cut_edges"]    = result.cut_edges;
    out["cut_through"]  = options.cut_through;
    out["close"]        = options.close_polyline;
    out["vertex_count"] = after_mesh.vertices.nb();
    out["edge_count"]   = after_mesh.edges.nb();
    out["facet_count"]  = after_mesh.facets.nb();
    out["queued"]       = result.changed;
    return make_json_content(out).dump();
}

namespace {

// The limit of the amount of a numeric inset or bevel and what sets it; infinity is no JSON number, so no limit is null.
void add_amount_limit(json& out, const char* const limit_key, const Amount_limit& limit, const float used)
{
    using erhe::geometry::operation::Limit_cause;
    out[limit_key]     = std::isfinite(limit.limit) ? json(limit.limit) : json(nullptr);
    out["limited"]     = (used < limit.asked);
    out["limit_cause"] = editor::c_str(limit.cause);
    if (limit.cause == Limit_cause::edge) {
        out["limit_edge_length"] = limit.edge_length;
    }
    if (limit.facet != GEO::NO_INDEX) {
        out["limit_facet"] = limit.facet;
    }
}

} // anonymous namespace

auto Mcp_server::action_inset_mesh_faces(const json& args) -> std::string
{
    // The numeric inset (doc/plans/mesh_modeling.md D6, section 4.8;
    // doc/editor/mesh_modeling.md): topology, placement and commit in one
    // call, one undo entry. Explicit-state rule (doc/agents/mcp_api_guidelines.md):
    // the option defaults are the library defaults, never the Operations
    // window's widgets.
    Mesh_component_selection*      selection = m_context.mesh_component_selection;
    Mesh_component_selection_tool* tool      = m_context.mesh_component_selection_tool;
    if ((selection == nullptr) || (tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    if (selection->get_mode() != Mesh_component_mode::face) {
        return make_error_content("inset_mesh_faces needs face mode (set_mesh_component_mode)");
    }
    erhe::geometry::operation::Inset_faces_options options{};
    options.thickness       = args.value("thickness",       options.thickness);
    options.depth           = args.value("depth",           options.depth);
    options.boundary        = args.value("boundary",        options.boundary);
    options.even_offset     = args.value("even_offset",     options.even_offset);
    options.relative_offset = args.value("relative_offset", options.relative_offset);
    options.edge_rail       = args.value("edge_rail",       options.edge_rail);
    options.outset          = args.value("outset",          options.outset);
    options.individual      = args.value("individual",      options.individual);
    options.interpolate     = args.value("interpolate",     options.interpolate);

    Inset_result result{};
    std::string  error;
    if (!tool->inset(options, result, error)) {
        return make_error_content(error);
    }
    json out = mesh_component_selection_json(*selection);
    out["thickness"]      = options.thickness;
    out["depth"]          = options.depth;
    out["changed"]        = result.changed;
    out["inset_vertices"] = result.inset_vertices;
    out["inset_facets"]   = result.inset_facets;
    out["rim_facets"]     = result.rim_facets;
    out["queued"]         = result.changed;
    out["thickness_used"] = result.thickness_used;
    add_amount_limit(out, "thickness_limit", result.limit, result.thickness_used);
    // The counts of the live entry's mesh primitive (the result when changed).
    for (const Mesh_component_entry& entry : selection->get_entries()) {
        if (!selection->is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!geometry) {
            continue;
        }
        const GEO::Mesh& mesh = geometry->get_mesh();
        out["vertex_count"] = mesh.vertices.nb();
        out["edge_count"]   = mesh.edges.nb();
        out["facet_count"]  = mesh.facets.nb();
        break;
    }
    return make_json_content(out).dump();
}

auto Mcp_server::action_bevel_mesh_edges(const json& args) -> std::string
{
    // The numeric bevel (doc/plans/mesh_modeling.md D6, section 4.9 M13a, M13b;
    // doc/editor/mesh_modeling.md): topology, placement and commit in one
    // call, one undo entry. Explicit-state rule (doc/agents/mcp_api_guidelines.md):
    // the option defaults are those of make_bevel_options(), never the Operations
    // window's widgets.
    Mesh_component_selection*      selection = m_context.mesh_component_selection;
    Mesh_component_selection_tool* tool      = m_context.mesh_component_selection_tool;
    if ((selection == nullptr) || (tool == nullptr)) {
        return make_error_content("Mesh component selection not available");
    }
    const Mesh_component_mode mode = selection->get_mode();
    if (!is_topology_edit_mode(mode)) {
        return make_error_content("bevel_mesh_edges needs vertex, edge or face mode (set_mesh_component_mode)");
    }
    erhe::geometry::operation::Bevel_edges_options options = make_bevel_options();
    options.amount     = args.value("amount",     options.amount);
    options.loop_slide = args.value("loop_slide", options.loop_slide);
    options.segments   = get_integer(args, "segments",   options.segments);
    options.profile    = args.value("profile",    options.profile);
    if ((options.segments < 1) || (options.segments > 1000)) {
        return make_error_content("bevel_mesh_edges: segments must be 1 .. 1000");
    }
    if (!(options.profile >= 0.0f) || !(options.profile <= 1.0f)) {
        return make_error_content("bevel_mesh_edges: profile must be 0 .. 1");
    }
    const std::string offset_type = args.value("offset_type", std::string{"offset"});
    if (offset_type == "offset") {
        options.offset_type = erhe::geometry::operation::Bevel_offset_type::offset;
    } else if (offset_type == "width") {
        options.offset_type = erhe::geometry::operation::Bevel_offset_type::width;
    } else {
        return make_error_content("bevel_mesh_edges: offset_type must be 'offset' or 'width'");
    }
    const std::string shading = args.value("shading", std::string{"smooth"});
    if (shading == "smooth") {
        options.shading = erhe::geometry::operation::Bevel_shading::smooth;
    } else if (shading == "flat") {
        options.shading = erhe::geometry::operation::Bevel_shading::flat;
    } else {
        return make_error_content("bevel_mesh_edges: shading must be 'smooth' or 'flat'");
    }
    const std::string corner = args.value("corner", std::string{"sharp"});
    if (corner == "sharp") {
        options.corner = erhe::geometry::operation::Bevel_corner::sharp;
    } else if (corner == "round") {
        options.corner = erhe::geometry::operation::Bevel_corner::round;
    } else {
        return make_error_content("bevel_mesh_edges: corner must be 'sharp' or 'round'");
    }
    options.spread = args.value("spread", options.spread);
    if (!(options.spread >= 0.0f) || !(options.spread <= c_bevel_max_spread)) {
        return make_error_content(fmt::format("bevel_mesh_edges: spread must be 0 .. {}", c_bevel_max_spread));
    }

    Bevel_result result{};
    std::string  error;
    if (!tool->bevel(options, result, error)) {
        return make_error_content("bevel_mesh_edges: " + error);
    }
    json out = mesh_component_selection_json(*selection);
    out["amount"]            = options.amount;
    out["offset_type"]       = offset_type;
    out["shading"]           = shading;
    out["corner"]            = corner;
    out["spread"]            = options.spread;
    out["round_corners"]     = result.round_corners;
    out["loop_slide"]        = options.loop_slide;
    out["segments"]          = options.segments;
    out["profile"]           = options.profile;
    out["changed"]           = result.changed;
    out["beveled_edges"]     = result.beveled_edges;
    out["boundary_vertices"] = result.boundary_vertices;
    out["edge_facets"]       = result.edge_facets;
    out["vertex_facets"]     = result.vertex_facets;
    out["queued"]            = result.changed;
    out["amount_used"]       = result.amount_used;
    add_amount_limit(out, "amount_limit", result.limit, result.amount_used);
    // The counts of the live entry's mesh primitive (the result when changed).
    for (const Mesh_component_entry& entry : selection->get_entries()) {
        if (!selection->is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!geometry) {
            continue;
        }
        const GEO::Mesh& mesh = geometry->get_mesh();
        out["vertex_count"] = mesh.vertices.nb();
        out["edge_count"]   = mesh.edges.nb();
        out["facet_count"]  = mesh.facets.nb();
        break;
    }
    return make_json_content(out).dump();
}

auto Mcp_server::action_set_gizmo_visibility(const json& args) -> std::string
{
    // Headless-scriptable equivalent of activating the Move/Rotate/Scale tool (or clicking
    // the viewport-toolbar gizmo toggles): tool activation is otherwise reachable only
    // through the hotbar / mouse UI.
    if (m_context.transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    Transform_tool_settings& settings = m_context.transform_tool->shared.settings;
    if (args.contains("translate")) {
        settings.show_translate = args.value("translate", settings.show_translate);
    }
    if (args.contains("rotate")) {
        settings.show_rotate = args.value("rotate", settings.show_rotate);
    }
    if (args.contains("scale")) {
        settings.show_scale = args.value("scale", settings.show_scale);
    }
    const std::string scale_gizmo_mode_str = args.value("scale_gizmo_mode", "");
    if (scale_gizmo_mode_str == "basic") {
        settings.scale_gizmo_mode = Scale_gizmo_mode::basic;
    } else if (scale_gizmo_mode_str == "bounding_box") {
        settings.scale_gizmo_mode = Scale_gizmo_mode::bounding_box;
    } else if (!scale_gizmo_mode_str.empty()) {
        return make_error_content("Invalid scale_gizmo_mode: " + scale_gizmo_mode_str + " (basic, bounding_box)");
    }
    m_context.transform_tool->update_visibility();

    json result;
    result["translate"]        = settings.show_translate;
    result["rotate"]           = settings.show_rotate;
    result["scale"]            = settings.show_scale;
    result["scale_gizmo_mode"] = (settings.scale_gizmo_mode == Scale_gizmo_mode::bounding_box) ? "bounding_box" : "basic";
    return make_json_content(result).dump();
}

auto Mcp_server::query_transform_state(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    const Transform_tool_shared& shared = m_context.transform_tool->shared;

    json result;
    result["reference_mode"]         = transform_reference_mode_lc(shared.settings.reference_mode);
    result["edge_normal_blend"]      = shared.settings.edge_normal_blend;
    result["use_anchor_orientation"] = shared.settings.use_anchor_orientation();
    result["component_mode"]         = shared.component_mode;
    result["selected_node_count"]    = shared.entries.size();

    const std::shared_ptr<erhe::scene::Node> ref_node = shared.reference_node.lock();
    if (ref_node) {
        result["reference_node"] = {{"name", ref_node->get_name()}, {"id", ref_node->get_id()}};
    } else {
        result["reference_node"] = nullptr;
    }

    if (m_context.editor_settings != nullptr) {
        result["transform_mode"] = std::string{::to_string(get_component_transform_mode(m_context))};
    }

    // The resolved gizmo anchor frame in world space (origin + orientation the
    // gizmo and the local-space numeric edits operate in).
    const erhe::scene::Trs_transform& anchor = shared.world_from_anchor;
    const glm::vec3 t = anchor.get_translation();
    const glm::quat r = anchor.get_rotation();
    result["anchor_frame"] = {
        {"translation",   {t.x, t.y, t.z}},
        {"rotation_xyzw", {r.x, r.y, r.z, r.w}}
    };
    result["component_edit"] = component_edit_state_to_json(m_context.transform_tool->get_component_edit_state());
    const Mesh_component_selection_tool* const selection_tool = m_context.mesh_component_selection_tool;
    const std::span<const Mesh_component_selection_tool::Gesture_scale> scales =
        (selection_tool != nullptr) ? selection_tool->get_gesture_scales() : std::span<const Mesh_component_selection_tool::Gesture_scale>{};
    const auto to_json = [&scales](const std::size_t index) -> json {
        if (index >= scales.size()) {
            return json(nullptr);
        }
        const Mesh_component_selection_tool::Gesture_scale& entry      = scales[index];
        const Amount_scale_parameters&                      parameters = entry.scale.get_parameters();
        return json{
            {"label",      parameters.label},
            {"kind",       (parameters.kind == Amount_scale_kind::amount) ? "amount" : "fraction"},
            {"value",      entry.state.value},
            {"end",        parameters.end},
            {"least",      parameters.least},
            {"greatest",   parameters.greatest},
            {"zero_x",     entry.origin.x + entry.scale.get_place(0.0f)},
            {"least_x",    entry.origin.x + entry.scale.get_place(parameters.least)},
            {"greatest_x", entry.origin.x + entry.scale.get_place(parameters.greatest)},
            {"y",          entry.origin.y}
        };
    };
    result["amount_scale"] = to_json(0);
    result["depth_scale"]  = to_json(1);
    return make_json_content(result).dump();
}


auto Mcp_server::query_mesh_buffer_info(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    const std::string variant_name    = args.value("variant", "original");
    erhe::primitive::Mesh_variant variant{erhe::primitive::Mesh_variant::original};
    if (!parse_mesh_variant(variant_name, variant)) {
        return make_error_content("variant must be original or optimized");
    }
    std::shared_ptr<erhe::primitive::Primitive> primitive;
    std::string                                 error;
    const erhe::primitive::Buffer_mesh* buffer_mesh = resolve_buffer_mesh(m_context, node, primitive_index, variant, variant_name, primitive, error);
    if (buffer_mesh == nullptr) {
        return make_error_content(error);
    }
    erhe::scene_renderer::Mesh_memory* mesh_memory = m_context.mesh_memory;
    if (mesh_memory == nullptr) {
        return make_error_content("Mesh_memory is not available");
    }

    const erhe::dataformat::Vertex_format& vertex_format = mesh_memory->get_vertex_input(buffer_mesh->vertex_input_key).vertex_format;

    const auto streams_json = [](const std::vector<erhe::primitive::Buffer_range>& ranges, const erhe::dataformat::Vertex_format& format) -> json {
        json streams = json::array();
        for (std::size_t stream_index = 0, end = ranges.size(); stream_index < end; ++stream_index) {
            const erhe::primitive::Buffer_range& range = ranges[stream_index];
            json stream_json = buffer_range_json(range);
            stream_json["stream"]      = stream_index;
            stream_json["base_vertex"] = static_cast<uint32_t>(range.byte_offset / range.element_size);
            json attributes = json::array();
            if (stream_index < format.streams.size()) {
                const erhe::dataformat::Vertex_stream& stream = format.streams[stream_index];
                stream_json["binding"] = stream.binding;
                stream_json["stride"]  = stream.stride;
                for (const erhe::dataformat::Vertex_attribute& attribute : stream.attributes) {
                    attributes.push_back({
                        {"usage",       erhe::dataformat::c_str(attribute.usage_type)},
                        {"usage_index", attribute.usage_index},
                        {"format",      erhe::dataformat::c_str(attribute.format)},
                        {"offset",      attribute.offset},
                        {"size",        erhe::dataformat::get_format_size_bytes(attribute.format)}
                    });
                }
            }
            stream_json["attributes"] = attributes;
            streams.push_back(stream_json);
        }
        return streams;
    };
    json expanded_streams = buffer_mesh->expanded_vertex_buffer_ranges.empty()
        ? json::array()
        : streams_json(buffer_mesh->expanded_vertex_buffer_ranges, mesh_memory->get_vertex_input(buffer_mesh->expanded_vertex_input_key).vertex_format);

    // The affine the vertex shader applies to a snorm16x3 position, the one
    // the build stored on the Buffer_mesh - so a caller reading the bytes can
    // reproduce the decoded position without guessing at the convention.
    const erhe::scene_renderer::Position_quantization quantization = buffer_mesh->position_quantization;
    const erhe::dataformat::Vertex_position_encoding  position_encoding = erhe::dataformat::get_vertex_position_encoding(&vertex_format);

    json index_range = buffer_range_json(buffer_mesh->index_buffer_range);
    index_range["base_index"] = buffer_mesh->base_index();

    return make_json_content({
        {"node",             node->get_name()},
        {"node_id",          node->get_id()},
        {"primitive_index",  primitive_index},
        {"variant",          variant_name},
        {"has_optimized",    primitive->has_renderable_mesh(erhe::primitive::Mesh_variant::optimized)},
        {"vertex_input_key", buffer_mesh->vertex_input_key},
        {"vertex_streams",   streams_json(buffer_mesh->vertex_buffer_ranges, vertex_format)},
        {"expanded_vertex_streams", expanded_streams},
        {"edge_line_range",  buffer_range_json(buffer_mesh->edge_line_vertex_buffer_range)},
        {"index_range",      index_range},
        {"index_ranges", {
            {"triangle_fill",     index_range_json(buffer_mesh->triangle_fill_indices)},
            {"edge_lines",        index_range_json(buffer_mesh->edge_line_indices)},
            {"corner_points",     index_range_json(buffer_mesh->corner_point_indices)},
            {"polygon_centroids", index_range_json(buffer_mesh->polygon_centroid_indices)}
        }},
        {"bounding_box", {
            {"min", {buffer_mesh->bounding_box.min.x, buffer_mesh->bounding_box.min.y, buffer_mesh->bounding_box.min.z}},
            {"max", {buffer_mesh->bounding_box.max.x, buffer_mesh->bounding_box.max.y, buffer_mesh->bounding_box.max.z}}
        }},
        {"position_encoding", erhe::dataformat::c_str(position_encoding)},
        {"position_quantization", {
            {"scale",  {quantization.scale.x,  quantization.scale.y,  quantization.scale.z}},
            {"offset", {quantization.offset.x, quantization.offset.y, quantization.offset.z}}
        }}
    }).dump();
}

auto Mcp_server::query_mesh_buffer_data(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    const std::string variant_name    = args.value("variant", "original");
    erhe::primitive::Mesh_variant variant{erhe::primitive::Mesh_variant::original};
    if (!parse_mesh_variant(variant_name, variant)) {
        return make_error_content("variant must be original or optimized");
    }
    const std::string buffer_kind = args.value("buffer", "vertex");
    if ((buffer_kind != "vertex") && (buffer_kind != "expanded_vertex") && (buffer_kind != "edge_line") && (buffer_kind != "index")) {
        return make_error_content("buffer must be vertex, expanded_vertex, edge_line or index");
    }
    const bool has_streams = (buffer_kind == "vertex") || (buffer_kind == "expanded_vertex");
    const std::string encoding = args.value("encoding", "base64");
    if ((encoding != "base64") && (encoding != "hex")) {
        return make_error_content("encoding must be base64 or hex");
    }
    std::shared_ptr<erhe::primitive::Primitive> primitive;
    std::string                                 error;
    const erhe::primitive::Buffer_mesh* buffer_mesh = resolve_buffer_mesh(m_context, node, primitive_index, variant, variant_name, primitive, error);
    if (buffer_mesh == nullptr) {
        return make_error_content(error);
    }
    erhe::scene_renderer::Mesh_memory* mesh_memory     = m_context.mesh_memory;
    erhe::graphics::Device*            graphics_device = m_context.graphics_device;
    if ((mesh_memory == nullptr) || (graphics_device == nullptr)) {
        return make_error_content("Mesh_memory or graphics device is not available");
    }

    const std::size_t                    stream_index = get_integer(args, "stream", std::size_t{0});
    erhe::graphics::Buffer*              source_buffer{nullptr};
    const erhe::primitive::Buffer_range* range        {nullptr};
    if (has_streams) {
        const std::vector<erhe::primitive::Buffer_range>& ranges = (buffer_kind == "vertex") ? buffer_mesh->vertex_buffer_ranges : buffer_mesh->expanded_vertex_buffer_ranges;
        if (stream_index >= ranges.size()) {
            return make_error_content(
                "stream out of range (this build has " + std::to_string(ranges.size()) + " " + buffer_kind + " streams)"
            );
        }
        range         = &ranges[stream_index];
        source_buffer = mesh_memory->get_vertex_buffer(*range);
    } else if (buffer_kind == "edge_line") {
        range = &buffer_mesh->edge_line_vertex_buffer_range;
        if (range->count == 0) {
            return make_error_content("Buffer range is empty");
        }
        source_buffer = mesh_memory->get_vertex_buffer(*range);
    } else {
        range         = &buffer_mesh->index_buffer_range;
        source_buffer = mesh_memory->get_index_buffer(*range);
    }
    if (source_buffer == nullptr) {
        return make_error_content("Buffer range does not resolve to a pool buffer");
    }
    if ((range->count == 0) || (range->element_size == 0)) {
        return make_error_content("Buffer range is empty");
    }

    // Both an element cap and a byte cap: the read stalls the device
    // (wait_idle) on the main thread inside the MCP request tick, and the reply
    // carries every byte as text.
    constexpr std::size_t max_element_count = 4096;
    constexpr std::size_t max_byte_count    = 256 * 1024;
    const std::size_t first_element = get_integer(args, "first_element", std::size_t{0});
    if (first_element >= range->count) {
        return make_error_content("first_element out of range (range has " + std::to_string(range->count) + " elements)");
    }
    const std::size_t available = range->count - first_element;
    const std::size_t requested = get_integer(args, "element_count", std::min(available, max_element_count));
    if (requested == 0) {
        return make_error_content("element_count must be greater than zero");
    }
    if (requested > max_element_count) {
        return make_error_content("too many elements (max " + std::to_string(max_element_count) + " per call)");
    }
    const std::size_t element_count = std::min(requested, available);
    const std::size_t byte_count    = element_count * range->element_size;
    if (byte_count > max_byte_count) {
        return make_error_content(
            "too many bytes (" + std::to_string(byte_count) + "; max " + std::to_string(max_byte_count) + " per call) - lower element_count"
        );
    }
    const std::size_t byte_offset = range->byte_offset + first_element * range->element_size;

    std::vector<uint8_t> bytes;
    if (!read_gpu_buffer_bytes(*graphics_device, *source_buffer, byte_offset, byte_count, bytes)) {
        return make_error_content("Buffer readback failed");
    }

    json result{
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"variant",         variant_name},
        {"buffer",          buffer_kind},
        {"first_element",   first_element},
        {"element_count",   element_count},
        {"element_size",    range->element_size},
        {"byte_offset",     byte_offset},
        {"byte_count",      byte_count},
        {"encoding",        encoding},
        {"data",            (encoding == "base64") ? encode_base64(bytes) : encode_hex(bytes)}
    };
    if (has_streams) {
        result["stream"] = stream_index;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_split_mesh_components(const json& args) -> std::string
{
    // Split (Y, doc/plans/mesh_modeling.md catalog M9) on the live component
    // selection of the current mode.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->split_components();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Split needs a live selection in a mesh component mode (vertex, edge or face)");
    }
    return make_json_content({{"queued", true}}).dump();
}

auto Mcp_server::action_rip_mesh_vertices(const json& args) -> std::string
{
    // Rip (V, catalog M9) on the live vertex or edge mode selection. The
    // optional direction is mesh-local (the side toward it is ripped); without
    // it the library picks the side (erhe::geometry::operation::rip_vertices()).
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Rip_options options{};
    if (args.contains("direction")) {
        const json& direction = args["direction"];
        if (!direction.is_array() || (direction.size() != 3)) {
            return make_error_content("direction must be [x, y, z] (mesh-local)");
        }
        options.direction = GEO::vec3f{direction[0].get<float>(), direction[1].get<float>(), direction[2].get<float>()};
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->rip_vertices(options, std::nullopt);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Rip needs a live selection in vertex or edge mode");
    }
    return make_json_content({
        {"queued",    true},
        {"direction", {options.direction.x, options.direction.y, options.direction.z}}
    }).dump();
}

auto Mcp_server::action_fill_mesh_selection(const json& args) -> std::string
{
    // Fill (F, doc/plans/mesh_modeling.md section 4.10, catalog M15) on the
    // live component selection of the current mode.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->fill_selection();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Fill needs a live selection in a mesh component mode (vertex, edge or face) and no running component edit");
    }
    return make_json_content({{"queued", true}}).dump();
}

auto Mcp_server::action_connect_mesh_vertices(const json& args) -> std::string
{
    // Connect vertex path (J, catalog M16) on the live vertex or edge mode
    // selection.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->connect_vertex_path();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Connect vertex path needs a live selection in vertex or edge mode and no running component edit");
    }
    return make_json_content({{"queued", true}}).dump();
}

auto Mcp_server::action_bridge_mesh_loops(const json& args) -> std::string
{
    // Bridge edge loops (doc/plans/mesh_modeling.md section 4.10, catalog
    // M14) on the live component selection. Explicit-state rule
    // (doc/agents/mcp_api_guidelines.md): the option defaults are the library
    // defaults, never the Operations window's widgets.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Bridge_loops_options options{};
    const std::string connection = args.value("connection", std::string{"open_loop"});
    if (connection == "open_loop") {
        options.connection = erhe::geometry::operation::Bridge_connection::open_loop;
    } else if (connection == "closed_loop") {
        options.connection = erhe::geometry::operation::Bridge_connection::closed_loop;
    } else if (connection == "loop_pairs") {
        options.connection = erhe::geometry::operation::Bridge_connection::loop_pairs;
    } else {
        return make_error_content("connection must be open_loop, closed_loop or loop_pairs");
    }
    options.merge        = args.value("merge",        options.merge);
    options.merge_factor = args.value("merge_factor", options.merge_factor);
    options.twist_offset = args.value("twist_offset", options.twist_offset);
    options.cuts         = get_integer(args, "cuts",         options.cuts);
    if ((options.merge_factor < 0.0f) || (options.merge_factor > 1.0f)) {
        return make_error_content("merge_factor must be in [0, 1]");
    }
    if ((options.cuts < 0) || (options.cuts > 500)) {
        return make_error_content("cuts must be in [0, 500]");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->bridge_loops(options);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Bridge edge loops needs a live selection in a mesh component mode (vertex, edge or face) and no running component edit");
    }
    return make_json_content({
        {"queued",       true},
        {"connection",   connection},
        {"merge",        options.merge},
        {"merge_factor", options.merge_factor},
        {"twist_offset", options.twist_offset},
        {"cuts",         options.cuts}
    }).dump();
}

auto Mcp_server::action_flip_mesh_facets(const json& args) -> std::string
{
    // Flip (catalog M10) on the facets of the live component selection.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->flip_normals();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Flip needs a live selection in a mesh component mode (vertex, edge or face) and no running component edit");
    }
    return make_json_content({{"queued", true}}).dump();
}

auto Mcp_server::action_recalculate_mesh_normals(const json& args) -> std::string
{
    // Recalculate normals (catalog M10): the facets of the live component
    // selection, or in object mode every facet of the selected meshes.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::string side_name = args.value("side", std::string{"outside"});
    erhe::geometry::operation::Normal_side side{erhe::geometry::operation::Normal_side::outside};
    if (side_name == "outside") {
        side = erhe::geometry::operation::Normal_side::outside;
    } else if (side_name == "inside") {
        side = erhe::geometry::operation::Normal_side::inside;
    } else {
        return make_error_content("side must be outside or inside");
    }
    bool queued = false;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        queued = m_context.operations->recalculate_normals(side);
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!queued) {
        return make_error_content("Recalculate normals needs a live selection in a mesh component mode and no running component edit, or a selected mesh in object mode");
    }
    return make_json_content({{"queued", true}, {"side", side_name}}).dump();
}

auto Mcp_server::action_smooth_mesh_vertices(const json& args) -> std::string
{
    // Smooth vertices (catalog M10) on the vertices of the live component
    // selection: one in-place vertex move per primitive (the Geometry and
    // the selection survive). Explicit-state rule: options not given take
    // the library defaults, never the Operations window's widgets.
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    erhe::geometry::operation::Smooth_vertices_options options{};
    options.factor = args.value("factor", options.factor);
    options.repeat = get_integer(args, "repeat", options.repeat);
    if ((options.factor < 0.0f) || (options.factor > 1.0f)) {
        return make_error_content("factor must be in [0, 1]");
    }
    if ((options.repeat < 1) || (options.repeat > 1000)) {
        return make_error_content("repeat must be in [1, 1000]");
    }
    if (!m_context.operations->smooth_vertices(options)) {
        return make_error_content("Smooth vertices needs a live selection in a mesh component mode (vertex, edge or face) with a vertex that moves, and no running component edit");
    }
    return make_json_content({{"queued", true}, {"factor", options.factor}, {"repeat", options.repeat}}).dump();
}

auto Mcp_server::action_weld_mesh_normals(const json&) -> std::string
{
    return weld_mesh_normals(erhe::geometry::Weld_action::weld);
}

auto Mcp_server::action_unweld_mesh_normals(const json&) -> std::string
{
    return weld_mesh_normals(erhe::geometry::Weld_action::unweld);
}

auto Mcp_server::weld_mesh_normals(const erhe::geometry::Weld_action action) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const Normal_weld_result result = m_context.operations->weld_normals(action);
    if (result.status == Normal_weld_status::refused) {
        return make_error_content(fmt::format("{}: {}", c_str(action), result.message));
    }
    json reply = {
        {"queued",          result.is_queued()},
        {"changed_corners", result.changed_corners},
        {"changed_meshes",  result.changed_meshes}
    };
    if (!result.is_queued()) {
        reply["reason"] = result.message;
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::action_reset_mesh_normals_smooth(const json& args) -> std::string
{
    return run_normal_command(Normal_command::reset_smooth, args);
}

auto Mcp_server::action_reset_mesh_normals_flat(const json& args) -> std::string
{
    return run_normal_command(Normal_command::reset_flat, args);
}

auto Mcp_server::action_reset_mesh_normals_by_angle(const json& args) -> std::string
{
    return run_normal_command(Normal_command::reset_by_angle, args);
}

auto Mcp_server::action_flatten_mesh_normals(const json& args) -> std::string
{
    return run_normal_command(Normal_command::flatten, args);
}

auto Mcp_server::action_align_mesh_normals(const json& args) -> std::string
{
    return run_normal_command(Normal_command::align, args);
}

auto Mcp_server::action_copy_mesh_frame(const json& args) -> std::string
{
    return run_normal_command(Normal_command::copy, args);
}

auto Mcp_server::action_paste_mesh_normal(const json& args) -> std::string
{
    return run_normal_command(Normal_command::paste_normal, args);
}

auto Mcp_server::action_paste_mesh_frame(const json& args) -> std::string
{
    return run_normal_command(Normal_command::paste_frame, args);
}

auto Mcp_server::action_flip_mesh_handedness(const json& args) -> std::string
{
    return run_normal_command(Normal_command::flip_handedness, args);
}

auto Mcp_server::action_regenerate_mesh_tangents(const json& args) -> std::string
{
    return run_normal_command(Normal_command::regenerate_tangents, args);
}

auto Mcp_server::run_normal_command(const Normal_command command, const json& args) -> std::string
{
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    // Options not given take the defaults, never the Operations window's widgets.
    Normal_command_options options{};
    options.reset_angle_degrees = args.value("angle", options.reset_angle_degrees);
    const Normal_command_result result = m_context.operations->run_normal_command(command, options);
    if (result.status == Normal_command_status::refused) {
        return make_error_content(fmt::format("{}: {}", c_str(command), result.message));
    }
    if (result.status == Normal_command_status::copied) {
        return make_json_content({{"copied", true}}).dump();
    }
    json reply = {
        {"queued",          result.is_queued()},
        {"changed_corners", result.changed_corners},
        {"changed_meshes",  result.changed_meshes}
    };
    if (!result.is_queued()) {
        reply["reason"] = result.message;
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::query_mesh_weld_state(const json& args) -> std::string
{
    if (m_context.mesh_component_selection_tool == nullptr) {
        return make_error_content("Mesh component selection tool not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const std::size_t primitive_index = get_integer(args, "primitive_index", std::size_t{0});
    std::shared_ptr<erhe::scene::Mesh>        mesh;
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    if (!resolve_mesh_geometry(node, primitive_index, mesh, geometry)) {
        return make_error_content("Node has no mesh geometry at primitive_index " + std::to_string(primitive_index) + ": " + node->get_name());
    }
    const GEO::Mesh&       geo_mesh = geometry->get_mesh();
    std::set<GEO::index_t> vertices;
    if (args.contains("vertices")) {
        if (!args["vertices"].is_array()) {
            return make_error_content("get_mesh_weld_state: vertices must be an array");
        }
        for (const json& value : args["vertices"]) {
            GEO::index_t vertex{0};
            std::string  error;
            if (!parse_index(value, geo_mesh.vertices.nb(), "vertex", vertex, error)) {
                return make_error_content("get_mesh_weld_state: " + error);
            }
            vertices.insert(vertex);
        }
    } else if (geo_mesh.facet_corners.nb() > c_max_addressed_corners) {
        return make_error_content(fmt::format("get_mesh_weld_state: the mesh has {} corners (max {} without vertices)", geo_mesh.facet_corners.nb(), c_max_addressed_corners));
    }

    // What the viewport draws, not a second computation.
    const erhe::geometry::Weld_state& state = m_context.mesh_component_selection_tool->get_weld_state(*mesh, primitive_index);
    json points = json::array();
    for (const erhe::geometry::Weld_state::Group& group : state.groups) {
        if (args.contains("vertices") && !vertices.contains(group.vertex)) {
            continue;
        }
        if (points.empty() || (points.back()["vertex"] != group.vertex)) {
            points.push_back({{"vertex", group.vertex}, {"groups", json::array()}});
        }
        json corners = json::array();
        for (std::size_t i = group.first, end = group.first + group.count; i < end; ++i) {
            corners.push_back(state.corners[i]);
        }
        points.back()["groups"].push_back(std::move(corners));
    }
    json hard_edges = json::array();
    for (const GEO::index_t edge : state.hard_edges) {
        const Mesh_edge_key key = make_edge_key(geo_mesh.edges.vertex(edge, 0), geo_mesh.edges.vertex(edge, 1));
        if (args.contains("vertices") && !vertices.contains(key.first) && !vertices.contains(key.second)) {
            continue;
        }
        hard_edges.push_back(json::array({key.first, key.second}));
    }
    return make_json_content({
        {"node",            node->get_name()},
        {"node_id",         node->get_id()},
        {"primitive_index", primitive_index},
        {"points",          points},
        {"hard_edges",      hard_edges}
    }).dump();
}

namespace {

[[nodiscard]] auto frame_vector_display_json(const Mesh_component_style& style) -> json
{
    return {
        {"normals",    style.show_normals},
        {"tangents",   style.show_tangents},
        {"bitangents", style.show_bitangents},
        {"elements",   std::string{::to_string(style.vectors_of)}},
        {"length",     style.vector_length},
        {"thickness",  style.vector_thickness}
    };
}

[[nodiscard]] auto frame_vec3_json(const glm::vec3& v) -> json
{
    return json::array({v.x, v.y, v.z});
}

[[nodiscard]] auto frame_window_position(const Viewport_scene_view& view, const glm::vec3& position) -> std::optional<glm::vec2>
{
    const std::optional<glm::vec3> projected = view.project_to_viewport(position);
    if (!projected.has_value()) {
        return std::nullopt;
    }
    const erhe::math::Viewport& window = view.get_window_viewport();
    const bool  is_y_up = view.get_conventions().framebuffer_origin == erhe::math::Framebuffer_origin::bottom_left;
    const float y       = is_y_up ? (static_cast<float>(window.height) - projected->y) : projected->y;
    return glm::vec2{projected->x + static_cast<float>(window.x), y + static_cast<float>(window.y)};
}

// Window pixel of a point, as the gesture tools take it; null when it does not project.
[[nodiscard]] auto frame_window_json(const Viewport_scene_view& view, const glm::vec3& position) -> json
{
    const std::optional<glm::vec2> pixel = frame_window_position(view, position);
    return pixel.has_value() ? json::array({pixel->x, pixel->y}) : json{nullptr};
}

[[nodiscard]] auto frame_gizmo_json(const Frame_gizmo& gizmo, const std::vector<GEO::index_t>& corners) -> json
{
    return {
        {"node_id",         gizmo.id.mesh->get_id()},
        {"primitive_index", gizmo.id.primitive_index},
        {"corners",         corners},
        {"corner",          gizmo.id.corner},
        {"center",          frame_vec3_json(gizmo.center)},
        {"normal",          frame_vec3_json(gizmo.axes[0])},
        {"tangent",         frame_vec3_json(gizmo.axes[1])},
        {"bitangent",       frame_vec3_json(gizmo.axes[2])},
        {"handedness",      gizmo.handedness},
        {"radius",          gizmo.radius},
        {"line_length",     gizmo.line_length},
        {"fills_view",      gizmo.fills_view},
        {"size",            c_str(gizmo.state)},
        {"blocked",         gizmo.is_blocked}
    };
}

// Whether a press on a window pixel grabs the ring or the sphere of a gizmo that is large.
[[nodiscard]] auto is_gizmo_part_at_pixel(
    App_context&                context,
    Viewport_scene_view&        view,
    const glm::vec2             pixel,
    const Frame_gizmo_id&       id,
    const Frame_gizmo_part_kind kind,
    const Frame_vector_kind     axis
) -> bool
{
    const erhe::math::Viewport& window    = view.get_window_viewport();
    const bool                  is_y_up   = view.get_conventions().framebuffer_origin == erhe::math::Framebuffer_origin::bottom_left;
    const float                 content_y = pixel.y - static_cast<float>(window.y);
    const glm::vec2             position{pixel.x - static_cast<float>(window.x), is_y_up ? (static_cast<float>(window.height) - content_y) : content_y};
    if ((position.x < 0.0f) || (position.y < 0.0f) || (position.x >= static_cast<float>(window.width)) || (position.y >= static_cast<float>(window.height))) {
        return false;
    }
    const std::optional<glm::vec3> near_position  = view.unproject_to_world(glm::vec3{position, view.get_reverse_depth() ? 1.0f : 0.0f});
    const std::optional<glm::vec3> other_position = view.unproject_to_world(glm::vec3{position, 0.5f});
    if (!near_position.has_value() || !other_position.has_value()) {
        return false;
    }
    const glm::vec3           direction = glm::normalize(other_position.value() - near_position.value());
    std::optional<Frame_pick> pick      = context.mesh_component_selection_tool->make_frame_pick(view, near_position.value(), direction);
    if (!pick.has_value()) {
        return false;
    }
    pick->content_t.reset(); // it is that of the pointer
    const std::optional<Frame_gizmo_part> part   = context.mesh_component_selection_tool->pick_frame_gizmo_part(pick.value(), id);
    const Handle                          handle = context.transform_tool->pick_handle(view, near_position.value(), direction);
    return
        part.has_value() && (part->gizmo.id == id) && (part->kind == kind) && (part->axis == axis) &&
        ((handle == Handle::e_handle_none) || (handle == Handle::e_handle_rotate_free));
}

// The middle of an octant between the rings where a press grabs the sphere, nearest to the eye first; null when none does.
[[nodiscard]] auto find_sphere_grab_pixel(App_context& context, Viewport_scene_view& view, const Frame_gizmo& gizmo) -> json
{
    class Candidate
    {
    public:
        glm::vec2 pixel;
        float     distance;
    };
    const glm::vec3        eye = glm::vec3{view.get_camera()->position_in_world()};
    std::vector<Candidate> candidates;
    for (int i = 0; i < 8; ++i) {
        const glm::vec3 octant{((i & 1) != 0) ? 1.0f : -1.0f, ((i & 2) != 0) ? 1.0f : -1.0f, ((i & 4) != 0) ? 1.0f : -1.0f};
        const glm::vec3 position = gizmo.center + (gizmo.radius * (gizmo.axes * glm::normalize(octant)));
        const std::optional<glm::vec2> pixel = frame_window_position(view, position);
        if (pixel.has_value()) {
            candidates.push_back({glm::round(pixel.value()), glm::distance(eye, position)});
        }
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& lhs, const Candidate& rhs) { return lhs.distance < rhs.distance; });
    for (const Candidate& candidate : candidates) {
        if (is_gizmo_part_at_pixel(context, view, candidate.pixel, gizmo.id, Frame_gizmo_part_kind::sphere, Frame_vector_kind::normal)) {
            return json::array({candidate.pixel.x, candidate.pixel.y});
        }
    }
    return nullptr;
}

// The point of the ring whose neighbouring pixels grab it too, nearest to the eye first; null when no point does.
[[nodiscard]] auto find_ring_grab_pixel(App_context& context, Viewport_scene_view& view, const Frame_gizmo_view& gizmo_view, const Frame_gizmo& gizmo, const Frame_vector_kind axis) -> json
{
    constexpr int      c_place_count = 48;
    constexpr float    c_neighbour   = 2.0f; // pixels
    const Rotate_rings rings         = make_rings(gizmo_view, gizmo);
    std::array<std::pair<float, glm::vec3>, c_place_count> places;
    for (int i = 0; i < c_place_count; ++i) {
        const glm::vec3 point = rings.get_point(static_cast<int>(axis), Rotate_rings::get_sample_angle(i, c_place_count));
        places[static_cast<std::size_t>(i)] = {glm::distance(point, rings.eye), point};
    }
    std::sort(places.begin(), places.end(), [](const std::pair<float, glm::vec3>& a, const std::pair<float, glm::vec3>& b) { return a.first < b.first; });
    json result     = nullptr;
    int  best_count = 0;
    for (const std::pair<float, glm::vec3>& place : places) {
        const std::optional<glm::vec2> window_position = frame_window_position(view, place.second);
        if (!window_position.has_value()) {
            continue;
        }
        const glm::vec2 pixel = glm::round(window_position.value());
        if (!is_gizmo_part_at_pixel(context, view, pixel, gizmo.id, Frame_gizmo_part_kind::ring, axis)) {
            continue;
        }
        int count = 1;
        for (const glm::vec2 offset : {glm::vec2{c_neighbour, 0.0f}, glm::vec2{-c_neighbour, 0.0f}, glm::vec2{0.0f, c_neighbour}, glm::vec2{0.0f, -c_neighbour}}) {
            count += is_gizmo_part_at_pixel(context, view, pixel + offset, gizmo.id, Frame_gizmo_part_kind::ring, axis) ? 1 : 0;
        }
        if (count > best_count) {
            best_count = count;
            result     = json::array({pixel.x, pixel.y});
        }
        if (count == 5) {
            break;
        }
    }
    return result;
}

} // anonymous namespace

auto Mcp_server::query_mesh_frame_vectors(const json& args) -> std::string
{
    if ((m_context.mesh_component_selection_tool == nullptr) || (m_context.editor_settings == nullptr)) {
        return make_error_content("Mesh component selection tool not available");
    }
    Mesh_component_selection_tool& tool       = *m_context.mesh_component_selection_tool;
    const Frame_overlay_statistics statistics = tool.get_frame_overlay_statistics();
    json counts = json::object();
    for (const Frame_vector_strength strength : {Frame_vector_strength::selected, Frame_vector_strength::hovered, Frame_vector_strength::other}) {
        for (const Frame_vector_kind kind : {Frame_vector_kind::normal, Frame_vector_kind::tangent, Frame_vector_kind::bitangent}) {
            counts[c_str(strength)][c_str(kind)] = statistics.vectors[static_cast<std::size_t>(strength)][static_cast<std::size_t>(kind)];
        }
    }
    json result = {
        {"display",        frame_vector_display_json(m_context.editor_settings->mesh_component_style)},
        {"counts",         counts},
        {"limit",          Mesh_frame_overlay::c_max_vectors},
        {"left_out",       {{"selected", statistics.selected_left_out}, {"other", statistics.other_left_out}}},
        {"list_rebuilds",  statistics.list_rebuilds},
        {"hover_rebuilds", statistics.hover_rebuilds},
        {"corner_updates", statistics.corner_updates},
        {"tip_scans",      statistics.tip_scans},
        {"ring_scans",     statistics.ring_scans},
        {"gizmo_count",    statistics.gizmos},
        {"gizmo_limit",    Mesh_frame_overlay::c_max_gizmos},
        {"gizmos_left_out", statistics.gizmos_left_out}
    };
    Viewport_scene_view* const             pointer_view = tool.get_debug_scene_view();
    const Mesh_frame_tip_tool&             tip_tool     = *m_context.mesh_frame_tip_tool;
    const Mesh_frame_tip_tool::Tip* const  tip          = tip_tool.get_tip();
    const std::shared_ptr<erhe::scene::Mesh> tip_mesh   = (tip != nullptr) ? tip->mesh.lock() : std::shared_ptr<erhe::scene::Mesh>{};
    result["tip"] = nullptr;
    if (tip_mesh && (pointer_view != nullptr)) {
        result["tip"] = {
            {"node_id",         tip_mesh->get_id()},
            {"primitive_index", tip->primitive_index},
            {"corners",         tip->corners},
            {"kind",            c_str(tip->kind)},
            {"strength",        c_str(tip->strength)},
            {"start",           frame_vec3_json(tip->start)},
            {"tip",             frame_vec3_json(tip->tip)},
            {"tip_in_window",   frame_window_json(*pointer_view, tip->tip)},
            {"sphere",          tip->sphere.has_value()},
            {"dragged",         tip_tool.is_dragging()},
            {"angle",           glm::degrees(tip_tool.get_turn_angle())}
        };
    }
    // The hovered or dragged ring of a gizmo.
    const Mesh_frame_gizmo_tool&             gizmo_tool = *m_context.mesh_frame_gizmo_tool;
    const Mesh_frame_gizmo_tool::Part* const ring       = gizmo_tool.get_ring();
    result["ring"] = nullptr;
    if ((ring != nullptr) && !ring->mesh.expired() && (pointer_view != nullptr)) {
        result["ring"] = frame_gizmo_json(ring->gizmo, ring->corners);
        result["ring"]["axis"]      = c_str(ring->axis);
        result["ring"]["in_window"] = frame_window_json(*pointer_view, ring->position);
        result["ring"]["dragged"]   = gizmo_tool.is_dragging();
        result["ring"]["angle"]     = glm::degrees(gizmo_tool.get_turn_angle());
    }
    const std::size_t gizmo_limit = get_integer(args, "gizmo_limit", std::size_t{0});
    if (gizmo_limit > 0) {
        const std::optional<Frame_gizmo_view> gizmo_view = (pointer_view != nullptr) ? make_frame_gizmo_view(m_context, *pointer_view) : std::nullopt;
        if (!gizmo_view.has_value()) {
            return make_error_content("get_mesh_frame_vectors: gizmo_limit needs a viewport");
        }
        std::vector<Frame_gizmo> gizmos;
        tool.get_frame_gizmos(*pointer_view, gizmos);
        json entries = json::array();
        for (std::size_t i = 0, end = std::min(gizmos.size(), gizmo_limit); i < end; ++i) {
            const Frame_gizmo& gizmo = gizmos[i];
            json entry = frame_gizmo_json(gizmo, std::vector<GEO::index_t>{gizmo.corners.begin(), gizmo.corners.end()});
            const glm::vec3 normal_tip = gizmo.get_tip_position();
            entry["center_in_window"] = frame_window_json(*pointer_view, gizmo.center);
            entry["rest_radius"]      = gizmo.rest_area;
            entry["large_radius"]     = gizmo.large_radius;
            entry["tip"]              = {{"position", frame_vec3_json(normal_tip)}, {"in_window", frame_window_json(*pointer_view, normal_tip)}};
            // Where they are while the gizmo is large, which it is not until the pointer has been over it.
            Frame_gizmo large = gizmo;
            large.radius = gizmo.large_radius;
            entry["grab"]["sphere"] = find_sphere_grab_pixel(m_context, *pointer_view, large);
            for (const Frame_vector_kind axis : {Frame_vector_kind::normal, Frame_vector_kind::tangent, Frame_vector_kind::bitangent}) {
                entry["grab"][c_str(axis)] = find_ring_grab_pixel(m_context, *pointer_view, gizmo_view.value(), large, axis);
            }
            entries.push_back(std::move(entry));
        }
        result["gizmos"] = std::move(entries);
    }
    const std::size_t vector_limit = get_integer(args, "vector_limit", std::size_t{0});
    if (vector_limit > 0) {
        const Viewport_scene_view* const view = pointer_view;
        if (view == nullptr) {
            return make_error_content("get_mesh_frame_vectors: vector_limit needs a viewport");
        }
        std::vector<Frame_vector> vectors;
        tool.get_frame_vectors(*view, vectors);
        json entries = json::array();
        for (std::size_t i = 0, end = std::min(vectors.size(), vector_limit); i < end; ++i) {
            const Frame_vector& vector = vectors[i];
            entries.push_back({
                {"node_id",         vector.mesh->get_id()},
                {"primitive_index", vector.primitive_index},
                {"corners",         std::vector<GEO::index_t>{vector.corners.begin(), vector.corners.end()}},
                {"kind",            c_str(vector.kind)},
                {"strength",        c_str(vector.strength)},
                {"start",           frame_vec3_json(vector.start)},
                {"tip",             frame_vec3_json(vector.tip)},
                {"tip_in_window",   frame_window_json(*view, vector.tip)},
                {"has_gizmo",       vector.has_gizmo}
            });
        }
        result["vector_count"] = vectors.size();
        result["vectors"]      = std::move(entries);
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_mesh_frame_vector_display(const json& args) -> std::string
{
    if ((m_context.mesh_component_selection_tool == nullptr) || (m_context.editor_settings == nullptr)) {
        return make_error_content("Mesh component selection tool not available");
    }
    Mesh_component_style style = m_context.editor_settings->mesh_component_style;
    if (args.contains("elements")) {
        const json& value = args.at("elements");
        if (!value.is_string() || !::from_string(value.get<std::string>(), style.vectors_of)) {
            return make_error_content("Invalid elements: " + value.dump() + " (selected, all)");
        }
    }
    style.show_normals     = args.value("normals",    style.show_normals);
    style.show_tangents    = args.value("tangents",   style.show_tangents);
    style.show_bitangents  = args.value("bitangents", style.show_bitangents);
    style.vector_length    = args.value("length",     style.vector_length);
    style.vector_thickness = args.value("thickness",  style.vector_thickness);
    if (!(style.vector_length > 0.0f)) {
        return make_error_content("Invalid length: it must be above 0");
    }
    m_context.editor_settings->mesh_component_style = style;
    m_context.mesh_component_selection_tool->on_frame_vectors_changed();
    if (m_context.app_settings != nullptr) {
        m_context.app_settings->settings_store().touch();
    }
    return make_json_content(frame_vector_display_json(style)).dump();
}

auto Mcp_server::action_separate_mesh_selection(const json& args) -> std::string
{
    // Separate (P, catalog M9): the selected faces become a new mesh node
    // beside the original. The operation is queued; the new node joins the
    // scene when the operation stack runs it (the next frame).
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    std::shared_ptr<Separate_selection_operation> operation;
    const std::string target_error = run_geometry_op_with_target(args, [&]() {
        operation = m_context.operations->separate_selection();
    });
    if (!target_error.empty()) {
        return make_error_content(target_error);
    }
    if (!operation) {
        return make_error_content("Separate needs a live selection in a mesh component mode holding at least one complete face");
    }
    if (operation->is_refused()) {
        return make_error_content(fmt::format("Separate refused: {}", operation->get_error()));
    }
    json nodes = json::array();
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : operation->get_separated_meshes()) {
        nodes.push_back({{"node_id", mesh->get_id()}, {"node_name", mesh->get_name()}});
    }
    json result = {{"queued", true}, {"nodes", nodes}};
    if (nodes.size() == 1) {
        result["node_id"]   = nodes[0]["node_id"];
        result["node_name"] = nodes[0]["node_name"];
    }
    return make_json_content(result).dump();
}

namespace {

constexpr std::array<std::string_view, 7> c_paint_brush_setting_keys{
    "paint_mode", "paints", "radius", "strength", "target", "blend", "channel"
};

[[nodiscard]] auto paint_mode_name(const Paint_mode mode) -> const char*
{
    switch (mode) {
        case Paint_mode::Point:   return "point";
        case Paint_mode::Corner:  return "corner";
        case Paint_mode::Polygon: return "polygon";
        case Paint_mode::Brush:   return "brush";
    }
    return "";
}

[[nodiscard]] auto paint_channel_mask_json(const unsigned int mask) -> json
{
    json channels = json::array();
    constexpr const char* names[] = { "r", "g", "b", "a" };
    for (unsigned int channel = 0; channel < 4; ++channel) {
        if ((mask & (1u << channel)) != 0u) {
            channels.push_back(names[channel]);
        }
    }
    return channels;
}

[[nodiscard]] auto paint_channel_source_name(const Paint_channel_source source) -> const char*
{
    switch (source) {
        case Paint_channel_source::material: return "material";
        case Paint_channel_source::tool:     return "tool";
        case Paint_channel_source::no_mesh:  return "no_mesh";
    }
    return "";
}

} // anonymous namespace

auto Mcp_server::query_paint_brush_settings(const json& args) -> std::string
{
    if (!args.is_object() || !args.empty()) {
        return make_error_content("get_paint_brush_settings takes no arguments");
    }
    const Paint_tool* const tool = m_context.paint_tool;
    if (tool == nullptr) {
        return make_error_content("get_paint_brush_settings: the Paint tool is not available");
    }
    constexpr const char* channel_names[] = { "r", "g", "b", "a" };
    const Paint_brush_config& config = tool->get_config();
    json result{
        {"tool_active",      tool->is_enabled()},
        {"paint_mode",       paint_mode_name(tool->get_paint_mode())},
        {"paints",           std::string{to_string(config.target_kind)}},
        {"radius",           config.radius},
        {"strength",         config.strength},
        {"target",           config.target},
        {"blend",            std::string{to_string(config.blend)}},
        {"channel",          std::string{to_string(config.channel)}},
        {"stroke_active",    tool->is_brush_stroke_active()},
        {"changed_vertices", tool->get_brush_changed_vertex_count()}
    };
    const std::optional<glm::vec3>& center = tool->get_brush_center();
    result["brush_center"] = center.has_value() ? json::array({center->x, center->y, center->z}) : json(nullptr);

    std::size_t                              hovered_index = 0;
    const std::shared_ptr<erhe::scene::Mesh> hovered       = tool->get_last_hovered_mesh(hovered_index);
    const Paint_channel_choice               choice        = tool->get_weight_channel(hovered.get(), hovered_index);
    result["weight_channel"] = json{
        {"channel",         channel_names[choice.channel & 3u]},
        {"source",          paint_channel_source_name(choice.source)},
        {"mesh",            hovered ? json(hovered->get_name()) : json(nullptr)},
        {"primitive_index", hovered_index}
    };

    const Paint_last_stroke& last = tool->get_last_stroke();
    result["last_stroke"] = json{
        {"outcome",          c_str(last.outcome)},
        {"mesh",             last.mesh_name},
        {"primitive_index",  last.primitive_index},
        {"channels",         paint_channel_mask_json(last.channel_mask)},
        {"changed_vertices", last.changed_vertices},
        {"recorded",         last.recorded},
        {"refusal",          last.refusal.empty() ? json(nullptr) : json(last.refusal)}
    };

    const std::shared_ptr<Viewport_scene_view> debug_view = tool->get_debug_view();
    result["detail_weight_view"] = debug_view ? json(debug_view->get_name()) : json(nullptr);
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_paint_brush_settings(const json& args) -> std::string
{
    const std::string tool_name = "set_paint_brush_settings";
    if (!args.is_object()) {
        return make_error_content(tool_name + ": the arguments must be an object");
    }
    for (const auto& [key, value] : args.items()) {
        static_cast<void>(value);
        if (std::find(c_paint_brush_setting_keys.begin(), c_paint_brush_setting_keys.end(), std::string_view{key}) == c_paint_brush_setting_keys.end()) {
            return make_error_content(tool_name + ": unrecognized argument '" + key + "' (accepted: paint_mode, paints, radius, strength, target, blend, channel); nothing changed");
        }
    }
    Paint_tool* const tool = m_context.paint_tool;
    if (tool == nullptr) {
        return make_error_content(tool_name + ": the Paint tool is not available");
    }

    // Every argument is read and checked first: a refusal changes nothing.
    std::optional<Paint_mode> paint_mode;
    if (args.contains("paint_mode")) {
        const std::string name = args["paint_mode"].is_string() ? args["paint_mode"].get<std::string>() : std::string{};
        for (const Paint_mode mode : {Paint_mode::Point, Paint_mode::Corner, Paint_mode::Polygon, Paint_mode::Brush}) {
            if (name == paint_mode_name(mode)) {
                paint_mode = mode;
            }
        }
        if (!paint_mode.has_value()) {
            return make_error_content(tool_name + ": paint_mode must be one of point, corner, polygon, brush; nothing changed");
        }
    }
    std::optional<Paint_brush_target> paints;
    if (args.contains("paints")) {
        Paint_brush_target value{};
        if (!args["paints"].is_string() || !from_string(args["paints"].get<std::string>(), value)) {
            return make_error_content(tool_name + ": paints must be weight or color; nothing changed");
        }
        paints = value;
    }
    std::optional<Paint_brush_blend> blend;
    if (args.contains("blend")) {
        Paint_brush_blend value{};
        if (!args["blend"].is_string() || !from_string(args["blend"].get<std::string>(), value)) {
            return make_error_content(tool_name + ": blend must be mix, add or subtract; nothing changed");
        }
        blend = value;
    }
    std::optional<Paint_brush_channel> channel;
    if (args.contains("channel")) {
        Paint_brush_channel value{};
        if (!args["channel"].is_string() || !from_string(args["channel"].get<std::string>(), value)) {
            return make_error_content(tool_name + ": channel must be one of r, g, b, a; nothing changed");
        }
        channel = value;
    }
    std::optional<float> radius;
    if (args.contains("radius")) {
        const float value = args["radius"].is_number() ? args["radius"].get<float>() : -1.0f;
        if (!std::isfinite(value) || (value < c_paint_brush_min_radius) || (value > c_paint_brush_max_radius)) {
            return make_error_content(fmt::format("{}: radius must be a number {} - {} (meters); nothing changed", tool_name, c_paint_brush_min_radius, c_paint_brush_max_radius));
        }
        radius = value;
    }
    float strength = 0.0f;
    float target   = 0.0f;
    if (!read_unit_float(args, "strength", 0.0f, strength)) {
        return make_error_content(tool_name + ": strength must be a number in [0, 1]; nothing changed");
    }
    if (!read_unit_float(args, "target", 0.0f, target)) {
        return make_error_content(tool_name + ": target must be a number in [0, 1]; nothing changed");
    }

    if (paint_mode.has_value()) {
        tool->set_paint_mode(paint_mode.value());
    }
    if (paints.has_value()) {
        tool->set_brush_target(paints.value());
    }
    if (blend.has_value()) {
        tool->set_brush_blend(blend.value());
    }
    if (channel.has_value()) {
        tool->set_brush_channel(channel.value());
    }
    if (radius.has_value()) {
        tool->set_brush_radius(radius.value());
    }
    if (args.contains("strength")) {
        tool->set_brush_strength(strength);
    }
    if (args.contains("target")) {
        tool->set_brush_value(target);
    }
    return query_paint_brush_settings(json::object());
}

} // namespace editor
