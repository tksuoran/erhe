// Terrain MCP tools (doc/editor/terrain.md "MCP"): terrain_create, terrain_get, terrain_get_height, terrain_raycast, terrain_add_region,
// terrain_remove_region, terrain_set_surface, terrain_set_palette, terrain_resample, terrain_generate_texture_coordinates,
// terrain_clear_texture_coordinates, terrain_cancel_texture_coordinates, terrain_release_texture_coordinates_hold,
// terrain_stroke, terrain_get_walkability, terrain_get_tool_settings, terrain_set_tool_settings.

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_create_operation.hpp"
#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_store.hpp"
#include "terrain/terrain_stroke.hpp"
#include "terrain/terrain_system.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "terrain/terrain_tool.hpp"
#include "tools/tools.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/terrain_tool_config.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_raycast.hpp"
#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_surface.hpp"
#include "erhe_terrain/terrain_texture_map.hpp"
#include "erhe_terrain/terrain_walkability.hpp"
#include "erhe_terrain/terrain_color.hpp"
#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_primitive/indexed_edge_lines.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_verify/verify.hpp"
#include "content_library/content_library.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

using json = nlohmann::json;
using namespace mcp_server_detail;

namespace {

[[nodiscard]] auto find_unknown_key(const json& object, std::initializer_list<std::string_view> known) -> std::optional<std::string>
{
    for (const auto& [key, value] : object.items()) {
        bool found = false;
        for (const std::string_view k : known) {
            if (key == k) {
                found = true;
                break;
            }
        }
        if (!found) {
            return key;
        }
    }
    return std::nullopt;
}

[[nodiscard]] auto read_string(const json& args, const char* key, const std::string_view fallback, std::string& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_string()) {
        out_error = fmt::format("'{}' must be a string", key);
        return false;
    }
    out_value = value.get<std::string>();
    return true;
}

[[nodiscard]] auto read_float(const json& args, const char* key, const float fallback, float& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
        out_error = fmt::format("'{}' must be a finite number", key);
        return false;
    }
    out_value = value.get<float>();
    if (!std::isfinite(out_value)) {
        out_error = fmt::format("'{}' is out of float range", key);
        return false;
    }
    return true;
}

[[nodiscard]] auto read_int(const json& args, const char* key, const int fallback, int& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_number_integer() || (value.get<int64_t>() < -(int64_t{1} << 30)) || (value.get<int64_t>() > (int64_t{1} << 30))) {
        out_error = fmt::format("'{}' must be an integer", key);
        return false;
    }
    out_value = static_cast<int>(value.get<int64_t>());
    return true;
}

[[nodiscard]] auto read_number_array(const json& args, const char* key, float* out_values, const std::size_t count, std::string& out_error) -> bool
{
    const json& value = args.at(key);
    if (!value.is_array() || (value.size() != count)) {
        out_error = fmt::format("'{}' must be an array of {} numbers", key, count);
        return false;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (!value[i].is_number() || !std::isfinite(value[i].get<double>())) {
            out_error = fmt::format("'{}' must be an array of {} finite numbers", key, count);
            return false;
        }
        out_values[i] = value[i].get<float>();
        if (!std::isfinite(out_values[i])) {
            out_error = fmt::format("'{}'[{}] is out of float range", key, i);
            return false;
        }
    }
    return true;
}

// An optional [r, g, b] of linear factors in 0 .. 1; absent leaves `out_color`.
[[nodiscard]] auto read_tint_color(const json& args, const char* key, glm::vec3& out_color, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        return true;
    }
    glm::vec3 color{1.0f};
    if (!read_number_array(args, key, &color.x, 3, out_error)) {
        return false;
    }
    if (glm::any(glm::lessThan(color, glm::vec3{0.0f})) || glm::any(glm::greaterThan(color, glm::vec3{1.0f}))) {
        out_error = fmt::format("'{}' [{}, {}, {}] must be linear factors in 0 .. 1", key, color.r, color.g, color.b);
        return false;
    }
    out_color = color;
    return true;
}

[[nodiscard]] auto read_int_pair(const json& args, const char* key, const glm::ivec2 fallback, glm::ivec2& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_array() || (value.size() != 2) || !value[0].is_number_integer() || !value[1].is_number_integer()) {
        out_error = fmt::format("'{}' must be an array of 2 integers", key);
        return false;
    }
    const int64_t limit = int64_t{max_region_coordinate};
    const int64_t x = value[0].get<int64_t>();
    const int64_t y = value[1].get<int64_t>();
    if ((x < -limit) || (x > limit) || (y < -limit) || (y > limit)) {
        out_error = fmt::format("'{}' is out of range (+-{})", key, limit);
        return false;
    }
    out_value = glm::ivec2{static_cast<int>(x), static_cast<int>(y)};
    return true;
}

// The fill object of terrain_create and terrain_add_region: {kind: flat | noise, height, amplitude, feature_size, octave_count, seed}.
[[nodiscard]] auto read_fill(const json& args, erhe::terrain::Region_fill& out_fill, std::string& out_error) -> bool
{
    out_fill = erhe::terrain::Region_fill{};
    if (!args.contains("fill")) {
        return true;
    }
    const json& fill = args.at("fill");
    if (!fill.is_object()) {
        out_error = "'fill' must be an object";
        return false;
    }
    const std::optional<std::string> unknown = find_unknown_key(fill, {"kind", "height", "amplitude", "feature_size", "octave_count", "seed"});
    if (unknown.has_value()) {
        out_error = fmt::format("unknown fill argument '{}'", unknown.value());
        return false;
    }
    std::string kind;
    if (!read_string(fill, "kind", "flat", kind, out_error)) {
        return false;
    }
    if (kind == "flat") {
        out_fill.kind = erhe::terrain::Fill_kind::flat;
    } else if (kind == "noise") {
        out_fill.kind = erhe::terrain::Fill_kind::noise;
    } else {
        out_error = fmt::format("fill kind '{}' is not flat or noise", kind);
        return false;
    }
    if (!read_float(fill, "height", 0.0f, out_fill.height, out_error)) {
        return false;
    }
    erhe::terrain::Noise_parameters& noise = out_fill.noise;
    if (
        !read_float(fill, "amplitude",    noise.amplitude,    noise.amplitude,    out_error) ||
        !read_float(fill, "feature_size", noise.feature_size, noise.feature_size, out_error) ||
        !read_int  (fill, "octave_count", noise.octave_count, noise.octave_count, out_error)
    ) {
        return false;
    }
    if (fill.contains("seed")) {
        const json& seed = fill.at("seed");
        if (!seed.is_number_integer() || (seed.get<int64_t>() < 0) || (seed.get<int64_t>() > int64_t{0xffffffff})) {
            out_error = "fill seed must be an integer in 0 .. 4294967295";
            return false;
        }
        noise.seed = static_cast<std::uint32_t>(seed.get<int64_t>());
    }
    const std::optional<std::string> refusal = region_fill_refusal(out_fill);
    if (refusal.has_value()) {
        out_error = refusal.value();
        return false;
    }
    return true;
}

// The terrain args name by "terrain_id" or "terrain_name", or the scene's one terrain when they name none.
[[nodiscard]] auto find_terrain(Scene_root& scene_root, const json& args, std::string& out_error) -> Terrain*
{
    const std::span<Terrain* const> terrains = scene_root.get_terrain_system().get_terrains();
    if (args.contains("terrain_id")) {
        if (!args.at("terrain_id").is_number_unsigned()) {
            out_error = "'terrain_id' must be a non-negative integer";
            return nullptr;
        }
        const std::size_t id = args.at("terrain_id").get<std::size_t>();
        for (Terrain* const terrain : terrains) {
            if (terrain->get_id() == id) {
                return terrain;
            }
        }
        out_error = fmt::format("no terrain with id {} in the scene", id);
        return nullptr;
    }
    if (args.contains("terrain_name")) {
        std::string name;
        if (!read_string(args, "terrain_name", "", name, out_error)) {
            return nullptr;
        }
        for (Terrain* const terrain : terrains) {
            if (terrain->get_name() == name) {
                return terrain;
            }
        }
        out_error = fmt::format("no terrain named '{}' in the scene", name);
        return nullptr;
    }
    if (terrains.size() == 1) {
        return terrains.front();
    }
    out_error = terrains.empty() ? "the scene has no terrain" : "the scene has several terrains: give terrain_id or terrain_name";
    return nullptr;
}

// Adds the distinct shared edge lists of the terrain's chunks to `lists` and returns its chunks that hold one
// (doc/editor/terrain.md "Chunks").
auto collect_edge_lists(const Terrain& terrain, std::vector<const erhe::primitive::Indexed_edge_lines*>& lists) -> std::size_t
{
    std::size_t chunks_with_edge_lines = 0;
    for (const auto& [coordinate, chunk] : terrain.get_chunks()) {
        for (const erhe::scene::Mesh_primitive& mesh_primitive : chunk.mesh->get_primitives()) {
            const erhe::primitive::Indexed_edge_lines* const lines = (mesh_primitive.primitive && mesh_primitive.primitive->render_shape)
                ? mesh_primitive.primitive->render_shape->get_renderable_mesh().indexed_edge_lines.get()
                : nullptr;
            if (lines == nullptr) {
                continue;
            }
            ++chunks_with_edge_lines;
            if (std::find(lists.begin(), lists.end(), lines) == lists.end()) {
                lists.push_back(lines);
            }
        }
    }
    return chunks_with_edge_lines;
}

// A double argument: the fallback when absent, else a finite number.
[[nodiscard]] auto read_texture_map_double(const json& args, const char* key, const double fallback, double& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        out_value = fallback;
        return true;
    }
    const json& value = args.at(key);
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
        out_error = fmt::format("'{}' must be a finite number", key);
        return false;
    }
    out_value = value.get<double>();
    return true;
}

