#include "terrain/terrain_store.hpp"
#include "json_read.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_settings.hpp"
#include "terrain/terrain_system.hpp"

#include "app_context.hpp"
#include "assets/asset_paths.hpp"
#include "editor_log.hpp"
#include "scene/scene_root.hpp"
#include "content_library/content_library.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_asset_store/key.hpp"
#include "erhe_file/file.hpp"
#include "erhe_hash/content_hash.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_terrain/region_bytes.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace editor {

using erhe::asset_store::Asset_store;
using erhe::asset_store::Item_data;
using erhe::asset_store::Item_info;
using erhe::asset_store::Item_kind;
using erhe::asset_store::Journal_rollback;
using erhe::asset_store::Key;
using erhe::asset_store::Key_builder;
using erhe::asset_store::Open_mode;
using erhe::asset_store::Write_transaction;

namespace {

constexpr const char*      c_container_extension   = ".erhe_terrain";
constexpr std::string_view items_record_name       = "terrain.items";
constexpr std::string_view save_serial_record_name = "terrain.save_serial";
constexpr std::string_view save_token_record_name  = "terrain.save_token";
constexpr std::string_view scene_id_record_name    = "terrain.scene_id";

[[nodiscard]] auto make_terrain_key(const std::uint64_t storage_id) -> Key
{
    return Key_builder{Item_kind::terrain}.add_uint_setting("terrain", storage_id).finish();
}

[[nodiscard]] auto make_region_key(const std::uint64_t storage_id, const glm::ivec2 region) -> Key
{
    return Key_builder{Item_kind::terrain_region}
        .add_uint_setting("terrain", storage_id)
        .add_int_setting("i", region.x)
        .add_int_setting("j", region.y)
        .finish();
}

[[nodiscard]] auto make_surface_key(const std::uint64_t storage_id, const glm::ivec2 region) -> Key
{
    return Key_builder{Item_kind::terrain_surface}
        .add_uint_setting("terrain", storage_id)
        .add_int_setting("i", region.x)
        .add_int_setting("j", region.y)
        .finish();
}

[[nodiscard]] auto make_texcoord_key(const std::uint64_t storage_id, const glm::ivec2 region) -> Key
{
    return Key_builder{Item_kind::terrain_texcoord}
        .add_uint_setting("terrain", storage_id)
        .add_int_setting("i", region.x)
        .add_int_setting("j", region.y)
        .finish();
}

[[nodiscard]] auto make_walkability_key(const std::uint64_t storage_id, const glm::ivec2 region) -> Key
{
    return Key_builder{Item_kind::terrain_walkability}
        .add_uint_setting("terrain", storage_id)
        .add_int_setting("i", region.x)
        .add_int_setting("j", region.y)
        .finish();
}

[[nodiscard]] auto make_color_key(const std::uint64_t storage_id, const glm::ivec2 region) -> Key
{
    return Key_builder{Item_kind::terrain_color}
        .add_uint_setting("terrain", storage_id)
        .add_int_setting("i", region.x)
        .add_int_setting("j", region.y)
        .finish();
}

[[nodiscard]] auto format_storage_id(const std::uint64_t storage_id) -> std::string
{
    return fmt::format("{:016x}", storage_id);
}

[[nodiscard]] auto parse_storage_id(const std::string_view text) -> std::optional<std::uint64_t>
{
    std::uint64_t value = 0;
    if (text.size() != 16) {
        return {};
    }
    const std::from_chars_result result = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if ((result.ec != std::errc{}) || (result.ptr != (text.data() + text.size()))) {
        return {};
    }
    return value;
}

// The storage id an item's meta names; empty when it does not read.
[[nodiscard]] auto read_meta_storage_id(const std::string& text) -> std::optional<std::uint64_t>
{
    const nlohmann::json meta = parse_json(text);
    if (!meta.is_object()) {
        return {};
    }
    const nlohmann::json::const_iterator storage_id = meta.find("storage_id");
    if ((storage_id == meta.end()) || !storage_id->is_string()) {
        return {};
    }
    return parse_storage_id(storage_id->get<std::string>());
}

[[nodiscard]] auto anisotropy_to_json(const erhe::terrain::Texture_map_anisotropy& anisotropy) -> nlohmann::json
{
    return nlohmann::json{
        {"max_log",      anisotropy.max_log},
        {"rms_log",      anisotropy.rms_log},
        {"flat_max_log", anisotropy.flat_max_log},
        {"flat_rms_log", anisotropy.flat_rms_log}
    };
}

[[nodiscard]] auto make_terrain_meta(const Terrain& terrain) -> std::string
{
    const erhe::terrain::Terrain_data& data = terrain.get_data();
    nlohmann::json regions = nlohmann::json::array();
    for (const auto& [coordinate, region] : data.get_regions()) {
        regions.push_back(nlohmann::json::array({coordinate.x, coordinate.y}));
    }
    const glm::vec3 translation = terrain.world_from_node_transform().get_translation();
    // Palette materials by name, the identity a material keeps across Save Scene and open (its glTF name).
    nlohmann::json palette = nlohmann::json::array();
    for (const std::shared_ptr<erhe::primitive::Material>& material : terrain.get_palette()) {
        palette.push_back(material ? nlohmann::json(material->get_name()) : nlohmann::json());
    }
    const erhe::terrain::Surface_rule& rule = terrain.get_surface_rule();
    const auto rule_entry = [](const std::optional<std::uint8_t> entry) -> nlohmann::json {
        return entry.has_value() ? nlohmann::json(entry.value()) : nlohmann::json();
    };
    // The record of the texture displacements, whose values are the terrain_texcoord items; null without them.
    const std::optional<erhe::terrain::Texture_map_record>& texture_map = data.get_texture_map_record();
    const nlohmann::json texture_coordinates = texture_map.has_value()
        ? nlohmann::json{
            {"out_of_date", texture_map->freshness == erhe::terrain::Texture_map_freshness::out_of_date},
            {"method",      erhe::terrain::c_str(texture_map->method)},
            {"max_abs_log", texture_map->max_abs_log},
            {"rms_log",     texture_map->rms_log},
            // null: unknown, as a record read from a container written before the figures.
            {"anisotropy",  texture_map->anisotropy.has_value() ? anisotropy_to_json(texture_map->anisotropy.value()) : nlohmann::json()},
            {"planar",      texture_map->planar.has_value()
                ? nlohmann::json{
                    {"max_abs_log", texture_map->planar->max_abs_log},
                    {"rms_log",     texture_map->planar->rms_log},
                    {"anisotropy",  anisotropy_to_json(texture_map->planar->anisotropy)}
                }
                : nlohmann::json()}
        }
        : nlohmann::json();
    // The height map's texture by name, as the palette names its materials.
    const Terrain_height_map& height_map = terrain.get_height_map();
    const nlohmann::json height_map_json{
        {"texture",  height_map.texture ? nlohmann::json(height_map.texture->get_name()) : nlohmann::json()},
        {"channel",  get_height_channel_identifier(height_map.channel)},
        {"rotation", height_map.rotation},
        {"scale",    nlohmann::json::array({height_map.scale.x, height_map.scale.y})},
        {"offset",   nlohmann::json::array({height_map.offset.x, height_map.offset.y})}
    };
    return nlohmann::json{
        {"texture_coordinates", texture_coordinates},
        {"height_map",     height_map_json},
        {"palette",        palette},
        {"surface_rule",   {{"flat", rule_entry(rule.flat_entry)}, {"steep", rule_entry(rule.steep_entry)}, {"snow", rule_entry(rule.snow_entry)}}},
        {"format_version", terrain_store_format_version},
        {"storage_id",     format_storage_id(terrain.get_storage_id())},
        {"name",           terrain.get_name()},
        {"translation",    nlohmann::json::array({translation.x, translation.y, translation.z})},
        {"visible",        terrain.is_visible()},
        {"sample_spacing", data.get_sample_spacing()},
        {"region_size",    data.get_region_size()},
        {"snow_height",    terrain.get_snow_height()},
        {"checker_cells",  terrain.get_checker_cells()},
        {"collision_level", terrain.get_collision_level()},
        {"height_blend",   terrain.get_height_blend() == Terrain_height_blend::on},
        {"blend_width",    terrain.get_blend_width()},
        {"height_influence", terrain.get_height_influence()},
        {"texture_source", erhe::primitive::get_identifier(terrain.get_texture_source())},
        {"wet_roughness",  terrain.get_wetness().roughness},
        {"wet_darkening",  terrain.get_wetness().darkening},
        {"macro_variation", {
            {"on",       terrain.get_macro_variation().mode == erhe::primitive::Macro_variation_mode::on},
            {"color_0",  nlohmann::json::array({terrain.get_macro_variation().color_0.r, terrain.get_macro_variation().color_0.g, terrain.get_macro_variation().color_0.b})},
            {"color_1",  nlohmann::json::array({terrain.get_macro_variation().color_1.r, terrain.get_macro_variation().color_1.g, terrain.get_macro_variation().color_1.b})},
            {"scale_0",  terrain.get_macro_variation().scale_0},
            {"scale_1",  terrain.get_macro_variation().scale_1},
            {"strength", terrain.get_macro_variation().strength}
        }},
        {"regions",        regions}
    }.dump();
}

[[nodiscard]] auto make_region_meta(const std::uint64_t storage_id, const glm::ivec2 region, const std::span<const std::byte> payload) -> std::string
{
    return nlohmann::json{
        {"format_version", terrain_store_format_version},
        {"storage_id",     format_storage_id(storage_id)},
        {"region",         nlohmann::json::array({region.x, region.y})},
        {"payload_hash",   erhe::hash::Xxh3_128_hasher::hash(payload).to_hex()}
    }.dump();
}

// 128 random bits as 32 hex digits; a save serial alone repeats across copies of a container.
[[nodiscard]] auto make_save_token() -> std::string
{
    thread_local std::mt19937_64 random_engine{std::random_device{}()};
    const std::uint64_t high = random_engine();
    const std::uint64_t low  = random_engine();
    return fmt::format("{:016x}{:016x}", high, low);
}

[[nodiscard]] auto format_regions(const std::vector<glm::ivec2>& regions) -> std::string
{
    std::string text;
    for (const glm::ivec2 region : regions) {
        text += fmt::format("{}({}, {})", text.empty() ? "" : " ", region.x, region.y);
    }
    return text;
}

[[nodiscard]] auto elapsed_ms(const std::chrono::steady_clock::time_point start) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

// A terrain item's meta, checked against the limits every terrain input is held to.
class Loaded_terrain
{
public:
    std::uint64_t           storage_id{0};
    std::string             name;
    glm::vec3               translation{0.0f};
    bool                    visible{true};
    float                   sample_spacing{0.0f};
    int                     region_size{0};
    float                   snow_height{default_snow_height};
    int                     checker_cells{default_checker_cells};
    int                     collision_level{default_collision_level};
    // A terrain stored before the height blend fields opens without it, so it looks as it was saved.
    Terrain_height_blend    height_blend{Terrain_height_blend::off};
    float                   blend_width{default_blend_width};
    float                   height_influence{default_height_influence};
    erhe::primitive::Texgen_mode texture_source{default_texture_source};
    // A terrain stored before the height map opens without one; the texture is found by name.
    Terrain_height_map          height_map{};
    std::optional<std::string>  height_map_texture_name;
    // A terrain stored before the wetness settings opens with the defaults (nothing could paint wetness then).
    Terrain_wetness             wetness{};
    // A terrain stored before the macro variation opens with it off.
    Terrain_macro_variation     macro_variation{};
    std::array<std::optional<std::string>, erhe::terrain::surface_entry_count> palette_names{};
    erhe::terrain::Surface_rule surface_rule{};
    // Empty: the regions have no texture displacements (a container written before them included).
    std::optional<erhe::terrain::Texture_map_record> texture_map;
    std::vector<glm::ivec2> regions;
};

// The terrain_create position rule: finite in float.
[[nodiscard]] auto read_finite(const nlohmann::json& value, float& out) -> bool
{
    if (!value.is_number()) {
        return false;
    }
    const double number = value.get<double>();
    if (!std::isfinite(number) || (std::abs(number) > static_cast<double>(std::numeric_limits<float>::max()))) {
        return false;
    }
    out = static_cast<float>(number);
    return true;
}

// Range checked on the 64-bit value, before any narrowing; an unsigned value above the limit is refused.
// The named finite, non-negative numbers of a texture coordinate record object; the reason when one does not read.
[[nodiscard]] auto read_texture_map_numbers(
    const nlohmann::json&                                  object,
    const std::span<const std::pair<const char*, double*>> fields,
    const std::string_view                                 what
) -> std::optional<std::string>
{
    for (const std::pair<const char*, double*>& field : fields) {
        const nlohmann::json::const_iterator value = object.find(field.first);
        if ((value == object.end()) || !value->is_number() || !std::isfinite(value->get<double>()) || (value->get<double>() < 0.0)) {
            return fmt::format("the texture coordinate record's {}{} is not a finite, non-negative number", what, field.first);
        }
        *field.second = value->get<double>();
    }
    return {};
}

// An absent or null anisotropy is unknown (empty); an object reads its four numbers.
[[nodiscard]] auto read_texture_map_anisotropy(
    const nlohmann::json&                                  object,
    const std::string_view                                 what,
    std::optional<erhe::terrain::Texture_map_anisotropy>& out
) -> std::optional<std::string>
{
    const nlohmann::json::const_iterator value = object.find("anisotropy");
    if ((value == object.end()) || value->is_null()) {
        out.reset();
        return {};
    }
    if (!value->is_object()) {
        return fmt::format("the texture coordinate record's {}anisotropy is not an object", what);
    }
    erhe::terrain::Texture_map_anisotropy anisotropy{};
    const std::pair<const char*, double*> fields[] = {
        {"max_log", &anisotropy.max_log}, {"rms_log", &anisotropy.rms_log}, {"flat_max_log", &anisotropy.flat_max_log}, {"flat_rms_log", &anisotropy.flat_rms_log}
    };
    const std::string prefix = fmt::format("{}anisotropy's ", what);
    const std::optional<std::string> problem = read_texture_map_numbers(*value, fields, prefix);
    if (problem.has_value()) {
        return problem;
    }
    out = anisotropy;
    return {};
}

[[nodiscard]] auto read_integer(const nlohmann::json& value, const std::int64_t min_value, const std::int64_t max_value, std::int64_t& out) -> bool
{
    if (value.is_number_unsigned()) {
        const std::uint64_t unsigned_value = value.get<std::uint64_t>();
        if (unsigned_value > static_cast<std::uint64_t>(max_value)) {
            return false;
        }
        out = static_cast<std::int64_t>(unsigned_value);
    } else if (value.is_number_integer()) {
        out = value.get<std::int64_t>();
    } else {
        return false;
    }
    return (out >= min_value) && (out <= max_value);
}

[[nodiscard]] auto parse_terrain_meta(const std::string& text, Loaded_terrain& out) -> std::string
{
    const nlohmann::json meta = parse_json(text);
    if (!meta.is_object()) {
        return "the meta is not a JSON object";
    }
    const nlohmann::json::const_iterator version = meta.find("format_version");
    std::int64_t version_value = 0;
    if ((version == meta.end()) || !read_integer(*version, 0, std::numeric_limits<std::int32_t>::max(), version_value)) {
        return "the meta has no format version";
    }
    if (version_value != terrain_store_format_version) {
        return fmt::format("it has format version {}; this build reads format version {}", version_value, terrain_store_format_version);
    }
    const nlohmann::json::const_iterator storage_id = meta.find("storage_id");
    const std::optional<std::uint64_t> parsed_id = ((storage_id != meta.end()) && storage_id->is_string())
        ? parse_storage_id(storage_id->get<std::string>())
        : std::optional<std::uint64_t>{};
    if (!parsed_id.has_value()) {
        return "the storage id does not read";
    }
    out.storage_id = parsed_id.value();
    const nlohmann::json::const_iterator name = meta.find("name");
    if ((name == meta.end()) || !name->is_string() || name->get<std::string>().empty()) {
        return "the name does not read";
    }
    out.name = name->get<std::string>();
    const nlohmann::json::const_iterator translation = meta.find("translation");
    if ((translation == meta.end()) || !translation->is_array() || (translation->size() != 3) ||
        !read_finite((*translation)[0], out.translation.x) || !read_finite((*translation)[1], out.translation.y) || !read_finite((*translation)[2], out.translation.z)) {
        return "the translation does not read or is not finite";
    }
    const nlohmann::json::const_iterator visible = meta.find("visible");
    if ((visible == meta.end()) || !visible->is_boolean()) {
        return "the visibility does not read";
    }
    out.visible = visible->get<bool>();
    const nlohmann::json::const_iterator sample_spacing = meta.find("sample_spacing");
    if ((sample_spacing == meta.end()) || !read_finite(*sample_spacing, out.sample_spacing) || !erhe::terrain::is_valid_sample_spacing(out.sample_spacing)) {
        return "the sample spacing is not one of the allowed values";
    }
    const nlohmann::json::const_iterator region_size = meta.find("region_size");
    std::int64_t region_size_value = 0;
    if ((region_size == meta.end()) || !read_integer(*region_size, 1, 1 << 16, region_size_value) || !erhe::terrain::is_valid_region_size(static_cast<int>(region_size_value))) {
        return "the region size is not one of the allowed values";
    }
    out.region_size = static_cast<int>(region_size_value);
    const nlohmann::json::const_iterator snow_height = meta.find("snow_height");
    if ((snow_height == meta.end()) || !read_finite(*snow_height, out.snow_height) || snow_height_refusal(out.snow_height).has_value()) {
        return "the snow height does not read or is outside its limits";
    }
    // Optional: a container written before the field reads as the default.
    const nlohmann::json::const_iterator checker_cells = meta.find("checker_cells");
    if (checker_cells != meta.end()) {
        std::int64_t checker_cells_value = 0;
        if (!read_integer(*checker_cells, 1, 1 << 16, checker_cells_value) ||
            checker_cells_refusal(static_cast<int>(checker_cells_value), out.region_size).has_value()) {
            return "the checker cells do not read or are outside their limits";
        }
        out.checker_cells = static_cast<int>(checker_cells_value);
    }
    const nlohmann::json::const_iterator collision_level = meta.find("collision_level");
    if (collision_level != meta.end()) {
        std::int64_t collision_level_value = 0;
        if (!read_integer(*collision_level, 0, max_collision_level, collision_level_value) ||
            collision_level_refusal(static_cast<int>(collision_level_value)).has_value()) {
            return "the collision level does not read or is outside its limits";
        }
        out.collision_level = static_cast<int>(collision_level_value);
    }
    const nlohmann::json::const_iterator height_blend = meta.find("height_blend");
    if (height_blend != meta.end()) {
        if (!height_blend->is_boolean()) {
            return "the height blend does not read";
        }
        out.height_blend = height_blend->get<bool>() ? Terrain_height_blend::on : Terrain_height_blend::off;
    }
    const nlohmann::json::const_iterator blend_width = meta.find("blend_width");
    if ((blend_width != meta.end()) && (!read_finite(*blend_width, out.blend_width) || blend_width_refusal(out.blend_width).has_value())) {
        return "the blend width does not read or is outside its limits";
    }
    const nlohmann::json::const_iterator height_influence = meta.find("height_influence");
    if ((height_influence != meta.end()) && (!read_finite(*height_influence, out.height_influence) || height_influence_refusal(out.height_influence).has_value())) {
        return "the height influence does not read or is outside its limits";
    }
    const nlohmann::json::const_iterator texture_source = meta.find("texture_source");
    if (texture_source != meta.end()) {
        const std::optional<erhe::primitive::Texgen_mode> mode = texture_source->is_string()
            ? erhe::primitive::parse_texgen_mode(texture_source->get<std::string>())
            : std::optional<erhe::primitive::Texgen_mode>{};
        if (!mode.has_value()) {
            return "the texture source does not read";
        }
        out.texture_source = mode.value();
    }
    const nlohmann::json::const_iterator height_map = meta.find("height_map");
    if (height_map != meta.end()) {
        if (!height_map->is_object()) {
            return "the height map is not an object";
        }
        const nlohmann::json::const_iterator texture = height_map->find("texture");
        if (texture != height_map->end()) {
            if (texture->is_string()) {
                out.height_map_texture_name = texture->get<std::string>();
            } else if (!texture->is_null()) {
                return "the height map texture is neither a texture name nor null";
            }
        }
        const nlohmann::json::const_iterator channel = height_map->find("channel");
        if (channel != height_map->end()) {
            const std::optional<erhe::primitive::Texture_channel> parsed = channel->is_string()
                ? parse_height_channel(channel->get<std::string>())
                : std::optional<erhe::primitive::Texture_channel>{};
            if (!parsed.has_value()) {
                return "the height map channel does not read";
            }
            out.height_map.channel = parsed.value();
        }
        const nlohmann::json::const_iterator rotation = height_map->find("rotation");
        if ((rotation != height_map->end()) && !read_finite(*rotation, out.height_map.rotation)) {
            return "the height map rotation does not read";
        }
        for (const std::pair<const char*, glm::vec2*>& field : {std::pair<const char*, glm::vec2*>{"scale", &out.height_map.scale}, std::pair<const char*, glm::vec2*>{"offset", &out.height_map.offset}}) {
            const nlohmann::json::const_iterator value = height_map->find(field.first);
            if (value == height_map->end()) {
                continue;
            }
            if (!value->is_array() || (value->size() != 2) || !read_finite((*value)[0], field.second->x) || !read_finite((*value)[1], field.second->y)) {
                return fmt::format("the height map {} does not read", field.first);
            }
        }
        if (height_map_refusal(out.height_map).has_value()) {
            return "the height map is outside its limits";
        }
    }
    for (const std::pair<const char*, float*>& field : {std::pair<const char*, float*>{"wet_roughness", &out.wetness.roughness}, std::pair<const char*, float*>{"wet_darkening", &out.wetness.darkening}}) {
        const nlohmann::json::const_iterator value = meta.find(field.first);
        if ((value != meta.end()) && !read_finite(*value, *field.second)) {
            return fmt::format("the {} does not read", field.first);
        }
    }
    if (wetness_refusal(out.wetness).has_value()) {
        return "the wetness settings are outside their limits";
    }
    const nlohmann::json::const_iterator macro = meta.find("macro_variation");
    if (macro != meta.end()) {
        if (!macro->is_object()) {
            return "the macro variation is not an object";
        }
        const nlohmann::json::const_iterator on = macro->find("on");
        if (on != macro->end()) {
            if (!on->is_boolean()) {
                return "the macro variation switch does not read";
            }
            out.macro_variation.mode = on->get<bool>() ? erhe::primitive::Macro_variation_mode::on : erhe::primitive::Macro_variation_mode::off;
        }
        for (const std::pair<const char*, glm::vec3*>& field : {std::pair<const char*, glm::vec3*>{"color_0", &out.macro_variation.color_0}, std::pair<const char*, glm::vec3*>{"color_1", &out.macro_variation.color_1}}) {
            const nlohmann::json::const_iterator value = macro->find(field.first);
            if (value == macro->end()) {
                continue;
            }
            if (!value->is_array() || (value->size() != 3) || !read_finite((*value)[0], field.second->r) || !read_finite((*value)[1], field.second->g) || !read_finite((*value)[2], field.second->b)) {
                return fmt::format("the macro variation {} does not read", field.first);
            }
        }
        for (const std::pair<const char*, float*>& field : {std::pair<const char*, float*>{"scale_0", &out.macro_variation.scale_0}, std::pair<const char*, float*>{"scale_1", &out.macro_variation.scale_1}, std::pair<const char*, float*>{"strength", &out.macro_variation.strength}}) {
            const nlohmann::json::const_iterator value = macro->find(field.first);
            if ((value != macro->end()) && !read_finite(*value, *field.second)) {
                return fmt::format("the macro variation {} does not read", field.first);
            }
        }
        if (macro_variation_refusal(out.macro_variation).has_value()) {
            return "the macro variation is outside its limits";
        }
    }
    const nlohmann::json::const_iterator palette = meta.find("palette");
    if (palette != meta.end()) {
        if (!palette->is_array() || (palette->size() > erhe::terrain::surface_entry_count)) {
            return fmt::format("the palette is not an array of at most {} entries", erhe::terrain::surface_entry_count);
        }
        for (std::size_t entry = 0; entry < palette->size(); ++entry) {
            const nlohmann::json& palette_name = (*palette)[entry];
            if (palette_name.is_string() && !palette_name.get<std::string>().empty()) {
                out.palette_names[entry] = palette_name.get<std::string>();
            } else if (!palette_name.is_null()) {
                return fmt::format("palette entry {} is neither a material name nor null", entry);
            }
        }
    }
    const nlohmann::json::const_iterator surface_rule = meta.find("surface_rule");
    if (surface_rule != meta.end()) {
        if (!surface_rule->is_object()) {
            return "the surface rule is not an object";
        }
        const std::pair<const char*, std::optional<std::uint8_t>*> fields[] = {
            {"flat", &out.surface_rule.flat_entry}, {"steep", &out.surface_rule.steep_entry}, {"snow", &out.surface_rule.snow_entry}
        };
        for (const std::pair<const char*, std::optional<std::uint8_t>*>& field : fields) {
            const nlohmann::json::const_iterator value = surface_rule->find(field.first);
            if ((value == surface_rule->end()) || value->is_null()) {
                continue;
            }
            std::int64_t entry = 0;
            if (!read_integer(*value, 0, static_cast<std::int64_t>(erhe::terrain::surface_entry_count) - 1, entry)) {
                return fmt::format("the surface rule's {} entry is not a palette entry", field.first);
            }
            *field.second = static_cast<std::uint8_t>(entry);
        }
    }
    const nlohmann::json::const_iterator texture_coordinates = meta.find("texture_coordinates");
    if ((texture_coordinates != meta.end()) && !texture_coordinates->is_null()) {
        if (!texture_coordinates->is_object()) {
            return "the texture coordinate record is not an object";
        }
        erhe::terrain::Texture_map_record record{};
        const nlohmann::json::const_iterator out_of_date = texture_coordinates->find("out_of_date");
        if ((out_of_date == texture_coordinates->end()) || !out_of_date->is_boolean()) {
            return "the texture coordinate record has no out of date state";
        }
        record.freshness = out_of_date->get<bool>() ? erhe::terrain::Texture_map_freshness::out_of_date : erhe::terrain::Texture_map_freshness::current;
        // A record written before the method and the figures reads as the transport map with unknown figures.
        const nlohmann::json::const_iterator method = texture_coordinates->find("method");
        if (method != texture_coordinates->end()) {
            const std::optional<erhe::terrain::Texture_map_method> parsed = method->is_string()
                ? erhe::terrain::parse_texture_map_method(method->get<std::string>())
                : std::optional<erhe::terrain::Texture_map_method>{};
            if (!parsed.has_value()) {
                return "the texture coordinate record's method is not area_transport or isotropic";
            }
            record.method = parsed.value();
        }
        const std::pair<const char*, double*> errors[] = {{"max_abs_log", &record.max_abs_log}, {"rms_log", &record.rms_log}};
        std::optional<std::string> problem = read_texture_map_numbers(*texture_coordinates, errors, "");
        if (!problem.has_value()) {
            problem = read_texture_map_anisotropy(*texture_coordinates, "", record.anisotropy);
        }
        const nlohmann::json::const_iterator planar = texture_coordinates->find("planar");
        if (!problem.has_value() && (planar != texture_coordinates->end()) && !planar->is_null()) {
            if (!planar->is_object()) {
                return "the texture coordinate record's planar is not an object";
            }
            erhe::terrain::Texture_map_figures figures{};
            const std::pair<const char*, double*> planar_errors[] = {{"max_abs_log", &figures.max_abs_log}, {"rms_log", &figures.rms_log}};
            problem = read_texture_map_numbers(*planar, planar_errors, "planar ");
            std::optional<erhe::terrain::Texture_map_anisotropy> anisotropy;
            if (!problem.has_value()) {
                problem = read_texture_map_anisotropy(*planar, "planar ", anisotropy);
            }
            if (!problem.has_value() && !anisotropy.has_value()) {
                problem = "the texture coordinate record's planar has no anisotropy";
            }
            if (!problem.has_value()) {
                figures.anisotropy = anisotropy.value();
                record.planar      = figures;
            }
        }
        if (problem.has_value()) {
            return problem.value();
        }
        out.texture_map = record;
    }
    const nlohmann::json::const_iterator regions = meta.find("regions");
    if ((regions == meta.end()) || !regions->is_array() || regions->empty()) {
        return "the region list does not read or is empty";
    }
    const std::size_t region_sample_count = static_cast<std::size_t>(out.region_size) * static_cast<std::size_t>(out.region_size);
    if ((regions->size() * region_sample_count) > max_terrain_sample_count) {
        return fmt::format("{} regions of {} samples exceed the sample limit", regions->size(), out.region_size);
    }
    std::set<glm::ivec2, erhe::terrain::Region_coordinate_less> seen;
    for (const nlohmann::json& region : *regions) {
        std::int64_t i = 0;
        std::int64_t j = 0;
        if (!region.is_array() || (region.size() != 2) ||
            !read_integer(region[0], -max_region_coordinate, max_region_coordinate, i) ||
            !read_integer(region[1], -max_region_coordinate, max_region_coordinate, j)) {
            return "a region coordinate does not read or is outside the coordinate limit";
        }
        const glm::ivec2 coordinate{static_cast<int>(i), static_cast<int>(j)};
        if (!seen.insert(coordinate).second) {
            return fmt::format("region ({}, {}) is listed twice", i, j);
        }
        out.regions.push_back(coordinate);
    }
    return {};
}

// The palette of a loaded terrain from the scene's library by name; a name not found is reported and left empty.
[[nodiscard]] auto find_palette_materials(const Scene_root& scene_root, const Loaded_terrain& loaded, const std::string& container_text) -> Terrain_palette
{
    Terrain_palette palette{};
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    for (std::size_t entry = 0; entry < loaded.palette_names.size(); ++entry) {
        if (!loaded.palette_names[entry].has_value()) {
            continue;
        }
        const std::string& name = loaded.palette_names[entry].value();
        if (library) {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
            for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
                if (material->get_name() == name) {
                    palette[entry] = material;
                    break;
                }
            }
        }
        if (!palette[entry]) {
            log_terrain->warn(
                "Terrain container '{}': terrain '{}' palette entry {} names material '{}', which the scene does not have; the entry is empty",
                container_text, loaded.name, entry, name
            );
        }
    }
    return palette;
}

