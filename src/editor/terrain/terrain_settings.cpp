#include "terrain/terrain_settings.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_texture_map_job.hpp"
#include "scene/scene_root.hpp"
#include "content_library/content_library.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace editor {

namespace {

[[nodiscard]] auto is_valid_region_coordinate(const glm::ivec2 region) -> bool
{
    return (std::abs(region.x) <= max_region_coordinate) && (std::abs(region.y) <= max_region_coordinate);
}

} // anonymous namespace

auto region_fill_refusal(const erhe::terrain::Region_fill& fill) -> std::optional<std::string>
{
    if (!std::isfinite(fill.height) || (std::abs(fill.height) > max_terrain_height)) {
        return fmt::format("fill height is out of range (+-{} m)", max_terrain_height);
    }
    if ((fill.kind == erhe::terrain::Fill_kind::noise) && !erhe::terrain::is_valid_noise_parameters(fill.noise)) {
        return fmt::format(
            "noise parameters out of range: octave_count {} .. {}, amplitude within +-{} m, feature_size {} .. {} m",
            erhe::terrain::min_noise_octave_count, erhe::terrain::max_noise_octave_count, erhe::terrain::max_noise_amplitude,
            erhe::terrain::min_noise_feature_size, erhe::terrain::max_noise_feature_size
        );
    }
    return {};
}

auto terrain_scene_refusal(const Scene_root& scene_root) -> std::optional<std::string>
{
    if (scene_root.get_source_format() == Scene_source_format::usd) {
        return fmt::format("scene '{}' is USD-backed: its Save writes no terrain container, so a terrain there would be lost at close", scene_root.get_name());
    }
    if (scene_root.is_prepared_run()) {
        return fmt::format("scene '{}' is a prepared run: it is not saved, so a terrain there would be lost at close", scene_root.get_name());
    }
    return {};
}

auto terrain_create_refusal(const Terrain_create_settings& settings) -> std::optional<std::string>
{
    if (settings.name.empty()) {
        return std::string{"the name is empty"};
    }
    if (!std::isfinite(settings.position.x) || !std::isfinite(settings.position.y) || !std::isfinite(settings.position.z)) {
        return std::string{"the position is not finite"};
    }
    if (!erhe::terrain::is_valid_sample_spacing(settings.sample_spacing)) {
        return fmt::format(
            "sample_spacing {} is outside {} .. {} m", settings.sample_spacing, erhe::terrain::min_sample_spacing, erhe::terrain::max_sample_spacing
        );
    }
    if (!erhe::terrain::is_valid_region_size(settings.region_size)) {
        return fmt::format("region_size {} is not 64, 128, 256, 512 or 1024", settings.region_size);
    }
    const glm::ivec2 count = settings.region_count;
    if ((count.x < 1) || (count.y < 1) || (count.x > max_create_region_count) || (count.y > max_create_region_count) || ((count.x * count.y) > max_create_region_count)) {
        return fmt::format("region_count must be at least 1 x 1 and at most {} regions", max_create_region_count);
    }
    if (!is_valid_region_coordinate(settings.region_min) || !is_valid_region_coordinate(settings.region_min + count - glm::ivec2{1, 1})) {
        return fmt::format("the region coordinates are out of range (+-{})", max_region_coordinate);
    }
    const std::size_t sample_count =
        static_cast<std::size_t>(count.x) * static_cast<std::size_t>(count.y) *
        static_cast<std::size_t>(settings.region_size) * static_cast<std::size_t>(settings.region_size);
    if (sample_count > max_terrain_sample_count) {
        return fmt::format("{} samples is more than the {} of a terrain", sample_count, max_terrain_sample_count);
    }
    return region_fill_refusal(settings.fill);
}

auto terrain_name_refusal(const erhe::Hierarchy& parent, const std::string_view name) -> std::optional<std::string>
{
    if (name.empty()) {
        return std::string{"the name is empty"};
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
        if (child->get_name() == name) {
            return fmt::format("the scene root already has a child named '{}'", name);
        }
    }
    return {};
}

