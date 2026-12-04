// Tests for erhe::voxel::Grid::from_function (doc/erhe/voxel.md "Rasterizing a function").

#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <span>
#include <string_view>
#include <tuple>
#include <vector>

namespace {

using Function_ptr = std::shared_ptr<const erhe::sdf::Sdf_function>;

// Half space below the plane y = height: unbounded and exact.
class Test_half_space : public erhe::sdf::Sdf_function
{
public:
    explicit Test_half_space(const float height) : m_height{height} {}

    void evaluate(
        const std::span<const glm::vec3> positions,
        const std::span<float>           distances,
        const std::span<float>           ids,
        erhe::sdf::Sdf_scratch&
    ) const override
    {
        for (std::size_t i = 0, end = positions.size(); i < end; ++i) {
            distances[i] = positions[i].y - m_height;
        }
        for (float& id : ids) {
            id = 0.0f;
        }
    }
    void get_lipschitz(
        std::span<const glm::vec3>,
        std::span<const float>,
        const std::span<float> bounds,
        erhe::sdf::Sdf_scratch&
    ) const override
    {
        for (float& bound : bounds) {
            bound = 1.0f;
        }
    }
    auto get_bounds() const -> erhe::math::Aabb override { return erhe::math::Aabb{}; }
    auto is_exact  () const -> bool override { return true; }
    void emit_glsl (erhe::sdf::Sdf_glsl_emitter&) const override {}

private:
    float m_height;
};

auto make_function(
    const std::string_view                                     name,
    const std::vector<Function_ptr>&                           inputs,
    const std::vector<std::pair<std::string_view, float>>&     float_parameters,
    const std::vector<std::pair<std::string_view, int>>&       enum_parameters = {}
) -> Function_ptr
{
    const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(name);
    EXPECT_NE(descriptor, nullptr);
    erhe::sdf::Sdf_parameter_values parameters{*descriptor};
    for (const std::pair<std::string_view, float>& parameter : float_parameters) {
        parameters.set_value(parameter.first, erhe::sdf::Sdf_parameter_value{.float_value = parameter.second});
    }
    for (const std::pair<std::string_view, int>& parameter : enum_parameters) {
        parameters.set_value(parameter.first, erhe::sdf::Sdf_parameter_value{.int_value = parameter.second});
    }
    return descriptor->make(inputs, parameters);
}

// The function bounds grown by the band plus one voxel, or unbounded_box for an unbounded function
// (the auto box of the editor's sdf_rasterize).
auto get_auto_box(
    const erhe::voxel::Grid_create_info& create_info,
    const erhe::sdf::Sdf_function&       function,
    const erhe::math::Aabb&              unbounded_box
) -> erhe::math::Aabb
{
    const erhe::math::Aabb bounds = function.get_bounds();
    if (erhe::sdf::is_unbounded(bounds)) {
        return unbounded_box;
    }
    const float background = create_info.voxel_size * static_cast<float>(create_info.narrow_band_width);
    return erhe::sdf::bounds_grown(bounds, background + create_info.voxel_size);
}

auto make_box(const glm::vec3 center, const float half_size) -> erhe::math::Aabb
{
    return erhe::math::Aabb{.min = center - glm::vec3{half_size}, .max = center + glm::vec3{half_size}};
}

auto count_boundary_edges(const erhe::geometry::Geometry& geometry) -> std::size_t
{
    const GEO::Mesh& mesh  = geometry.get_mesh();
    std::size_t      count = 0;
    for (GEO::index_t facet : mesh.facets) {
        for (GEO::index_t local_edge = 0, end = mesh.facets.nb_vertices(facet); local_edge < end; ++local_edge) {
            if (mesh.facets.adjacent(facet, local_edge) == GEO::NO_INDEX) {
                ++count;
            }
        }
    }
    return count;
}

void expect_closed_mesh(const erhe::voxel::Grid& grid)
{
    erhe::geometry::Geometry geometry{"rasterized"};
    grid.to_geometry(geometry);
    EXPECT_GT(geometry.get_mesh().facets.nb(), 0u);
    EXPECT_EQ(count_boundary_edges(geometry), 0u);
}

// Exact distance to the box shrunk by the band, as the rasterizer clips with it.
auto shrunk_box_distance(const erhe::math::Aabb& box, const float shrink, const glm::vec3 p) -> float
{
    const glm::vec3 q = glm::abs(p - box.center()) - ((0.5f * box.diagonal()) - glm::vec3{shrink});
    return glm::length(glm::max(q, glm::vec3{0.0f})) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}

auto floor_div(const int a, const int b) -> int
{
    const int q = a / b;
    return (((a % b) != 0) && ((a < 0) != (b < 0))) ? (q - 1) : q;
}

// Leaves with a voxel in the rasterizer's band abs(g) < L * background, g = max(f, box distance) and
// L the function's bound over the leaf sphere (at least 1), over the 32^3 blocks covering the box.
auto get_reference_leaves(
    const erhe::voxel::Grid_create_info& create_info,
    const erhe::sdf::Sdf_function&       function,
    const erhe::math::Aabb&              box
) -> std::set<std::tuple<int, int, int>>
{
    const float      voxel_size = create_info.voxel_size;
    const float      background = voxel_size * static_cast<float>(create_info.narrow_band_width);
    const glm::ivec3 index_min{glm::floor(box.min / voxel_size)};
    const glm::ivec3 index_max{glm::ceil (box.max / voxel_size)};
    glm::ivec3 first{0};
    glm::ivec3 last {0};
    for (int axis = 0; axis < 3; ++axis) {
        first[axis] = floor_div(index_min[axis], 32) * 32;
        last [axis] = (floor_div(index_max[axis], 32) * 32) + 31;
    }
    const float leaf_offset = 3.5f * voxel_size;
    const float leaf_radius = std::sqrt(3.0f) * leaf_offset;

    std::set<std::tuple<int, int, int>> leaves;
    erhe::sdf::Sdf_scratch scratch;
    std::vector<glm::vec3> points;
    std::vector<float>     values;
    for (int lx = first.x; lx <= last.x; lx += 8) {
        for (int ly = first.y; ly <= last.y; ly += 8) {
            for (int lz = first.z; lz <= last.z; lz += 8) {
                const glm::vec3 origin = glm::vec3{static_cast<float>(lx), static_cast<float>(ly), static_cast<float>(lz)} * voxel_size;
                const std::array<glm::vec3, 1> center{origin + glm::vec3{leaf_offset}};
                const std::array<float, 1>     radius{leaf_radius};
                std::array<float, 1>           lipschitz{0.0f};
                function.get_lipschitz(center, radius, lipschitz, scratch);
                const float band = std::max(lipschitz[0], 1.0f) * background;
                points.clear();
                for (int x = 0; x < 8; ++x) {
                    for (int y = 0; y < 8; ++y) {
                        for (int z = 0; z < 8; ++z) {
                            points.push_back(glm::vec3{static_cast<float>(lx + x), static_cast<float>(ly + y), static_cast<float>(lz + z)} * voxel_size);
                        }
                    }
                }
                values.resize(points.size());
                function.evaluate(points, values, {}, scratch);
                for (std::size_t i = 0; i < points.size(); ++i) {
                    const float g = std::max(values[i], shrunk_box_distance(box, background, points[i]));
                    if (std::abs(g) < band) {
                        leaves.insert({lx, ly, lz});
                        break;
                    }
                }
            }
        }
    }
    return leaves;
}

// Count of edge-connected facet components of the mesh.
auto count_pieces(const erhe::geometry::Geometry& geometry) -> std::size_t
{
    const GEO::Mesh&          mesh = geometry.get_mesh();
    std::vector<bool>         visited(mesh.facets.nb(), false);
    std::vector<GEO::index_t> stack;
    std::size_t               pieces = 0;
    for (GEO::index_t start : mesh.facets) {
        if (visited[start]) {
            continue;
        }
        ++pieces;
        visited[start] = true;
        stack.push_back(start);
        while (!stack.empty()) {
            const GEO::index_t facet = stack.back();
            stack.pop_back();
            for (GEO::index_t local_edge = 0, end = mesh.facets.nb_vertices(facet); local_edge < end; ++local_edge) {
                const GEO::index_t neighbor = mesh.facets.adjacent(facet, local_edge);
                if ((neighbor != GEO::NO_INDEX) && !visited[neighbor]) {
                    visited[neighbor] = true;
                    stack.push_back(neighbor);
                }
            }
        }
    }
    return pieces;
}

} // anonymous namespace