// The height map of a loaded terrain, its texture from the scene's library by name; a name not found is reported and
// the terrain has no height map.
[[nodiscard]] auto find_height_map(const Scene_root& scene_root, const Loaded_terrain& loaded, const std::string& container_text) -> Terrain_height_map
{
    Terrain_height_map height_map = loaded.height_map;
    if (!loaded.height_map_texture_name.has_value()) {
        return height_map;
    }
    const std::string& name = loaded.height_map_texture_name.value();
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : library->get_all<erhe::graphics::Texture>()) {
            if (texture->get_name() == name) {
                height_map.texture = texture;
                break;
            }
        }
    }
    if (!height_map.texture) {
        log_terrain->warn(
            "Terrain container '{}': terrain '{}' height map names texture '{}', which the scene does not have; the terrain has no height map",
            container_text, loaded.name, name
        );
    }
    return height_map;
}

// The terrain and region items of a container, by kind, with their meta.
class Container_items
{
public:
    std::vector<Item_info> terrains;
    std::vector<Item_info> regions;
    std::vector<Item_info> surfaces;
    std::vector<Item_info> texcoords;
    std::vector<Item_info> walkabilities;
    std::vector<Item_info> colors;
};

[[nodiscard]] auto list_container_items(const Asset_store& store, Container_items& out) -> bool
{
    return store.for_each_item(
        [&out](const Item_info& info) {
            if (info.kind == Item_kind::terrain) {
                out.terrains.push_back(info);
            } else if (info.kind == Item_kind::terrain_region) {
                out.regions.push_back(info);
            } else if (info.kind == Item_kind::terrain_surface) {
                out.surfaces.push_back(info);
            } else if (info.kind == Item_kind::terrain_texcoord) {
                out.texcoords.push_back(info);
            } else if (info.kind == Item_kind::terrain_walkability) {
                out.walkabilities.push_back(info);
            } else if (info.kind == Item_kind::terrain_color) {
                out.colors.push_back(info);
            }
        }
    );
}

