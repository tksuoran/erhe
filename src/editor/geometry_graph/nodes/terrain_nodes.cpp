#include "geometry_graph/nodes/terrain_nodes.hpp"

#include "level/kit_blocks.hpp"
#include "level/kit_grid_solid.hpp"
#include "level/kit_lattice.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_rock_face.hpp"
#include "level/kit_rock_shaft.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace editor {

namespace {

constexpr Block_input c_frame{.name = "frame", .key = nullptr, .type = Block_input_type::frame, .tooltip = "Where the part stands; the points and lengths below are in it"};

enum Shaft_row : std::size_t {
    shaft_frame = 0, shaft_rows, shaft_columns, shaft_radius, shaft_height, shaft_lean, shaft_roughness, shaft_ledge_depth, shaft_least_ledge, shaft_most_ledge, shaft_top_shift,
    shaft_apex_rise, shaft_apex_drift, shaft_shelf_slot, shaft_top_slot
};
constexpr Block_input c_shaft_inputs[] = {
    c_frame,
    {.name = "rows",        .key = nullptr,       .type = Block_input_type::points, .tooltip =
        "Two points for each row, bottom to top:\n"
        "its reach as a share of the radius, its share of the height, the share a notch cuts on its side\n"
        "the reach of its bed (1: as stated), its stratum (0: the foot, 1 and on: the shaft, -1: a cap), and 1 where a ledge starts or 2 for the shelf over that row, else 0"},
    {.name = "columns",     .key = "columns",     .type = Block_input_type::count,  .tooltip = "About so many points around; the back and both ends of each ledge have one of their own", .value = glm::vec3{12.0f}},
    {.name = "radius",      .key = "radius",      .type = Block_input_type::number, .tooltip = "Of a row with the reach 1", .value = glm::vec3{1.0f}},
    {.name = "height",      .key = "height",      .type = Block_input_type::number, .tooltip = "Of a row at 1", .value = glm::vec3{2.0f}},
    {.name = "lean",        .key = "lean",        .type = Block_input_type::number, .tooltip = "Drift of the top per meter of height, to a side the draws choose"},
    {.name = "roughness",   .key = "roughness",   .type = Block_input_type::number, .tooltip = "0 to 1: how much of lobes, grooves, dip, faults and shoulders there is", .value = glm::vec3{0.5f}},
    {.name = "ledge depth", .key = "ledge_depth", .type = Block_input_type::number, .tooltip = "How far a ledge sets back the face over it, a share of the reach, up to 0.5", .value = glm::vec3{0.2f}},
    {.name = "least ledge", .key = "least_ledge", .type = Block_input_type::number, .tooltip = "How far the shortest ledge goes around, in degrees", .value = glm::vec3{60.0f}},
    {.name = "most ledge",  .key = "most_ledge",  .type = Block_input_type::number, .tooltip = "How far the longest ledge goes around, in degrees, up to 180", .value = glm::vec3{150.0f}},
    {.name = "top shift",   .key = "top_shift",   .type = Block_input_type::number, .tooltip = "How much of the dip of the strata the last row has; 0: it is level", .value = glm::vec3{1.0f}},
    {.name = "apex rise",   .key = "apex_rise",   .type = Block_input_type::number, .tooltip = "The apex over the last row, in meters", .value = glm::vec3{0.1f}},
    {.name = "apex drift",  .key = "apex_drift",  .type = Block_input_type::number, .tooltip = "The most the draws move the apex, in meters"},
    {.name = "shelf slot",  .key = "shelf_slot",  .type = Block_input_type::count,  .tooltip = "The material slot of the shelves of the ledges"},
    {.name = "top slot",    .key = "top_slot",    .type = Block_input_type::count,  .tooltip = "The material slot of the fan about the apex"}
};
constexpr Block_stream c_shaft_streams[] = {
    {.key = "cell_stream",  .label = "Cell stream",  .tooltip = "The draws of grooves, faults and diagonals: whole numbers that decide which points there are"},
    {.key = "ledge_stream", .label = "Ledge stream", .tooltip = "The draws of the places of the ledges"}
};
constexpr Block_output c_shaft_outputs[] = {{.name = "part", .key = Geometry_pin_key::part}, {.name = "next cell draw", .key = Geometry_pin_key::int_value}};

enum Face_row : std::size_t {
    face_rows = 0, face_columns, face_length, face_relief, face_side_jitter, face_noise, face_bulges, face_bulge_weight, face_patches, face_patch_width, face_features, face_rim,
    face_least_z
};
constexpr Block_input c_face_inputs[] = {
    {.name = "rows",         .key = nullptr,        .type = Block_input_type::points,  .tooltip = "Two points for each row, bottom to top: its z, its height and the most its points move up or down; then its patch row, 0, 0"},
    {.name = "columns",      .key = "columns",      .type = Block_input_type::count,   .tooltip = "Cells along x", .value = glm::vec3{8.0f}},
    {.name = "length",       .key = "length",       .type = Block_input_type::number,  .tooltip = "Along x, about 0. The first and the last column keep the z of the rows, so faces of equal rows join", .value = glm::vec3{4.0f}},
    {.name = "relief",       .key = "relief",       .type = Block_input_type::number,  .tooltip = "Meters for an amount of 1 of the bulges, patches and features", .value = glm::vec3{0.5f}},
    {.name = "side jitter",  .key = "side_jitter",  .type = Block_input_type::number,  .tooltip = "The most a point moves along x, below half of a column"},
    {.name = "noise",        .key = "noise",        .type = Block_input_type::number,  .tooltip = "The most a point moves in or out by itself"},
    {.name = "bulges",       .key = nullptr,        .type = Block_input_type::points,  .tooltip = "Two points for each: its x, height and radius; then its amount, 0, 0. The face swells there, or sinks below 0"},
    {.name = "bulge weight", .key = "bulge_weight", .type = Block_input_type::number,  .tooltip = "A factor on the bulges, whose sum counts from -1.2 to 1.2", .value = glm::vec3{1.0f}},
    {.name = "patches",      .key = nullptr,        .type = Block_input_type::points,  .tooltip = "The x of each is the amount of a patch that stands in or out, patch row after patch row; a row has columns / patch width + 1, cut to a whole number"},
    {.name = "patch width",  .key = "patch_width",  .type = Block_input_type::count,   .tooltip = "Columns in a patch", .value = glm::vec3{1.0f}},
    {.name = "features",     .key = nullptr,        .type = Block_input_type::points,  .tooltip = "The x of each is the amount of a column of points from the foot to the top, a crack or a buttress: one more than the columns"},
    {.name = "rim",          .key = "rim",          .type = Block_input_type::number,  .tooltip = "The most the last row stands in or out", .value = glm::vec3{0.4f}},
    {.name = "least z",      .key = "least_z",      .type = Block_input_type::number,  .tooltip = "No point is behind it", .value = glm::vec3{-1000.0f}}
};
constexpr Block_output c_points_output[] = {{.name = "points", .key = Geometry_pin_key::points}};

enum Grid_row : std::size_t { grid_frame = 0, grid_points, grid_row_points, grid_end, grid_top_slot };
constexpr Block_input c_grid_inputs[] = {
    c_frame,
    {.name = "points",     .key = nullptr,      .type = Block_input_type::points, .tooltip = "The points of the grid, row after row"},
    {.name = "row points", .key = "row_points", .type = Block_input_type::count,  .tooltip = "How many points a row has", .value = glm::vec3{2.0f}},
    {.name = "end",        .key = "end",        .type = Block_input_type::number, .tooltip = "Where the solid ends: the z of the back of a wall, the y of the underside of ground"},
    {.name = "top slot",   .key = "top_slot",   .type = Block_input_type::count,  .tooltip = "The material slot of the level top of a wall"}
};
constexpr const char*  c_grid_sides[]   = {"wall", "ground"}; // Kit_grid_side
constexpr Block_choice c_grid_choices[] = {{
    .key     = "side",
    .label   = "Side",
    .tooltip = "wall - the grid stands and faces +z: rows from a level base to a level top, each along +x\nground - it lies and faces up: rows along +x, each toward +z",
    .names   = c_grid_sides
}};

enum Lengths_row : std::size_t { lengths_points = 0, lengths_ring_points };
constexpr Block_input c_lengths_inputs[] = {
    {.name = "points",      .key = nullptr,       .type = Block_input_type::points, .tooltip = "Ring after ring, as those of a loft"},
    {.name = "ring points", .key = "ring_points", .type = Block_input_type::count,  .tooltip = "How many points a ring has", .value = glm::vec3{4.0f}}
};
constexpr const char*  c_lengths_wraps[]    = {"closed", "open"}; // Kit_loft_wrap
constexpr Block_choice c_lengths_choices[]  = {{.key = "wrap", .label = "Rings", .tooltip = "closed - a ring goes on from its last point to its first\nopen - it is a row", .names = c_lengths_wraps}};
constexpr Block_output c_lengths_outputs[]  = {{.name = "along", .key = Geometry_pin_key::float_value}, {.name = "around", .key = Geometry_pin_key::float_value}};

enum Slope_row : std::size_t { slope_points = 0, slope_ring_points, slope_first_ring, slope_last_point };
constexpr Block_input c_slope_inputs[] = {
    {.name = "points",      .key = nullptr,       .type = Block_input_type::points, .tooltip = "Ring after ring, as those of a loft with the cells 1, each counter-clockwise seen from above"},
    {.name = "ring points", .key = "ring_points", .type = Block_input_type::count,  .tooltip = "How many points a ring has", .value = glm::vec3{4.0f}},
    {.name = "first ring",  .key = "first_ring",  .type = Block_input_type::count,  .tooltip = "The rings before this one do not count; from 0"},
    {.name = "last point",  .key = "last_point",  .type = Block_input_type::vector, .tooltip = "Of an end in a point"}
};
constexpr const char*  c_slope_ends[]    = {"point", "open"};
constexpr Block_choice c_slope_choices[] = {{.key = "last_end", .label = "Last end", .tooltip = "point - the facets from the last ring to the last point count too\nopen - they do not", .names = c_slope_ends}};
constexpr Block_output c_slope_outputs[] = {{.name = "degrees", .key = Geometry_pin_key::float_value}};

enum Lattice_row : std::size_t { lattice_radius = 0, lattice_spacing, lattice_most };
constexpr Block_input c_lattice_inputs[] = {
    {.name = "radius",  .key = "radius",  .type = Block_input_type::number, .tooltip = "The cells stay in a circle about 0", .value = glm::vec3{1.0f}},
    {.name = "spacing", .key = "spacing", .type = Block_input_type::number, .tooltip = "From the middle of a cell to the next: its width across its flats", .value = glm::vec3{0.5f}},
    {.name = "most",    .key = "most",    .type = Block_input_type::count,  .tooltip = "Where there would be more cells the spacing grows", .value = glm::vec3{64.0f}}
};
constexpr Block_output c_lattice_outputs[] = {
    {.name = "profile", .key = Geometry_pin_key::profile}, {.name = "count", .key = Geometry_pin_key::int_value}, {.name = "spacing", .key = Geometry_pin_key::float_value}
};
constexpr float c_most_lattice_cells = 256.0f; // across the radius: what is tried before the spacing grows

enum Rise_row : std::size_t { rise_points = 0, rise_reach, rise_rise };
constexpr Block_input c_rise_inputs[] = {
    {.name = "points", .key = nullptr, .type = Block_input_type::points, .tooltip = "Points whose y is a height, or a count of steps"},
    {.name = "reach",  .key = "reach", .type = Block_input_type::number, .tooltip = "Points so near in x and z are neighbours", .value = glm::vec3{1.0f}},
    {.name = "rise",   .key = "rise",  .type = Block_input_type::number, .tooltip = "The most a point is over a neighbour; one that is higher comes down to it", .value = glm::vec3{1.0f}}
};

[[nodiscard]] auto share_positions(const std::shared_ptr<const Point_cloud>& points) -> std::shared_ptr<const std::vector<glm::vec3>>
{
    return std::shared_ptr<const std::vector<glm::vec3>>{points, &points->positions};
}

[[nodiscard]] auto make_points(std::vector<glm::vec3>&& positions) -> Geometry_payload
{
    const std::shared_ptr<Point_cloud> cloud = std::make_shared<Point_cloud>();
    cloud->positions = std::move(positions);
    return Geometry_payload{.value = cloud};
}

[[nodiscard]] auto is_slot(const int slot) -> bool
{
    return (slot >= 0) && (slot <= c_last_kit_part_slot);
}

// Why the points make no rings of n, else empty.
[[nodiscard]] auto refuse_rings(const std::shared_ptr<const Point_cloud>& points, const int n, const int least) -> std::string
{
    if (!points) {
        return "there is no list of points";
    }
    if ((n < least) || points->positions.empty() || ((points->positions.size() % static_cast<std::size_t>(n)) != 0)) {
        return fmt::format("{} points make no rings of {}", points->positions.size(), n);
    }
    return {};
}

[[nodiscard]] auto get_amounts(const std::shared_ptr<const Point_cloud>& points) -> std::vector<float>
{
    std::vector<float> amounts;
    if (points) {
        for (const glm::vec3& point : points->positions) {
            amounts.push_back(point.x);
        }
    }
    return amounts;
}

// The whole number of a coordinate, or below any where it is none.
[[nodiscard]] auto to_whole(const float value) -> int
{
    return ((std::abs(value) < 1.0e6f) && (value == std::round(value))) ? static_cast<int>(value) : -1000000;
}

[[nodiscard]] auto refuse_pairs(const std::shared_ptr<const Point_cloud>& points, const char* const name) -> std::string
{
    if (!points) {
        return fmt::format("There are no {}", name);
    }
    if (((points->positions.size() % 2) != 0) || (points->positions.size() > c_max_kit_points)) {
        return fmt::format("{} points are no {}, which have two each", points->positions.size(), name);
    }
    const bool is_finite = std::ranges::all_of(points->positions, [](const glm::vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); });
    return is_finite ? std::string{} : fmt::format("One of the {} is not finite", name);
}

} // anonymous namespace