TEST(Sdf_rasterize, sphere_matches_make_sphere)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const float        radius = 0.4f;
    const Function_ptr sphere = make_function("sdf3d_sphere", {}, {{"r", radius}});

    const erhe::math::Aabb box = get_auto_box(create_info, *sphere, erhe::math::Aabb{});
    const erhe::voxel::Function_rasterize_result result    = erhe::voxel::Grid::from_function(create_info, *sphere, box);
    const erhe::voxel::Grid                      reference = erhe::voxel::Grid::make_sphere(create_info, glm::vec3{0.0f}, radius);

    EXPECT_FALSE(result.clipped);
    EXPECT_FALSE(result.grid.is_empty());
    EXPECT_NEAR(result.grid.get_volume(), reference.get_volume(), 0.01f * reference.get_volume());

    // Fibonacci directions at radii inside the band of both grids.
    std::vector<glm::vec3> points;
    const int   direction_count = 200;
    const float golden_angle    = 2.39996323f;
    for (int i = 0; i < direction_count; ++i) {
        const float y   = 1.0f - ((2.0f * (static_cast<float>(i) + 0.5f)) / static_cast<float>(direction_count));
        const float rho = std::sqrt(1.0f - (y * y));
        const float phi = golden_angle * static_cast<float>(i);
        const glm::vec3 direction{rho * std::cos(phi), y, rho * std::sin(phi)};
        for (const float r : {radius - 0.03f, radius - 0.01f, radius, radius + 0.015f, radius + 0.03f}) {
            points.push_back(r * direction);
        }
    }
    std::vector<float> batch(points.size());
    result.grid.sample(points, batch);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float single = result.grid.sample(points[i]);
        EXPECT_EQ(batch[i], single);
        EXPECT_NEAR(single, reference.sample(points[i]), 0.5f * create_info.voxel_size) << "point " << i;
    }
}