// A region item's meta against its key; out_payload_hash gets the hash the payload must have.
[[nodiscard]] auto check_region_meta(const std::string& text, const std::uint64_t storage_id, const glm::ivec2 coordinate, std::string& out_payload_hash) -> std::string
{
    const nlohmann::json meta = parse_json(text);
    if (!meta.is_object()) {
        return "its meta is not a JSON object";
    }
    const nlohmann::json::const_iterator version = meta.find("format_version");
    std::int64_t version_value = 0;
    if ((version == meta.end()) || !read_integer(*version, 0, std::numeric_limits<std::int32_t>::max(), version_value) || (version_value != terrain_store_format_version)) {
        return fmt::format("its meta does not have format version {}", terrain_store_format_version);
    }
    if (read_meta_storage_id(text) != std::optional<std::uint64_t>{storage_id}) {
        return "its meta names another storage id";
    }
    const nlohmann::json::const_iterator region = meta.find("region");
    std::int64_t i = 0;
    std::int64_t j = 0;
    if ((region == meta.end()) || !region->is_array() || (region->size() != 2) ||
        !read_integer((*region)[0], -max_region_coordinate, max_region_coordinate, i) ||
        !read_integer((*region)[1], -max_region_coordinate, max_region_coordinate, j) ||
        (glm::ivec2{static_cast<int>(i), static_cast<int>(j)} != coordinate)) {
        return "its meta names another region";
    }
    const nlohmann::json::const_iterator payload_hash = meta.find("payload_hash");
    if ((payload_hash == meta.end()) || !payload_hash->is_string() || !erhe::hash::Content_hash::from_hex(payload_hash->get<std::string>()).has_value()) {
        return "its meta has no payload hash";
    }
    out_payload_hash = payload_hash->get<std::string>();
    return {};
}