auto terrain_region_add_refusal(const Terrain& terrain, const glm::ivec2 region, const erhe::terrain::Region_fill& fill) -> std::optional<std::string>
{
    const erhe::terrain::Terrain_data& data = terrain.get_data();
    if (!is_valid_region_coordinate(region)) {
        return fmt::format("region ({}, {}) is out of range (+-{})", region.x, region.y, max_region_coordinate);
    }
    if (data.find_region(region) != nullptr) {
        return fmt::format("region ({}, {}) of terrain '{}' is already allocated", region.x, region.y, terrain.get_name());
    }
    const std::size_t region_samples = static_cast<std::size_t>(data.get_region_size()) * static_cast<std::size_t>(data.get_region_size());
    if ((data.get_sample_count() + region_samples) > max_terrain_sample_count) {
        return fmt::format("terrain '{}' would have more than {} samples", terrain.get_name(), max_terrain_sample_count);
    }
    return region_fill_refusal(fill);
}

auto terrain_region_remove_refusal(const Terrain& terrain, const glm::ivec2 region) -> std::optional<std::string>
{
    const erhe::terrain::Terrain_data& data = terrain.get_data();
    if (data.find_region(region) == nullptr) {
        return fmt::format("region ({}, {}) of terrain '{}' is not allocated", region.x, region.y, terrain.get_name());
    }
    if (data.get_region_count() == 1) {
        return fmt::format("region ({}, {}) is the last region of terrain '{}'; delete the terrain instead", region.x, region.y, terrain.get_name());
    }
    return {};
}

auto texture_map_parameters_refusal(const erhe::terrain::Texture_map_method method, const double tolerance, const int max_iterations_per_level) -> std::optional<std::string>
{
    const bool   isotropic     = (method == erhe::terrain::Texture_map_method::isotropic);
    const double min_tolerance = isotropic ? min_isotropic_map_tolerance : min_texture_map_tolerance;
    const double max_tolerance = isotropic ? max_isotropic_map_tolerance : max_texture_map_tolerance;
    if (!std::isfinite(tolerance) || (tolerance < min_tolerance) || (tolerance > max_tolerance)) {
        return fmt::format("the tolerance {} of the {} method is outside {} .. {}", tolerance, erhe::terrain::c_str(method), min_tolerance, max_tolerance);
    }
    if ((max_iterations_per_level < 1) || (max_iterations_per_level > max_texture_map_iterations)) {
        return fmt::format("the iteration limit per level {} is outside 1 .. {}", max_iterations_per_level, max_texture_map_iterations);
    }
    return {};
}

auto isotropic_map_parameters_refusal(const double isotropy_weight, const erhe::terrain::Curvature_parameters& curvature) -> std::optional<std::string>
{
    if (!std::isfinite(isotropy_weight) || (isotropy_weight < 0.0) || (isotropy_weight > max_isotropy_weight)) {
        return fmt::format("the isotropy weight {} is outside 0 .. {}", isotropy_weight, max_isotropy_weight);
    }
    if (!std::isfinite(curvature.smoothing_radius) || (curvature.smoothing_radius < 0.0) || (curvature.smoothing_radius > max_curvature_smoothing_radius)) {
        return fmt::format("the curvature smoothing radius {} m is outside 0 .. {} m", curvature.smoothing_radius, max_curvature_smoothing_radius);
    }
    if (!std::isfinite(curvature.turning_radius) || (curvature.turning_radius < min_curvature_turning_radius) || (curvature.turning_radius > max_curvature_turning_radius)) {
        return fmt::format("the curvature turning radius {} m is outside {} .. {} m", curvature.turning_radius, min_curvature_turning_radius, max_curvature_turning_radius);
    }
    if (!std::isfinite(curvature.flatness_floor) || (curvature.flatness_floor < 0.0) || (curvature.flatness_floor > 1.0)) {
        return fmt::format("the curvature floor {} is outside 0 .. 1", curvature.flatness_floor);
    }
    return {};
}

auto terrain_texture_coordinates_apply_refusal(const Terrain& terrain, const std::span<const glm::ivec2> regions) -> std::optional<std::string>
{
    const erhe::terrain::Region_map& current = terrain.get_data().get_regions();
    const bool same = (current.size() == regions.size()) && std::all_of(
        regions.begin(), regions.end(), [&current](const glm::ivec2 region) { return current.contains(region); }
    );
    if (!same) {
        return fmt::format("the regions of terrain '{}' changed since its texture coordinates were computed", terrain.get_name());
    }
    return {};
}

auto terrain_texture_coordinates_clear_refusal(const Terrain& terrain) -> std::optional<std::string>
{
    if (!terrain.get_data().has_texture_displacements()) {
        return fmt::format("terrain '{}' has no generated texture coordinates to clear", terrain.get_name());
    }
    return {};
}