TEST(Sdf_rasterize, twisted_box_loses_no_leaf)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const Function_ptr box_function = make_function("sdf3d_box", {}, {});
    const Function_ptr twisted      = make_function("twist", {box_function}, {{"angle", 180.0f}}, {{"axis", 1}});
    ASSERT_FALSE(twisted->is_exact());

    // A margin wide enough that the box distance never decides a band voxel.
    const erhe::math::Aabb box = make_box(glm::vec3{0.0f}, 0.8f);
    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, *twisted, box);
    EXPECT_FALSE(result.clipped);
    EXPECT_FALSE(result.grid.is_empty());

    // Dense reference: every leaf with a voxel inside the band, by the rasterizer's criterion.
    const std::set<std::tuple<int, int, int>> reference_leaves = get_reference_leaves(create_info, *twisted, box);
    EXPECT_EQ(result.statistics.written_leaf_count, static_cast<std::int64_t>(reference_leaves.size()));
    EXPECT_LT(result.statistics.kept_leaf_count, result.statistics.block_count * 64);
}

TEST(Sdf_rasterize, steep_twist_gives_closed_mesh)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const Function_ptr box_function = make_function("sdf3d_box", {}, {{"sx", 1.0f}, {"sy", 0.3f}, {"sz", 1.0f}, {"r", 0.0f}});
    const Function_ptr twisted      = make_function("twist", {box_function}, {{"angle", 360.0f}}, {{"axis", 1}});

    // Near the vertical edges the gradient exceeds the band width in voxels: without the
    // distance band whole leaves across the surface stay unwritten (volume about 0.1 of the box).
    {
        erhe::sdf::Sdf_scratch         scratch;
        const std::array<glm::vec3, 1> center{glm::vec3{1.0f, 0.0f, 1.0f}};
        const std::array<float, 1>     radius{create_info.voxel_size};
        std::array<float, 1>           lipschitz{0.0f};
        twisted->get_lipschitz(center, radius, lipschitz, scratch);
        ASSERT_GT(lipschitz[0], static_cast<float>(create_info.narrow_band_width));
    }

    const erhe::math::Aabb box = get_auto_box(create_info, *twisted, erhe::math::Aabb{});
    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, *twisted, box);
    EXPECT_FALSE(result.clipped);
    expect_closed_mesh(result.grid);

    // Twist preserves volume: the untwisted box.
    const float expected = 2.0f * 0.6f * 2.0f;
    EXPECT_NEAR(result.grid.get_volume(), expected, 0.02f * expected);
}

