#pragma once

#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_library.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Helpers and per-batch expectation rows shared by the kit shape test sources (doc/editor/level_tools.md "Verification").
namespace editor::kit_test {

constexpr float default_module      = 1.0f;
constexpr float default_wall_height = 3.0f;

[[nodiscard]] auto get_library() -> const Kit_shape_library&;
[[nodiscard]] auto get_shape  (const char* id) -> const Kit_shape_definition&;

[[nodiscard]] auto defaults(const Kit_shape_definition& shape) -> Kit_parameter_values;
[[nodiscard]] auto generate(const Kit_parameter_values& values) -> std::unique_ptr<GEO::Mesh>;
[[nodiscard]] auto describe(const Kit_mesh_report& report) -> std::string;

enum class Range_end : unsigned int { min = 0, max };

[[nodiscard]] auto c_str(Range_end end) -> const char*;

// One end of one parameter's range, with every other parameter at its default.
[[nodiscard]] auto make_range_end(const Kit_shape_definition& shape, std::size_t index, Range_end range_end) -> Kit_parameter_values;

// Every derivable parameter of the shape in the mask, derived from the seed at the default lengths.
[[nodiscard]] auto all_derived(const Kit_shape_definition& shape, int seed) -> Kit_parameter_values;

// Values of the shape with an empty mask (every value explicit) and the given seed.
[[nodiscard]] auto explicit_values(const Kit_shape_definition& shape, int seed) -> Kit_parameter_values;

// Seed sweeps. A shape whose generator draws nothing from the seed (Kit_randomness::none, which
// seeds_select_the_mesh proves for every shape) gives one mesh for every seed of explicit values,
// so its sweep is one seed; a seeded shape's is c_seed_sweep_count seeds.
constexpr int c_seed_sweep_count = 2;
[[nodiscard]] auto sweep_seeds(const Kit_shape_definition& shape) -> std::vector<int>;

// Sweeps of derived values (all_derived): the seed picks the derived values of every shape.
constexpr int c_derive_sweep_count = 8;
[[nodiscard]] auto derive_seeds() -> std::vector<int>;

// The positions of the mesh's vertices on the plane x = plane_x, sorted.
[[nodiscard]] auto vertices_on_x(const GEO::Mesh& mesh, float plane_x) -> std::vector<std::array<float, 3>>;

// Every parameter of the shape at the minimum or the maximum of its range, an empty mask.
[[nodiscard]] auto range_corner(const Kit_shape_definition& shape, Range_end range_end) -> Kit_parameter_values;

// The defaults, both range corners and the derived values of four seeds: the value sets a shape's bounds are checked at.
[[nodiscard]] auto bounds_value_sets(const Kit_shape_definition& shape) -> std::vector<Kit_parameter_values>;

// The values' mesh passes the checks and its bounds are the given box, within 1e-5 of the box's diagonal.
void expect_bounds(const Kit_parameter_values& values, const glm::vec3& expected_min, const glm::vec3& expected_max);

// The mesh checks pass within the ceiling and every slot has facets (a piece has a part for every slot); returns the report.
auto expect_valid_with_every_slot_within(const Kit_parameter_values& values, unsigned int triangle_ceiling) -> Kit_mesh_report;
// Within the ceiling of the shape's kit.
void expect_valid_with_every_slot(const Kit_parameter_values& values);

// Calls visit(index) for the corners a sweep of `count` two-ended parameters visits: bit i of an index is set when
// parameter i is at its maximum. Both full corners, and each parameter alone at the other end from each: every pair of
// ends of every two parameters is visited, in 2 * count + 2 corners, not the 2 ^ count of every combination.
template <typename Visit>
void for_each_corner_index(const std::size_t count, const Visit& visit)
{
    const std::size_t all = (std::size_t{1} << count) - 1;
    std::vector<std::size_t> masks{0, all};
    for (std::size_t i = 0; i < count; ++i) {
        masks.push_back(std::size_t{1} << i);
        masks.push_back(all ^ (std::size_t{1} << i));
    }
    std::sort(masks.begin(), masks.end());
    masks.erase(std::unique(masks.begin(), masks.end()), masks.end());
    for (const std::size_t mask : masks) {
        visit(mask);
    }
}

// The corners of for_each_corner_index() of the named parameters' range ends on the values, the others as given.
template <typename Visit>
void for_each_corner(const Kit_parameter_values& values, const std::vector<std::string>& names, const Visit& visit)
{
    const Kit_shape_definition& shape = *values.get_shape();
    for_each_corner_index(names.size(), [&](const std::size_t mask) {
        Kit_parameter_values corner = values;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const Kit_parameter& parameter = shape.parameters[shape.find_parameter(names[i]).value()];
            const bool           at_max    = ((mask >> i) & 1u) != 0u;
            if (parameter.type == Kit_parameter_type::float_value) {
                ASSERT_TRUE(corner.set_float(names[i], at_max ? parameter.float_max : parameter.float_min));
            } else {
                ASSERT_TRUE(corner.set_int(names[i], at_max ? parameter.int_max : parameter.int_min));
            }
        }
        visit(corner);
    });
}

