// Tests for erhe::voxel::Grid::from_function (doc/erhe/voxel.md "Rasterizing a function").

#include "erhe_voxel/voxel.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"
#include "erhe_sdf/sdf_function.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>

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
        float,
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

} // anonymous namespace

TEST(Sdf_rasterize, sphere_matches_make_sphere)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.02f, .narrow_band_width = 3};
    const float        radius = 0.4f;
    const Function_ptr sphere = make_function("sdf3d_sphere", {}, {{"r", radius}});

    const erhe::math::Aabb box = erhe::voxel::get_function_auto_box(create_info, *sphere, erhe::math::Aabb{});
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

    // Dense reference: every leaf with a voxel inside the band.
    const float      voxel_size = create_info.voxel_size;
    const float      background = voxel_size * static_cast<float>(create_info.narrow_band_width);
    const glm::ivec3 index_min{glm::floor(box.min / voxel_size)};
    const glm::ivec3 index_max{glm::ceil (box.max / voxel_size)};
    std::set<std::tuple<int, int, int>> reference_leaves;
    erhe::sdf::Sdf_scratch  scratch;
    std::vector<glm::vec3>  row;
    std::vector<float>      distances;
    for (int x = index_min.x; x <= index_max.x; ++x) {
        for (int y = index_min.y; y <= index_max.y; ++y) {
            row.clear();
            for (int z = index_min.z; z <= index_max.z; ++z) {
                row.push_back(glm::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} * voxel_size);
            }
            distances.resize(row.size());
            twisted->evaluate(row, distances, {}, scratch);
            for (std::size_t i = 0; i < row.size(); ++i) {
                if (std::abs(distances[i]) < background) {
                    const int z = index_min.z + static_cast<int>(i);
                    reference_leaves.insert({x & ~7, y & ~7, z & ~7});
                }
            }
        }
    }
    EXPECT_EQ(result.statistics.written_leaf_count, static_cast<std::int64_t>(reference_leaves.size()));
    EXPECT_LT(result.statistics.kept_leaf_count, result.statistics.block_count * 64);
}

TEST(Sdf_rasterize, plane_gives_closed_clipped_mesh)
{
    const erhe::voxel::Grid_create_info create_info{.voxel_size = 0.05f, .narrow_band_width = 3};
    const Test_half_space  half_space{0.1f};
    const erhe::math::Aabb explicit_box = make_box(glm::vec3{0.0f}, 0.5f);
    const erhe::math::Aabb box = erhe::voxel::get_function_auto_box(create_info, half_space, explicit_box);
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

    const erhe::math::Aabb box = erhe::voxel::get_function_auto_box(create_info, *blend, erhe::math::Aabb{});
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