TEST(Sdf_rasterize, plane_gives_closed_clipped_mesh)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.05f, .narrow_band_width = 3};
    const Test_half_space  half_space{0.1f};
    const erhe::math::Aabb explicit_box = make_box(glm::vec3{0.0f}, 0.5f);
    const erhe::math::Aabb box = get_auto_box(create_info, half_space, explicit_box);
    EXPECT_EQ(box.min, explicit_box.min);
    EXPECT_EQ(box.max, explicit_box.max);

    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, half_space, box);
    EXPECT_TRUE(result.clipped);
    expect_closed_mesh(result.grid);

    // The box shrunk by the band, below the plane.
    const float background = create_info.voxel_size * static_cast<float>(create_info.narrow_band_width);
    const float side       = 1.0f - (2.0f * background);
    const float expected   = side * side * (0.1f - (-0.5f + background));
    EXPECT_NEAR(result.grid.get_volume(), expected, 0.05f * expected);
}

TEST(Sdf_rasterize, too_small_box_gives_closed_clipped_mesh)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.05f, .narrow_band_width = 3};
    const Function_ptr sphere = make_function("sdf3d_sphere", {}, {{"r", 0.4f}});
    const erhe::voxel::Function_rasterize_result result =
        erhe::voxel::Grid::from_function(create_info, *sphere, make_box(glm::vec3{0.0f}, 0.4f));
    EXPECT_TRUE(result.clipped);
    expect_closed_mesh(result.grid);
}