// The x and z extents of the n points of get_kit_circle_point() at the radius: {min x, max x, min z, max z}.
[[nodiscard]] auto circle_extent(int n, float radius) -> std::array<float, 4>;

// What generated_meshes_are_pinned keeps of a mesh: counts and slots exactly, positions within a tolerance.
class Mesh_pin
{
public:
    std::string          name;
    unsigned int         vertices{0};
    unsigned int         facets  {0};
    unsigned int         corners {0};
    uint64_t             slots   {0}; // FNV-1a 64 of the facet count of each slot, in slot order
    std::array<float, 3> min     {};
    std::array<float, 3> max     {};
    std::array<float, 3> centroid{}; // mean of the vertex positions
    float                area    {0.0f};
};

[[nodiscard]] auto make_mesh_pin(const std::string& name, const GEO::Mesh& mesh) -> Mesh_pin;

// A shape's component count at its defaults; a shape without a row is one component.
enum class Kit_component_rule : unsigned int { exactly = 0, more_than };

class Kit_component_row
{
public:
    std::string        id;
    Kit_component_rule rule {Kit_component_rule::exactly};
    unsigned int       count{1};
};

// One batch's expectations; the tests take the union of every batch's rows.
class Kit_shape_rows
{
public:
    std::vector<std::string>                          shapes;              // ids of the shapes the batch adds
    std::vector<std::string>                          seeded_shapes;       // ids of the batch's shapes of Kit_randomness::seeded
    std::vector<std::string>                          enum_shapes;         // ids whose every enum value is checked
    std::vector<Kit_component_row>                    components;          // by shape id
    std::vector<std::string>                          walkability_open;    // ids left out of derived walkability at other lengths
    std::vector<std::pair<std::string, unsigned int>> triangle_counts;     // at the defaults
    std::vector<std::pair<std::string, std::string>>  worst_cases;         // shape id, canonical text
    std::vector<Mesh_pin>                             pins;                // "<id> <seed>" at the defaults
};

// One function per batch, each in its own kit_shape_rows_<batch>.cpp.
[[nodiscard]] auto get_starter_rows          () -> Kit_shape_rows;
[[nodiscard]] auto get_graph_rows            () -> Kit_shape_rows;
[[nodiscard]] auto get_build_13_16_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_build_17_20_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_build_21_24_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_extra_01_08_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_extra_09_16_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_extra_17_24_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_extra_25_32_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_extra_33_36_rows      () -> Kit_shape_rows;
[[nodiscard]] auto get_machine_01_08_rows    () -> Kit_shape_rows;
[[nodiscard]] auto get_machine_09_18_rows    () -> Kit_shape_rows;

[[nodiscard]] auto get_all_rows() -> const std::vector<Kit_shape_rows>&;

// Ids of the shapes whose texture coordinate checks (Kit_texcoord_report) must pass in Kit_texcoords.every_shape_of_the_rows;
// each unit of doc/plans/level_kit_texcoords.md adds the shapes it finishes.
[[nodiscard]] auto get_texcoord_enforced_shapes() -> const std::vector<std::string>&;

// A shape left out of the enforcement, with the reason; its own Kit_texcoords.excluded_* test pins its failures.
class Texcoord_exclusion
{
public:
    std::string id;
    std::string reason;
};