enum class Container_check : unsigned int
{
    accepted = 0,
    refused,
    failed
};

// The container is this scene's and holds only items this scene loaded or stored (doc/editor/terrain.md "Storage").
[[nodiscard]] auto check_container(const Asset_store& store, const Terrain_store_snapshot& snapshot, Container_items& out_items, std::string& out_reason) -> Container_check
{
    const std::string& name = snapshot.result.container_name;
    out_items = Container_items{};
    if (!list_container_items(store, out_items)) {
        out_reason = fmt::format("the items of '{}' cannot be listed", name);
        return Container_check::failed;
    }
    const std::optional<std::string> stored_scene_id = store.get_record(scene_id_record_name);
    if (stored_scene_id.has_value() ? (stored_scene_id.value() != snapshot.scene_id) : (!out_items.terrains.empty() || !out_items.regions.empty() || !out_items.surfaces.empty() || !out_items.texcoords.empty() || !out_items.walkabilities.empty() || !out_items.colors.empty())) {
        out_reason = stored_scene_id.has_value()
            ? fmt::format("'{}' holds the terrains of another scene (scene id '{}', this scene '{}') - it is left as it is", name, stored_scene_id.value(), snapshot.scene_id)
            : fmt::format("'{}' holds terrain items of no recorded scene - it is left as it is", name);
        return Container_check::refused;
    }
    std::set<std::uint64_t> current_ids;
    for (const Terrain_store_entry& entry : snapshot.entries) {
        current_ids.insert(entry.storage_id);
    }
    // Every terrain item is one this scene loaded or stored; a save removes only those it no longer holds.
    for (const std::vector<Item_info>* list : {&out_items.terrains, &out_items.regions, &out_items.surfaces, &out_items.texcoords, &out_items.walkabilities, &out_items.colors}) {
        for (const Item_info& info : *list) {
            const std::optional<std::uint64_t> owner = read_meta_storage_id(info.meta);
            if (!owner.has_value() || (!current_ids.contains(owner.value()) && !snapshot.known_storage_ids.contains(owner.value()))) {
                out_reason = fmt::format("'{}' holds item {} that this scene did not load or store - it is left as it is", name, info.key.to_hex());
                return Container_check::refused;
            }
        }
    }
    return Container_check::accepted;
}

// Empty, or why the journal of a save that died inside its commit could not be rolled back (doc/editor/terrain.md "Storage").
[[nodiscard]] auto roll_back_hot_journal(const std::filesystem::path& container) -> std::string
{
    std::string error;
    const Journal_rollback rollback = Asset_store::roll_back_hot_journal(container, error);
    if (rollback == Journal_rollback::rolled_back) {
        log_terrain->warn(
            "Terrain container '{}' had the journal of a save that did not finish; it is rolled back to its last commit",
            erhe::file::to_string(container)
        );
    }
    return (rollback == Journal_rollback::failed)
        ? fmt::format(
            "the journal of a save that did not finish could not be rolled back ({}); keep the file '{}-journal' beside it, the terrains are not complete without it",
            error, get_terrain_container_name(container)
        )
        : std::string{};
}

// Reads a region's surface item into `region` when the container holds one; empty, else why it does not read.
[[nodiscard]] auto read_surface_item(
    const Asset_store&      store,
    const Key&              surface_key,
    const Loaded_terrain&   loaded,
    const glm::ivec2        coordinate,
    std::vector<std::byte>& bytes,
    erhe::terrain::Region&  region
) -> std::string
{
    const std::optional<Item_info> info = store.get_info(surface_key);
    if (!info.has_value()) {
        return {};
    }
    if (info->kind != Item_kind::terrain_surface) {
        return "its surface item is of another kind";
    }
    std::string payload_hash;
    const std::string meta_problem = check_region_meta(info->meta, loaded.storage_id, coordinate, payload_hash);
    if (!meta_problem.empty()) {
        return "its surface item: " + meta_problem;
    }
    const std::size_t expected_size = erhe::terrain::get_surface_byte_size(loaded.region_size);
    erhe::terrain::Surface_read_result result = erhe::terrain::Surface_read_result::truncated;
    if (info->payload_size == expected_size) {
        bytes.resize(expected_size);
        if (store.read_payload(surface_key, 0, std::span<std::byte>{bytes})) {
            result = erhe::terrain::read_surface_bytes(std::span<const std::byte>{bytes}, loaded.region_size, region);
        }
    } else if (info->payload_size > expected_size) {
        result = erhe::terrain::Surface_read_result::trailing_bytes;
    }
    if (result != erhe::terrain::Surface_read_result::ok) {
        return fmt::format("its surface map: {}", erhe::terrain::c_str(result));
    }
    if (erhe::hash::Xxh3_128_hasher::hash(std::span<const std::byte>{bytes}).to_hex() != payload_hash) {
        return "its surface payload does not match the hash in its meta";
    }
    return {};
}