[[nodiscard]] auto anisotropy_to_json(const erhe::terrain::Texture_map_anisotropy& anisotropy) -> json
{
    return json{
        {"max_log",      anisotropy.max_log},
        {"rms_log",      anisotropy.rms_log},
        {"flat_max_log", anisotropy.flat_max_log},
        {"flat_rms_log", anisotropy.flat_rms_log}
    };
}

[[nodiscard]] auto quality_to_json(const erhe::terrain::Texture_map_quality& quality) -> json
{
    const auto finite_or_null = [](const double value) -> json {
        return std::isfinite(value) ? json(value) : json();
    };
    return json{
        {"max_abs_log",           finite_or_null(quality.max_abs_log_area)},
        {"rms_log",               finite_or_null(quality.rms_log_area)},
        {"anisotropy", {
            {"max_log",      finite_or_null(quality.max_log_anisotropy)},
            {"rms_log",      finite_or_null(quality.rms_log_anisotropy)},
            {"flat_max_log", finite_or_null(quality.flat_max_log_anisotropy)},
            {"flat_rms_log", finite_or_null(quality.flat_rms_log_anisotropy)}
        }},
        {"folded_triangle_count", quality.folded_triangle_count}
    };
}

[[nodiscard]] auto area_error_to_json(const erhe::terrain::Area_error& error) -> json
{
    const auto finite_or_null = [](const double value) -> json {
        return std::isfinite(value) ? json(value) : json();
    };
    return json{
        {"max_abs_log",           finite_or_null(error.max_abs_log)},
        {"rms_log",               finite_or_null(error.rms_log)},
        {"folded_triangle_count", error.folded_triangle_count}
    };
}

// The terrain's texture coordinate job, running or the last one (doc/editor/terrain.md "Texture coordinates").
[[nodiscard]] auto texture_map_job_to_json(const Terrain& terrain) -> json
{
    const std::shared_ptr<Texture_map_job>& job = terrain.get_texture_map_job();
    if (!job) {
        return json();
    }
    const Texture_map_job_progress progress = job->get_progress();
    json reply{
        {"method",         erhe::terrain::c_str(job->get_method())},
        {"state",          c_str(job->get_state())},
        {"outcome",        (job->get_outcome() == Texture_map_job_outcome::none) ? json() : json(c_str(job->get_outcome()))},
        {"reason",         job->get_reason()},
        {"cancel_requested", job->is_cancel_requested()},
        {"rebuilt_chunks", job->get_rebuilt_chunks()},
        {"progress", {
            {"started",     progress.started},
            {"held",        progress.held},
            {"level_index", progress.level_index},
            {"level_count", progress.level_count},
            {"iteration",   progress.iteration},
            {"fraction",    progress.fraction}
        }},
        {"converged",      json()},
        {"solver",         json()}
    };
    if (job->get_state() != Texture_map_job_state::solving) {
        const Texture_map_job_result&     job_result = job->get_result();
        const Texture_map_job_parameters& parameters = job->get_parameters();
        reply["converged"] = job_result.cancelled ? json() : json(job_result.converged);
        json levels = json::array();
        if (job->get_method() == erhe::terrain::Texture_map_method::area_transport) {
            const erhe::terrain::Transport_result& result = job_result.transport;
            for (const erhe::terrain::Transport_level_report& level : result.levels) {
                levels.push_back({
                    {"cells",             json::array({level.cells_x, level.cells_z})},
                    {"iterations",        level.iterations},
                    {"tolerance_reached", level.tolerance_reached},
                    {"end_error",         area_error_to_json(level.end_error)}
                });
            }
            reply["solver"] = json{
                {"cancelled",         result.cancelled},
                {"planar_error",      area_error_to_json(result.planar_error)},
                {"error",             area_error_to_json(result.error)},
                {"tolerance",         parameters.transport.tolerance},
                {"tolerance_reached", result.tolerance_reached},
                {"levels",            levels},
                {"seconds",           job->get_solve_seconds()}
            };
        } else {
            const erhe::terrain::Isotropic_map_result& result = job_result.isotropic;
            for (const erhe::terrain::Isotropic_level_report& level : result.levels) {
                levels.push_back({
                    {"cells",             json::array({level.cells_x, level.cells_z})},
                    {"iterations",        level.iterations},
                    {"linear_iterations", level.linear_iterations},
                    {"converged",         level.converged},
                    {"stalled",           level.stalled},
                    {"repair_scale",      level.repair_scale},
                    {"start_energy",      level.start_energy},
                    {"end_energy",        level.end_energy}
                });
            }
            reply["solver"] = json{
                {"cancelled",        result.cancelled},
                {"isotropy_weight",  parameters.isotropic.isotropy_weight},
                {"curvature_smoothing_radius", parameters.isotropic.curvature.smoothing_radius},
                {"curvature_turning_radius",   parameters.isotropic.curvature.turning_radius},
                {"curvature_floor",            parameters.isotropic.curvature.flatness_floor},
                {"tolerance",        parameters.isotropic.tolerance},
                {"converged",        result.converged},
                {"pinning_rotation", result.pinning_rotation},
                {"pinning_residual", result.pinning_residual},
                {"levels",           levels},
                {"seconds",          job->get_solve_seconds()}
            };
        }
        // measure_texture_map() of both methods, against the true triangle shapes.
        reply["solver"]["quality"]        = job_result.cancelled ? json() : quality_to_json(job_result.quality);
        reply["solver"]["planar_quality"] = job_result.cancelled ? json() : quality_to_json(job_result.planar_quality);
    }
    return reply;
}

// The shared height map: texture null for none, rotation in radians.
[[nodiscard]] auto height_map_to_json(const Terrain_height_map& height_map) -> json
{
    return json{
        {"texture",  height_map.texture ? json(height_map.texture->get_name()) : json()},
        {"channel",  get_height_channel_identifier(height_map.channel)},
        {"rotation", height_map.rotation},
        {"scale",    {height_map.scale.x, height_map.scale.y}},
        {"offset",   {height_map.offset.x, height_map.offset.y}}
    };
}

