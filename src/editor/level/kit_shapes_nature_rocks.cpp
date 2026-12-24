#include "level/kit_blocks.hpp"
#include "level/kit_check_text.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_lattice.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_rock_shaft.hpp"
#include "level/kit_shapes.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string_view>
#include <vector>

namespace editor {

namespace {

// The rock spire's topology follows from its integer values and integer draws alone; random floats only move vertices.

constexpr uint32_t spire_rock_slot   = 0;
constexpr uint32_t spire_turf_slot   = 1; // ledge tops and a flat top
constexpr int      spire_strata_max  = 16;
constexpr int      spire_block_sides = 5;

enum class Spire_kind : unsigned int {
    pinnacle = 0,
    stack,
    hoodoo,
    mesa
};

[[nodiscard]] auto get_spire_kind(const std::string_view form) -> Spire_kind
{
    if (form == "stack") {
        return Spire_kind::stack;
    }
    if (form == "hoodoo") {
        return Spire_kind::hoodoo;
    }
    if (form == "mesa") {
        return Spire_kind::mesa;
    }
    return Spire_kind::pinnacle;
}

// A row of the foot or of a cap rock: its height (share of the height), its radius and the share a notch cuts on its side.
class Spire_fixed_row
{
public:
    float t;
    float scale;
    float cut;
};

// Foot rows are shares of the base radius, the last one the shaft's; cap rows are shares of the shaft's top radius.
constexpr std::array<Spire_fixed_row, 2> spire_pinnacle_foot{{{0.00f, 1.00f, 0.0f}, {0.08f, 0.80f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 4> spire_stack_foot   {{{0.00f, 1.00f, 0.0f}, {0.04f, 0.92f, 0.0f}, {0.11f, 0.84f, 0.24f}, {0.22f, 0.90f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 2> spire_hoodoo_foot  {{{0.00f, 1.00f, 0.0f}, {0.08f, 0.76f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 3> spire_mesa_foot    {{{0.00f, 1.00f, 0.0f}, {0.10f, 0.86f, 0.0f}, {0.22f, 0.74f, 0.0f}}};
constexpr std::array<Spire_fixed_row, 3> spire_hoodoo_cap   {{{0.835f, 1.55f, 0.0f}, {0.915f, 1.80f, 0.0f}, {0.975f, 1.30f, 0.0f}}};

enum class Spire_top : unsigned int {
    point = 0,
    flat
};

class Spire_form
{
public:
    std::span<const Spire_fixed_row> foot;
    std::span<const Spire_fixed_row> cap;
    float     strata_end;  // share of the height where the strata end
    int       ledges;
    float     ledge_depth; // share of the radius a ledge sets the face back
    Spire_top top;
    float     top_shift;   // share of the columns' vertical shift the top row takes
    uint32_t  top_slot;
    uint32_t  block_min;   // fallen blocks at the foot: block_min + [0, block_range)
    uint32_t  block_range;
};

[[nodiscard]] auto get_spire_form(const Spire_kind kind) -> Spire_form
{
    switch (kind) {
        case Spire_kind::stack:  return Spire_form{spire_stack_foot,    {},               1.00f, 2, 0.16f, Spire_top::flat,  0.5f, spire_turf_slot, 1, 2};
        case Spire_kind::hoodoo: return Spire_form{spire_hoodoo_foot,   spire_hoodoo_cap, 0.80f, 2, 0.12f, Spire_top::flat,  1.0f, spire_rock_slot, 2, 2};
        case Spire_kind::mesa:   return Spire_form{spire_mesa_foot,     {},               1.00f, 2, 0.14f, Spire_top::flat,  0.0f, spire_turf_slot, 3, 3};
        case Spire_kind::pinnacle:
        default:                 return Spire_form{spire_pinnacle_foot, {},               1.00f, 3, 0.22f, Spire_top::point, 1.0f, spire_rock_slot, 2, 3};
    }
}

// The shaft's radius along the strata, x from 0 at the foot's top to 1, as a share of the shaft's radius at x = 0.
[[nodiscard]] auto spire_profile(const Spire_kind kind, const float x, const float taper) -> float
{
    switch (kind) {
        case Spire_kind::stack: {
            return 1.0f - (0.35f * taper * x) + (0.05f * std::sin(std::numbers::pi_v<float> * x));
        }
        case Spire_kind::hoodoo: {
            // A column narrowing to a neck under its cap rock.
            const float column = 1.0f - ((0.36f + (0.2f * taper)) * x);
            const float neck   = std::max(0.0f, (x - 0.7f) / 0.3f);
            return column * (1.0f - (0.28f * neck * neck));
        }
        case Spire_kind::mesa: {
            return 1.0f - (0.12f * taper * x);
        }
        case Spire_kind::pinnacle:
        default: {
            const float top = 0.24f + (0.3f * (1.0f - taper));
            return 1.0f + ((top - 1.0f) * std::pow(x, 0.9f));
        }
    }
}

// A fallen block on the ground about the center: a five-sided stump with an uneven top.
void add_spire_block(Kit_mesh_builder& builder, Kit_random& random, const glm::vec3& center, const float size)
{
    const float     phase   = random.next_range(0.0f, kit_two_pi);
    const float     shift_x = draw_kit_signed(random);
    const float     shift_z = draw_kit_signed(random);
    const glm::vec3 shift   = (0.15f * size) * glm::vec3{shift_x, 0.0f, shift_z};
    std::array<glm::vec3, 2 * spire_block_sides> points{};
    for (int r = 0; r < 2; ++r) {
        for (int i = 0; i < spire_block_sides; ++i) {
            const float angle_draw  = draw_kit_signed(random);
            const float radius_draw = draw_kit_signed(random);
            const float height_draw = random.next_range(0.45f, 0.85f);
            const float angle       = phase + (kit_two_pi * (static_cast<float>(i) + (0.25f * angle_draw)) / static_cast<float>(spire_block_sides));
            const float radius      = size * ((r == 0) ? 0.6f : 0.42f) * (1.0f + (0.2f * radius_draw));
            const glm::vec3 point   = center + glm::vec3{radius * std::cos(angle), 0.0f, -radius * std::sin(angle)};
            points[static_cast<std::size_t>((r * spire_block_sides) + i)] = (r == 0) ? point : (point + shift + glm::vec3{0.0f, size * height_draw, 0.0f});
        }
    }
    // Each column at its widest cell and the band at its longest.
    std::vector<float> point_s;
    std::vector<float> ring_t;
    const float around_length = get_kit_widest_cell_s(points, spire_block_sides, Kit_loft_wrap::closed, point_s);
    get_kit_longest_cell_t(points, spire_block_sides, ring_t);
    add_loft(builder, Kit_loft{
        .points        = points,
        .point_count   = spire_block_sides,
        .first_end     = Kit_loft_end::fan,
        .last_end      = Kit_loft_end::fan,
        .first_point   = center,
        .last_point    = center + shift + glm::vec3{0.0f, 0.92f * size, 0.0f},
        .cell          = Kit_loft_cell::diagonal_a,
        .around_length = around_length,
        .point_s       = point_s,
        .ring_t        = ring_t,
        .seam_point    = get_kit_loft_texture_seam_point(points, spire_block_sides)
    });
}

void generate_rock_spire(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const Spire_kind    kind      = get_spire_kind(values.get_enum("form"));
    const Spire_form form      = get_spire_form(kind);
    const float         height    = values.get_float("height");
    const float         radius    = values.get_float("radius");
    const float         taper     = values.get_float("taper");
    const float         lean      = std::tan(glm::radians(values.get_float("lean")));
    const float         roughness = values.get_float("roughness");
    const int           strata    = std::clamp(values.get_int("strata"), 2, spire_strata_max);
    const uint32_t      segments  = static_cast<uint32_t>(values.get_int("segments"));

    Kit_random random{values.get_seed(), "rock spire v2"};       // moves vertices
    Kit_random cells {values.get_seed(), "rock spire v2 cells"}; // decides the topology: integer draws only
    Kit_random ledge_draws{values.get_seed(), "rock spire ledges"};  // the ledges' windows, drawn alike at every column count

    // The rows: the foot, the strata of uneven thickness with a ledge's shelf row after some, the cap rock.
    std::vector<Kit_rock_shaft_row> rows;
    for (const Spire_fixed_row& row : form.foot) {
        rows.push_back(Kit_rock_shaft_row{.t = row.t, .scale = row.scale, .cut = row.cut, .stratum = 0});
    }
    const float foot_t = form.foot.back().t;
    const float shaft  = form.foot.back().scale;
    std::array<float, spire_strata_max + 1> along{};
    float weight_sum = 0.0f;
    for (int k = 1; k <= strata; ++k) {
        const float draw = draw_kit_signed(random);
        weight_sum += 1.0f + (0.45f * roughness * draw);
        along[static_cast<std::size_t>(k)] = weight_sum;
    }
    for (int k = 1; k <= strata; ++k) {
        along[static_cast<std::size_t>(k)] /= weight_sum;
    }
    int next_ledge = 0;
    for (int k = 1; k <= strata; ++k) {
        const float x         = along[static_cast<std::size_t>(k)];
        const float band_draw = random.next_range(0.3f, 1.0f);
        const float band      = 1.0f + (0.09f * roughness * band_draw * (((k % 2) == 0) ? 1.0f : -1.0f));
        const bool  is_lip = (next_ledge < form.ledges) && (k < strata) && (k == (((next_ledge + 1) * strata) / (form.ledges + 1)));
        rows.push_back(Kit_rock_shaft_row{
            .t = foot_t + ((form.strata_end - foot_t) * x), .scale = shaft * spire_profile(kind, x, taper), .band = band,
            .stratum = k, .kind = is_lip ? Kit_shaft_row_kind::lip : Kit_shaft_row_kind::plain
        });
        if (is_lip) {
            const float middle = 0.5f * (x + along[static_cast<std::size_t>(k + 1)]);
            rows.push_back(Kit_rock_shaft_row{
                .t = foot_t + ((form.strata_end - foot_t) * middle), .scale = shaft * spire_profile(kind, middle, taper),
                .stratum = k, .kind = Kit_shaft_row_kind::shelf
            });
            ++next_ledge;
        }
    }
    const float shaft_top = rows.back().scale;
    for (const Spire_fixed_row& row : form.cap) {
        rows.push_back(Kit_rock_shaft_row{.t = row.t, .scale = shaft_top * row.scale, .cut = row.cut, .stratum = -1});
    }

    // The top: a point off the last ring's center, or a slightly domed flat.
    const float top_radius = radius * rows.back().scale;
    const bool  point      = (form.top == Spire_top::point);
    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    builder.set_slot(spire_rock_slot);
    add_kit_rock_shaft(builder, Kit_frame{}, Kit_rock_shaft_draws{.points = random, .cells = cells, .ledges = ledge_draws}, Kit_rock_shaft{
        .rows        = rows,
        .columns     = static_cast<int>(segments),
        .radius      = radius,
        .height      = height,
        .lean        = lean,
        .roughness   = roughness,
        .ledge_depth = form.ledge_depth,
        .top_shift   = form.top_shift,
        .apex_rise   = point ? std::min((1.1f * top_radius) + (0.04f * radius), 0.25f * height) : std::min(0.05f * top_radius, 0.02f * height),
        .apex_drift  = point ? (0.45f * top_radius * roughness) : 0.0f,
        .shelf_slot  = spire_turf_slot,
        .top_slot    = form.top_slot
    });

    // Fallen blocks half sunk in the foot.
    builder.set_slot(spire_rock_slot);
    const uint32_t block_count = form.block_min + (cells.next_u32() % form.block_range);
    for (uint32_t b = 0; b < block_count; ++b) {
        const float angle = random.next_range(0.0f, kit_two_pi);
        const float reach = random.next_range(0.92f, 1.22f);
        const float size  = random.next_range(0.20f, 0.38f);
        add_spire_block(builder, random, (radius * reach) * glm::vec3{std::cos(angle), 0.0f, -std::sin(angle)}, radius * size);
    }
    builder.write(mesh);
}

constexpr int basalt_max_columns = 72; // 20 triangles each: within the kit's ceiling at every value

void generate_basalt_columns(const Kit_parameter_values& values, GEO::Mesh& mesh)
{
    const float radius = values.get_float("radius");
    const float height = values.get_float("height");
    const float spread = values.get_float("height_spread");
    const float step   = values.get_float("step");
    std::vector<glm::vec2> cells;
    const float spacing = make_kit_hex_lattice(radius, values.get_float("column_width"), basalt_max_columns, cells);

    // Heights: whole steps down from the height, a smooth field rising toward a seeded side and toward the middle with a
    // little noise, then at most one step between neighbours: terraces.
    Kit_random random{values.get_seed(), "basalt columns"};
    const float     heading = random.next_range(0.0f, kit_two_pi);
    const glm::vec2 rise_direction{std::cos(heading), -std::sin(heading)};
    const float     wave_phase = random.next_range(0.0f, kit_two_pi);
    const int       max_steps  = static_cast<int>(std::floor(((height * spread) / step) + 1.0e-4f));
    const float     extent     = std::max(radius, 1.0e-3f);
    std::vector<glm::vec3> steps(cells.size()); // y: down from the height
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const glm::vec2 p      = cells[i] / extent;
        const float     side   = 0.5f + (0.5f * glm::dot(p, rise_direction));
        const float     middle = 1.0f - glm::dot(p, p);
        const float     wave   = 0.5f + (0.5f * std::sin((3.0f * glm::dot(p, glm::vec2{-rise_direction.y, rise_direction.x})) + wave_phase));
        const float     level  = (0.45f * side) + (0.35f * middle) + (0.2f * wave) + random.next_range(-0.08f, 0.08f);
        steps[i] = glm::vec3{cells[i].x, std::round(static_cast<float>(max_steps) * std::clamp(1.0f - level, 0.0f, 1.0f)), cells[i].y};
    }
    limit_kit_rise(steps, 1.1f * spacing, 1.0f);

    Kit_mesh_builder builder{get_kit_crease_degrees(values)};
    for (std::size_t i = 0; i < cells.size(); ++i) {
        // Joints: each column stands 2 - 4 cm in from its cell, so neighbours share no vertex.
        const float joint     = 0.02f + (0.03f * random.next_unit());
        const float corner    = ((0.5f * spacing) - joint) * (2.0f / std::sqrt(3.0f));
        const float top       = height - (steps[i].y * step);
        const glm::vec2 c     = cells[i];
        add_prism(builder, Kit_frame{.origin = glm::vec3{c.x, 0.0f, c.y}}, 6, corner, 0.0f, top, Kit_lathe_phase::side);
    }
    builder.write(mesh);
}

} // anonymous namespace

void add_nature_rock_shapes(std::vector<Kit_shape_definition>& shapes)
{
    {
        Kit_shape_definition shape;
        shape.id              = "nature.rock_spire";
        shape.kit             = "nature";
        shape.display_name    = "Rock spire";
        shape.description     =
            "Standing rock on a flat base at its origin, a weathered shaft over a flaring foot with fallen blocks about it: a "
            "pinnacle tapering to a leaning point, a sea stack over a wave-cut notch, a hoodoo whose narrowing column carries "
            "a wider cap rock, or a mesa of steep walls over a talus foot with a flat top. Strata of uneven thickness dip and "
            "are broken by faults from column to column, grooves run up the faces, and ledges set a part of the perimeter "
            "back; the ledge tops and a flat top are slot grass.";
        shape.tags            = {"obstacle", "rock", "coast", "size:2x2x6"};
        shape.parameters      = {
            derive_enum(make_enum_parameter("form", "Pinnacle, sea stack, hoodoo or mesa", {"pinnacle", "stack", "hoodoo", "mesa"}, 0)),
            from_seed_by_default(derive_float(make_length_parameter("height", "Height of the top", 2.0f, Kit_default_scale::wall_heights, 0.5f, 60.0f), 1.0f, 6.0f, 0.1f)),
            from_seed_by_default(derive_float(make_length_parameter("radius", "Radius of the base", 1.0f, Kit_default_scale::modules, 0.2f, 32.0f), 0.5f, 4.0f, 0.1f)),
            derive_float(make_ratio_parameter("taper", "How much narrower the top is", 0.5f), 0.2f, 0.8f, 0.05f),
            from_seed_by_default(derive_float(make_angle_parameter("lean", "Lean of the rock from the vertical", 3.0f, 0.0f, 15.0f), 0.0f, 8.0f, 0.5f)),
            derive_float(make_ratio_parameter("roughness", "Amount of lobes, grooves, dip, faults and lean of the top", 0.6f), 0.3f, 0.9f, 0.05f),
            derive_int(make_count_parameter("strata", "Bands of rock between the foot and the top", 9, 4, spire_strata_max), 7, 11),
            make_seed_parameter(),
            make_count_parameter("segments", "Columns around the axis", 12, 6, 20)
        };
        shape.material_slots  = {"rock", "grass"};
        shape.normal_style    = Kit_normal_style::smooth; // when the shading parameter is smooth
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 480;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.detail_counts   = {{"segments", 1, 2}};
        shape.generator       = generate_rock_spire;
        shape.get_connectors  = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_proportional_handles(shape, "height", {Kit_side::y_pos}, {}, Kit_handle_place{0.5f, 0.5f, 0.4f});
        add_proportional_handles(shape, "radius", {Kit_side::z_pos, Kit_side::z_neg}, {}, Kit_handle_place{0.5f, 0.1f, 0.5f});
        shapes.push_back(std::move(shape));
    }
    {
        Kit_shape_definition shape;
        shape.id              = "nature.basalt_columns";
        shape.kit             = "nature";
        shape.display_name    = "Basalt columns";
        shape.description     =
            "Cluster of hexagonal basalt columns in a round footprint at its origin, their flat tops whole steps below the "
            "height, rising toward a seeded side; neighbouring tops differ by at most one step, so at the agent's climb the "
            "tops are stairs.";
        shape.tags            = {"walkable", "obstacle", "rock", "coast", "size:3x3x3"};
        Kit_parameter spread = derive_float(make_ratio_parameter("height_spread", "Share of the height the lowest columns stand below the highest", 0.35f), 0.1f, 0.6f, 0.05f);
        spread.float_max = 0.9f;
        shape.parameters      = {
            from_seed_by_default(derive_float(make_length_parameter("radius", "Radius of the footprint", 1.5f, Kit_default_scale::modules, 0.25f, 16.0f), 1.0f, 3.0f, 0.25f)),
            derive_float(make_length_parameter("column_width", "Width of a column across its flats", 0.5f, Kit_default_scale::modules, 0.15f, 4.0f), 0.4f, 0.8f, 0.05f),
            derive_float(make_length_parameter("height", "Height of the highest column", 1.0f, Kit_default_scale::wall_heights, 0.2f, 32.0f), 0.5f, 1.5f, 0.05f),
            from_seed_by_default(spread),
            make_length_parameter("step", "Height quantum of the tops", 0.3f, Kit_default_scale::meters, 0.05f, 2.0f),
            make_seed_parameter()
        };
        shape.material_slots  = {"rock"};
        shape.normal_style    = Kit_normal_style::smooth; // when the shading parameter is smooth
        shape.default_shading = Kit_shading::faceted;
        shape.triangle_budget = 760;
        shape.collision       = Kit_collision::triangle_mesh;
        shape.randomness      = Kit_randomness::seeded;
        shape.generator       = generate_basalt_columns;
        shape.check_walkability = [](const Kit_parameter_values& values, const Kit_agent& agent) -> std::string {
            if (values.get_float("step") > agent.max_climb) {
                return fmt::format("{}: step {} m is higher than the agent's climb {} m", values.get_shape()->id, print_long_length(values.get_float("step"), agent.max_climb), print_check_length(agent.max_climb));
            }
            return {};
        };
        shape.get_connectors  = [](const Kit_parameter_values&, std::vector<Kit_connector>& out_connectors) {
            out_connectors.push_back(Kit_connector{.name = "base", .position = glm::vec3{0.0f}, .outward = glm::vec3{0.0f, -1.0f, 0.0f}, .up = glm::vec3{0.0f, 0.0f, 1.0f}});
        };
        add_proportional_handles(shape, "height", {Kit_side::y_pos});
        add_from_base_handle(shape, "radius", Kit_side::x_pos, Kit_handle_place{0.5f, 0.2f, 0.5f});
        shapes.push_back(std::move(shape));
    }
}

} // namespace editor