// Reads a region's walkability item into `region` when the container holds one; empty, else why it does not read.
[[nodiscard]] auto read_walkability_item(
    const Asset_store&      store,
    const Key&              walkability_key,
    const Loaded_terrain&   loaded,
    const glm::ivec2        coordinate,
    std::vector<std::byte>& bytes,
    erhe::terrain::Region&  region
) -> std::string
{
    const std::optional<Item_info> info = store.get_info(walkability_key);
    if (!info.has_value()) {
        return {};
    }
    if (info->kind != Item_kind::terrain_walkability) {
        return "its walkability item is of another kind";
    }
    std::string payload_hash;
    const std::string meta_problem = check_region_meta(info->meta, loaded.storage_id, coordinate, payload_hash);
    if (!meta_problem.empty()) {
        return "its walkability item: " + meta_problem;
    }
    const std::size_t expected_size = erhe::terrain::get_walkability_byte_size(loaded.region_size);
    erhe::terrain::Walkability_read_result result = erhe::terrain::Walkability_read_result::truncated;
    if (info->payload_size == expected_size) {
        bytes.resize(expected_size);
        if (store.read_payload(walkability_key, 0, std::span<std::byte>{bytes})) {
            result = erhe::terrain::read_walkability_bytes(std::span<const std::byte>{bytes}, loaded.region_size, region);
        }
    } else if (info->payload_size > expected_size) {
        result = erhe::terrain::Walkability_read_result::trailing_bytes;
    }
    if (result != erhe::terrain::Walkability_read_result::ok) {
        return fmt::format("its walkability layer: {}", erhe::terrain::c_str(result));
    }
    if (erhe::hash::Xxh3_128_hasher::hash(std::span<const std::byte>{bytes}).to_hex() != payload_hash) {
        return "its walkability payload does not match the hash in its meta";
    }
    return {};
}

// Reads a region's color item into `region` when the container holds one; empty, else why it does not read.
[[nodiscard]] auto read_color_item(
    const Asset_store&      store,
    const Key&              color_key,
    const Loaded_terrain&   loaded,
    const glm::ivec2        coordinate,
    std::vector<std::byte>& bytes,
    erhe::terrain::Region&  region
) -> std::string
{
    const std::optional<Item_info> info = store.get_info(color_key);
    if (!info.has_value()) {
        return {};
    }
    if (info->kind != Item_kind::terrain_color) {
        return "its color item is of another kind";
    }
    std::string payload_hash;
    const std::string meta_problem = check_region_meta(info->meta, loaded.storage_id, coordinate, payload_hash);
    if (!meta_problem.empty()) {
        return "its color item: " + meta_problem;
    }
    const std::size_t expected_size = erhe::terrain::get_color_byte_size(loaded.region_size);
    erhe::terrain::Color_read_result result = erhe::terrain::Color_read_result::truncated;
    if (info->payload_size == expected_size) {
        bytes.resize(expected_size);
        if (store.read_payload(color_key, 0, std::span<std::byte>{bytes})) {
            result = erhe::terrain::read_color_bytes(std::span<const std::byte>{bytes}, loaded.region_size, region);
        }
    } else if (info->payload_size > expected_size) {
        result = erhe::terrain::Color_read_result::trailing_bytes;
    }
    if (result != erhe::terrain::Color_read_result::ok) {
        return fmt::format("its color layer: {}", erhe::terrain::c_str(result));
    }
    if (erhe::hash::Xxh3_128_hasher::hash(std::span<const std::byte>{bytes}).to_hex() != payload_hash) {
        return "its color payload does not match the hash in its meta";
    }
    return {};
}

// Reads a region's texture displacement item into `region`, which holds displacements; empty, else why it does not read.
[[nodiscard]] auto read_texcoord_item(
    const Asset_store&      store,
    const Key&              texcoord_key,
    const Loaded_terrain&   loaded,
    const glm::ivec2        coordinate,
    std::vector<std::byte>& bytes,
    erhe::terrain::Region&  region
) -> std::string
{
    const std::optional<Item_info> info = store.get_info(texcoord_key);
    if (!info.has_value()) {
        return "its texture coordinate item is missing";
    }
    if (info->kind != Item_kind::terrain_texcoord) {
        return "its texture coordinate item is of another kind";
    }
    std::string payload_hash;
    const std::string meta_problem = check_region_meta(info->meta, loaded.storage_id, coordinate, payload_hash);
    if (!meta_problem.empty()) {
        return "its texture coordinate item: " + meta_problem;
    }
    const std::size_t expected_size = erhe::terrain::get_displacement_byte_size(loaded.region_size);
    erhe::terrain::Displacement_read_result result = erhe::terrain::Displacement_read_result::truncated;
    if (info->payload_size == expected_size) {
        bytes.resize(expected_size);
        if (store.read_payload(texcoord_key, 0, std::span<std::byte>{bytes})) {
            result = erhe::terrain::read_displacement_bytes(std::span<const std::byte>{bytes}, loaded.region_size, region);
        }
    } else if (info->payload_size > expected_size) {
        result = erhe::terrain::Displacement_read_result::trailing_bytes;
    }
    if (result != erhe::terrain::Displacement_read_result::ok) {
        return fmt::format("its texture displacements: {}", erhe::terrain::c_str(result));
    }
    if (erhe::hash::Xxh3_128_hasher::hash(std::span<const std::byte>{bytes}).to_hex() != payload_hash) {
        return "its texture coordinate payload does not match the hash in its meta";
    }
    return {};
}

void log_store_problem(const Terrain_store_result& result, const std::string_view scene_name)
{
    log_terrain->error("Terrain store of scene '{}' {}: {}; the terrains are not stored", scene_name, c_str(result.outcome), result.reason);
}

} // anonymous namespace

auto get_terrain_container_path(const std::filesystem::path& scene_path) -> std::filesystem::path
{
    std::filesystem::path container = make_asset_path_key(scene_path);
    container += c_container_extension;
    return container;
}

auto get_terrain_container_name(const std::filesystem::path& container) -> std::string
{
    return erhe::file::to_string(container.filename());
}

auto begin_terrain_store(Scene_root& scene_root, const std::filesystem::path& scene_path, Terrain_store_result& out_result) -> std::unique_ptr<Terrain_store_snapshot>
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const std::filesystem::path container = get_terrain_container_path(scene_path);
    Terrain_system&             system    = scene_root.get_terrain_system();
    out_result = Terrain_store_result{};
    out_result.container_name = get_terrain_container_name(container);
    const std::optional<Terrain_open_problem>& open_problem = system.get_open_problem();
    if (
        open_problem.has_value() &&
        (open_problem->container != container) &&
        (open_problem->container == get_terrain_container_path(scene_root.get_source_path())) // the scene still lives in the file it was opened from
    ) {
        out_result.not_read_at_open = fmt::format(
            "'{}' is saved without the terrain data of '{}' that did not read when the scene opened ({})",
            erhe::file::to_string(scene_path.filename()), get_terrain_container_name(open_problem->container), open_problem->reason
        );
    }
    const std::set<std::uint64_t> known = system.get_known_storage_ids(container);
    if (system.get_terrains().empty() && known.empty()) {
        return {}; // nothing to store; an existing container is left alone
    }
    const std::string* const unreadable = system.find_unreadable_reason(container);
    if (unreadable != nullptr) {
        out_result.outcome = Terrain_store_outcome::refused;
        out_result.reason  = fmt::format("'{}' {} - it is left as it is; save the scene to another path to store its terrains", out_result.container_name, *unreadable);
        log_store_problem(out_result, scene_root.get_name());
        return {};
    }
    std::unique_ptr<Terrain_store_snapshot> snapshot = std::make_unique<Terrain_store_snapshot>();
    snapshot->scene_name        = scene_root.get_name();
    snapshot->scene_id          = scene_root.get_scene_settings().scene_id;
    snapshot->container         = container;
    snapshot->known_storage_ids = known;
    snapshot->expected_token    = system.get_container_token(container);
    snapshot->save_token        = make_save_token();
    snapshot->result            = out_result;
    // Every region is copied: whether the container still holds the clean ones is known only inside the write's transaction.
    for (const Terrain* const terrain : system.get_terrains()) {
        const erhe::terrain::Terrain_data& data = terrain->get_data();
        Terrain_store_entry entry{};
        entry.storage_id      = terrain->get_storage_id();
        entry.name            = terrain->get_name();
        entry.meta            = make_terrain_meta(*terrain);
        entry.container_state = (terrain->get_stored_container() == container) ? Terrain_container_state::last_stored : Terrain_container_state::other;
        entry.unread_regions  = terrain->get_unread_regions();
        entry.stored_changes  = terrain->get_dirty_regions();
        entry.stored_surface_changes = terrain->get_dirty_surface_regions();
        entry.stored_texcoord_changes = terrain->get_dirty_texcoord_regions();
        entry.stored_walkability_changes = terrain->get_dirty_walkability_regions();
        entry.stored_color_changes = terrain->get_dirty_color_regions();
        for (const auto& [coordinate, region] : data.get_regions()) {
            std::unique_ptr<erhe::terrain::Region> copy = std::make_unique<erhe::terrain::Region>(region->get_size());
            const std::span<const float> heights = std::as_const(*region).get_heights();
            std::copy(heights.begin(), heights.end(), copy->get_heights().begin());
            entry.regions.push_back(coordinate);
            entry.heights.push_back(std::move(copy));
            // An all-unpainted map is not stored: a save removes the item it may have had.
            std::vector<std::byte>& surface = entry.surfaces.emplace_back();
            if (!region->is_surface_unpainted()) {
                erhe::terrain::write_surface_bytes(*region, surface);
            }
            // A terrain without displacements has no texcoord items: a save removes those the container holds.
            std::vector<std::byte>& texcoord = entry.texcoords.emplace_back();
            if (region->has_texture_displacements()) {
                erhe::terrain::write_displacement_bytes(*region, texcoord);
            }
            // A layer without a painted sample is not stored: a save removes the item it may have had.
            std::vector<std::byte>& walkability = entry.walkabilities.emplace_back();
            if (!region->is_walkability_automatic()) {
                erhe::terrain::write_walkability_bytes(*region, walkability);
            }
            // A neutral layer is not stored: a save removes the item it may have had.
            std::vector<std::byte>& color = entry.colors.emplace_back();
            if (!region->is_color_neutral()) {
                erhe::terrain::write_color_bytes(*region, color);
            }
        }
        snapshot->entries.push_back(std::move(entry));
    }
    snapshot->copy_ms = elapsed_ms(start);
    return snapshot;
}