[[nodiscard]] auto terrain_to_json(const Terrain& terrain) -> json
{
    const erhe::terrain::Terrain_data& data = terrain.get_data();
    json regions = json::array();
    for (const auto& [coordinate, region] : data.get_regions()) {
        regions.push_back(json::array({coordinate.x, coordinate.y}));
    }
    json chunks = json::array();
    // The chunks' vertex formats (doc/editor/terrain.md "Walkability"): the layer weight stream with a palette or the
    // walkability class, else the plain format; the bytes are those of the CPU soups the GPU vertices are built from.
    std::size_t layer_weight_chunk_count = 0;
    std::size_t chunk_vertex_bytes       = 0;
    for (const auto& [coordinate, chunk] : terrain.get_chunks()) {
        const std::shared_ptr<erhe::primitive::Triangle_soup>& soup = chunk.surface.soup;
        if (soup) {
            chunk_vertex_bytes += soup->vertex_data.size();
            if (soup->vertex_format.find_attribute(erhe::dataformat::Vertex_attribute_usage::custom, erhe::dataformat::custom_attribute_layer_weights_low).attribute != nullptr) {
                ++layer_weight_chunk_count;
            }
        }
        chunks.push_back({
            {"chunk", json::array({coordinate.x, coordinate.y})},
            {"id",    chunk.mesh->get_id()},
            {"name",  chunk.mesh->get_name()}
        });
    }
    json palette = json::array();
    for (std::size_t entry = 0; entry < terrain.get_palette().size(); ++entry) {
        const std::shared_ptr<erhe::primitive::Material>& material = terrain.get_palette()[entry];
        palette.push_back({
            {"entry",         entry},
            {"material_name", material ? json(material->get_name()) : json()},
            {"material_id",   material ? json(material->get_id())   : json()}
        });
    }
    const erhe::terrain::Surface_rule& rule = terrain.get_surface_rule();
    const auto rule_entry = [](const std::optional<std::uint8_t> entry) -> json {
        return entry.has_value() ? json(entry.value()) : json();
    };
    const json surface_rule{
        {"flat",  rule_entry(rule.flat_entry)},
        {"steep", rule_entry(rule.steep_entry)},
        {"snow",  rule_entry(rule.snow_entry)}
    };
    const std::optional<glm::vec2> kept_range = terrain.get_height_range();
    const erhe::terrain::Sample_rectangle bounds = data.get_allocated_bounds();
    float      height_min = 0.0f;
    float      height_max = 0.0f;
    const bool has_range  = data.get_height_range(height_min, height_max);
    const glm::vec3 position = terrain.world_from_node_transform().get_translation();
    json unread_regions = json::array();
    for (const glm::ivec2 region : terrain.get_unread_regions()) {
        unread_regions.push_back(json::array({region.x, region.y}));
    }
    const Scene_root* const terrain_scene = dynamic_cast<const Scene_root*>(terrain.get_item_host());
    const Terrain_system* const system = find_terrain_system(terrain);
    std::vector<const erhe::primitive::Indexed_edge_lines*> edge_lists;
    const std::size_t chunks_with_edge_lines = collect_edge_lists(terrain, edge_lists);
    // Over every terrain of the scene: the lists the chunks of equal shape share across terrains.
    std::vector<const erhe::primitive::Indexed_edge_lines*> scene_edge_lists;
    if (system != nullptr) {
        for (const Terrain* const scene_terrain : system->get_terrains()) {
            static_cast<void>(collect_edge_lists(*scene_terrain, scene_edge_lists));
        }
    }
    const std::string* const unreadable = ((terrain_scene != nullptr) && (system != nullptr) && !terrain_scene->get_source_path().empty())
        ? system->find_unreadable_reason(get_terrain_container_path(terrain_scene->get_source_path()))
        : nullptr;
    const json storage{
        {"stored_container",     terrain.get_stored_container().empty() ? json() : json(get_terrain_container_name(terrain.get_stored_container()))},
        {"container_unreadable", (unreadable != nullptr) ? json(*unreadable) : json()},
        {"dirty_region_count",   terrain.get_dirty_regions().size()},
        {"dirty_surface_region_count", terrain.get_dirty_surface_regions().size()},
        {"dirty_texcoord_region_count", terrain.get_dirty_texcoord_regions().size()},
        {"dirty_walkability_region_count", terrain.get_dirty_walkability_regions().size()},
        {"dirty_color_region_count", terrain.get_dirty_color_regions().size()},
        {"unread_regions",       unread_regions}
    };
    // The generated texture coordinates (doc/editor/terrain.md "Texture coordinates"); null without them.
    const std::optional<erhe::terrain::Texture_map_record>& texture_map = data.get_texture_map_record();
    const json texture_coordinates = texture_map.has_value()
        ? json{
            {"out_of_date", texture_map->freshness == erhe::terrain::Texture_map_freshness::out_of_date},
            {"method",      erhe::terrain::c_str(texture_map->method)},
            {"max_abs_log", texture_map->max_abs_log},
            {"rms_log",     texture_map->rms_log},
            // null: unknown (a record read from a container written before the figures).
            {"anisotropy",  texture_map->anisotropy.has_value() ? anisotropy_to_json(texture_map->anisotropy.value()) : json()},
            {"planar",      texture_map->planar.has_value()
                ? json{
                    {"max_abs_log", texture_map->planar->max_abs_log},
                    {"rms_log",     texture_map->planar->rms_log},
                    {"anisotropy",  anisotropy_to_json(texture_map->planar->anisotropy)}
                }
                : json()},
            {"hash",        data.hash_texture_displacements().to_hex()}
        }
        : json();
    return json{
        {"storage",        storage},
        {"texture_coordinates", texture_coordinates},
        {"texture_coordinates_job", texture_map_job_to_json(terrain)},
        {"name",           terrain.get_name()},
        {"id",             terrain.get_id()},
        {"storage_id",     fmt::format("{:016x}", terrain.get_storage_id())},
        {"visible",        terrain.is_visible()},
        {"position",       json::array({position.x, position.y, position.z})},
        {"sample_spacing", data.get_sample_spacing()},
        {"region_size",    data.get_region_size()},
        {"snow_height",    terrain.get_snow_height()},
        {"checker_cells",  terrain.get_checker_cells()},
        {"checker_cell_size", (static_cast<float>(data.get_region_size()) * data.get_sample_spacing()) / static_cast<float>(terrain.get_checker_cells())},
        {"collision_level",      terrain.get_collision_level()},
        {"height_blend",         terrain.get_height_blend() == Terrain_height_blend::on},
        {"blend_width",          terrain.get_blend_width()},
        {"height_influence",     terrain.get_height_influence()},
        {"texture_source",       erhe::primitive::get_identifier(terrain.get_texture_source())},
        {"wet_roughness",        terrain.get_wetness().roughness},
        {"wet_darkening",        terrain.get_wetness().darkening},
        {"macro_variation",      terrain.get_macro_variation().mode == erhe::primitive::Macro_variation_mode::on},
        {"macro_color_0",        json::array({terrain.get_macro_variation().color_0.r, terrain.get_macro_variation().color_0.g, terrain.get_macro_variation().color_0.b})},
        {"macro_color_1",        json::array({terrain.get_macro_variation().color_1.r, terrain.get_macro_variation().color_1.g, terrain.get_macro_variation().color_1.b})},
        {"macro_scale_0",        terrain.get_macro_variation().scale_0},
        {"macro_scale_1",        terrain.get_macro_variation().scale_1},
        {"macro_strength",       terrain.get_macro_variation().strength},
        {"height_map",           height_map_to_json(terrain.get_height_map())},
        {"collision_body_count", terrain.get_collision_body_count()},
        {"collision_dirty_count", terrain.get_collision_dirty_count()},
        {"region_count",   data.get_region_count()},
        {"regions",        regions},
        {"sample_count",   data.get_sample_count()},
        {"sample_bounds",  {{"min", json::array({bounds.min.x, bounds.min.y})}, {"max", json::array({bounds.max.x, bounds.max.y})}}},
        {"height_min",     has_range ? json(height_min) : json()},
        {"height_max",     has_range ? json(height_max) : json()},
        {"kept_height_range", kept_range.has_value() ? json::array({kept_range->x, kept_range->y}) : json()},
        {"hash",           data.hash_heights().to_hex()},
        {"surface_hash",   data.hash_surface().to_hex()},
        {"painted_sample_count", terrain.get_painted_sample_count()},
        {"walkability_hash",     data.hash_walkability().to_hex()},
        {"walkable_sample_count", terrain.get_walkability_sample_count(erhe::terrain::Walkability::walkable)},
        {"blocked_sample_count",  terrain.get_walkability_sample_count(erhe::terrain::Walkability::blocked)},
        {"color_hash",            data.hash_color().to_hex()},
        {"color_painted_sample_count", terrain.get_color_painted_sample_count()},
        {"palette",        palette},
        {"surface_rule",   surface_rule},
        {"chunk_count",    terrain.get_chunks().size()},
        {"chunk_vertex_format", {
            {"layer_weights_chunk_count", layer_weight_chunk_count},
            {"vertex_bytes",              chunk_vertex_bytes}
        }},
        // The scene's views in Terrain Walkability; while any, the chunks carry the walkability class.
        {"walkability_overlay_view_count", (system != nullptr) ? system->get_walkability_view_count() : std::size_t{0}},
        {"chunks_with_edge_lines", chunks_with_edge_lines},
        {"edge_list_count",        edge_lists.size()},
        {"scene_edge_list_count",  scene_edge_lists.size()},
        {"chunks",         chunks}
    };
}

[[nodiscard]] auto to_json(const glm::vec4& color) -> json
{
    return json::array({color.r, color.g, color.b, color.a});
}

// The Terrain tool's values and state: the reply of terrain_get_tool_settings and terrain_set_tool_settings.
[[nodiscard]] auto terrain_tool_to_json(const App_context& context, const Terrain_tool& tool) -> json
{
    const Terrain_tool_config& config = tool.get_config();
    json brush = json();
    const std::optional<Terrain_brush>& tool_brush = tool.get_brush();
    if (tool_brush.has_value()) {
        const std::shared_ptr<Terrain> terrain = tool_brush->terrain.lock();
        brush = json{
            {"terrain_id",    terrain ? json(terrain->get_id()) : json()},
            {"center",        json::array({tool_brush->center.x, tool_brush->center.y, tool_brush->center.z})},
            {"radius",        tool_brush->radius},
            {"circle_radius", tool.get_circle_radius()}
        };
    }
    const std::shared_ptr<Terrain> palette_terrain = tool.get_palette_terrain();
    json reply = json{
        {"tool_active", (context.tools != nullptr) && (context.tools->get_priority_tool() == &tool)},
        {"palette_terrain_id", palette_terrain ? json(palette_terrain->get_id()) : json()},
        {"operation",   c_str(to_terrain_operation(config.operation))},
        {"right_operation", c_str(to_terrain_operation(config.right_operation))},
        {"radius",      config.radius},
        {"strength",    config.strength},
        {"falloff",     config.falloff},
        {"entry",       config.entry},
        {"right_entry", config.right_entry},
        {"spray_strength", config.spray_strength},
        {"shape",       c_str(to_brush_shape(config.shape))},
        {"patch_anchor", c_str(to_patch_anchor(config.patch_anchor))},
        {"move_content", config.move_content},
        {"tint_color",  json::array({config.tint_color.r, config.tint_color.g, config.tint_color.b})},
        {"brush",       brush},
        {"stroke_open", tool.is_stroke_open()}
    };
    const std::optional<Terrain_stroke_button>          stroke_button    = tool.get_stroke_button();
    const std::optional<Terrain_operation>     stroke_operation = tool.get_stroke_operation();
    reply["stroke_button"]    = stroke_button.has_value()    ? json(c_str(stroke_button.value()))    : json();
    reply["stroke_operation"] = stroke_operation.has_value() ? json(c_str(stroke_operation.value())) : json();
    if (context.editor_settings != nullptr) {
        reply["brush_color"]  = to_json(context.editor_settings->debug_visualizations_style.terrain_brush_color);
        reply["stroke_color"] = to_json(context.editor_settings->debug_visualizations_style.terrain_stroke_color);
    }
    return reply;
}

} // anonymous namespace