auto get_texture_map_solve_bytes_per_cell(const erhe::terrain::Texture_map_method method) -> std::size_t
{
    return (method == erhe::terrain::Texture_map_method::isotropic) ? isotropic_map_solve_bytes_per_cell : transport_map_solve_bytes_per_cell;
}

auto get_texture_map_solve_bytes(const Terrain& terrain, const erhe::terrain::Texture_map_method method) -> std::size_t
{
    const erhe::terrain::Sample_rectangle bounds = terrain.get_data().get_allocated_bounds();
    const std::size_t cells_x = static_cast<std::size_t>(std::max(bounds.width()  - 1, 0));
    const std::size_t cells_z = static_cast<std::size_t>(std::max(bounds.height() - 1, 0));
    return cells_x * cells_z * get_texture_map_solve_bytes_per_cell(method);
}

auto write_terrain_texture_coordinates_generate_refusal(const Terrain& terrain, const erhe::terrain::Texture_map_method method, const std::span<char> buffer) -> std::string_view
{
    ERHE_VERIFY(!buffer.empty());
    const auto write = [&buffer]<typename... Args>(fmt::format_string<Args...> format, Args&&... args) -> std::string_view {
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(buffer.data(), buffer.size(), format, std::forward<Args>(args)...);
        return std::string_view{buffer.data(), static_cast<std::size_t>(end.out - buffer.data())};
    };
    const std::shared_ptr<Texture_map_job>& job = terrain.get_texture_map_job();
    if (job && (job->get_state() != Texture_map_job_state::finished)) {
        return write("a texture coordinate job of terrain '{}' is running; cancel it first", terrain.get_name());
    }
    const std::size_t bytes = get_texture_map_solve_bytes(terrain, method);
    if (bytes > max_texture_map_solve_bytes) {
        const double gib = 1.0 / static_cast<double>(std::size_t{1} << 30);
        return write(
            "the {} solve would need about {:.1f} GB ({} bytes per cell of the regions' bounding rectangle), more than the {:.0f} GB limit",
            erhe::terrain::c_str(method), static_cast<double>(bytes) * gib, get_texture_map_solve_bytes_per_cell(method),
            static_cast<double>(max_texture_map_solve_bytes) * gib
        );
    }
    return {};
}

auto terrain_texture_coordinates_generate_refusal(const Terrain& terrain, const erhe::terrain::Texture_map_method method) -> std::optional<std::string>
{
    std::array<char, 256> buffer{};
    const std::string_view refusal = write_terrain_texture_coordinates_generate_refusal(terrain, method, std::span<char>{buffer});
    if (refusal.empty()) {
        return {};
    }
    return std::string{refusal};
}

auto write_terrain_resample_refusal(const Terrain& terrain, const erhe::terrain::Resample_direction direction, const std::span<char> buffer) -> std::string_view
{
    ERHE_VERIFY(!buffer.empty());
    const erhe::terrain::Terrain_data& data         = terrain.get_data();
    const float                        spacing      = erhe::terrain::get_resampled_sample_spacing(data.get_sample_spacing(), direction);
    const int                          region_size  = erhe::terrain::get_resampled_region_size(data.get_region_size(), direction);
    const std::size_t                  sample_count = erhe::terrain::get_resampled_sample_count(data, direction);
    const auto write = [&buffer]<typename... Args>(fmt::format_string<Args...> format, Args&&... args) -> std::string_view {
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(buffer.data(), buffer.size(), format, std::forward<Args>(args)...);
        return std::string_view{buffer.data(), static_cast<std::size_t>(end.out - buffer.data())};
    };
    switch (erhe::terrain::get_resample_problem(data, direction)) {
        case erhe::terrain::Resample_problem::sample_spacing: {
            return write(
                "the {} sample spacing {} m is outside {} .. {} m",
                erhe::terrain::c_str(direction), spacing, erhe::terrain::min_sample_spacing, erhe::terrain::max_sample_spacing
            );
        }
        case erhe::terrain::Resample_problem::region_size: {
            return write("the {} region size {} is not 64, 128, 256, 512 or 1024", erhe::terrain::c_str(direction), region_size);
        }
        case erhe::terrain::Resample_problem::none:
        default: {
            break;
        }
    }
    if (sample_count > max_terrain_sample_count) {
        return write("the {} terrain would have {} samples, more than the {} of a terrain", erhe::terrain::c_str(direction), sample_count, max_terrain_sample_count);
    }
    return {};
}