void write_terrain_store(Terrain_store_snapshot& snapshot)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    Terrain_store_result& result = snapshot.result;
    const std::string& name = result.container_name;
    const auto fail = [&result](const Terrain_store_outcome outcome, std::string reason) {
        result.outcome = outcome;
        result.reason  = std::move(reason);
    };
    const auto check = [&snapshot, &fail](const Asset_store& store, Container_items& items) -> bool {
        std::string reason;
        const Container_check outcome = check_container(store, snapshot, items, reason);
        if (outcome == Container_check::accepted) {
            return true;
        }
        if (outcome == Container_check::refused) {
            snapshot.mark_unreadable = true;
            fail(Terrain_store_outcome::refused, std::move(reason));
        } else {
            fail(Terrain_store_outcome::failed, std::move(reason));
        }
        return false;
    };
    const std::string rollback_problem = roll_back_hot_journal(snapshot.container);
    if (!rollback_problem.empty()) {
        fail(Terrain_store_outcome::failed, fmt::format("'{}': {}", name, rollback_problem));
        return;
    }
    std::error_code error_code;
    const bool exists     = std::filesystem::exists(snapshot.container, error_code);
    const bool empty_file = exists && std::filesystem::is_regular_file(snapshot.container, error_code) && (std::filesystem::file_size(snapshot.container, error_code) == 0);
    std::string error;
    Container_items items;
    if (exists && !empty_file) {
        // Checked read-only first: the open for writing switches a WAL-mode file to the rollback journal (doc/erhe/asset_store.md).
        const std::unique_ptr<Asset_store> reader = Asset_store::open(snapshot.container, Open_mode::prepared_read_only, error);
        if (!reader) {
            fail(Terrain_store_outcome::failed, fmt::format("'{}' cannot be opened ({})", name, error));
            return;
        }
        if (!check(*reader, items)) {
            return;
        }
    }
    std::unique_ptr<Asset_store> store = Asset_store::open(snapshot.container, Open_mode::authoring_read_write, error);
    if (!store) {
        fail(Terrain_store_outcome::failed, fmt::format("'{}' cannot be opened ({})", name, error));
        return;
    }
    Write_transaction transaction{*store};
    if (!transaction.is_active()) {
        fail(Terrain_store_outcome::failed, fmt::format("'{}' gave no writer turn", name));
        return;
    }
    // The writer turn keeps every other writer out until the commit: the checks and the token read here hold for it.
    if (!check(*store, items)) {
        return;
    }
    const std::optional<std::string> stored_token = store->get_record(save_token_record_name);
    const bool container_unchanged = stored_token.has_value() && !snapshot.expected_token.empty() && (stored_token.value() == snapshot.expected_token);
    std::set<Key> held;
    for (const std::vector<Item_info>* list : {&items.terrains, &items.regions, &items.surfaces, &items.texcoords, &items.walkabilities, &items.colors}) {
        for (const Item_info& info : *list) {
            held.insert(info.key);
        }
    }
    std::set<Key> current;
    for (const Terrain_store_entry& entry : snapshot.entries) {
        current.insert(make_terrain_key(entry.storage_id));
        for (std::size_t i = 0, end = entry.regions.size(); i < end; ++i) {
            current.insert(make_region_key(entry.storage_id, entry.regions[i]));
            if (!entry.surfaces[i].empty()) {
                current.insert(make_surface_key(entry.storage_id, entry.regions[i]));
            }
            if (!entry.texcoords[i].empty()) {
                current.insert(make_texcoord_key(entry.storage_id, entry.regions[i]));
            }
            if (!entry.walkabilities[i].empty()) {
                current.insert(make_walkability_key(entry.storage_id, entry.regions[i]));
            }
            if (!entry.colors[i].empty()) {
                current.insert(make_color_key(entry.storage_id, entry.regions[i]));
            }
        }
    }
    std::vector<Key> removals;
    for (const Key& key : held) {
        if (!current.contains(key)) {
            removals.push_back(key);
        }
    }
    std::uint64_t save_serial = 1;
    const std::optional<std::string> serial_text = store->get_record(save_serial_record_name);
    if (serial_text.has_value()) {
        std::uint64_t previous = 0;
        const std::from_chars_result parsed = std::from_chars(serial_text->data(), serial_text->data() + serial_text->size(), previous);
        if (parsed.ec == std::errc{}) {
            save_serial = previous + 1;
        }
    }
    const std::string info = nlohmann::json{{"save", save_serial}}.dump();

    nlohmann::json         terrain_keys = nlohmann::json::array();
    std::vector<std::byte> bytes;
    const std::string terrain_stamp = fmt::format("erhe_terrain={}", terrain_store_format_version);
    const std::string region_stamp  = fmt::format("erhe_terrain_region={}", erhe::terrain::region_bytes_version);
    const std::string surface_stamp = fmt::format("erhe_terrain_surface={}", erhe::terrain::surface_bytes_version);
    const std::string texcoord_stamp = fmt::format("erhe_terrain_texcoord={}", erhe::terrain::displacement_bytes_version);
    const std::string walkability_stamp = fmt::format("erhe_terrain_walkability={}", erhe::terrain::walkability_bytes_version);
    const std::string color_stamp       = fmt::format("erhe_terrain_color={}", erhe::terrain::color_bytes_version);
    for (const Terrain_store_entry& entry : snapshot.entries) {
        const Key terrain_key = make_terrain_key(entry.storage_id);
        terrain_keys.push_back(terrain_key.to_hex());
        if (!transaction.put(Item_data{.key = terrain_key, .kind = Item_kind::terrain, .stamp = terrain_stamp, .meta = entry.meta, .info = info, .payload = {}})) {
            fail(Terrain_store_outcome::failed, fmt::format("terrain '{}' was not written", entry.name));
            return;
        }
        // Only a container unchanged since this scene's last store or load, which the terrain was last stored to, holds its clean regions.
        const bool incremental = container_unchanged && (entry.container_state == Terrain_container_state::last_stored);
        for (std::size_t i = 0, end = entry.regions.size(); i < end; ++i) {
            const glm::ivec2 coordinate = entry.regions[i];
            const Key        region_key = make_region_key(entry.storage_id, coordinate);
            const Key        surface_key = make_surface_key(entry.storage_id, coordinate);
            const Key        texcoord_key = make_texcoord_key(entry.storage_id, coordinate);
            const Key        walkability_key = make_walkability_key(entry.storage_id, coordinate);
            const Key        color_key       = make_color_key(entry.storage_id, coordinate);
            const std::vector<std::byte>& color       = entry.colors[i];
            const std::vector<std::byte>& surface     = entry.surfaces[i];
            const std::vector<std::byte>& texcoord    = entry.texcoords[i];
            const std::vector<std::byte>& walkability = entry.walkabilities[i];
            // Each layer has a dirty set of its own: a stroke of one rewrites only its items.
            const bool heights_clean  = incremental && !entry.stored_changes.contains(coordinate);
            const bool surface_clean  = incremental && !entry.stored_surface_changes.contains(coordinate);
            const bool texcoord_clean = incremental && !entry.stored_texcoord_changes.contains(coordinate);
            const bool walkability_clean = incremental && !entry.stored_walkability_changes.contains(coordinate);
            const bool color_clean       = incremental && !entry.stored_color_changes.contains(coordinate);
            if (
                (heights_clean && !held.contains(region_key)) ||
                (surface_clean && !surface.empty() && !held.contains(surface_key)) ||
                (texcoord_clean && !texcoord.empty() && !held.contains(texcoord_key)) ||
                (walkability_clean && !walkability.empty() && !held.contains(walkability_key)) ||
                (color_clean && !color.empty() && !held.contains(color_key))
            ) {
                fail(
                    Terrain_store_outcome::failed,
                    fmt::format("'{}' lacks unchanged region ({}, {}) of '{}' (changed outside the editor); the next save writes every region", name, coordinate.x, coordinate.y, entry.name)
                );
                return;
            }
            if (!heights_clean) {
                erhe::terrain::write_region_bytes(*entry.heights[i], bytes);
                const std::string region_meta = make_region_meta(entry.storage_id, coordinate, std::span<const std::byte>{bytes});
                const Item_data item{
                    .key     = region_key,
                    .kind    = Item_kind::terrain_region,
                    .stamp   = region_stamp,
                    .meta    = region_meta,
                    .info    = info,
                    .payload = std::span<const std::byte>{bytes}
                };
                if (!transaction.put(item)) {
                    fail(Terrain_store_outcome::failed, fmt::format("region ({}, {}) of '{}' was not written", coordinate.x, coordinate.y, entry.name));
                    return;
                }
                ++result.written_region_count;
            }
            // An unpainted map has no item; the removals below take one the container held.
            if (!surface_clean && !surface.empty()) {
                const std::string surface_meta = make_region_meta(entry.storage_id, coordinate, std::span<const std::byte>{surface});
                const Item_data item{
                    .key     = surface_key,
                    .kind    = Item_kind::terrain_surface,
                    .stamp   = surface_stamp,
                    .meta    = surface_meta,
                    .info    = info,
                    .payload = std::span<const std::byte>{surface}
                };
                if (!transaction.put(item)) {
                    fail(Terrain_store_outcome::failed, fmt::format("the surface map of region ({}, {}) of '{}' was not written", coordinate.x, coordinate.y, entry.name));
                    return;
                }
                ++result.written_surface_count;
            }
            if (!texcoord_clean && !texcoord.empty()) {
                const std::string texcoord_meta = make_region_meta(entry.storage_id, coordinate, std::span<const std::byte>{texcoord});
                const Item_data item{
                    .key     = texcoord_key,
                    .kind    = Item_kind::terrain_texcoord,
                    .stamp   = texcoord_stamp,
                    .meta    = texcoord_meta,
                    .info    = info,
                    .payload = std::span<const std::byte>{texcoord}
                };
                if (!transaction.put(item)) {
                    fail(Terrain_store_outcome::failed, fmt::format("the texture displacements of region ({}, {}) of '{}' were not written", coordinate.x, coordinate.y, entry.name));
                    return;
                }
                ++result.written_texcoord_count;
            }
            // A layer without a painted sample has no item; the removals below take one the container held.
            if (!walkability_clean && !walkability.empty()) {
                const std::string walkability_meta = make_region_meta(entry.storage_id, coordinate, std::span<const std::byte>{walkability});
                const Item_data item{
                    .key     = walkability_key,
                    .kind    = Item_kind::terrain_walkability,
                    .stamp   = walkability_stamp,
                    .meta    = walkability_meta,
                    .info    = info,
                    .payload = std::span<const std::byte>{walkability}
                };
                if (!transaction.put(item)) {
                    fail(Terrain_store_outcome::failed, fmt::format("the walkability layer of region ({}, {}) of '{}' was not written", coordinate.x, coordinate.y, entry.name));
                    return;
                }
                ++result.written_walkability_count;
            }
            // A neutral layer has no item; the removals below take one the container held.
            if (!color_clean && !color.empty()) {
                const std::string color_meta = make_region_meta(entry.storage_id, coordinate, std::span<const std::byte>{color});
                const Item_data item{
                    .key     = color_key,
                    .kind    = Item_kind::terrain_color,
                    .stamp   = color_stamp,
                    .meta    = color_meta,
                    .info    = info,
                    .payload = std::span<const std::byte>{color}
                };
                if (!transaction.put(item)) {
                    fail(Terrain_store_outcome::failed, fmt::format("the color layer of region ({}, {}) of '{}' was not written", coordinate.x, coordinate.y, entry.name));
                    return;
                }
                ++result.written_color_count;
            }
        }
        if (!entry.unread_regions.empty()) {
            result.incomplete_terrains.push_back(fmt::format("{}: {}", entry.name, format_regions(entry.unread_regions)));
        }
    }
    for (const Key& key : removals) {
        if (!transaction.remove(key)) {
            fail(Terrain_store_outcome::failed, fmt::format("item {} was not removed", key.to_hex()));
            return;
        }
        ++result.removed_item_count;
    }
    if (
        !transaction.set_record(items_record_name, terrain_keys.dump()) ||
        !transaction.set_record(save_serial_record_name, std::to_string(save_serial)) ||
        !transaction.set_record(save_token_record_name, snapshot.save_token) ||
        !transaction.set_record(scene_id_record_name, snapshot.scene_id) ||
        !transaction.commit()
    ) {
        fail(Terrain_store_outcome::failed, fmt::format("the transaction on '{}' did not commit", name));
        return;
    }
    result.outcome       = Terrain_store_outcome::stored;
    result.terrain_count = snapshot.entries.size();
    snapshot.write_ms    = elapsed_ms(start);
}