TEST(Sdf_rasterize, smooth_union_auto_box_loses_no_negative_sample)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const Function_ptr sphere = make_function("sdf3d_sphere", {}, {{"r", 0.25f}});
    const Function_ptr left   = make_function("sdf3d_translate", {sphere}, {{"x", -0.3f}});
    const Function_ptr right  = make_function("sdf3d_translate", {sphere}, {{"x",  0.3f}, {"y", 0.1f}});
    const Function_ptr blend  = make_function("sdf3d_smoothboolean", {left, right}, {{"k", 0.4f}});

    const erhe::math::Aabb box = get_auto_box(create_info, *blend, erhe::math::Aabb{});
    ASSERT_TRUE(box.is_valid_3d());
    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, *blend, box);
    EXPECT_FALSE(result.clipped);

    // Dense samples over the auto box grown by k; each clearly negative one is inside the grid.
    const float            voxel_size = create_info.voxel_size;
    const float            background = voxel_size * static_cast<float>(create_info.narrow_band_width);
    const erhe::math::Aabb region     = erhe::sdf::bounds_grown(box, 0.4f);
    const float            step       = 0.0173f;
    std::vector<glm::vec3> points;
    for (float x = region.min.x; x <= region.max.x; x += step) {
        for (float y = region.min.y; y <= region.max.y; y += step) {
            for (float z = region.min.z; z <= region.max.z; z += step) {
                points.push_back(glm::vec3{x, y, z});
            }
        }
    }
    std::vector<float>     distances(points.size());
    erhe::sdf::Sdf_scratch scratch;
    blend->evaluate(points, distances, {}, scratch);

    std::vector<float> grid_distances(points.size());
    result.grid.sample(points, grid_distances);
    std::size_t negative_count = 0;
    std::size_t outside_box    = 0;
    std::size_t lost           = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (distances[i] >= -voxel_size) {
            continue;
        }
        ++negative_count;
        const glm::vec3 p = points[i];
        if (glm::any(glm::lessThan(p, box.min + glm::vec3{background})) || glm::any(glm::greaterThan(p, box.max - glm::vec3{background}))) {
            ++outside_box;
        }
        if (grid_distances[i] >= 0.0f) {
            ++lost;
        }
    }
    EXPECT_GT(negative_count, 1000u);
    EXPECT_EQ(outside_box, 0u);
    EXPECT_EQ(lost, 0u);
    expect_closed_mesh(result.grid);
}

TEST(Sdf_rasterize, repeat_in_explicit_box)
{
    // Spheres of radius 0.1 at the cell centers k / 3; the box holds the 3 x 3 cells around the origin.
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const float        radius   = 0.1f;
    const Function_ptr sphere   = make_function("sdf3d_sphere", {}, {{"r", radius}});
    const Function_ptr repeated = make_function("sdf3d_repeat", {sphere}, {{"rx", 3.0f}, {"ry", 3.0f}});
    ASSERT_FALSE(repeated->is_exact());

    const erhe::math::Aabb explicit_box = make_box(glm::vec3{0.0f}, 0.55f);
    const erhe::math::Aabb box = get_auto_box(create_info, *repeated, explicit_box);
    EXPECT_EQ(box.min, explicit_box.min);
    EXPECT_EQ(box.max, explicit_box.max);

    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, *repeated, box);
    EXPECT_FALSE(result.clipped);
    expect_closed_mesh(result.grid);

    erhe::geometry::Geometry geometry{"rasterized"};
    result.grid.to_geometry(geometry);
    EXPECT_EQ(count_pieces(geometry), 9u);

    const float expected = 9.0f * (4.0f / 3.0f) * 3.14159265f * radius * radius * radius;
    EXPECT_NEAR(result.grid.get_volume(), expected, 0.05f * expected);
}

namespace {

auto make_grid_function(const erhe::voxel::Grid& grid) -> std::shared_ptr<const erhe::voxel::Grid_function>
{
    return std::make_shared<erhe::voxel::Grid_function>(std::make_shared<const erhe::voxel::Grid>(grid));
}

// Points on a lattice of spacing `step` over the box, offset off the voxel lattice.
auto make_lattice_points(const erhe::math::Aabb& box, const float step) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3> points;
    for (float x = box.min.x + (0.37f * step); x < box.max.x; x += step) {
        for (float y = box.min.y + (0.61f * step); y < box.max.y; y += step) {
            for (float z = box.min.z + (0.13f * step); z < box.max.z; z += step) {
                points.push_back(glm::vec3{x, y, z});
            }
        }
    }
    return points;
}

// Largest central-difference gradient length of the function over points whose distance is inside the band.
auto get_max_gradient(const erhe::sdf::Sdf_function& function, const std::vector<glm::vec3>& points, const float band, const float h) -> float
{
    erhe::sdf::Sdf_scratch scratch;
    float max_gradient = 0.0f;
    for (const glm::vec3& p : points) {
        if (std::abs(function.evaluate_point(p, scratch).x) >= band) {
            continue;
        }
        glm::vec3 gradient{0.0f};
        for (int axis = 0; axis < 3; ++axis) {
            glm::vec3 offset{0.0f};
            offset[axis] = h;
            gradient[axis] = (function.evaluate_point(p + offset, scratch).x - function.evaluate_point(p - offset, scratch).x) / (2.0f * h);
        }
        max_gradient = std::max(max_gradient, glm::length(gradient));
    }
    return max_gradient;
}

} // anonymous namespace