auto terrain_resample_refusal(const Terrain& terrain, const erhe::terrain::Resample_direction direction) -> std::optional<std::string>
{
    std::array<char, 256> buffer{};
    const std::string_view refusal = write_terrain_resample_refusal(terrain, direction, std::span<char>{buffer});
    if (refusal.empty()) {
        return {};
    }
    return std::string{refusal};
}

auto snow_height_refusal(const float snow_height) -> std::optional<std::string>
{
    if (!std::isfinite(snow_height) || (std::abs(snow_height) > max_terrain_height)) {
        return fmt::format("snow height is out of range (+-{} m)", max_terrain_height);
    }
    return {};
}

auto checker_cells_refusal(const int checker_cells, const int region_size) -> std::optional<std::string>
{
    const bool power_of_two = (checker_cells > 0) && ((checker_cells & (checker_cells - 1)) == 0);
    if (!power_of_two || (checker_cells < min_checker_cells) || (checker_cells > region_size)) {
        return fmt::format("checker cells {} is not a power of two from {} to the region size {}", checker_cells, min_checker_cells, region_size);
    }
    return {};
}

auto collision_level_refusal(const int collision_level) -> std::optional<std::string>
{
    if ((collision_level < 0) || (collision_level > max_collision_level)) {
        return fmt::format("collision level {} is not 0 .. {}", collision_level, max_collision_level);
    }
    return {};
}

auto blend_width_refusal(const float blend_width) -> std::optional<std::string>
{
    if (!std::isfinite(blend_width) || (blend_width < 0.0f) || (blend_width > 1.0f)) {
        return fmt::format("blend width {} is not 0 .. 1", blend_width);
    }
    return {};
}

auto height_influence_refusal(const float height_influence) -> std::optional<std::string>
{
    if (!std::isfinite(height_influence) || (height_influence < 0.0f) || (height_influence > 1.0f)) {
        return fmt::format("height influence {} is not 0 .. 1", height_influence);
    }
    return {};
}

auto wetness_refusal(const Terrain_wetness& wetness) -> std::optional<std::string>
{
    if (!std::isfinite(wetness.roughness) || (wetness.roughness < 0.0f) || (wetness.roughness > 1.0f)) {
        return fmt::format("wet roughness {} is not 0 .. 1", wetness.roughness);
    }
    if (!std::isfinite(wetness.darkening) || (wetness.darkening < 0.0f) || (wetness.darkening > 1.0f)) {
        return fmt::format("wet darkening {} is not 0 .. 1", wetness.darkening);
    }
    return {};
}

auto macro_variation_refusal(const Terrain_macro_variation& macro_variation) -> std::optional<std::string>
{
    const auto is_unit = [](const float value) -> bool { return std::isfinite(value) && (value >= 0.0f) && (value <= 1.0f); };
    for (const glm::vec3& color : {macro_variation.color_0, macro_variation.color_1}) {
        if (!is_unit(color.r) || !is_unit(color.g) || !is_unit(color.b)) {
            return fmt::format("macro color ({}, {}, {}) is not 0 .. 1 per channel", color.r, color.g, color.b);
        }
    }
    for (const float scale : {macro_variation.scale_0, macro_variation.scale_1}) {
        if (!std::isfinite(scale) || (scale < min_macro_scale) || (scale > max_macro_scale)) {
            return fmt::format("macro scale {} is not {} .. {} m", scale, min_macro_scale, max_macro_scale);
        }
    }
    if (!is_unit(macro_variation.strength)) {
        return fmt::format("macro strength {} is not 0 .. 1", macro_variation.strength);
    }
    if ((macro_variation.mode != erhe::primitive::Macro_variation_mode::off) && (macro_variation.mode != erhe::primitive::Macro_variation_mode::on)) {
        return "macro variation mode is not off or on";
    }
    return {};
}