Rock_shaft_node::Rock_shaft_node()
    : Block_part_node{"Rock Shaft", Block_table{.inputs = c_shaft_inputs, .draws = Block_draws::of_a_seed, .streams = c_shaft_streams, .outputs = c_shaft_outputs}}
{
}

auto Rock_shaft_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(shaft_rows).get_points();
    if (std::string refusal = refuse_pairs(points, "rows"); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    std::vector<Kit_rock_shaft_row> rows;
    for (std::size_t k = 0; k < points->positions.size(); k += 2) {
        const glm::vec3& place = points->positions[k];
        const glm::vec3& bed   = points->positions[k + 1];
        const int        kind  = to_whole(bed.z);
        if ((kind < 0) || (kind > 2)) {
            return Made{.refusal = fmt::format("The row {} is of the kind {}: 0, 1 where a ledge starts or 2 for its shelf", (k / 2) + 1, bed.z)};
        }
        rows.push_back(Kit_rock_shaft_row{.t = place.y, .scale = place.x, .cut = place.z, .band = bed.x, .stratum = to_whole(bed.y), .kind = static_cast<Kit_shaft_row_kind>(kind)});
    }
    if (!is_slot(get_count(shaft_shelf_slot)) || !is_slot(get_count(shaft_top_slot))) {
        return Made{.refusal = fmt::format("The slots are {} and {}; the last is {}", get_count(shaft_shelf_slot), get_count(shaft_top_slot), c_last_kit_part_slot)};
    }
    const Kit_rock_shaft shaft{
        .rows                = rows,
        .columns             = get_count(shaft_columns),
        .radius              = get_number(shaft_radius),
        .height              = get_number(shaft_height),
        .lean                = get_number(shaft_lean),
        .roughness           = get_number(shaft_roughness),
        .ledge_depth         = get_number(shaft_ledge_depth),
        .ledge_least_degrees = get_number(shaft_least_ledge),
        .ledge_most_degrees  = get_number(shaft_most_ledge),
        .top_shift           = get_number(shaft_top_shift),
        .apex_rise           = get_number(shaft_apex_rise),
        .apex_drift          = get_number(shaft_apex_drift),
        .shelf_slot          = static_cast<uint32_t>(get_count(shaft_shelf_slot)),
        .top_slot            = static_cast<uint32_t>(get_count(shaft_top_slot))
    };
    if (std::string refusal = check_kit_rock_shaft(shaft); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    const Kit_rock_shaft_draw_counts counts = get_kit_rock_shaft_draw_counts(shaft, get_random(1));
    return Made{
        .block      = std::make_shared<const Kit_rock_shaft_part>(std::move(rows), shaft, get_random(), get_random(0), get_random(1)),
        .values     = {Geometry_payload{.value = counts.cells}},
        .draw_count = counts.points
    };
}

Rock_face_node::Rock_face_node()
    : Block_part_node{"Rock Face", Block_table{.inputs = c_face_inputs, .draws = Block_draws::of_a_seed, .slot = Block_slot::none, .outputs = c_points_output}}
{
}

auto Rock_face_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> row_points = get_input(face_rows).get_points();
    const std::shared_ptr<const Point_cloud> bumps      = get_input(face_bulges).get_points();
    std::string refusal = refuse_pairs(row_points, "rows");
    if (refusal.empty() && bumps) {
        refusal = refuse_pairs(bumps, "bulges");
    }
    if (!refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    std::vector<Kit_rock_face_row> rows;
    for (std::size_t k = 0; k < row_points->positions.size(); k += 2) {
        const glm::vec3& place = row_points->positions[k];
        rows.push_back(Kit_rock_face_row{.y = place.y, .z = place.x, .jitter = place.z, .patch_row = to_whole(row_points->positions[k + 1].x)});
    }
    std::vector<Kit_rock_bulge> bulges;
    for (std::size_t k = 0; bumps && (k < bumps->positions.size()); k += 2) {
        const glm::vec3& place = bumps->positions[k];
        bulges.push_back(Kit_rock_bulge{.x = place.x, .y = place.y, .radius = place.z, .amount = bumps->positions[k + 1].x});
    }
    if (get_count(face_patch_width) < 1) {
        return Made{.refusal = fmt::format("The patches are {} columns wide", get_count(face_patch_width))};
    }
    const std::vector<float> patches  = get_amounts(get_input(face_patches).get_points());
    const std::vector<float> features = get_amounts(get_input(face_features).get_points());
    const Kit_rock_face face{
        .rows         = rows,
        .columns      = get_count(face_columns),
        .length       = get_number(face_length),
        .relief       = get_number(face_relief),
        .side_jitter  = get_number(face_side_jitter),
        .noise        = get_number(face_noise),
        .bulges       = bulges,
        .bulge_weight = get_number(face_bulge_weight),
        .patches      = patches,
        .patch_width  = get_count(face_patch_width),
        .features     = features,
        .rim          = get_number(face_rim),
        .least_z      = get_number(face_least_z)
    };
    if (!std::ranges::all_of(patches, [](const float amount) { return std::isfinite(amount); }) || !std::ranges::all_of(features, [](const float amount) { return std::isfinite(amount); })) {
        return Made{.refusal = "One of the patches or features is not finite"};
    }
    refusal = check_kit_rock_face(face);
    if (!refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    std::vector<glm::vec3> points;
    Kit_random             random = get_random();
    make_kit_rock_face(random, face, points);
    return Made{.values = {make_points(std::move(points))}, .draw_count = get_kit_rock_face_draw_count(face)};
}

Grid_solid_node::Grid_solid_node()
    : Block_part_node{"Grid Solid", Block_table{.inputs = c_grid_inputs, .choices = c_grid_choices}}
{
}

auto Grid_solid_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(grid_points).get_points();
    if (!points) {
        return Made{.refusal = "The solid has no points"};
    }
    if (!is_slot(get_count(grid_top_slot))) {
        return Made{.refusal = fmt::format("The top slot is {}; the last is {}", get_count(grid_top_slot), c_last_kit_part_slot)};
    }
    const Kit_grid_solid solid{
        .points     = points->positions,
        .row_points = get_count(grid_row_points),
        .side       = get_choice<Kit_grid_side>(0),
        .end        = get_number(grid_end),
        .top_slot   = static_cast<uint32_t>(get_count(grid_top_slot))
    };
    return Made{.block = std::make_shared<const Kit_grid_solid_part>(share_positions(points), solid), .refusal = check_kit_grid_solid(solid)};
}

Loft_lengths_node::Loft_lengths_node()
    : Block_part_node{"Loft Lengths", Block_table{.inputs = c_lengths_inputs, .choices = c_lengths_choices, .slot = Block_slot::none, .outputs = c_lengths_outputs}}
{
}

auto Loft_lengths_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(lengths_points).get_points();
    const int                                n      = get_count(lengths_ring_points);
    if (std::string refusal = refuse_rings(points, n, 1); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    const Kit_loft_lengths lengths = get_kit_loft_lengths(points->positions, n, get_choice<Kit_loft_wrap>(0));
    if (!std::isfinite(lengths.along) || !std::isfinite(lengths.around)) {
        return Made{.refusal = "a point is not finite"};
    }
    return Made{.values = {Geometry_payload{.value = lengths.along}, Geometry_payload{.value = lengths.around}}};
}

Loft_slope_node::Loft_slope_node()
    : Block_part_node{"Loft Slope", Block_table{.inputs = c_slope_inputs, .choices = c_slope_choices, .slot = Block_slot::none, .outputs = c_slope_outputs}}
{
}

auto Loft_slope_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(slope_points).get_points();
    const int                                n      = get_count(slope_ring_points);
    if (std::string refusal = refuse_rings(points, n, 3); !refusal.empty()) {
        return Made{.refusal = std::move(refusal)};
    }
    if (!std::ranges::all_of(points->positions, [](const glm::vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); })) {
        return Made{.refusal = "a point is not finite"};
    }
    const std::size_t rings      = points->positions.size() / static_cast<std::size_t>(n);
    const int         first_ring = get_count(slope_first_ring);
    if ((first_ring < 0) || (static_cast<std::size_t>(first_ring) >= rings)) {
        return Made{.refusal = fmt::format("The first ring is {} of {}, counted from 0", first_ring, rings)};
    }
    const std::span<const glm::vec3> counted    = std::span<const glm::vec3>{points->positions}.subspan(static_cast<std::size_t>(first_ring) * static_cast<std::size_t>(n));
    const std::optional<glm::vec3>   last_point = (get_choice<int>(0) == 0) ? std::optional<glm::vec3>{get_vector(slope_last_point)} : std::nullopt;
    return Made{.values = {Geometry_payload{.value = get_kit_loft_steepest_degrees(counted, n, last_point)}}};
}