TEST(Sdf_grid_function, sampling_equals_grid_sample)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const erhe::voxel::Grid grid     = erhe::voxel::Grid::make_sphere(create_info, glm::vec3{0.1f, 0.0f, -0.05f}, 0.3f);
    const std::shared_ptr<const erhe::voxel::Grid_function> function = make_grid_function(grid);

    const std::vector<glm::vec3> points = make_lattice_points(make_box(glm::vec3{0.1f, 0.0f, -0.05f}, 0.45f), 0.031f);
    std::vector<float> distances(points.size());
    std::vector<float> ids      (points.size(), 7.0f);
    erhe::sdf::Sdf_scratch scratch;
    function->evaluate(points, distances, ids, scratch);
    for (std::size_t i = 0; i < points.size(); ++i) {
        EXPECT_EQ(distances[i], grid.sample(points[i])) << "point " << i;
        EXPECT_EQ(ids[i], 0.0f);
    }
    EXPECT_FALSE(function->is_exact());
    EXPECT_EQ(function->get_clamp_distance(), grid.get_background());
}

TEST(Sdf_grid_function, bounds_contain_negative_region)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 0.6f, 0.4f, 0.2f);
    const erhe::voxel::Grid grid = erhe::voxel::Grid::from_geometry(create_info, box_geometry);
    const std::shared_ptr<const erhe::voxel::Grid_function> function = make_grid_function(grid);

    const erhe::math::Aabb bounds = function->get_bounds();
    ASSERT_FALSE(erhe::sdf::is_unbounded(bounds));
    const std::vector<glm::vec3> points = make_lattice_points(make_box(glm::vec3{0.0f}, 0.6f), 0.017f);
    std::vector<float> distances(points.size());
    erhe::sdf::Sdf_scratch scratch;
    function->evaluate(points, distances, {}, scratch);
    std::size_t negative_count = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (distances[i] < 0.0f) {
            ++negative_count;
            const glm::vec3 p = points[i];
            EXPECT_TRUE(
                (p.x >= bounds.min.x) && (p.y >= bounds.min.y) && (p.z >= bounds.min.z) &&
                (p.x <= bounds.max.x) && (p.y <= bounds.max.y) && (p.z <= bounds.max.z)
            ) << "point " << i;
        }
    }
    EXPECT_GT(negative_count, 0u);

    // An empty grid has no negative region: a zero-size box, not unbounded.
    const std::shared_ptr<const erhe::voxel::Grid_function> empty = make_grid_function(erhe::voxel::Grid{create_info});
    EXPECT_FALSE(erhe::sdf::is_unbounded(empty->get_bounds()));
}