auto height_map_refusal(const Terrain_height_map& height_map) -> std::optional<std::string>
{
    if (height_map.channel == erhe::primitive::Texture_channel::none) {
        return std::string{"the height channel is not one of r, g, b, a"};
    }
    if (!std::isfinite(height_map.rotation) || (std::abs(height_map.rotation) > 1.0e3f)) {
        return fmt::format("height map rotation {} is not a finite angle up to 1000 radians", height_map.rotation);
    }
    for (int i = 0; i < 2; ++i) {
        const float scale = height_map.scale[i];
        if (!std::isfinite(scale) || (std::abs(scale) < 1.0e-6f) || (std::abs(scale) > max_height_map_scale)) {
            return fmt::format("height map scale {} is not 1e-6 .. {} in magnitude", scale, max_height_map_scale);
        }
        const float offset = height_map.offset[i];
        if (!std::isfinite(offset) || (std::abs(offset) > max_height_map_offset)) {
            return fmt::format("height map offset {} is not within {}", offset, max_height_map_offset);
        }
    }
    return {};
}

auto get_height_channel_identifier(const erhe::primitive::Texture_channel channel) -> const char*
{
    switch (channel) {
        case erhe::primitive::Texture_channel::r: return "r";
        case erhe::primitive::Texture_channel::g: return "g";
        case erhe::primitive::Texture_channel::b: return "b";
        case erhe::primitive::Texture_channel::a: return "a";
        default:                                  return "none";
    }
}

auto parse_height_channel(const std::string_view identifier) -> std::optional<erhe::primitive::Texture_channel>
{
    for (const erhe::primitive::Texture_channel channel : {erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g, erhe::primitive::Texture_channel::b, erhe::primitive::Texture_channel::a}) {
        if (identifier == get_height_channel_identifier(channel)) {
            return channel;
        }
    }
    return {};
}

auto Terrain_surface_change::is_empty() const -> bool
{
    return
        !snow_height.has_value() && !checker_cells.has_value() && !collision_level.has_value() &&
        !height_blend.has_value() && !blend_width.has_value() && !height_influence.has_value() && !texture_source.has_value() &&
        !height_map.has_value() && !wet_roughness.has_value() && !wet_darkening.has_value() &&
        !macro_variation.has_value();
}

auto has_palette_entry(const Terrain_palette& palette) -> bool
{
    return std::any_of(palette.begin(), palette.end(), [](const std::shared_ptr<erhe::primitive::Material>& entry) { return entry != nullptr; });
}

auto surface_rule_refusal(const erhe::terrain::Surface_rule& rule) -> std::optional<std::string>
{
    if (!erhe::terrain::is_valid_surface_rule(rule)) {
        return fmt::format("a rule entry is not a palette entry 0 .. {}", erhe::terrain::surface_entry_count - 1);
    }
    return {};
}

auto palette_material_refusal(const Scene_root& scene_root, const erhe::primitive::Material& material) -> std::optional<std::string>
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    bool listed = false;
    if (library) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        listed = library->has_item(material);
    }
    if (!listed) {
        return fmt::format("material '{}' is not in the material library of scene '{}'", material.get_name(), scene_root.get_name());
    }
    return {};
}

auto Terrain_palette_change::is_empty() const -> bool
{
    return !rule.has_value() && std::none_of(entries.begin(), entries.end(), [](const std::optional<std::shared_ptr<erhe::primitive::Material>>& entry) { return entry.has_value(); });
}

auto c_str(const Terrain_operation operation) -> const char*
{
    switch (operation) {
        case Terrain_operation::raise:           return "raise";
        case Terrain_operation::lower:           return "lower";
        case Terrain_operation::smooth:          return "smooth";
        case Terrain_operation::flatten:         return "flatten";
        case Terrain_operation::paint:           return "paint";
        case Terrain_operation::spray:           return "spray";
        case Terrain_operation::unpaint:         return "unpaint";
        case Terrain_operation::smudge:          return "smudge";
        case Terrain_operation::material_smooth: return "material_smooth";
        case Terrain_operation::material_smudge: return "material_smudge";
        case Terrain_operation::mark_walkable:     return "mark_walkable";
        case Terrain_operation::mark_blocked:      return "mark_blocked";
        case Terrain_operation::clear_walkability: return "clear_walkability";
        case Terrain_operation::tint:              return "tint";
        case Terrain_operation::wet:               return "wet";
        case Terrain_operation::dry:               return "dry";
    }
    return "";
}

