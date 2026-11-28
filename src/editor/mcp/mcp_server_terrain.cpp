// Terrain MCP tools (doc/editor/terrain.md "MCP"): terrain_create, terrain_get, terrain_get_height, terrain_add_region,
// terrain_remove_region.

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
#include "terrain/terrain_system.hpp"

#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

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

[[nodiscard]] auto terrain_to_json(const Terrain& terrain) -> json
{
    const erhe::terrain::Terrain_data& data = terrain.get_data();
    json regions = json::array();
    for (const auto& [coordinate, region] : data.get_regions()) {
        regions.push_back(json::array({coordinate.x, coordinate.y}));
    }
    json chunks = json::array();
    for (const auto& [coordinate, chunk] : terrain.get_chunks()) {
        chunks.push_back({
            {"chunk", json::array({coordinate.x, coordinate.y})},
            {"id",    chunk.mesh->get_id()},
            {"name",  chunk.mesh->get_name()}
        });
    }
    const std::optional<glm::vec2> kept_range = terrain.get_height_range();
    const erhe::terrain::Sample_rectangle bounds = data.get_allocated_bounds();
    float      height_min = 0.0f;
    float      height_max = 0.0f;
    const bool has_range  = data.get_height_range(height_min, height_max);
    const glm::vec3 position = terrain.world_from_node_transform().get_translation();
    return json{
        {"name",           terrain.get_name()},
        {"id",             terrain.get_id()},
        {"position",       json::array({position.x, position.y, position.z})},
        {"sample_spacing", data.get_sample_spacing()},
        {"region_size",    data.get_region_size()},
        {"snow_height",    terrain.get_snow_height()},
        {"region_count",   data.get_region_count()},
        {"regions",        regions},
        {"sample_count",   data.get_sample_count()},
        {"sample_bounds",  {{"min", json::array({bounds.min.x, bounds.min.y})}, {"max", json::array({bounds.max.x, bounds.max.y})}}},
        {"height_min",     has_range ? json(height_min) : json()},
        {"height_max",     has_range ? json(height_max) : json()},
        {"kept_height_range", kept_range.has_value() ? json::array({kept_range->x, kept_range->y}) : json()},
        {"hash",           data.hash_heights().to_hex()},
        {"chunk_count",    terrain.get_chunks().size()},
        {"chunks",         chunks}
    };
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
    const std::optional<std::string> refusal = terrain_create_refusal(settings);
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
    return make_json_content({
        {"terrain_id", terrain->get_id()},
        {"outside",    false},
        {"height",     height.value()},
        {"position",   json::array({x, height.value(), z})},
        {"normal",     json::array({n.x, n.y, n.z})}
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

auto Mcp_server::action_terrain_add_region(const json& args) -> std::string
{
    return change_terrain_region(args, Terrain_region_change::add);
}

auto Mcp_server::action_terrain_remove_region(const json& args) -> std::string
{
    return change_terrain_region(args, Terrain_region_change::remove);
}

} // namespace editor