TEST(Sdf_grid_function, gradient_bounded_inside_band)
{
    // get_lipschitz() reports the trilinear bound sqrt(3); a smooth surface's band measures about 1,
    // sharp features more (doc/erhe/voxel.md "Grid function").
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const erhe::voxel::Grid grid = erhe::voxel::Grid::make_sphere(create_info, glm::vec3{0.0f}, 0.35f);
    const std::shared_ptr<const erhe::voxel::Grid_function> function = make_grid_function(grid);

    const std::array<glm::vec3, 1> center{glm::vec3{0.0f}};
    const std::array<float, 1>     radius{1.0f};
    std::array<float, 1>           lipschitz{0.0f};
    erhe::sdf::Sdf_scratch scratch;
    function->get_lipschitz(center, radius, lipschitz, scratch);
    EXPECT_EQ(lipschitz[0], std::sqrt(3.0f));

    const std::vector<glm::vec3> points = make_lattice_points(make_box(glm::vec3{0.0f}, 0.45f), 0.0097f);
    const float max_gradient = get_max_gradient(*function, points, grid.get_background(), 0.25f * create_info.voxel_size);
    EXPECT_GT(max_gradient, 0.9f);
    EXPECT_LE(max_gradient, 1.0f + 0.03f) << "max gradient " << max_gradient;

    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 0.6f, 0.4f, 0.2f);
    const erhe::voxel::Grid box_grid = erhe::voxel::Grid::from_geometry(create_info, box_geometry);
    const float box_max = get_max_gradient(*make_grid_function(box_grid), make_lattice_points(make_box(glm::vec3{0.0f}, 0.45f), 0.0097f), box_grid.get_background(), 0.25f * create_info.voxel_size);
    EXPECT_GT(box_max, 1.0f);              // edges and corners: about 1.2 measured
    EXPECT_LE(box_max, std::sqrt(3.0f));   // trilinear bound for samples with unit axis differences
}

TEST(Sdf_grid_function, rasterized_sphere_round_trips_volume)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const erhe::voxel::Grid sphere = erhe::voxel::Grid::make_sphere(create_info, glm::vec3{0.05f, -0.1f, 0.0f}, 0.4f);
    const std::shared_ptr<const erhe::voxel::Grid_function> function = make_grid_function(sphere);

    const erhe::math::Aabb box = get_auto_box(create_info, *function, erhe::math::Aabb{});
    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(create_info, *function, box);
    EXPECT_FALSE(result.clipped);
    EXPECT_NEAR(result.grid.get_volume(), sphere.get_volume(), 0.02f * sphere.get_volume());
    expect_closed_mesh(result.grid);
}

namespace {

// A box grid as a function, rasterized at a finer voxel size (under sdf3d_scale `scale`), against the
// box function rasterized directly: the same volume, a closed mesh and a band, not the clamp plateau.
void expect_grid_function_matches_box(const float voxel_ratio, const float scale)
{
    const erhe::voxel::Grid_create_info source_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 0.6f, 0.4f, 0.2f);
    const erhe::voxel::Grid box_grid = erhe::voxel::Grid::from_geometry(source_info, box_geometry);

    const Function_ptr box      = make_function("sdf3d_box", {}, {{"sx", 0.3f}, {"sy", 0.2f}, {"sz", 0.1f}, {"r", 0.0f}});
    const Function_ptr grid     = make_grid_function(box_grid);
    const Function_ptr direct   = (scale == 1.0f) ? box  : make_function("sdf3d_scale", {box},  {{"s", scale}});
    const Function_ptr function = (scale == 1.0f) ? grid : make_function("sdf3d_scale", {grid}, {{"s", scale}});
    ASSERT_EQ(function->get_clamp_distance(), scale * box_grid.get_background());

    const erhe::voxel::Grid_create_info create_info{.voxel_size = (scale * source_info.voxel_size) / voxel_ratio, .narrow_band_width = 3};
    const erhe::voxel::Function_rasterize_result reference = erhe::voxel::Grid::from_function(
        create_info, *direct, get_auto_box(create_info, *direct, erhe::math::Aabb{})
    );
    const erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(
        create_info, *function, get_auto_box(create_info, *function, erhe::math::Aabb{})
    );
    EXPECT_FALSE(result.clipped);
    expect_closed_mesh(result.grid);
    const float expected_volume = 0.6f * 0.4f * 0.2f * scale * scale * scale;
    EXPECT_NEAR(reference.grid.get_volume(), expected_volume, 0.01f * expected_volume);
    EXPECT_NEAR(result.grid.get_volume(), reference.grid.get_volume(), 0.03f * expected_volume);
    const double reference_count = static_cast<double>(reference.grid.get_active_voxel_count());
    const double active_count    = static_cast<double>(result.grid.get_active_voxel_count());
    EXPECT_LT(active_count, 1.5 * reference_count) << "active " << active_count << ", reference " << reference_count;

