#include "level/kit_shape_library.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_home.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

namespace {


} // anonymous namespace

auto make_length_parameter(
    const char*             name,
    const char*             description,
    const float             default_value,
    const Kit_default_scale default_scale,
    const float             min_value,
    const float             max_value
) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name          = name;
    parameter.description   = description;
    parameter.type          = Kit_parameter_type::float_value;
    parameter.unit          = Kit_unit::meters;
    parameter.default_scale = default_scale;
    parameter.float_default = default_value;
    parameter.float_min     = min_value;
    parameter.float_max     = max_value;
    return parameter;
}

auto make_ratio_parameter(const char* name, const char* description, const float default_value) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name          = name;
    parameter.description   = description;
    parameter.type          = Kit_parameter_type::float_value;
    parameter.unit          = Kit_unit::ratio;
    parameter.default_scale = Kit_default_scale::meters;
    parameter.float_default = default_value;
    parameter.float_min     = 0.0f;
    parameter.float_max     = 1.0f;
    return parameter;
}

auto make_angle_parameter(const char* name, const char* description, const float default_degrees, const float min_degrees, const float max_degrees) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name          = name;
    parameter.description   = description;
    parameter.type          = Kit_parameter_type::float_value;
    parameter.unit          = Kit_unit::degrees;
    parameter.default_scale = Kit_default_scale::meters;
    parameter.float_default = default_degrees;
    parameter.float_min     = min_degrees;
    parameter.float_max     = max_degrees;
    return parameter;
}

auto make_count_parameter(const char* name, const char* description, const int default_value, const int min_value, const int max_value) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name        = name;
    parameter.description = description;
    parameter.type        = Kit_parameter_type::int_value;
    parameter.unit        = Kit_unit::count;
    parameter.int_default = default_value;
    parameter.int_min     = min_value;
    parameter.int_max     = max_value;
    return parameter;
}

auto make_seed_parameter() -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name        = "seed";
    parameter.description = "Random seed; equal seeds give equal meshes and equal derived values";
    parameter.type        = Kit_parameter_type::int_value;
    parameter.unit        = Kit_unit::none;
    parameter.int_default = 1;
    parameter.int_min     = 0;
    parameter.int_max     = kit_seed_max;
    return parameter;
}

auto make_detail_parameter() -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name          = c_kit_detail_parameter;
    parameter.description   = "Level of detail: the default is the shape's own, lower values fewer triangles, higher more";
    parameter.type          = Kit_parameter_type::float_value;
    parameter.unit          = Kit_unit::ratio;
    parameter.default_scale = Kit_default_scale::meters;
    parameter.float_default = c_kit_detail_default;
    parameter.float_min     = c_kit_detail_min;
    parameter.float_max     = 1.0f;
    parameter.text_presence = Kit_text_presence::unless_default;
    return parameter;
}

auto make_enum_parameter(const char* name, const char* description, std::vector<std::string> value_names, const int default_index) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name        = name;
    parameter.description = description;
    parameter.type        = Kit_parameter_type::enum_value;
    parameter.unit        = Kit_unit::none;
    parameter.int_default = default_index;
    parameter.int_min     = 0;
    parameter.int_max     = static_cast<int>(value_names.size()) - 1;
    parameter.enum_values = std::move(value_names);
    return parameter;
}

auto make_shading_parameter(const Kit_shading default_shading) -> Kit_parameter
{
    Kit_parameter parameter = make_enum_parameter(
        c_kit_shading_parameter, "Normals: flat faces, or smooth with the shape's hard edges",
        {c_str(Kit_shading::faceted), c_str(Kit_shading::smooth)}, static_cast<int>(default_shading)
    );
    parameter.text_presence = Kit_text_presence::unless_default; // pieces saved before it read as the default
    return parameter;
}

auto all_sides() -> std::vector<Kit_side>
{
    return {Kit_side::x_neg, Kit_side::x_pos, Kit_side::y_neg, Kit_side::y_pos, Kit_side::z_neg, Kit_side::z_pos};
}

auto derive_float(Kit_parameter parameter, const float min_value, const float max_value, const float step) -> Kit_parameter
{
    parameter.derive            = Kit_derive::derivable;
    parameter.derive_float_min  = min_value;
    parameter.derive_float_max  = max_value;
    parameter.derive_float_step = step;
    return parameter;
}