auto find_terrain_operation(const std::string_view name) -> std::optional<Terrain_operation>
{
    for (const Terrain_operation operation : {
        Terrain_operation::raise, Terrain_operation::lower, Terrain_operation::smooth, Terrain_operation::flatten,
        Terrain_operation::paint, Terrain_operation::spray, Terrain_operation::unpaint, Terrain_operation::smudge,
        Terrain_operation::material_smooth, Terrain_operation::material_smudge, Terrain_operation::mark_walkable,
        Terrain_operation::mark_blocked, Terrain_operation::clear_walkability, Terrain_operation::tint,
        Terrain_operation::wet, Terrain_operation::dry
    }) {
        if (name == c_str(operation)) {
            return operation;
        }
    }
    return {};
}

auto get_layer(const Terrain_operation operation) -> Terrain_layer
{
    switch (operation) {
        case Terrain_operation::paint:
        case Terrain_operation::spray:
        case Terrain_operation::unpaint:
        case Terrain_operation::material_smooth:
        case Terrain_operation::material_smudge: return Terrain_layer::surface;
        case Terrain_operation::mark_walkable:
        case Terrain_operation::mark_blocked:
        case Terrain_operation::clear_walkability: return Terrain_layer::walkability;
        case Terrain_operation::tint:
        case Terrain_operation::wet:
        case Terrain_operation::dry:               return Terrain_layer::color;
        default:                                 return Terrain_layer::heights;
    }
}

auto to_brush_operation(const Terrain_operation operation) -> erhe::terrain::Brush_operation
{
    switch (operation) {
        case Terrain_operation::raise:   return erhe::terrain::Brush_operation::raise;
        case Terrain_operation::lower:   return erhe::terrain::Brush_operation::lower;
        case Terrain_operation::smooth:  return erhe::terrain::Brush_operation::smooth;
        case Terrain_operation::flatten: return erhe::terrain::Brush_operation::flatten;
        case Terrain_operation::smudge:  return erhe::terrain::Brush_operation::smudge;
        default: break;
    }
    ERHE_FATAL("%s is not a sculpt operation", c_str(operation));
}

auto to_surface_operation(const Terrain_operation operation) -> erhe::terrain::Surface_operation
{
    switch (operation) {
        case Terrain_operation::paint:           return erhe::terrain::Surface_operation::paint;
        case Terrain_operation::spray:           return erhe::terrain::Surface_operation::spray;
        case Terrain_operation::unpaint:         return erhe::terrain::Surface_operation::unpaint;
        case Terrain_operation::material_smooth: return erhe::terrain::Surface_operation::smooth;
        case Terrain_operation::material_smudge: return erhe::terrain::Surface_operation::smudge;
        default: break;
    }
    ERHE_FATAL("%s is not a surface operation", c_str(operation));
}

auto to_walkability_value(const Terrain_operation operation) -> erhe::terrain::Walkability
{
    switch (operation) {
        case Terrain_operation::mark_walkable:     return erhe::terrain::Walkability::walkable;
        case Terrain_operation::mark_blocked:      return erhe::terrain::Walkability::blocked;
        case Terrain_operation::clear_walkability: return erhe::terrain::Walkability::automatic;
        default: break;
    }
    ERHE_FATAL("%s is not a walkability operation", c_str(operation));
}

auto to_color_operation(const Terrain_operation operation) -> erhe::terrain::Color_operation
{
    switch (operation) {
        case Terrain_operation::tint: return erhe::terrain::Color_operation::tint;
        case Terrain_operation::wet:  return erhe::terrain::Color_operation::wet;
        case Terrain_operation::dry:  return erhe::terrain::Color_operation::dry;
        default: break;
    }
    ERHE_FATAL("%s is not a color layer operation", c_str(operation));
}

auto to_tint_bytes(const glm::vec3 color) -> glm::u8vec3
{
    const glm::vec3 clamped = glm::clamp(color, glm::vec3{0.0f}, glm::vec3{1.0f});
    return glm::u8vec3{glm::round(clamped * 255.0f)};
}

auto uses_palette_entry(const Terrain_operation operation) -> bool
{
    return (operation == Terrain_operation::paint) || (operation == Terrain_operation::spray);
}

auto uses_palette(const Terrain_operation operation) -> bool
{
    return (get_layer(operation) == Terrain_layer::surface) && (operation != Terrain_operation::unpaint);
}

auto uses_spray_strength(const Terrain_operation operation) -> bool
{
    return
        (operation == Terrain_operation::spray) ||
        (operation == Terrain_operation::material_smooth) ||
        (operation == Terrain_operation::material_smudge) ||
        (get_layer(operation) == Terrain_layer::color);
}