// With get_texcoord_enforced_shapes(), every shape of the library exactly once.
[[nodiscard]] auto get_texcoord_excluded_shapes() -> const std::vector<Texcoord_exclusion>&;

// The concatenation of one table over every batch.
template <typename T>
[[nodiscard]] auto get_union(std::vector<T> Kit_shape_rows::* const table) -> std::vector<T>
{
    std::vector<T> all;
    for (const Kit_shape_rows& rows : get_all_rows()) {
        all.insert(all.end(), (rows.*table).begin(), (rows.*table).end());
    }
    return all;
}

[[nodiscard]] auto get_vertex_point(const GEO::Mesh& mesh, GEO::index_t vertex) -> glm::vec3;

// The vertex and facet counts, the sums of the position components and an index-weighted sum (a reordering or a
// swapped pair changes it): a fingerprint that holds across math libraries.
[[nodiscard]] auto position_fingerprint(const GEO::Mesh& mesh) -> std::array<double, 7>;
void expect_fingerprint(const Kit_parameter_values& values, const std::array<double, 7>& expected);
// The values of the shape with an explicit mask at the seed, the enum parameter set to the variant.
[[nodiscard]] auto variant_values(const char* shape_id, const char* enum_name, const char* variant, int seed) -> Kit_parameter_values;

// The wind values of one vertex (doc/editor/level_tools.md "Wind data").
class Vertex_wind
{
public:
    glm::vec3 root  {0.0f};
    float     w1    {0.0f};
    glm::vec3 axis  {0.0f};
    float     phase {0.0f};
    float     flex  {0.0f};
    float     leaf_x{0.0f};
};

// Every vertex's wind values; fails when a vertex lacks an attribute.
[[nodiscard]] auto read_vertex_wind(const GEO::Mesh& mesh) -> std::vector<Vertex_wind>;
// The slot of every vertex, from the facets that use it.
[[nodiscard]] auto read_vertex_slots(const GEO::Mesh& mesh) -> std::vector<uint32_t>;
// The vertices of each branch (same root and axis), in index order, in the order the branches first appear.
[[nodiscard]] auto group_branches(const std::vector<Vertex_wind>& wind) -> std::vector<std::vector<uint32_t>>;

class Arc_branch_expectation
{
public:
    float flexibility{1.0f};
    float root_reach {0.35f}; // the root station lies within this share of the branch length of the root
    float tip_reach  {0.05f}; // a vertex at w1 = 1 lies within this share of the branch length of the tip
};

// A branch along an arc (doc/editor/level_tools.md "Wind data"): root station at w1 = 0, rising stations, a tip vertex
// at w1 = 1. Returns the count of the leading vertices whose w1 rises (the branch's own stations).
auto expect_arc_branch(const GEO::Mesh& mesh, const std::vector<Vertex_wind>& wind, const std::vector<uint32_t>& group, const Arc_branch_expectation& expectation) -> std::size_t;

// The mesh starts with level 0 vertices (a zero axis) and has a branch after them.
void expect_level0_vertices(const std::vector<Vertex_wind>& wind);

// make_kit_geometry() and make_kit_part_geometries() keep the wind attributes on every vertex of every slot part.
// How the foliage parts of a shape take the leaf coordinate's 0 (doc/editor/level_tools.md "Wind data").
enum class Kit_leaf_parts : unsigned int {
    each_attached = 0, // every connected foliage part has a vertex at 0: where it is attached
    continuous         // parts lying on another foliage part (a blocky tree's buds) take its coordinate there
};

// The leaf coordinate rule of every enum_name variant (or the defaults when enum_name is empty) at a few seeds: 0 on
// every vertex of the wood slots, within [0, 1], 0 on each attached foliage part and above least_reach somewhere.
void expect_leaf_coordinates(
    const char*                         shape_id,
    std::string_view                    enum_name,
    std::span<const std::string_view>   wood_slots,
    float                               least_reach,
    Kit_leaf_parts                      parts
);

void expect_wind_through_slot_split(const Kit_parameter_values& values);

} // namespace editor::kit_test