auto derive_int(Kit_parameter parameter, const int min_value, const int max_value) -> Kit_parameter
{
    parameter.derive         = Kit_derive::derivable;
    parameter.derive_int_min = min_value;
    parameter.derive_int_max = max_value;
    return parameter;
}

auto derive_enum(Kit_parameter parameter) -> Kit_parameter
{
    parameter.derive         = Kit_derive::derivable;
    parameter.derive_int_min = 0;
    parameter.derive_int_max = static_cast<int>(parameter.enum_values.size()) - 1;
    return parameter;
}

auto from_seed_by_default(Kit_parameter parameter) -> Kit_parameter
{
    parameter.default_source = Kit_value_source::seed;
    return parameter;
}

void finish_kit_shape_definition(Kit_shape_definition& shape)
{
    ERHE_VERIFY(!shape.find_parameter(c_kit_shading_parameter).has_value());
    ERHE_VERIFY(!shape.find_parameter(c_kit_detail_parameter).has_value());
    ERHE_VERIFY(shape.normal_style != Kit_normal_style::faceted);
    ERHE_VERIFY(!shape.wind.has_value() || is_valid_kit_wind(shape.wind.value()));
    ERHE_VERIFY(!shape.foliage_radius.has_value() || (std::isfinite(shape.foliage_radius.value()) && (shape.foliage_radius.value() > 0.0f)));
    shape.parameters.push_back(make_shading_parameter(shape.default_shading));
    shape.parameters.push_back(make_detail_parameter());
    if (shape.detail_counts.empty()) {
        return;
    }
    // The generator builds from the counts the detail scales, and every callback describing its mesh takes the same values.
    shape.detail_response = Kit_detail_response::scaled;
    shape.generator = [f = std::move(shape.generator)](const Kit_parameter_values& values, GEO::Mesh& mesh) {
        f(get_kit_detail_values(values), mesh);
    };
    if (shape.check_walkability) {
        shape.check_walkability = [f = std::move(shape.check_walkability)](const Kit_parameter_values& values, const Kit_agent& agent) {
            return f(get_kit_detail_values(values), agent);
        };
    }
    if (shape.get_seam_sides) {
        shape.get_seam_sides = [f = std::move(shape.get_seam_sides)](const Kit_parameter_values& values) {
            return f(get_kit_detail_values(values));
        };
    }
    if (shape.get_connectors) {
        shape.get_connectors = [f = std::move(shape.get_connectors)](const Kit_parameter_values& values, std::vector<Kit_connector>& out_connectors) {
            f(get_kit_detail_values(values), out_connectors);
        };
    }
    if (shape.get_light_frames) {
        shape.get_light_frames = [f = std::move(shape.get_light_frames)](const Kit_parameter_values& values, std::vector<Kit_light_frame>& out_frames) {
            f(get_kit_detail_values(values), out_frames);
        };
    }
    if (shape.get_collision) {
        shape.get_collision = [f = std::move(shape.get_collision)](const Kit_parameter_values& values) {
            return f(get_kit_detail_values(values));
        };
    }
}