auto uses_falloff(const Terrain_operation operation) -> bool
{
    return get_layer(operation) != Terrain_layer::walkability;
}

auto is_smudge(const Terrain_operation operation) -> bool
{
    return (operation == Terrain_operation::smudge) || (operation == Terrain_operation::material_smudge);
}

auto get_surface_paint_problem(const Terrain& terrain, const Terrain_operation operation, const std::uint8_t entry) -> Surface_paint_problem
{
    if (!uses_palette(operation)) {
        return Surface_paint_problem::none;
    }
    const Terrain_palette& palette = terrain.get_palette();
    if (!has_palette_entry(palette)) {
        return Surface_paint_problem::no_palette;
    }
    if (!uses_palette_entry(operation)) {
        return Surface_paint_problem::none;
    }
    if ((entry >= palette.size()) || !palette[entry]) {
        return Surface_paint_problem::entry_empty;
    }
    return Surface_paint_problem::none;
}

auto get_max_brush_radius(const Terrain& terrain) -> float
{
    return std::min(max_brush_radius, erhe::terrain::get_max_dab_radius(terrain.get_data().get_sample_spacing()));
}

auto terrain_brush_refusal(const Terrain& terrain, const Terrain_brush_settings& settings) -> std::optional<std::string>
{
    const float max_radius = get_max_brush_radius(terrain);
    if (!std::isfinite(settings.radius) || (settings.radius < min_brush_radius) || (settings.radius > max_radius)) {
        return fmt::format("radius {} is outside {} .. {} m (the most on terrain '{}')", settings.radius, min_brush_radius, max_radius, terrain.get_name());
    }
    if (get_layer(settings.operation) == Terrain_layer::heights) {
        if (!std::isfinite(settings.strength) || (settings.strength < min_brush_strength) || (settings.strength > max_brush_strength)) {
            return fmt::format("strength {} is outside {} .. {}", settings.strength, min_brush_strength, max_brush_strength);
        }
    } else if (uses_spray_strength(settings.operation)) {
        if (!std::isfinite(settings.strength) || (settings.strength < min_spray_strength) || (settings.strength > max_spray_strength)) {
            return fmt::format("{} strength {} is outside {} .. {} per second", c_str(settings.operation), settings.strength, min_spray_strength, max_spray_strength);
        }
    }
    if (!std::isfinite(settings.falloff) || (settings.falloff < 0.0f) || (settings.falloff > 1.0f)) {
        return fmt::format("falloff {} is outside 0 .. 1", settings.falloff);
    }
    if (settings.entry >= erhe::terrain::surface_entry_count) {
        return fmt::format("palette entry {} is not 0 .. {}", settings.entry, erhe::terrain::surface_entry_count - 1);
    }
    switch (get_surface_paint_problem(terrain, settings.operation, settings.entry)) {
        case Surface_paint_problem::none:        break;
        case Surface_paint_problem::no_palette:  return fmt::format("terrain '{}' has an empty palette: set a palette entry in Properties first", terrain.get_name());
        case Surface_paint_problem::entry_empty: return fmt::format("palette entry {} of terrain '{}' holds no material", settings.entry, terrain.get_name());
    }
    return {};
}

auto brush_time_step_refusal(const float time_step) -> std::optional<std::string>
{
    if (!std::isfinite(time_step) || !(time_step > 0.0f) || (time_step > max_brush_time_step)) {
        return fmt::format("time_step {} is not in (0, {}] s", time_step, max_brush_time_step);
    }
    return {};
}

auto make_filled_terrain(const Terrain_create_settings& settings) -> std::shared_ptr<Terrain>
{
    ERHE_VERIFY(!terrain_create_refusal(settings).has_value());
    const std::shared_ptr<Terrain> terrain = make_terrain(settings.name, settings.sample_spacing, settings.region_size);
    for (int j = 0; j < settings.region_count.y; ++j) {
        for (int i = 0; i < settings.region_count.x; ++i) {
            terrain->add_region(settings.region_min + glm::ivec2{i, j}, settings.fill);
        }
    }
    // World pose: the insert keeps the world transform the item has before it.
    terrain->set_world_from_node(erhe::scene::Trs_transform{settings.position});
    return terrain;
}

} // namespace editor