    // Near the surface the result follows the direct rasterization: no leaf at an edge or corner is lost.
    const float tolerance = 0.5f * scale * source_info.voxel_size;
    float       max_error = 0.0f;
    std::size_t near_count = 0;
    for (const glm::vec3& p : make_lattice_points(make_box(glm::vec3{0.0f}, 0.4f * scale), 0.25f * scale * source_info.voxel_size)) {
        const float d = reference.grid.sample(p);
        if (std::abs(d) >= (2.0f * create_info.voxel_size)) {
            continue;
        }
        ++near_count;
        max_error = std::max(max_error, std::abs(result.grid.sample(p) - d));
    }
    EXPECT_GT(near_count, 1000u);
    EXPECT_LE(max_error, tolerance) << "largest difference near the surface " << max_error;
    // Written leaves: the band around the surface, not every leaf of the clamp plateau that the culling keeps.
    EXPECT_LT(result.statistics.written_leaf_count, 3 * reference.statistics.written_leaf_count) // the band is sqrt(3) wider
        << "written " << result.statistics.written_leaf_count << ", reference " << reference.statistics.written_leaf_count;
}

} // anonymous namespace

TEST(Sdf_grid_function, same_voxels_stay_a_band)
{
    expect_grid_function_matches_box(1.0f, 1.0f);
}

TEST(Sdf_grid_function, finer_voxels_keep_box_edges)
{
    expect_grid_function_matches_box(4.0f, 1.0f);
    expect_grid_function_matches_box(8.0f, 1.0f);
}

TEST(Sdf_grid_function, scaled_keeps_box_edges)
{
    expect_grid_function_matches_box(4.0f, 3.0f);
}

TEST(Sdf_grid_function, band_propagates_through_tree)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const erhe::voxel::Grid sphere = erhe::voxel::Grid::make_sphere(create_info, glm::vec3{0.0f}, 0.3f);
    const Function_ptr      grid   = make_grid_function(sphere);
    const Function_ptr      ball   = make_function("sdf3d_sphere", {}, {{"r", 0.2f}});
    const float             band   = sphere.get_background();

    EXPECT_EQ(make_function("sdf3d_translate", {grid}, {{"x", 0.1f}})->get_clamp_distance(), band);
    EXPECT_EQ(make_function("sdf3d_scale", {grid}, {{"s", 2.0f}})->get_clamp_distance(), 2.0f * band);
    EXPECT_EQ(make_function("sdf3d_boolean", {ball, grid}, {})->get_clamp_distance(), band);
    EXPECT_TRUE(std::isinf(make_function("sdf3d_boolean", {ball, ball}, {})->get_clamp_distance()));
    EXPECT_NEAR(make_function("sdf3d_rounded", {grid}, {{"r", 0.01f}})->get_clamp_distance(), band - 0.01f, 1.0e-6f);
    // Used up: a rounding as wide as the band, a smooth blend over 4 / 5 of it, a morph between the ends.
    EXPECT_LE(make_function("sdf3d_rounded", {grid}, {{"r", band}})->get_clamp_distance(), 0.0f);
    EXPECT_GT(make_function("sdf3d_smoothboolean", {ball, grid}, {{"k", 0.7f * band}})->get_clamp_distance(), 0.0f);
    EXPECT_LE(make_function("sdf3d_smoothboolean", {ball, grid}, {{"k", 0.81f * band}})->get_clamp_distance(), 0.0f);
    EXPECT_LE(make_function("sdf3d_morph", {ball, grid}, {{"amount", 0.5f}})->get_clamp_distance(), 0.0f);
    EXPECT_TRUE(std::isinf(make_function("sdf3d_morph", {ball, grid}, {{"amount", 0.0f}})->get_clamp_distance()));
}