auto Mcp_server::action_terrain_create(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(
        args, {"scene_name", "name", "position", "sample_spacing", "region_size", "region_min", "region_count", "fill"}
    );
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_create: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_create: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain_create_settings settings{};
    if (
        !read_string  (args, "name",           settings.name,           settings.name,           error) ||
        !read_float   (args, "sample_spacing", settings.sample_spacing, settings.sample_spacing, error) ||
        !read_int     (args, "region_size",    settings.region_size,    settings.region_size,    error) ||
        !read_int_pair(args, "region_min",     settings.region_min,     settings.region_min,     error) ||
        !read_int_pair(args, "region_count",   settings.region_count,   settings.region_count,   error) ||
        !read_fill    (args, settings.fill, error)
    ) {
        return make_error_content("terrain_create: " + error);
    }
    if (args.contains("position") && !read_number_array(args, "position", &settings.position.x, 3, error)) {
        return make_error_content("terrain_create: " + error);
    }
    std::optional<std::string> refusal = terrain_scene_refusal(*scene_root);
    if (!refusal.has_value()) {
        refusal = terrain_create_refusal(settings);
    }
    if (refusal.has_value()) {
        return make_error_content("terrain_create: " + refusal.value());
    }
    const std::shared_ptr<erhe::Hierarchy> parent = scene_root->get_hosted_scene()->get_root_node();
    const std::optional<std::string> name_refusal = terrain_name_refusal(*parent, settings.name);
    if (name_refusal.has_value()) {
        return make_error_content("terrain_create: " + name_refusal.value());
    }

    const std::shared_ptr<Terrain> terrain = make_filled_terrain(settings);
    const erhe::terrain::Terrain_data& data = terrain->get_data();

    const std::shared_ptr<Terrain_create_operation> operation = std::make_shared<Terrain_create_operation>(m_context, terrain, parent);
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content("terrain_create: " + operation->get_error());
    }
    if (outcome == Operation_outcome::deferred) {
        // Queued behind a save hold: the item is created when the hold ends.
        return make_json_content({{"scene_name", scene_name}, {"name", terrain->get_name()}, {"id", terrain->get_id()}, {"queued", true}}).dump();
    }
    log_mcp->info("terrain_create '{}': {} regions, {} chunks", terrain->get_name(), data.get_region_count(), terrain->get_chunks().size());
    json reply = terrain_to_json(*terrain);
    reply["scene_name"] = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::query_terrain_get(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_get: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_get: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_get: " + error);
    }
    json reply = terrain_to_json(*terrain);
    reply["scene_name"] = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::query_terrain_get_height(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "x", "z"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_get_height: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_get_height: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_get_height: " + error);
    }
    if (!args.contains("x") || !args.contains("z")) {
        return make_error_content("terrain_get_height: give the world position as 'x' and 'z'");
    }
    float x = 0.0f;
    float z = 0.0f;
    if (!read_float(args, "x", 0.0f, x, error) || !read_float(args, "z", 0.0f, z, error)) {
        return make_error_content("terrain_get_height: " + error);
    }
    const glm::vec3                 world_position{x, 0.0f, z};
    const std::optional<float>      height = terrain->get_world_height(world_position);
    const std::optional<glm::vec3>  normal = terrain->get_world_normal(world_position);
    if (!height.has_value() || !normal.has_value()) {
        return make_json_content({{"terrain_id", terrain->get_id()}, {"outside", true}}).dump();
    }
    const glm::vec3 n = normal.value();
    const std::optional<erhe::terrain::Surface_weights> weights = erhe::terrain::get_surface_weights_at(
        terrain->get_data(), terrain->get_surface_rule(), terrain->get_snow_height(), terrain->get_set_entries(), terrain->get_local_position(world_position)
    );
    json surface_weights = json();
    if (weights.has_value()) {
        surface_weights = json::array();
        for (const float weight : weights.value()) {
            surface_weights.push_back(weight);
        }
    }
    // The color layer of the nearest sample, its bytes as stored (doc/editor/terrain.md "Color layer").
    const glm::vec2  local   = terrain->get_local_position(world_position);
    const float      spacing = terrain->get_data().get_sample_spacing();
    const glm::ivec2 sample{static_cast<int>(std::lround(local.x / spacing)), static_cast<int>(std::lround(local.y / spacing))};
    const erhe::terrain::Color_sample* const color_sample = terrain->get_data().find_color_sample(sample);
    const json color = (color_sample != nullptr)
        ? json{
            {"sample",  json::array({sample.x, sample.y})},
            {"tint",    json::array({color_sample->tint.r, color_sample->tint.g, color_sample->tint.b})},
            {"wetness", color_sample->wetness}
        }
        : json();
    return make_json_content({
        {"terrain_id",      terrain->get_id()},
        {"outside",         false},
        {"height",          height.value()},
        {"position",        json::array({x, height.value(), z})},
        {"normal",          json::array({n.x, n.y, n.z})},
        {"surface_weights", surface_weights},
        {"color",           color}
    }).dump();
}

auto Mcp_server::query_terrain_raycast(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(
        args, {"scene_name", "terrain_id", "terrain_name", "origin", "direction", "max_distance"}
    );
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_raycast: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_raycast: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_raycast: " + error);
    }
    if (!args.contains("origin") || !args.contains("direction")) {
        return make_error_content("terrain_raycast: give the world ray as 'origin' and 'direction'");
    }
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f};
    if (!read_number_array(args, "origin", &origin.x, 3, error) || !read_number_array(args, "direction", &direction.x, 3, error)) {
        return make_error_content("terrain_raycast: " + error);
    }
    if (direction == glm::vec3{0.0f}) {
        return make_error_content("terrain_raycast: 'direction' must be a non-zero vector");
    }
    float max_distance = std::numeric_limits<float>::infinity();
    if (args.contains("max_distance")) {
        if (!read_float(args, "max_distance", 0.0f, max_distance, error)) {
            return make_error_content("terrain_raycast: " + error);
        }
        if (max_distance < 0.0f) {
            return make_error_content("terrain_raycast: 'max_distance' must not be negative");
        }
    }
    const std::optional<erhe::terrain::Ray_hit> hit = terrain->intersect_world_ray(origin, direction, max_distance);
    if (!hit.has_value()) {
        return make_json_content({{"terrain_id", terrain->get_id()}, {"hit", false}}).dump();
    }
    const glm::vec3 p = hit->position;
    const glm::vec3 n = hit->normal;
    return make_json_content({
        {"terrain_id", terrain->get_id()},
        {"hit",        true},
        {"distance",   hit->distance},
        {"position",   json::array({p.x, p.y, p.z})},
        {"normal",     json::array({n.x, n.y, n.z})},
        {"face",       erhe::terrain::c_str(hit->face)}
    }).dump();
}