Kit_shape_library::Kit_shape_library()
{
    m_kits = {
        Kit_definition{.name = "basic",        .display_name = "Basic",        .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "architecture", .display_name = "Architecture", .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "nature",       .display_name = "Nature",       .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "prop",         .display_name = "Props",        .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "ruin",         .display_name = "Ruins",        .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "traversal",    .display_name = "Traversal",    .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "harbour",      .display_name = "Harbour",      .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "light",        .display_name = "Lights",       .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "industrial",   .display_name = "Industrial",   .triangle_ceiling = c_kit_triangle_ceiling},
        Kit_definition{.name = "machine",      .display_name = "Machine Elements", .triangle_ceiling = c_kit_triangle_ceiling}
    };
    m_code_kit_count = m_kits.size();
    std::vector<Kit_shape_definition> shapes;
    add_basic_shapes           (shapes);
    add_architecture_shapes    (shapes);
    add_nature_shapes          (shapes);
    add_build_13_16_shapes     (shapes);
    add_build_17_20_shapes     (shapes);
    add_build_21_24_shapes     (shapes);
    add_extra_01_08_shapes     (shapes);
    add_extra_09_16_shapes     (shapes);
    add_extra_17_24_shapes     (shapes);
    add_extra_25_32_shapes     (shapes);
    add_extra_33_36_shapes     (shapes);
    add_machine_01_08_shapes   (shapes);
    add_machine_09_18_shapes   (shapes);
    for (Kit_shape_definition& shape : shapes) {
        finish_kit_shape_definition(shape);
        ERHE_VERIFY(find(shape.id) == nullptr); // every id names one shape
        m_shapes.push_back(m_definitions.emplace_back(std::make_unique<Kit_shape_definition>(std::move(shape))).get());
    }
    collect_foliage_shapes();
    // Base colors are linear.
    m_palette = {
        Kit_palette_material{.name = "Kit Stone",          .base_color = glm::vec3{0.50f, 0.50f, 0.47f}, .roughness = 0.85f},
        Kit_palette_material{.name = "Kit Floor",          .base_color = glm::vec3{0.42f, 0.34f, 0.26f}, .roughness = 0.75f},
        Kit_palette_material{.name = "Kit Plaster",        .base_color = glm::vec3{0.78f, 0.72f, 0.60f}, .roughness = 0.90f},
        Kit_palette_material{.name = "Kit Trim",           .base_color = glm::vec3{0.60f, 0.56f, 0.50f}, .roughness = 0.80f},
        Kit_palette_material{.name = "Kit Wood",           .base_color = glm::vec3{0.45f, 0.29f, 0.15f}, .roughness = 0.70f},
        Kit_palette_material{.name = "Kit Dark Wood",      .base_color = glm::vec3{0.16f, 0.09f, 0.05f}, .roughness = 0.70f},
        Kit_palette_material{.name = "Kit Vermilion",      .base_color = glm::vec3{0.72f, 0.07f, 0.03f}, .roughness = 0.55f},
        Kit_palette_material{.name = "Kit Rock",           .base_color = glm::vec3{0.36f, 0.35f, 0.34f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Earth",          .base_color = glm::vec3{0.36f, 0.24f, 0.14f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Grass",          .base_color = glm::vec3{0.22f, 0.42f, 0.12f}, .roughness = 0.90f},
        Kit_palette_material{.name = "Kit Foliage",        .base_color = glm::vec3{0.10f, 0.32f, 0.08f}, .roughness = 0.85f},
        Kit_palette_material{.name = "Kit Autumn Foliage", .base_color = glm::vec3{0.48f, 0.22f, 0.05f}, .roughness = 0.85f},
        Kit_palette_material{.name = "Kit Bark",           .base_color = glm::vec3{0.22f, 0.15f, 0.09f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Dark Rock",      .base_color = glm::vec3{0.13f, 0.12f, 0.11f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Sand",           .base_color = glm::vec3{0.76f, 0.62f, 0.40f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Shell",          .base_color = glm::vec3{0.85f, 0.78f, 0.70f}, .roughness = 0.60f},
        Kit_palette_material{.name = "Kit Roof Tile",      .base_color = glm::vec3{0.52f, 0.20f, 0.12f}, .roughness = 0.80f},
        Kit_palette_material{.name = "Kit Water",          .base_color = glm::vec3{0.04f, 0.18f, 0.30f}, .roughness = 0.10f},
        Kit_palette_material{.name = "Kit Shallow Water",  .base_color = glm::vec3{0.10f, 0.40f, 0.42f}, .roughness = 0.10f},
        Kit_palette_material{.name = "Kit Straw",          .base_color = glm::vec3{0.66f, 0.55f, 0.30f}, .roughness = 0.90f},
        Kit_palette_material{.name = "Kit Bamboo",         .base_color = glm::vec3{0.30f, 0.42f, 0.10f}, .roughness = 0.55f},
        Kit_palette_material{.name = "Kit Golden Bamboo",  .base_color = glm::vec3{0.68f, 0.52f, 0.16f}, .roughness = 0.55f},
        Kit_palette_material{.name = "Kit Pale Wood",      .base_color = glm::vec3{0.62f, 0.47f, 0.28f}, .roughness = 0.80f},
        Kit_palette_material{.name = "Kit Coral",          .base_color = glm::vec3{0.80f, 0.30f, 0.18f}, .roughness = 0.70f},
        Kit_palette_material{.name = "Kit Glow",           .base_color = glm::vec3{1.00f, 0.72f, 0.36f}, .roughness = 0.40f, .emissive = glm::vec3{2.20f, 1.20f, 0.35f}},
        Kit_palette_material{.name = "Kit Metal",          .base_color = glm::vec3{0.22f, 0.23f, 0.25f}, .roughness = 0.50f, .metallic = 0.6f},
        Kit_palette_material{.name = "Kit Rust",           .base_color = glm::vec3{0.32f, 0.13f, 0.06f}, .roughness = 0.85f, .metallic = 0.4f},
        Kit_palette_material{.name = "Kit Cloth",          .base_color = glm::vec3{0.70f, 0.64f, 0.52f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Red Cloth",      .base_color = glm::vec3{0.55f, 0.07f, 0.06f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Blue Cloth",     .base_color = glm::vec3{0.08f, 0.17f, 0.42f}, .roughness = 0.95f},
        Kit_palette_material{.name = "Kit Clay",           .base_color = glm::vec3{0.58f, 0.27f, 0.15f}, .roughness = 0.80f},
        Kit_palette_material{.name = "Kit Ember",          .base_color = glm::vec3{0.60f, 0.18f, 0.05f}, .roughness = 0.60f, .emissive = glm::vec3{1.60f, 0.45f, 0.08f}},
        Kit_palette_material{.name = "Kit Steel",          .base_color = glm::vec3{0.70f, 0.72f, 0.75f}, .roughness = 0.35f, .metallic = 0.6f},
        Kit_palette_material{.name = "Kit Brass",          .base_color = glm::vec3{0.78f, 0.58f, 0.22f}, .roughness = 0.35f, .metallic = 0.6f},
        // Leaves (doc/erhe/leaf_material.md): a base color of the opaque counterpart / (1 - transmission), so
        // they reflect as much as it does; thicknesses over the shapes' thickest leaf (palm fronds and
        // banana blades about 5 cm, grass blades about 3.6 cm).
        Kit_palette_material{.name = "Kit Leaf",           .base_color = glm::vec3{0.17f, 0.53f, 0.13f}, .roughness = 0.60f, .transmission = 0.40f, .transmission_color = glm::vec3{0.45f, 0.75f, 0.12f}, .thickness = 0.06f},
        Kit_palette_material{.name = "Kit Young Leaf",     .base_color = glm::vec3{0.40f, 0.70f, 0.18f}, .roughness = 0.55f, .transmission = 0.45f, .transmission_color = glm::vec3{0.60f, 0.85f, 0.20f}, .thickness = 0.06f},
        Kit_palette_material{.name = "Kit Autumn Leaf",    .base_color = glm::vec3{0.80f, 0.37f, 0.08f}, .roughness = 0.70f, .transmission = 0.40f, .transmission_color = glm::vec3{0.95f, 0.55f, 0.12f}, .thickness = 0.06f},
        Kit_palette_material{.name = "Kit Grass Blade",    .base_color = glm::vec3{0.34f, 0.65f, 0.18f}, .roughness = 0.70f, .transmission = 0.35f, .transmission_color = glm::vec3{0.55f, 0.80f, 0.18f}, .thickness = 0.04f}
    };
    // One default per slot name and a few alternatives (R2.9).
    m_slot_palettes = {
        Kit_slot_palette{.slot = "stone",   .default_material = "Kit Stone",   .alternatives = {"Kit Rock", "Kit Plaster", "Kit Wood", "Kit Shell", "Kit Clay"}},
        Kit_slot_palette{.slot = "floor",   .default_material = "Kit Floor",   .alternatives = {"Kit Wood", "Kit Stone", "Kit Earth"}},
        Kit_slot_palette{.slot = "wall",    .default_material = "Kit Plaster", .alternatives = {"Kit Stone", "Kit Wood", "Kit Trim"}},
        Kit_slot_palette{.slot = "trim",    .default_material = "Kit Trim",    .alternatives = {"Kit Wood", "Kit Stone", "Kit Plaster"}},
        Kit_slot_palette{.slot = "rock",    .default_material = "Kit Rock",    .alternatives = {"Kit Stone", "Kit Earth"}},
        Kit_slot_palette{.slot = "earth",   .default_material = "Kit Earth",   .alternatives = {"Kit Grass", "Kit Rock", "Kit Stone", "Kit Sand"}},
        Kit_slot_palette{.slot = "grass",   .default_material = "Kit Grass",   .alternatives = {"Kit Earth", "Kit Foliage"}},
        Kit_slot_palette{.slot = "foliage", .default_material = "Kit Foliage", .alternatives = {"Kit Autumn Foliage", "Kit Grass"}},
        // Thin leaves and blades (the leaf BxDF); "foliage" stays the closed clumps of trees and bushes.
        Kit_slot_palette{.slot = "leaf",       .default_material = "Kit Leaf",        .alternatives = {"Kit Young Leaf", "Kit Autumn Leaf", "Kit Foliage"}},
        Kit_slot_palette{.slot = "young_leaf", .default_material = "Kit Young Leaf",  .alternatives = {"Kit Leaf", "Kit Autumn Leaf", "Kit Grass"}},
        Kit_slot_palette{.slot = "blade",      .default_material = "Kit Grass Blade", .alternatives = {"Kit Leaf", "Kit Autumn Leaf", "Kit Grass", "Kit Straw"}},
        Kit_slot_palette{.slot = "bark",    .default_material = "Kit Bark",    .alternatives = {"Kit Wood", "Kit Rock"}},
        Kit_slot_palette{.slot = "cliff",   .default_material = "Kit Dark Rock", .alternatives = {"Kit Rock", "Kit Stone", "Kit Sand"}},
        Kit_slot_palette{.slot = "sand",    .default_material = "Kit Sand",    .alternatives = {"Kit Earth", "Kit Rock"}},
        Kit_slot_palette{.slot = "roof",    .default_material = "Kit Roof Tile", .alternatives = {"Kit Wood", "Kit Stone"}},
        Kit_slot_palette{.slot = "water",   .default_material = "Kit Water",   .alternatives = {"Kit Shallow Water"}},
        Kit_slot_palette{.slot = "wood",    .default_material = "Kit Wood",    .alternatives = {"Kit Vermilion", "Kit Dark Wood", "Kit Bark"}},
        Kit_slot_palette{.slot = "shoot",   .default_material = "Kit Grass",   .alternatives = {"Kit Foliage", "Kit Autumn Foliage"}},
        Kit_slot_palette{.slot = "plume",   .default_material = "Kit Straw",   .alternatives = {"Kit Shell", "Kit Bark", "Kit Autumn Foliage"}},
        Kit_slot_palette{.slot = "cane",    .default_material = "Kit Bamboo",  .alternatives = {"Kit Golden Bamboo", "Kit Straw", "Kit Dark Wood"}},
        Kit_slot_palette{.slot = "sapwood",   .default_material = "Kit Pale Wood", .alternatives = {"Kit Wood", "Kit Straw", "Kit Shell"}},
        Kit_slot_palette{.slot = "heartwood", .default_material = "Kit Wood",      .alternatives = {"Kit Dark Wood", "Kit Bark", "Kit Pale Wood"}},
        Kit_slot_palette{.slot = "shell",     .default_material = "Kit Shell",     .alternatives = {"Kit Sand", "Kit Stone", "Kit Coral"}},
        Kit_slot_palette{.slot = "coral",     .default_material = "Kit Coral",     .alternatives = {"Kit Shell", "Kit Vermilion", "Kit Sand"}},
        Kit_slot_palette{.slot = "glow",      .default_material = "Kit Glow",      .alternatives = {"Kit Ember"}},
        Kit_slot_palette{.slot = "metal",     .default_material = "Kit Metal",     .alternatives = {"Kit Rust", "Kit Dark Wood", "Kit Stone", "Kit Steel", "Kit Brass"}},
        Kit_slot_palette{.slot = "cloth",     .default_material = "Kit Cloth",     .alternatives = {"Kit Red Cloth", "Kit Blue Cloth", "Kit Straw"}},
        Kit_slot_palette{.slot = "steel",     .default_material = "Kit Steel",     .alternatives = {"Kit Brass", "Kit Metal", "Kit Rust"}}
    };
}

auto Kit_shape_library::get_kits() const -> const std::vector<Kit_definition>&
{
    return m_kits;
}

auto Kit_shape_library::get_shapes() const -> Kit_shape_range
{
    return Kit_shape_range{std::span<const Kit_shape_definition* const>{m_shapes}, Kit_shape_dereference{}};
}

void Kit_shape_library::collect_foliage_shapes()
{
    m_foliage_shapes.clear();
    for (const Kit_shape_definition* const shape : m_shapes) {
        if (shape->foliage_radius.has_value()) {
            m_foliage_shapes.push_back(shape);
        }
    }
}

void Kit_shape_library::collect_kits()
{
    std::set<std::string> names;
    for (const Kit_shape_definition* const shape : m_shapes) {
        if (std::ranges::none_of(std::span{m_kits}.first(m_code_kit_count), [shape](const Kit_definition& kit) { return kit.name == shape->kit; })) {
            names.insert(shape->kit);
        }
    }
    m_kits.resize(m_code_kit_count);
    for (const std::string& name : names) {
        m_kits.push_back(Kit_definition{.name = name, .display_name = make_kit_display_name(name), .triangle_ceiling = c_kit_triangle_ceiling});
    }
}

void Kit_shape_library::on_table_changed()
{
    collect_foliage_shapes();
    collect_kits();
}

void Kit_shape_library::add_graph_shape(Kit_graph_shape&& graph_shape)
{
    const std::shared_ptr<Kit_shape_instances_holder> instances = graph_shape.instances;
    put_graph_shape(*store_graph_shape(std::move(graph_shape)), instances);
}

auto Kit_shape_library::store_graph_shape(Kit_graph_shape&& graph_shape) -> const Kit_shape_definition*
{
    ERHE_VERIFY(!graph_shape.definition.file.empty());
    return m_definitions.emplace_back(std::make_unique<Kit_shape_definition>(std::move(graph_shape.definition))).get();
}

void Kit_shape_library::set_triangle_budget(const Kit_shape_definition& shape, const unsigned int triangle_budget)
{
    const auto definition = std::ranges::find(m_definitions, &shape, [](const std::unique_ptr<Kit_shape_definition>& i) -> const Kit_shape_definition* { return i.get(); });
    ERHE_VERIFY(definition != m_definitions.end());
    (*definition)->triangle_budget = triangle_budget;
}

void Kit_shape_library::put_graph_shape(const Kit_shape_definition& shape, const std::shared_ptr<Kit_shape_instances_holder>& instances)
{
    const std::vector<const Kit_shape_definition*>::iterator place = std::ranges::find(m_shapes, shape.id, &Kit_shape_definition::id);
    if (place != m_shapes.end()) {
        *place = &shape;
    } else {
        m_shapes.push_back(&shape);
    }
    std::erase_if(m_failed_shapes, [&shape](const Kit_failed_shape& failed) { return failed.id == shape.id; });
    m_instances.insert_or_assign(shape.id, instances);
    on_table_changed();
}

auto Kit_shape_library::find_instances(const std::string_view id) const -> std::shared_ptr<Kit_shape_instances_holder>
{
    const auto i = m_instances.find(id);
    return (i != m_instances.end()) ? i->second : std::shared_ptr<Kit_shape_instances_holder>{};
}

void Kit_shape_library::remove_shape(const std::string_view id)
{
    std::erase_if(m_shapes,        [id](const Kit_shape_definition* const shape) { return shape->id == id; });
    std::erase_if(m_failed_shapes, [id](const Kit_failed_shape& failed) { return failed.id == id; });
    if (const auto i = m_instances.find(id); i != m_instances.end()) {
        m_instances.erase(i);
    }
    on_table_changed();
}

void Kit_shape_library::add_failed_shape(Kit_failed_shape&& failed)
{
    remove_shape(failed.id);
    m_failed_shapes.push_back(std::move(failed));
}

void Kit_shape_library::add_refused_file(Kit_failed_shape&& refused)
{
    m_refused_files.push_back(std::move(refused));
}

auto Kit_shape_library::get_refused_files() const -> const std::vector<Kit_failed_shape>&
{
    return m_refused_files;
}

auto Kit_shape_library::get_failed_shapes() const -> const std::vector<Kit_failed_shape>&
{
    return m_failed_shapes;
}

auto Kit_shape_library::find_failed_shape(const std::string_view id) const -> const Kit_failed_shape*
{
    const std::vector<Kit_failed_shape>::const_iterator i = std::ranges::find(m_failed_shapes, id, &Kit_failed_shape::id);
    return (i != m_failed_shapes.end()) ? &*i : nullptr;
}

auto Kit_shape_library::get_reference_shape(const std::string_view id) const -> const Kit_shape_definition*
{
    for (const std::unique_ptr<Kit_shape_definition>& definition : m_definitions) {
        if ((definition->id == id) && definition->file.empty()) {
            return (find(id) != definition.get()) ? definition.get() : nullptr;
        }
    }
    return nullptr;
}

auto Kit_shape_library::explain_missing_shape(const std::string_view id) const -> std::string
{
    const Kit_failed_shape* const failed = find_failed_shape(id);
    return (failed != nullptr)
        ? fmt::format("the file of the shape '{}' gives no shape: {}", id, failed->failure)
        : fmt::format("the kits have no shape '{}'", id);
}

auto Kit_shape_library::get_foliage_shapes() const -> const std::vector<const Kit_shape_definition*>&
{
    return m_foliage_shapes;
}

auto Kit_shape_library::find(const std::string_view id) const -> const Kit_shape_definition*
{
    for (const Kit_shape_definition* const shape : m_shapes) {
        if (shape->id == id) {
            return shape;
        }
    }
    return nullptr;
}

auto read_kit_piece_record(
    const Kit_shape_library& library,
    const std::string_view   shape_id,
    const std::string_view   parameters,
    Kit_parameter_values&    out_values
) -> std::string
{
    const Kit_shape_definition* const shape = library.find(shape_id);
    if (shape == nullptr) {
        return library.explain_missing_shape(shape_id);
    }
    return read_kit_parameters_text(*shape, parameters, out_values);
}

auto read_kit_parameters_text(const Kit_shape_definition& shape, const std::string_view parameters, Kit_parameter_values& out_values) -> std::string
{
    out_values = Kit_parameter_values{shape};
    const std::string parse_error = parse_canonical_text(shape, parameters, out_values);
    if (!parse_error.empty()) {
        return fmt::format("the parameters do not read: {}", parse_error);
    }
    return out_values.validate();
}

auto Kit_shape_library::find_kit(const std::string_view name) const -> const Kit_definition*
{
    for (const Kit_definition& kit : m_kits) {
        if (kit.name == name) {
            return &kit;
        }
    }
    return nullptr;
}

auto Kit_shape_library::get_triangle_ceiling(const Kit_parameter_values& values) const -> unsigned int
{
    const Kit_shape_definition* const shape = values.get_shape();
    if (shape == nullptr) {
        return 0;
    }
    const Kit_definition* const kit = find_kit(shape->kit); // null: a definition not in the table is alone in it
    // The ceiling holds at the default detail; a higher detail asks for its share more.
    const float scale = shape->get_ceiling_scale ? std::max(shape->get_ceiling_scale(values), 1.0f) : 1.0f;
    return static_cast<unsigned int>(static_cast<float>((kit != nullptr) ? kit->triangle_ceiling : c_kit_triangle_ceiling) * scale * std::max(get_kit_detail_factor(values), 1.0f));
}

auto Kit_shape_library::get_palette() const -> const std::vector<Kit_palette_material>&
{
    return m_palette;
}

auto Kit_shape_library::find_palette_material(const std::string_view name) const -> const Kit_palette_material*
{
    for (const Kit_palette_material& material : m_palette) {
        if (material.name == name) {
            return &material;
        }
    }
    return nullptr;
}

auto Kit_shape_library::get_slot_palettes() const -> const std::vector<Kit_slot_palette>&
{
    return m_slot_palettes;
}

auto Kit_shape_library::find_slot_palette(const std::string_view slot) const -> const Kit_slot_palette*
{
    for (const Kit_slot_palette& palette : m_slot_palettes) {
        if (palette.slot == slot) {
            return &palette;
        }
    }
    return nullptr;
}

auto Kit_shape_library::find_slot_default(const std::string_view slot) const -> const Kit_palette_material*
{
    const Kit_slot_palette* const palette = find_slot_palette(slot);
    return (palette != nullptr) ? find_palette_material(palette->default_material) : nullptr;
}

} // namespace editor