auto finish_terrain_store(Scene_root& scene_root, const Terrain_store_snapshot& snapshot) -> Terrain_store_result
{
    Terrain_system& system = scene_root.get_terrain_system();
    const Terrain_store_result& result = snapshot.result;
    const bool stored = (result.outcome == Terrain_store_outcome::stored);
    for (Terrain* const terrain : system.get_terrains()) {
        for (const Terrain_store_entry& entry : snapshot.entries) {
            if (entry.storage_id != terrain->get_storage_id()) {
                continue;
            }
            if (stored) {
                terrain->set_stored(snapshot.container, entry.stored_changes, entry.stored_surface_changes, entry.stored_texcoord_changes, entry.stored_walkability_changes, entry.stored_color_changes);
            } else {
                terrain->forget_stored();
            }
        }
    }
    system.set_container_token(snapshot.container, stored ? std::string_view{snapshot.save_token} : std::string_view{});
    if (stored) {
        for (const Terrain_store_entry& entry : snapshot.entries) {
            system.add_known_storage_id(snapshot.container, entry.storage_id);
        }
        log_terrain->info(
            "Terrain store of scene '{}': {} terrains, {} regions, {} surface maps, {} texture displacement maps, {} walkability layers and {} color layers written, {} items removed in '{}' (copy {:.1f} ms, write {:.1f} ms)",
            snapshot.scene_name, result.terrain_count, result.written_region_count, result.written_surface_count, result.written_texcoord_count, result.written_walkability_count, result.written_color_count, result.removed_item_count,
            result.container_name, snapshot.copy_ms, snapshot.write_ms
        );
        for (const std::string& incomplete : result.incomplete_terrains) {
            log_terrain->error("Terrain store of scene '{}': stored without the regions that did not read when the scene opened - {}", snapshot.scene_name, incomplete);
        }
    } else {
        if (snapshot.mark_unreadable) {
            system.set_unreadable_container(snapshot.container, result.reason);
        }
        log_store_problem(result, snapshot.scene_name);
    }
    return result;
}