auto Mcp_server::change_terrain_region(const json& args, const Terrain_region_change change) -> std::string
{
    const bool        is_add    = (change == Terrain_region_change::add);
    const char* const tool_name = is_add ? "terrain_add_region" : "terrain_remove_region";
    const std::optional<std::string> unknown = is_add
        ? find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "region", "fill"})
        : find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "region"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("{}: unknown argument '{}'", tool_name, unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content(std::string{tool_name} + ": " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content(fmt::format("{}: {}", tool_name, error));
    }
    if (!args.contains("region")) {
        return make_error_content(fmt::format("{}: give the region coordinate as 'region' [i, j]", tool_name));
    }
    glm::ivec2                 region{0, 0};
    erhe::terrain::Region_fill fill{};
    if (!read_int_pair(args, "region", region, region, error) || (is_add && !read_fill(args, fill, error))) {
        return make_error_content(fmt::format("{}: {}", tool_name, error));
    }
    const std::optional<std::string> refusal = is_add
        ? terrain_region_add_refusal(*terrain, region, fill)
        : terrain_region_remove_refusal(*terrain, region);
    if (refusal.has_value()) {
        return make_error_content(fmt::format("{}: {}", tool_name, refusal.value()));
    }
    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    const std::shared_ptr<Terrain_region_operation> operation = std::make_shared<Terrain_region_operation>(terrain_shared, region, change, fill);
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content(fmt::format("{}: {}", tool_name, operation->get_error()));
    }
    if (outcome == Operation_outcome::deferred) {
        return make_json_content({{"scene_name", scene_name}, {"terrain_id", terrain->get_id()}, {"queued", true}}).dump();
    }
    json reply = terrain_to_json(*terrain);
    reply["scene_name"] = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_set_surface(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "snow_height", "checker_cells", "collision_level", "height_blend", "blend_width", "height_influence", "texture_source", "height_map", "height_channel", "height_map_rotation", "height_map_scale", "height_map_offset", "wet_roughness", "wet_darkening", "macro_variation", "macro_color_0", "macro_color_1", "macro_scale_0", "macro_scale_1", "macro_strength"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_set_surface: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_set_surface: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_set_surface: " + error);
    }
    const Terrain_surface before = terrain->get_surface();
    Terrain_surface       after  = before;
    if (
        !read_float(args, "snow_height",   after.snow_height,   after.snow_height,   error) ||
        !read_int  (args, "checker_cells", after.checker_cells, after.checker_cells, error) ||
        !read_int  (args, "collision_level", after.collision_level, after.collision_level, error) ||
        !read_float(args, "blend_width",     after.blend_width,     after.blend_width,     error) ||
        !read_float(args, "height_influence", after.height_influence, after.height_influence, error) ||
        !read_float(args, "wet_roughness",    after.wetness.roughness, after.wetness.roughness, error) ||
        !read_float(args, "wet_darkening",    after.wetness.darkening, after.wetness.darkening, error) ||
        !read_float(args, "macro_scale_0",    after.macro_variation.scale_0, after.macro_variation.scale_0, error) ||
        !read_float(args, "macro_scale_1",    after.macro_variation.scale_1, after.macro_variation.scale_1, error) ||
        !read_float(args, "macro_strength",   after.macro_variation.strength, after.macro_variation.strength, error) ||
        !read_tint_color(args, "macro_color_0", after.macro_variation.color_0, error) ||
        !read_tint_color(args, "macro_color_1", after.macro_variation.color_1, error)
    ) {
        return make_error_content("terrain_set_surface: " + error);
    }
    if (args.contains("height_blend")) {
        const json& height_blend = args.at("height_blend");
        if (!height_blend.is_boolean()) {
            return make_error_content("terrain_set_surface: 'height_blend' must be a boolean");
        }
        after.height_blend = height_blend.get<bool>() ? Terrain_height_blend::on : Terrain_height_blend::off;
    }
    if (args.contains("macro_variation")) {
        const json& macro_variation = args.at("macro_variation");
        if (!macro_variation.is_boolean()) {
            return make_error_content("terrain_set_surface: 'macro_variation' must be a boolean");
        }
        after.macro_variation.mode = macro_variation.get<bool>() ? erhe::primitive::Macro_variation_mode::on : erhe::primitive::Macro_variation_mode::off;
    }
    if (args.contains("texture_source")) {
        const json& texture_source = args.at("texture_source");
        const std::optional<erhe::primitive::Texgen_mode> mode = texture_source.is_string()
            ? erhe::primitive::parse_texgen_mode(texture_source.get<std::string>())
            : std::optional<erhe::primitive::Texgen_mode>{};
        if (!mode.has_value()) {
            return make_error_content(
                "terrain_set_surface: 'texture_source' must be one of \"uv0\", \"uv1\", \"uv2\", \"world_xy\", \"world_xz\", \"world_yz\", "
                "\"node_xy\", \"node_xz\", \"node_yz\", \"tangent\", \"terrain_uv\""
            );
        }
        after.texture_source = mode.value();
    }
    if (args.contains("height_map")) {
        const json& height_map = args.at("height_map");
        if (height_map.is_null() || (height_map.is_string() && height_map.get<std::string>().empty())) {
            after.height_map.texture.reset();
        } else if (!height_map.is_string()) {
            return make_error_content("terrain_set_surface: 'height_map' must be a texture name, or null or \"\" for none");
        } else {
            const std::string name = height_map.get<std::string>();
            std::shared_ptr<erhe::graphics::Texture> texture;
            const std::shared_ptr<Content_library>& library = scene_root->get_content_library();
            if (library) {
                const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> library_lock{library->mutex};
                for (const std::shared_ptr<erhe::graphics::Texture>& candidate : library->get_all<erhe::graphics::Texture>()) {
                    if (candidate->get_name() == name) {
                        texture = candidate;
                        break;
                    }
                }
            }
            if (!texture) {
                return make_error_content(fmt::format("terrain_set_surface: the scene's library has no texture named '{}'", name));
            }
            after.height_map.texture = texture;
        }
    }
    if (args.contains("height_channel")) {
        const json& channel = args.at("height_channel");
        const std::string name = channel.is_string() ? channel.get<std::string>() : std::string{};
        const std::optional<erhe::primitive::Texture_channel> parsed = parse_height_channel(name);
        if (!parsed.has_value()) {
            return make_error_content("terrain_set_surface: 'height_channel' must be one of \"r\", \"g\", \"b\", \"a\"");
        }
        after.height_map.channel = parsed.value();
    }
    if (!read_float(args, "height_map_rotation", after.height_map.rotation, after.height_map.rotation, error)) {
        return make_error_content("terrain_set_surface: " + error);
    }
    for (const std::pair<const char*, glm::vec2*>& field : {std::pair<const char*, glm::vec2*>{"height_map_scale", &after.height_map.scale}, std::pair<const char*, glm::vec2*>{"height_map_offset", &after.height_map.offset}}) {
        if (!args.contains(field.first)) {
            continue;
        }
        const json& value = args.at(field.first);
        if (!value.is_array() || (value.size() != 2) || !value[0].is_number() || !value[1].is_number()) {
            return make_error_content(fmt::format("terrain_set_surface: '{}' must be an array of two numbers", field.first));
        }
        *field.second = glm::vec2{value[0].get<float>(), value[1].get<float>()};
    }
    std::optional<std::string> refusal = snow_height_refusal(after.snow_height);
    if (!refusal.has_value()) {
        refusal = checker_cells_refusal(after.checker_cells, terrain->get_data().get_region_size());
    }
    if (!refusal.has_value()) {
        refusal = collision_level_refusal(after.collision_level);
    }
    if (!refusal.has_value()) {
        refusal = blend_width_refusal(after.blend_width);
    }
    if (!refusal.has_value()) {
        refusal = height_influence_refusal(after.height_influence);
    }
    if (!refusal.has_value()) {
        refusal = height_map_refusal(after.height_map);
    }
    if (!refusal.has_value()) {
        refusal = wetness_refusal(after.wetness);
    }
    if (!refusal.has_value()) {
        refusal = macro_variation_refusal(after.macro_variation);
    }
    if (refusal.has_value()) {
        return make_error_content("terrain_set_surface: " + refusal.value());
    }
    Terrain_surface_change change;
    if (after.snow_height != before.snow_height) {
        change.snow_height = after.snow_height;
    }
    if (after.checker_cells != before.checker_cells) {
        change.checker_cells = after.checker_cells;
    }
    if (after.collision_level != before.collision_level) {
        change.collision_level = after.collision_level;
    }
    if (after.height_blend != before.height_blend) {
        change.height_blend = after.height_blend;
    }
    if (after.blend_width != before.blend_width) {
        change.blend_width = after.blend_width;
    }
    if (after.height_influence != before.height_influence) {
        change.height_influence = after.height_influence;
    }
    if (after.texture_source != before.texture_source) {
        change.texture_source = after.texture_source;
    }
    if (after.height_map != before.height_map) {
        change.height_map = after.height_map;
    }
    if (after.wetness.roughness != before.wetness.roughness) {
        change.wet_roughness = after.wetness.roughness;
    }
    if (after.wetness.darkening != before.wetness.darkening) {
        change.wet_darkening = after.wetness.darkening;
    }
    if (after.macro_variation != before.macro_variation) {
        change.macro_variation = after.macro_variation;
    }
    const bool changed = !change.is_empty();
    Terrain_surface_rebuild rebuild{};
    if (changed) {
        const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
        const std::shared_ptr<Terrain_surface_operation> operation = std::make_shared<Terrain_surface_operation>(terrain_shared, change);
        const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
        if (outcome == Operation_outcome::refused) {
            return make_error_content("terrain_set_surface: " + operation->get_error());
        }
        if (outcome == Operation_outcome::deferred) {
            return make_json_content({{"scene_name", scene_name}, {"terrain_id", terrain->get_id()}, {"queued", true}}).dump();
        }
        rebuild = operation->get_rebuild();
    }
    json reply = terrain_to_json(*terrain);
    reply["recorded"]       = changed;
    reply["rebuilt_chunks"] = rebuild.chunks;
    reply["rebuilt_bodies"] = rebuild.bodies;
    reply["scene_name"]     = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_resample(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "direction"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_resample: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_resample: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    // A part id (a chunk, the material) names no terrain and is refused here.
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_resample: " + error);
    }
    std::string direction_name;
    if (!args.contains("direction") || !read_string(args, "direction", "", direction_name, error)) {
        return make_error_content("terrain_resample: give 'direction' as \"upsample\" or \"downsample\"");
    }
    erhe::terrain::Resample_direction direction = erhe::terrain::Resample_direction::upsample;
    if (direction_name == erhe::terrain::c_str(erhe::terrain::Resample_direction::downsample)) {
        direction = erhe::terrain::Resample_direction::downsample;
    } else if (direction_name != erhe::terrain::c_str(erhe::terrain::Resample_direction::upsample)) {
        return make_error_content(fmt::format("terrain_resample: 'direction' must be \"upsample\" or \"downsample\", not '{}'", direction_name));
    }
    const std::optional<std::string> refusal = terrain_resample_refusal(*terrain, direction);
    if (refusal.has_value()) {
        return make_error_content("terrain_resample: " + refusal.value());
    }
    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    const std::shared_ptr<Terrain_resample_operation> operation = std::make_shared<Terrain_resample_operation>(terrain_shared, direction);
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content("terrain_resample: " + operation->get_error());
    }
    if (outcome == Operation_outcome::deferred) {
        return make_json_content({{"scene_name", scene_name}, {"terrain_id", terrain->get_id()}, {"queued", true}}).dump();
    }
    json reply = terrain_to_json(*terrain);
    reply["rebuilt_chunks"] = operation->get_rebuild().chunks;
    reply["rebuilt_bodies"] = operation->get_rebuild().bodies;
    reply["scene_name"]     = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_generate_texture_coordinates(const json& args) -> std::string
{
    constexpr std::string_view tool = "terrain_generate_texture_coordinates";
    const std::optional<std::string> unknown = find_unknown_key(
        args,
        {
            "scene_name", "terrain_id", "terrain_name", "method", "tolerance", "max_iterations_per_level", "isotropy_weight",
            "curvature_smoothing_radius", "curvature_turning_radius", "curvature_floor", "hold"
        }
    );
    if (unknown.has_value()) {
        return make_error_content(fmt::format("{}: unknown argument '{}'", tool, unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    // A part id (a chunk, the material) names no terrain and is refused here.
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    Texture_map_job_parameters parameters{};
    if (args.contains("method")) {
        const json& method = args.at("method");
        const std::optional<erhe::terrain::Texture_map_method> parsed = method.is_string()
            ? erhe::terrain::parse_texture_map_method(method.get<std::string>())
            : std::optional<erhe::terrain::Texture_map_method>{};
        if (!parsed.has_value()) {
            return make_error_content(fmt::format("{}: 'method' must be \"isotropic\" or \"area_transport\"", tool));
        }
        parameters.method = parsed.value();
    }
    const bool isotropic = (parameters.method == erhe::terrain::Texture_map_method::isotropic);
    if (!isotropic) {
        for (const char* const key : {"isotropy_weight", "curvature_smoothing_radius", "curvature_turning_radius", "curvature_floor"}) {
            if (args.contains(key)) {
                return make_error_content(fmt::format("{}: '{}' applies to the isotropic method only, not to area_transport", tool, key));
            }
        }
    }
    double tolerance                = isotropic ? parameters.isotropic.tolerance : parameters.transport.tolerance;
    int    max_iterations_per_level = isotropic ? parameters.isotropic.max_iterations_per_level : parameters.transport.max_iterations_per_level;
    erhe::terrain::Isotropic_map_parameters& isotropic_parameters = parameters.isotropic;
    if (
        !read_texture_map_double(args, "tolerance", tolerance, tolerance, error) ||
        !read_int               (args, "max_iterations_per_level", max_iterations_per_level, max_iterations_per_level, error) ||
        !read_texture_map_double(args, "isotropy_weight", isotropic_parameters.isotropy_weight, isotropic_parameters.isotropy_weight, error) ||
        !read_texture_map_double(args, "curvature_smoothing_radius", isotropic_parameters.curvature.smoothing_radius, isotropic_parameters.curvature.smoothing_radius, error) ||
        !read_texture_map_double(args, "curvature_turning_radius", isotropic_parameters.curvature.turning_radius, isotropic_parameters.curvature.turning_radius, error) ||
        !read_texture_map_double(args, "curvature_floor", isotropic_parameters.curvature.flatness_floor, isotropic_parameters.curvature.flatness_floor, error)
    ) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    Texture_map_job_hold hold = Texture_map_job_hold::none;
    if (args.contains("hold")) {
        if (!args.at("hold").is_boolean()) {
            return make_error_content(fmt::format("{}: 'hold' must be a boolean", tool));
        }
        hold = args.at("hold").get<bool>() ? Texture_map_job_hold::before_first_iteration : Texture_map_job_hold::none;
    }
    std::optional<std::string> refusal = texture_map_parameters_refusal(parameters.method, tolerance, max_iterations_per_level);
    if (!refusal.has_value()) {
        refusal = isotropic_map_parameters_refusal(isotropic_parameters.isotropy_weight, isotropic_parameters.curvature);
    }
    if (refusal.has_value()) {
        return make_error_content(fmt::format("{}: {}", tool, refusal.value()));
    }
    if (isotropic) {
        isotropic_parameters.tolerance                = tolerance;
        isotropic_parameters.max_iterations_per_level = max_iterations_per_level;
    } else {
        parameters.transport.tolerance                = tolerance;
        parameters.transport.max_iterations_per_level = max_iterations_per_level;
    }
    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    const std::optional<std::string> start_refusal = m_context.terrain_texture_map_jobs->start(terrain_shared, parameters, hold);
    if (start_refusal.has_value()) {
        return make_error_content(fmt::format("{}: {}", tool, start_refusal.value()));
    }
    json reply = terrain_to_json(*terrain);
    reply["scene_name"] = scene_name;
    return make_json_content(reply).dump();
}

namespace {

// The running job of the terrain the args name, or the refusal; for the cancel and release tools.
[[nodiscard]] auto find_running_texture_map_job(Terrain& terrain, std::string& out_error) -> std::shared_ptr<Texture_map_job>
{
    const std::shared_ptr<Texture_map_job>& job = terrain.get_texture_map_job();
    if (!job || (job->get_state() == Texture_map_job_state::finished)) {
        out_error = fmt::format("no texture coordinate job of terrain '{}' is running", terrain.get_name());
        return {};
    }
    return job;
}

} // anonymous namespace

auto Mcp_server::action_terrain_cancel_texture_coordinates(const json& args) -> std::string
{
    return texture_map_job_action(args, Texture_map_job_request::cancel);
}

auto Mcp_server::action_terrain_release_texture_coordinates_hold(const json& args) -> std::string
{
    return texture_map_job_action(args, Texture_map_job_request::release_hold);
}

auto Mcp_server::texture_map_job_action(const json& args, const Texture_map_job_request request) -> std::string
{
    const std::string_view tool = (request == Texture_map_job_request::cancel)
        ? std::string_view{"terrain_cancel_texture_coordinates"}
        : std::string_view{"terrain_release_texture_coordinates_hold"};
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("{}: unknown argument '{}'", tool, unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    const std::shared_ptr<Texture_map_job> job = find_running_texture_map_job(*terrain, error);
    if (!job) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    if (request == Texture_map_job_request::cancel) {
        job->request_cancel("cancelled over MCP");
    } else {
        job->release_hold();
    }
    json reply = terrain_to_json(*terrain);
    reply["scene_name"] = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_clear_texture_coordinates(const json& args) -> std::string
{
    constexpr std::string_view tool = "terrain_clear_texture_coordinates";
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("{}: unknown argument '{}'", tool, unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    const std::optional<std::string> refusal = terrain_texture_coordinates_clear_refusal(*terrain);
    if (refusal.has_value()) {
        return make_error_content(fmt::format("{}: {}", tool, refusal.value()));
    }
    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    const std::shared_ptr<Terrain_texture_coordinates_operation> operation = std::make_shared<Terrain_texture_coordinates_operation>(
        terrain_shared, erhe::terrain::Texture_displacements{}
    );
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        return make_error_content(fmt::format("{}: {}", tool, operation->get_error()));
    }
    if (outcome == Operation_outcome::deferred) {
        return make_json_content({{"scene_name", scene_name}, {"terrain_id", terrain->get_id()}, {"queued", true}}).dump();
    }
    json reply = terrain_to_json(*terrain);
    reply["rebuilt_chunks"] = operation->get_rebuilt_chunks();
    reply["scene_name"]     = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_set_palette(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"scene_name", "terrain_id", "terrain_name", "entries", "rule"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_set_palette: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_set_palette: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_set_palette: " + error);
    }
    Terrain_palette_change change{};
    const Terrain_palette& before = terrain->get_palette();
    if (args.contains("entries")) {
        const json& entries = args.at("entries");
        if (!entries.is_array() || (entries.size() > erhe::terrain::surface_entry_count)) {
            return make_error_content(fmt::format("terrain_set_palette: 'entries' must be an array of at most {} items", erhe::terrain::surface_entry_count));
        }
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        for (std::size_t entry = 0; entry < erhe::terrain::surface_entry_count; ++entry) {
            std::shared_ptr<erhe::primitive::Material> material;
            if (entry < entries.size()) {
                const json& item = entries.at(entry);
                if (item.is_string()) {
                    const std::string name = item.get<std::string>();
                    if (library) {
                        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
                        for (const std::shared_ptr<erhe::primitive::Material>& candidate : library->get_all<erhe::primitive::Material>()) {
                            if (candidate->get_name() == name) {
                                material = candidate;
                                break;
                            }
                        }
                    }
                    if (!material && before[entry] && (before[entry]->get_name() == name)) {
                        material = before[entry]; // the entry's own material, also when deleted from the library since
                    }
                    if (!material) {
                        return make_error_content(fmt::format("terrain_set_palette: entry {}: no material named '{}' in the scene's material library", entry, name));
                    }
                } else if (item.is_number_unsigned()) {
                    material = find_material_by_id(item.get<std::size_t>());
                    if (!material) {
                        return make_error_content(fmt::format("terrain_set_palette: entry {}: no material with id {}", entry, item.get<std::size_t>()));
                    }
                } else if (!item.is_null()) {
                    return make_error_content(fmt::format("terrain_set_palette: entry {} must be a material name, a material id or null", entry));
                }
            }
            if (material == before[entry]) {
                continue; // an unchanged entry keeps its material, also one deleted from the library since
            }
            if (material) {
                const std::optional<std::string> refusal = palette_material_refusal(*scene_root, *material);
                if (refusal.has_value()) {
                    return make_error_content(fmt::format("terrain_set_palette: entry {}: {}", entry, refusal.value()));
                }
            }
            change.entries[entry] = material;
        }
    }
    if (args.contains("rule")) {
        const json& rule_json = args.at("rule");
        if (!rule_json.is_object()) {
            return make_error_content("terrain_set_palette: 'rule' must be an object {flat, steep, snow}");
        }
        const std::optional<std::string> unknown_rule = find_unknown_key(rule_json, {"flat", "steep", "snow"});
        if (unknown_rule.has_value()) {
            return make_error_content(fmt::format("terrain_set_palette: unknown rule key '{}'", unknown_rule.value()));
        }
        erhe::terrain::Surface_rule rule = terrain->get_surface_rule();
        const std::pair<const char*, std::optional<std::uint8_t>*> fields[] = {
            {"flat", &rule.flat_entry}, {"steep", &rule.steep_entry}, {"snow", &rule.snow_entry}
        };
        for (const std::pair<const char*, std::optional<std::uint8_t>*>& field : fields) {
            if (!rule_json.contains(field.first)) {
                continue;
            }
            const json& value = rule_json.at(field.first);
            if (value.is_null()) {
                field.second->reset();
            } else if (value.is_number_unsigned() && (value.get<std::uint64_t>() < erhe::terrain::surface_entry_count)) {
                *field.second = static_cast<std::uint8_t>(value.get<std::uint64_t>());
            } else {
                return make_error_content(fmt::format("terrain_set_palette: rule '{}' must be a palette entry 0 .. {} or null", field.first, erhe::terrain::surface_entry_count - 1));
            }
        }
        const std::optional<std::string> refusal = surface_rule_refusal(rule);
        if (refusal.has_value()) {
            return make_error_content("terrain_set_palette: " + refusal.value());
        }
        const erhe::terrain::Surface_rule& current = terrain->get_surface_rule();
        if ((rule.flat_entry != current.flat_entry) || (rule.steep_entry != current.steep_entry) || (rule.snow_entry != current.snow_entry)) {
            change.rule = rule;
        }
    }
    const bool  changed        = !change.is_empty();
    std::size_t rebuilt_chunks = 0;
    if (changed) {
        const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
        const std::shared_ptr<Terrain_palette_operation> operation = std::make_shared<Terrain_palette_operation>(terrain_shared, change);
        const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
        if (outcome == Operation_outcome::refused) {
            return make_error_content("terrain_set_palette: " + operation->get_error());
        }
        if (outcome == Operation_outcome::deferred) {
            return make_json_content({{"scene_name", scene_name}, {"terrain_id", terrain->get_id()}, {"queued", true}}).dump();
        }
        rebuilt_chunks = operation->get_rebuilt_chunks();
    }
    json reply = terrain_to_json(*terrain);
    reply["recorded"]       = changed;
    reply["rebuilt_chunks"] = rebuilt_chunks;
    reply["scene_name"]     = scene_name;
    return make_json_content(reply).dump();
}

auto Mcp_server::action_terrain_stroke(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(
        args, {"scene_name", "terrain_id", "terrain_name", "operation", "radius", "strength", "falloff", "points", "time_step", "entry", "shape", "patch_anchor", "move_content", "color"}
    );
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_stroke: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_stroke: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_stroke: " + error);
    }
    if (!args.contains("operation") || !args.contains("radius") || !args.contains("points")) {
        return make_error_content("terrain_stroke: give 'operation', 'radius' and 'points'");
    }
    std::string operation_name;
    if (!read_string(args, "operation", "", operation_name, error)) {
        return make_error_content("terrain_stroke: " + error);
    }
    const std::optional<Terrain_operation> operation = find_terrain_operation(operation_name);
    if (!operation.has_value()) {
        return make_error_content(fmt::format("terrain_stroke: operation '{}' is not raise, lower, smooth, flatten, smudge, paint, spray, unpaint, material_smooth, material_smudge, mark_walkable, mark_blocked, clear_walkability, tint, wet or dry", operation_name));
    }
    const Terrain_layer layer = get_layer(operation.value());
    if (layer == Terrain_layer::color) {
        // A color dab takes no palette entry or smudge patch.
        for (const char* const key : {"entry", "patch_anchor"}) {
            if (args.contains(key)) {
                return make_error_content(fmt::format("terrain_stroke: {} takes no '{}'", operation_name, key));
            }
        }
    }
    if ((operation.value() == Terrain_operation::tint) != args.contains("color")) {
        return make_error_content((operation.value() == Terrain_operation::tint)
            ? std::string{"terrain_stroke: tint takes the target 'color' [r, g, b], linear factors in 0 .. 1"}
            : fmt::format("terrain_stroke: {} takes no 'color' (only tint does)", operation_name));
    }
    if (layer == Terrain_layer::walkability) {
        // A walkability dab writes its value over the shape: no strength, falloff, time step, entry or patch.
        for (const char* const key : {"strength", "falloff", "time_step", "entry", "patch_anchor"}) {
            if (args.contains(key)) {
                return make_error_content(fmt::format("terrain_stroke: {} takes no '{}' (only 'radius', 'shape' and 'points')", operation_name, key));
            }
        }
    }
    Terrain_brush_settings settings{
        .operation = operation.value(),
        .strength  = (layer == Terrain_layer::heights) ? Terrain_brush_settings{}.strength : default_spray_strength
    };
    float time_step = 1.0f / 60.0f;
    int   entry     = 0;
    if (
        !read_float(args, "radius",    settings.radius,   settings.radius,   error) ||
        !read_float(args, "strength",  settings.strength, settings.strength, error) ||
        !read_float(args, "falloff",   settings.falloff,  settings.falloff,  error) ||
        !read_float(args, "time_step", time_step,         time_step,         error) ||
        !read_int  (args, "entry",     entry,             entry,             error)
    ) {
        return make_error_content("terrain_stroke: " + error);
    }
    if (uses_palette_entry(settings.operation) && !args.contains("entry")) {
        return make_error_content(fmt::format("terrain_stroke: {} takes the palette 'entry' 0 .. {}", c_str(settings.operation), erhe::terrain::surface_entry_count - 1));
    }
    if ((entry < 0) || (entry >= erhe::terrain::surface_entry_count)) {
        return make_error_content(fmt::format("terrain_stroke: entry {} is not a palette entry 0 .. {}", entry, erhe::terrain::surface_entry_count - 1));
    }
    settings.entry = static_cast<std::uint8_t>(entry);
    if (args.contains("shape")) {
        std::string shape_name;
        if (!read_string(args, "shape", "", shape_name, error)) {
            return make_error_content("terrain_stroke: " + error);
        }
        const std::optional<erhe::terrain::Brush_shape> shape = find_brush_shape(shape_name);
        if (!shape.has_value()) {
            return make_error_content(fmt::format("terrain_stroke: shape '{}' is not sphere or circle", shape_name));
        }
        settings.shape = shape.value();
    }
    if (args.contains("patch_anchor")) {
        std::string anchor_name;
        if (!read_string(args, "patch_anchor", "", anchor_name, error)) {
            return make_error_content("terrain_stroke: " + error);
        }
        const std::optional<erhe::terrain::Smudge_patch_anchor> anchor = find_patch_anchor(anchor_name);
        if (!anchor.has_value()) {
            return make_error_content(fmt::format("terrain_stroke: patch_anchor '{}' is not sample_grid or brush_center", anchor_name));
        }
        settings.patch_anchor = anchor.value();
    }
    glm::vec3 tint_color{1.0f};
    if (!read_tint_color(args, "color", tint_color, error)) {
        return make_error_content("terrain_stroke: " + error);
    }
    settings.tint_color = to_tint_bytes(tint_color);
    std::optional<std::string> refusal = terrain_brush_refusal(*terrain, settings);
    if (!refusal.has_value()) {
        refusal = brush_time_step_refusal(time_step);
    }
    if (refusal.has_value()) {
        return make_error_content("terrain_stroke: " + refusal.value());
    }
    const json& points_json = args.at("points");
    if (!points_json.is_array() || points_json.empty() || (points_json.size() > max_stroke_point_count)) {
        return make_error_content(fmt::format("terrain_stroke: 'points' must be an array of 1 .. {} world [x, z] points", max_stroke_point_count));
    }
    // Every dab is checked before the first one runs: a refused call changes nothing.
    std::vector<glm::vec3> points;
    points.reserve(points_json.size());
    for (std::size_t i = 0, end = points_json.size(); i < end; ++i) {
        const json& point = points_json[i];
        if (!point.is_array() || (point.size() != 2) || !point[0].is_number() || !point[1].is_number() ||
            !std::isfinite(point[0].get<double>()) || !std::isfinite(point[1].get<double>())) {
            return make_error_content(fmt::format("terrain_stroke: points[{}] must be an array of 2 finite numbers [x, z]", i));
        }
        const glm::vec3 world_position{point[0].get<float>(), 0.0f, point[1].get<float>()};
        const glm::vec2 center = terrain->get_local_position(world_position);
        bool valid = std::isfinite(world_position.x) && std::isfinite(world_position.z);
        if (valid && (layer == Terrain_layer::color)) {
            valid = erhe::terrain::is_valid_color_dab(terrain->get_data(), erhe::terrain::Color_dab{
                .operation = to_color_operation(settings.operation),
                .center    = center,
                .radius    = settings.radius,
                .strength  = settings.strength,
                .falloff   = settings.falloff,
                .time_step = time_step,
                .color     = settings.tint_color,
                .shape     = settings.shape
            });
        } else if (valid && (layer == Terrain_layer::walkability)) {
            valid = erhe::terrain::is_valid_walkability_dab(terrain->get_data(), erhe::terrain::Walkability_dab{
                .center = center,
                .radius = settings.radius,
                .shape  = settings.shape,
                .value  = to_walkability_value(settings.operation)
            });
        } else if (valid && (layer == Terrain_layer::heights)) {
            valid = erhe::terrain::is_valid_brush_dab(terrain->get_data(), erhe::terrain::Brush_dab{
                .operation = to_brush_operation(settings.operation),
                .center    = center,
                .radius    = settings.radius,
                .strength  = settings.strength,
                .falloff   = settings.falloff,
                .time_step = time_step
            });
        } else if (valid) {
            valid = erhe::terrain::is_valid_surface_dab(terrain->get_data(), erhe::terrain::Surface_dab{
                .operation   = to_surface_operation(settings.operation),
                .center      = center,
                .radius      = settings.radius,
                .strength    = settings.strength,
                .falloff     = settings.falloff,
                .time_step   = time_step,
                .entry       = settings.entry,
                .rule        = terrain->get_surface_rule(),
                .snow_height = terrain->get_snow_height(),
                .set_entries = terrain->get_set_entries()
            });
        }
        if (!valid) {
            return make_error_content(fmt::format("terrain_stroke: points[{}] gives a dab outside the brush limits", i));
        }
        points.push_back(world_position);
    }

    Terrain_content_follow content_follow = Terrain_content_follow::move;
    if (args.contains("move_content")) {
        if (!args.at("move_content").is_boolean()) {
            return make_error_content("terrain_stroke: 'move_content' must be a boolean");
        }
        content_follow = args.at("move_content").get<bool>() ? Terrain_content_follow::move : Terrain_content_follow::stay;
    }

    const std::shared_ptr<Terrain> terrain_shared = std::static_pointer_cast<Terrain>(terrain->shared_from_this());
    Terrain_stroke stroke{m_context};
    // Nothing is drawn between the dabs of one call: the chunks are rebuilt once, at the end.
    const std::string begin_refusal = stroke.begin(terrain_shared, settings, points.front(), Terrain_chunk_rebuild::at_end);
    if (!begin_refusal.empty()) {
        return make_error_content("terrain_stroke: " + begin_refusal);
    }
    for (const glm::vec3 point : points) {
        const std::string dab_refusal = stroke.dab(point, time_step);
        if (!dab_refusal.empty()) {
            stroke.cancel();
            return make_error_content("terrain_stroke: " + dab_refusal);
        }
    }
    const Terrain_stroke_end end            = stroke.end(content_follow);
    const std::size_t        rebuilt_chunks = stroke.get_max_rebuild_chunks();
    log_mcp->info(
        "terrain_stroke {} on '{}': {} dabs, {}, {} chunks rebuilt, {} content nodes moved",
        c_str(settings.operation), terrain->get_name(), points.size(), c_str(end), rebuilt_chunks, stroke.get_moved_content_count()
    );
    json reply = terrain_to_json(*terrain);
    reply["scene_name"]     = scene_name;
    reply["dab_count"]      = points.size();
    reply["recorded"]       = (end == Terrain_stroke_end::recorded);
    reply["rebuilt_chunks"] = rebuilt_chunks;
    reply["rebuilt_bodies"] = stroke.get_rebuilt_body_count();
    reply["moved_content"]  = stroke.get_moved_content_count();
    return make_json_content(reply).dump();
}

auto Mcp_server::query_terrain_get_walkability(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(
        args, {"scene_name", "terrain_id", "terrain_name", "position", "slope_limit_degrees", "smoothing_radius"}
    );
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_get_walkability: unknown argument '{}'", unknown.value()));
    }
    std::string error;
    std::string scene_name;
    if (!read_string(args, "scene_name", "", scene_name, error)) {
        return make_error_content("terrain_get_walkability: " + error);
    }
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const Terrain* const terrain = find_terrain(*scene_root, args, error);
    if (terrain == nullptr) {
        return make_error_content("terrain_get_walkability: " + error);
    }
    if (!args.contains("position")) {
        return make_error_content("terrain_get_walkability: give the world position as 'position' [x, z]");
    }
    glm::vec2 position{0.0f};
    if (!read_number_array(args, "position", &position.x, 2, error)) {
        return make_error_content("terrain_get_walkability: " + error);
    }
    // The defaults of the navigation build: the agent's 45 degree slope limit, the slope smoothed over the agent radius.
    float slope_limit_degrees = 45.0f;
    float smoothing_radius    = 0.3f;
    if (
        !read_float(args, "slope_limit_degrees", slope_limit_degrees, slope_limit_degrees, error) ||
        !read_float(args, "smoothing_radius",    smoothing_radius,    smoothing_radius,    error)
    ) {
        return make_error_content("terrain_get_walkability: " + error);
    }
    const erhe::terrain::Terrain_data& data = terrain->get_data();
    const erhe::terrain::Walkability_parameters parameters{
        .slope_limit      = glm::radians(slope_limit_degrees),
        .smoothing_radius = smoothing_radius
    };
    if (!(slope_limit_degrees > 0.0f) || !(slope_limit_degrees < 90.0f) || !erhe::terrain::is_valid_walkability_parameters(data, parameters)) {
        return make_error_content(fmt::format(
            "terrain_get_walkability: 'slope_limit_degrees' must be in (0, 90) and 'smoothing_radius' in 0 .. {} m ({} sample spacings)",
            static_cast<float>(erhe::terrain::max_walkability_smoothing_samples) * data.get_sample_spacing(), erhe::terrain::max_walkability_smoothing_samples
        ));
    }
    const glm::vec2  local   = terrain->get_local_position(glm::vec3{position.x, 0.0f, position.y});
    const float      spacing = data.get_sample_spacing();
    const glm::ivec2 sample{static_cast<int>(std::lround(local.x / spacing)), static_cast<int>(std::lround(local.y / spacing))};
    const erhe::terrain::Walkability* const value = data.find_walkability_sample(sample);
    if (value == nullptr) {
        return make_json_content({{"terrain_id", terrain->get_id()}, {"outside", true}, {"sample", json::array({sample.x, sample.y})}}).dump();
    }
    // A query, not per frame: the field of the whole terrain in buffers of this call.
    erhe::terrain::Walkability_scratch scratch;
    erhe::terrain::Walkability_field   field;
    erhe::terrain::compute_walkability_field(data, parameters, scratch, field);
    const float* const slope = field.find_slope(sample);
    const float* const score = field.find_score(sample);
    ERHE_VERIFY((slope != nullptr) && (score != nullptr));
    const std::optional<float> height = data.get_height(glm::vec2{static_cast<float>(sample.x) * spacing, static_cast<float>(sample.y) * spacing});
    const glm::vec3 local_sample{static_cast<float>(sample.x) * spacing, height.value_or(0.0f), static_cast<float>(sample.y) * spacing};
    const glm::vec3 world_sample = terrain->transform_point_from_local_to_world(local_sample);
    return make_json_content({
        {"terrain_id",          terrain->get_id()},
        {"outside",             false},
        {"sample",              json::array({sample.x, sample.y})},
        {"sample_position",     json::array({world_sample.x, world_sample.y, world_sample.z})},
        {"value",               erhe::terrain::c_str(*value)},
        {"slope",               *slope},
        {"slope_degrees",       glm::degrees(std::atan(*slope))},
        {"score",               *score},
        {"slope_limit_degrees", slope_limit_degrees},
        {"smoothing_radius",    smoothing_radius}
    }).dump();
}

auto Mcp_server::query_terrain_get_tool_settings(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_get_tool_settings: unknown argument '{}'", unknown.value()));
    }
    if (m_context.terrain_tool == nullptr) {
        return make_error_content("terrain_get_tool_settings: the editor has no Terrain tool");
    }
    return make_json_content(terrain_tool_to_json(m_context, *m_context.terrain_tool)).dump();
}

auto Mcp_server::action_terrain_set_tool_settings(const json& args) -> std::string
{
    const std::optional<std::string> unknown = find_unknown_key(args, {"operation", "right_operation", "radius", "strength", "falloff", "entry", "right_entry", "spray_strength", "shape", "patch_anchor", "move_content", "tint_color"});
    if (unknown.has_value()) {
        return make_error_content(fmt::format("terrain_set_tool_settings: unknown argument '{}'", unknown.value()));
    }
    if (m_context.terrain_tool == nullptr) {
        return make_error_content("terrain_set_tool_settings: the editor has no Terrain tool");
    }
    Terrain_tool& tool = *m_context.terrain_tool;
    // Every argument is checked before any value changes.
    std::string error;
    std::optional<Terrain_operation> operation;
    std::optional<Terrain_operation> right_operation;
    const std::pair<const char*, std::optional<Terrain_operation>*> operation_arguments[] = {{"operation", &operation}, {"right_operation", &right_operation}};
    for (const std::pair<const char*, std::optional<Terrain_operation>*>& argument : operation_arguments) {
        if (!args.contains(argument.first)) {
            continue;
        }
        std::string name;
        if (!read_string(args, argument.first, "", name, error)) {
            return make_error_content("terrain_set_tool_settings: " + error);
        }
        *argument.second = find_terrain_operation(name);
        if (!argument.second->has_value() || !is_terrain_tool_operation(argument.second->value())) {
            return make_error_content(fmt::format("terrain_set_tool_settings: {} '{}' is not raise, lower, smooth, flatten, smudge, paint, spray, unpaint, material_smooth, material_smudge, tint, wet or dry (the Navigation Paint tool paints walkability)", argument.first, name));
        }
    }
    const Terrain_tool_config& config = tool.get_config();
    erhe::terrain::Brush_shape shape  = to_brush_shape(config.shape);
    if (args.contains("shape")) {
        std::string shape_name;
        if (!read_string(args, "shape", "", shape_name, error)) {
            return make_error_content("terrain_set_tool_settings: " + error);
        }
        const std::optional<erhe::terrain::Brush_shape> found = find_brush_shape(shape_name);
        if (!found.has_value()) {
            return make_error_content(fmt::format("terrain_set_tool_settings: shape '{}' is not sphere or circle", shape_name));
        }
        shape = found.value();
    }
    erhe::terrain::Smudge_patch_anchor patch_anchor = to_patch_anchor(config.patch_anchor);
    if (args.contains("patch_anchor")) {
        std::string anchor_name;
        if (!read_string(args, "patch_anchor", "", anchor_name, error)) {
            return make_error_content("terrain_set_tool_settings: " + error);
        }
        const std::optional<erhe::terrain::Smudge_patch_anchor> found = find_patch_anchor(anchor_name);
        if (!found.has_value()) {
            return make_error_content(fmt::format("terrain_set_tool_settings: patch_anchor '{}' is not sample_grid or brush_center", anchor_name));
        }
        patch_anchor = found.value();
    }
    Terrain_content_follow content_follow = tool.get_content_follow();
    if (args.contains("move_content")) {
        if (!args.at("move_content").is_boolean()) {
            return make_error_content("terrain_set_tool_settings: 'move_content' must be a boolean");
        }
        content_follow = args.at("move_content").get<bool>() ? Terrain_content_follow::move : Terrain_content_follow::stay;
    }
    glm::vec3 tint_color = config.tint_color;
    if (!read_tint_color(args, "tint_color", tint_color, error)) {
        return make_error_content("terrain_set_tool_settings: " + error);
    }
    float radius         = config.radius;
    float strength       = config.strength;
    float falloff        = config.falloff;
    float spray_strength = config.spray_strength;
    int   entry          = config.entry;
    int   right_entry    = config.right_entry;
    if (
        !read_float(args, "radius",         radius,         radius,         error) ||
        !read_float(args, "strength",       strength,       strength,       error) ||
        !read_float(args, "falloff",        falloff,        falloff,        error) ||
        !read_float(args, "spray_strength", spray_strength, spray_strength, error) ||
        !read_int  (args, "entry",          entry,          entry,          error) ||
        !read_int  (args, "right_entry",    right_entry,    right_entry,    error)
    ) {
        return make_error_content("terrain_set_tool_settings: " + error);
    }
    if ((radius < min_brush_radius) || (radius > max_brush_radius)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: radius {} is outside {} .. {} m", radius, min_brush_radius, max_brush_radius));
    }
    if ((strength < min_brush_strength) || (strength > max_brush_strength)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: strength {} is outside {} .. {}", strength, min_brush_strength, max_brush_strength));
    }
    if ((falloff < 0.0f) || (falloff > 1.0f)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: falloff {} is outside 0 .. 1", falloff));
    }
    if ((spray_strength < min_spray_strength) || (spray_strength > max_spray_strength)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: spray_strength {} is outside {} .. {} per second", spray_strength, min_spray_strength, max_spray_strength));
    }
    if ((entry < 0) || (entry >= erhe::terrain::surface_entry_count)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: entry {} is not a palette entry 0 .. {}", entry, erhe::terrain::surface_entry_count - 1));
    }
    if ((right_entry < 0) || (right_entry >= erhe::terrain::surface_entry_count)) {
        return make_error_content(fmt::format("terrain_set_tool_settings: right_entry {} is not a palette entry 0 .. {}", right_entry, erhe::terrain::surface_entry_count - 1));
    }
    tool.set_values(
        Terrain_tool_values{
            .operation       = operation.value_or(to_terrain_operation(config.operation)),
            .right_operation = right_operation.value_or(to_terrain_operation(config.right_operation)),
            .radius         = radius,
            .strength       = strength,
            .falloff        = falloff,
            .entry          = static_cast<std::uint8_t>(entry),
            .right_entry    = static_cast<std::uint8_t>(right_entry),
            .spray_strength = spray_strength,
            .shape          = shape,
            .patch_anchor   = patch_anchor,
            .content_follow = content_follow,
            .tint_color     = tint_color
        }
    );
    return make_json_content(terrain_tool_to_json(m_context, tool)).dump();
}

auto Mcp_server::action_terrain_add_region(const json& args) -> std::string
{
    return change_terrain_region(args, Terrain_region_change::add);
}

auto Mcp_server::action_terrain_remove_region(const json& args) -> std::string
{
    return change_terrain_region(args, Terrain_region_change::remove);
}

} // namespace editor