Hex_lattice_node::Hex_lattice_node()
    : Block_part_node{"Hex Lattice", Block_table{.inputs = c_lattice_inputs, .slot = Block_slot::none, .outputs = c_lattice_outputs}}
{
}

auto Hex_lattice_node::make() const -> Made
{
    const float radius  = get_number(lattice_radius);
    const float spacing = get_number(lattice_spacing);
    const int   most    = get_count(lattice_most);
    if (!(radius > 0.0f) || !(spacing > 0.0f) || ((radius / spacing) > c_most_lattice_cells)) {
        return Made{.refusal = fmt::format("The radius is {} and the spacing {}; the lattice takes up to {} cells across the radius", radius, spacing, c_most_lattice_cells)};
    }
    if ((most < 1) || (most > static_cast<int>(c_max_kit_profile_points))) {
        return Made{.refusal = fmt::format("The most cells are {}; it takes 1 to {}", most, c_max_kit_profile_points)};
    }
    const std::shared_ptr<Kit_profile> profile = std::make_shared<Kit_profile>();
    const float                        wide    = make_kit_hex_lattice(radius, spacing, static_cast<std::size_t>(most), profile->points);
    const int                          count   = static_cast<int>(profile->points.size());
    return Made{.values = {Geometry_payload{.value = std::shared_ptr<const Kit_profile>{profile}}, Geometry_payload{.value = count}, Geometry_payload{.value = wide}}};
}

Limit_rise_node::Limit_rise_node()
    : Block_part_node{"Limit Rise", Block_table{.inputs = c_rise_inputs, .slot = Block_slot::none, .outputs = c_points_output}}
{
}

auto Limit_rise_node::make() const -> Made
{
    const std::shared_ptr<const Point_cloud> points = get_input(rise_points).get_points();
    if (!points) {
        return Made{.refusal = "there is no list of points"};
    }
    if (points->positions.size() > c_max_kit_profile_points) { // each is compared with every other one, over and over
        return Made{.refusal = fmt::format("{} points; it takes {}", points->positions.size(), c_max_kit_profile_points)};
    }
    if (!(get_number(rise_reach) >= 0.0f) || !(get_number(rise_rise) >= 0.0f)) {
        return Made{.refusal = "The reach and the rise are 0 or more"};
    }
    std::vector<glm::vec3> positions = points->positions;
    limit_kit_rise(positions, get_number(rise_reach), get_number(rise_rise));
    return Made{.values = {make_points(std::move(positions))}};
}

} // namespace editor