void load_terrain_store(App_context& context, Scene_root& scene_root, const std::filesystem::path& scene_path)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    const std::filesystem::path container = get_terrain_container_path(scene_path);
    const std::string container_text = get_terrain_container_name(container);
    // The terrains beside the scene file that is read: a user's scene never takes those of the shipped one it replaces.
    std::filesystem::path file = find_asset_file(scene_path);
    file += c_container_extension;
    const Open_mode read_mode = is_shipped_asset_file(scene_path) ? Open_mode::immutable_read_only : Open_mode::prepared_read_only;
    const std::string rollback_problem = (read_mode == Open_mode::prepared_read_only) ? roll_back_hot_journal(file) : std::string{};
    std::error_code error_code;
    const bool exists = std::filesystem::exists(file, error_code);
    if (!error_code && (!exists || (std::filesystem::is_regular_file(file, error_code) && (std::filesystem::file_size(file, error_code) == 0)))) {
        return; // no container, or an empty file: no terrains
    }
    Terrain_system& system = scene_root.get_terrain_system();
    const auto note_open_problem = [&context, &system, &container, &container_text, &scene_root](const std::string& reason) {
        system.set_unreadable_container(container, reason);
        system.set_open_problem(container, reason);
        if (context.operation_stack != nullptr) {
            context.operation_stack->set_notice(
                fmt::format("Scene '{}' opened without terrain data of '{}': {}", scene_root.get_name(), container_text, reason)
            );
        }
    };
    const auto refuse = [&note_open_problem, &container_text, &scene_root](const std::string& reason) {
        log_terrain->error(
            "Terrain container '{}' of scene '{}': {}; the scene opens without its terrains, and Save Scene leaves the file as it is",
            container_text, scene_root.get_name(), reason
        );
        note_open_problem(reason);
    };
    if (!rollback_problem.empty()) {
        refuse(rollback_problem);
        return;
    }
    std::size_t problem_count = 0;
    std::size_t terrain_count = 0;
    std::size_t region_count  = 0;
    double      build_ms      = 0.0;
    double      collision_ms  = 0.0;
    {
        // Read-only: an open never writes the container (doc/erhe/asset_store.md "prepared_read_only").
        std::string error;
        std::unique_ptr<Asset_store> store = Asset_store::open(file, read_mode, error);
        if (!store) {
            refuse(fmt::format("it cannot be opened ({})", error));
            return;
        }
        Container_items items;
        if (!list_container_items(*store, items)) {
            refuse("its items cannot be listed");
            return;
        }
        const std::optional<std::string> stored_scene_id = store->get_record(scene_id_record_name);
        if (!stored_scene_id.has_value() && items.terrains.empty() && items.regions.empty() && items.surfaces.empty() && items.texcoords.empty() && items.walkabilities.empty() && items.colors.empty()) {
            return; // the schema alone, left by a first save that did not commit: no terrains
        }
        const std::string& scene_id = scene_root.get_scene_settings().scene_id;
        if (!stored_scene_id.has_value() || (stored_scene_id.value() != scene_id)) {
            refuse(
                stored_scene_id.has_value()
                    ? fmt::format("it holds the terrains of another scene (scene id '{}', this scene '{}')", stored_scene_id.value(), scene_id)
                    : std::string{"it records no scene id"}
            );
            return;
        }
        const std::optional<std::string> save_token = store->get_record(save_token_record_name);
        if (save_token.has_value()) {
            system.set_container_token(container, save_token.value());
        }
        // The record is a cross-check: the items themselves are what the container holds.
        const std::optional<std::string> items_text = store->get_record(items_record_name);
        const nlohmann::json listed = items_text.has_value() ? parse_json(items_text.value()) : nlohmann::json{};
        std::set<std::string> listed_keys;
        if (listed.is_array()) {
            for (const nlohmann::json& entry : listed) {
                if (entry.is_string()) {
                    listed_keys.insert(entry.get<std::string>());
                }
            }
        }
        std::set<std::string> terrain_keys;
        for (const Item_info& info : items.terrains) {
            terrain_keys.insert(info.key.to_hex());
        }
        if (!listed.is_array() || (listed_keys != terrain_keys)) {
            log_terrain->error("Terrain container '{}': the record {} does not list exactly its {} terrain items", container_text, items_record_name, terrain_keys.size());
            ++problem_count;
        }
        const std::shared_ptr<erhe::scene::Node> root_node = scene_root.get_scene().get_root_node();
        std::set<Key>          claimed;
        std::set<std::uint64_t> seen_ids;
        std::vector<std::byte> bytes;
        for (const Item_info& info : items.terrains) {
            const std::string key_text = info.key.to_hex();
            Loaded_terrain loaded{};
            const std::string meta_problem = parse_terrain_meta(info.meta, loaded);
            if (!meta_problem.empty()) {
                log_terrain->error("Terrain container '{}': terrain item {} does not read ({}); skipped", container_text, key_text, meta_problem);
                ++problem_count;
                continue;
            }
            if ((make_terrain_key(loaded.storage_id) != info.key) || !seen_ids.insert(loaded.storage_id).second) {
                log_terrain->error("Terrain container '{}': terrain item {} does not match its storage id; skipped", container_text, key_text);
                ++problem_count;
                continue;
            }
            const std::optional<std::string> name_refusal = terrain_name_refusal(*root_node, loaded.name);
            if (name_refusal.has_value()) {
                log_terrain->error("Terrain container '{}': terrain item {}: {}; skipped", container_text, key_text, name_refusal.value());
                ++problem_count;
                continue;
            }
            claimed.insert(info.key);
            std::shared_ptr<Terrain> terrain = make_terrain(loaded.name, loaded.sample_spacing, loaded.region_size);
            terrain->set_storage_id(loaded.storage_id);
            if (loaded.texture_map.has_value()) {
                // The record before the regions, which then come with their displacements.
                erhe::terrain::Texture_displacements record_only{.record = loaded.texture_map, .regions = {}};
                terrain->get_data().swap_texture_displacements(record_only);
            }
            const erhe::terrain::Region_displacements region_displacements = loaded.texture_map.has_value()
                ? erhe::terrain::Region_displacements::present
                : erhe::terrain::Region_displacements::absent;
            std::size_t ignored_texcoord_count = 0;
            const std::size_t expected_size = erhe::terrain::get_region_byte_size(loaded.region_size);
            std::vector<glm::ivec2> unread_regions;
            for (const glm::ivec2 coordinate : loaded.regions) {
                const Key region_key = make_region_key(loaded.storage_id, coordinate);
                claimed.insert(region_key);
                const std::optional<Item_info> region_info = store->get_info(region_key);
                std::unique_ptr<erhe::terrain::Region> region = std::make_unique<erhe::terrain::Region>(loaded.region_size, region_displacements);
                std::string problem;
                std::string payload_hash;
                if (!region_info.has_value() || (region_info->kind != Item_kind::terrain_region)) {
                    problem = "missing";
                } else {
                    problem = check_region_meta(region_info->meta, loaded.storage_id, coordinate, payload_hash);
                }
                if (problem.empty()) {
                    erhe::terrain::Region_read_result result = erhe::terrain::Region_read_result::truncated;
                    if (region_info->payload_size == expected_size) {
                        bytes.resize(expected_size);
                        if (store->read_payload(region_key, 0, std::span<std::byte>{bytes})) {
                            result = erhe::terrain::read_region_bytes(std::span<const std::byte>{bytes}, loaded.region_size, *region);
                        }
                    } else if (region_info->payload_size > expected_size) {
                        result = erhe::terrain::Region_read_result::trailing_bytes;
                    }
                    if (result != erhe::terrain::Region_read_result::ok) {
                        problem = erhe::terrain::c_str(result);
                    } else if (erhe::hash::Xxh3_128_hasher::hash(std::span<const std::byte>{bytes}).to_hex() != payload_hash) {
                        problem = "its payload does not match the hash in its meta";
                    }
                }
                // The surface map, read into the region before its chunks are built; no item is an unpainted map.
                const Key surface_key = make_surface_key(loaded.storage_id, coordinate);
                claimed.insert(surface_key);
                const Key* problem_key = &region_key;
                if (problem.empty()) {
                    problem     = read_surface_item(*store, surface_key, loaded, coordinate, bytes, *region);
                    problem_key = &surface_key;
                }
                // The walkability layer, read into the region before the chunks are built; no item is a layer without a painted sample.
                const Key walkability_key = make_walkability_key(loaded.storage_id, coordinate);
                claimed.insert(walkability_key);
                if (problem.empty()) {
                    problem     = read_walkability_item(*store, walkability_key, loaded, coordinate, bytes, *region);
                    problem_key = &walkability_key;
                }
                // The color layer, read into the region before the chunks are built; no item is a neutral layer.
                const Key color_key = make_color_key(loaded.storage_id, coordinate);
                claimed.insert(color_key);
                if (problem.empty()) {
                    problem     = read_color_item(*store, color_key, loaded, coordinate, bytes, *region);
                    problem_key = &color_key;
                }
                // The texture displacements: an item per region exactly when the meta has the record.
                const Key texcoord_key = make_texcoord_key(loaded.storage_id, coordinate);
                claimed.insert(texcoord_key);
                if (problem.empty() && loaded.texture_map.has_value()) {
                    problem     = read_texcoord_item(*store, texcoord_key, loaded, coordinate, bytes, *region);
                    problem_key = &texcoord_key;
                } else if (!loaded.texture_map.has_value() && store->get_info(texcoord_key).has_value()) {
                    ++ignored_texcoord_count;
                }
                if (!problem.empty()) {
                    log_terrain->error(
                        "Terrain container '{}': region ({}, {}) of '{}', item {}, does not read ({}); skipped",
                        container_text, coordinate.x, coordinate.y, loaded.name, problem_key->to_hex(), problem
                    );
                    ++problem_count;
                    unread_regions.push_back(coordinate);
                    continue;
                }
                terrain->insert_region(coordinate, std::move(region));
            }
            if (terrain->get_data().get_region_count() == 0) {
                log_terrain->error("Terrain container '{}': terrain '{}' has no region that reads; skipped", container_text, loaded.name);
                continue;
            }
            if (ignored_texcoord_count > 0) {
                // A build that does not know texture coordinates rewrote the meta without the record and kept the items.
                log_terrain->warn(
                    "Terrain container '{}': terrain '{}' has {} texture coordinate items but no texture coordinate record; it opens without texture coordinates and the next save removes the items",
                    container_text, loaded.name, ignored_texcoord_count
                );
            }
            terrain->set_unread_regions(std::move(unread_regions));
            terrain->set_world_from_node(erhe::scene::Trs_transform{loaded.translation});
            terrain->set_visible(loaded.visible);
            terrain->set_parent(root_node);
            const std::chrono::steady_clock::time_point build_start = std::chrono::steady_clock::now();
            terrain->set_checker_cells(loaded.checker_cells);
            terrain->set_height_blend(loaded.height_blend, loaded.blend_width, loaded.height_influence);
            terrain->set_texture_source(loaded.texture_source);
            terrain->set_wetness(loaded.wetness);
            terrain->set_macro_variation(loaded.macro_variation);
            terrain->set_height_map(find_height_map(scene_root, loaded, container_text));
            terrain->set_collision_level(context, loaded.collision_level); // before the chunks, which take its indices
            // Before the chunks, which take its vertex format: the scene file's materials are in the library by now.
            static_cast<void>(terrain->set_palette(context, find_palette_materials(scene_root, loaded, container_text), loaded.surface_rule));
            terrain->set_snow_height(context, loaded.snow_height); // builds every chunk
            build_ms += elapsed_ms(build_start);
            const std::chrono::steady_clock::time_point collision_start = std::chrono::steady_clock::now();
            static_cast<void>(terrain->update_collision(context));
            collision_ms += elapsed_ms(collision_start);
            const Terrain_dirty_regions loaded_regions  = terrain->get_dirty_regions();
            const Terrain_dirty_regions loaded_surfaces  = terrain->get_dirty_surface_regions();
            const Terrain_dirty_regions loaded_texcoords = terrain->get_dirty_texcoord_regions();
            const Terrain_dirty_regions loaded_walkability = terrain->get_dirty_walkability_regions();
            const Terrain_dirty_regions loaded_color       = terrain->get_dirty_color_regions();
            terrain->set_stored(container, loaded_regions, loaded_surfaces, loaded_texcoords, loaded_walkability, loaded_color);
            system.add_known_storage_id(container, loaded.storage_id);
            ++terrain_count;
            region_count += terrain->get_data().get_region_count();
        }
        for (const std::vector<Item_info>* list : {&items.regions, &items.surfaces, &items.texcoords, &items.walkabilities, &items.colors}) {
            for (const Item_info& info : *list) {
                if (!claimed.contains(info.key)) {
                    log_terrain->error("Terrain container '{}': {} item {} belongs to no terrain that loaded", container_text, erhe::asset_store::c_str(info.kind), info.key.to_hex());
                    ++problem_count;
                }
            }
        }
    }
    if (problem_count > 0) {
        note_open_problem(fmt::format("had {} items that did not read when the scene opened", problem_count));
        log_terrain->error(
            "Terrain container '{}': {} items did not read; Save Scene leaves the file as it is (save the scene to another path to store the terrains that loaded)",
            container_text, problem_count
        );
    }
    log_terrain->info(
        "Terrain store of scene '{}': loaded {} terrains, {} regions from '{}' in {:.1f} ms ({:.1f} ms of it the chunk build, {:.1f} ms the collision build)",
        scene_root.get_name(), terrain_count, region_count, container_text, elapsed_ms(start), build_ms, collision_ms
    );
}

} // namespace editor
