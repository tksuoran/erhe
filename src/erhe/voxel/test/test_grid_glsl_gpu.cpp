// The GLSL form of Grid_function against evaluate() (doc/erhe/voxel.md "Grid function";
// D17 of doc/plans/geometry_graph/nanovdb_preview.md).

#include "sdf_test_nodes.hpp"
#include "voxel_gpu_test_setup.hpp"

#include "gpu_test_sdf.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_log/log.hpp"
#include "erhe_sdf/sdf_glsl_emitter.hpp"
#include "erhe_voxel/grid_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <algorithm>
#include <vector>

namespace erhe::voxel::test {

namespace {

constexpr std::size_t c_point_count = 1u << 18u;
constexpr float       c_half_extent = 1.0f; // the tree point set fills [-1, 1]^3

auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> logger = []() {
        std::shared_ptr<spdlog::logger> result = erhe::log::make_logger("erhe.voxel.sdf_gpu_test");
        result->set_level(spdlog::level::info);
        return result;
    }();
    return *logger;
}

[[nodiscard]] auto make_points(const glm::vec3 min_corner, const glm::vec3 max_corner) -> std::vector<glm::vec3>
{
    std::vector<glm::vec3>                points(c_point_count);
    std::mt19937                          random{12345u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (glm::vec3& point : points) {
        point = min_corner + ((max_corner - min_corner) * glm::vec3{unit(random), unit(random), unit(random)});
    }
    return points;
}

class Test_tree
{
public:
    std::string      label;
    Sdf_function_ptr function;
    std::size_t      buffer_entry_count{0};
};

} // anonymous namespace

class Sdf_grid_glsl : public erhe::graphics::test::Sdf_gpu_test, public ::testing::WithParamInterface<Nanovdb_value_type>
{
protected:
    void SetUp() override
    {
        Sdf_gpu_test::SetUp();
        initialize_voxel_gpu_test_once();
    }
};

namespace {

// The CPU bound of the quantization of each value type, in voxels (Nanovdb.sample_matches_grid).
[[nodiscard]] auto get_quantization_voxels(const Nanovdb_value_type value_type) -> float
{
    switch (value_type) {
        case Nanovdb_value_type::float32: return 0.0f;
        case Nanovdb_value_type::half16:  return 0.01f;
        case Nanovdb_value_type::fp8:     return 0.03f;
        default:                          return 1.0e-3f;
    }
}

[[nodiscard]] auto get_value_type_name(const Nanovdb_value_type value_type) -> const char*
{
    switch (value_type) {
        case Nanovdb_value_type::float32: return "float32";
        case Nanovdb_value_type::half16:  return "half16";
        case Nanovdb_value_type::fp8:     return "fp8";
        default:                          return "fp16";
    }
}

} // anonymous namespace

TEST_P(Sdf_grid_glsl, cross_check)
{
    const std::shared_ptr<const Grid> sphere = std::make_shared<const Grid>(
        Grid::make_sphere(Grid_create_info{.voxel_size = 0.05f}, glm::vec3{0.1f, -0.2f, 0.05f}, 0.5f)
    );
    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 1.0f, 0.6f, 0.4f);
    const std::shared_ptr<const Grid> box = std::make_shared<const Grid>(Grid::from_geometry(Grid_create_info{.voxel_size = 0.03f}, box_geometry));
    ASSERT_FALSE(sphere->is_empty());
    ASSERT_FALSE(box->is_empty());

    const std::shared_ptr<const Grid_function> sphere_leaf = std::make_shared<const Grid_function>(sphere, GetParam());
    const std::shared_ptr<const Grid_function> box_leaf    = std::make_shared<const Grid_function>(box, GetParam());

    // D17 first bullet: each leaf alone over its bounds grown by twice the background, within 1e-3 voxel.
    for (const std::shared_ptr<const Grid_function>& leaf : {sphere_leaf, box_leaf}) {
        const Grid&            grid       = *leaf->get_grid();
        const float            voxel_size = grid.get_voxel_size();
        const erhe::math::Aabb bounds     = leaf->get_bounds();
        const glm::vec3        grow{2.0f * grid.get_background()};
        const std::string      label = "Sdf_grid_glsl.cross_check leaf, voxel size " + std::to_string(voxel_size);
        SCOPED_TRACE(label);
        const erhe::graphics::test::Sdf_cross_check_result result = expect_sdf_map_matches(
            *leaf, make_points(bounds.min - grow, bounds.max + grow), (1.0e-3f + get_quantization_voxels(GetParam())) * voxel_size, label, get_log()
        );
        get_log().info("{}: max error {:.3g} voxel", label, result.max_difference / voxel_size);
    }

    // D17 second bullet: trees over the leaves, by the rule of Sdf_glsl.cross_check.
    const Sdf_function_ptr analytic_sphere = make_sdf_node("sdf3d_sphere", {}, {{"r", sdf_float(0.35f)}});
    const Sdf_function_ptr analytic_box    = make_sdf_node("sdf3d_box",    {}, {});
    const std::vector<Test_tree> trees{
        Test_tree{
            .label              = "translate",
            .function           = make_sdf_node("sdf3d_translate", {sphere_leaf}, {{"x", sdf_float(0.2f)}, {"y", sdf_float(-0.1f)}, {"z", sdf_float(0.3f)}}),
            .buffer_entry_count = 1
        },
        Test_tree{
            .label              = "scale",
            .function           = make_sdf_node("sdf3d_scale", {box_leaf}, {{"s", sdf_float(1.5f)}}),
            .buffer_entry_count = 1
        },
        Test_tree{
            .label              = "twist",
            .function           = make_sdf_node("sdf3d_twist", {box_leaf}, {{"axis", sdf_int(1)}, {"angle", sdf_float(90.0f)}}),
            .buffer_entry_count = 1
        },
        Test_tree{
            .label              = "smooth union with a sphere",
            .function           = make_sdf_node("sdf3d_smoothboolean", {sphere_leaf, analytic_sphere}, {}),
            .buffer_entry_count = 1
        },
        Test_tree{
            .label              = "smooth union with a box, translated",
            .function           = make_sdf_node(
                "sdf3d_translate",
                {make_sdf_node("sdf3d_smoothboolean", {box_leaf, analytic_box}, {{"k", sdf_float(0.1f)}})},
                {{"x", sdf_float(-0.15f)}}
            ),
            .buffer_entry_count = 1
        },
        Test_tree{
            .label              = "union of two grids of different voxel sizes",
            .function           = make_sdf_node("sdf3d_boolean", {sphere_leaf, box_leaf}, {}),
            .buffer_entry_count = 2
        },
        Test_tree{
            .label              = "subtraction of one grid function from itself translated",
            .function           = make_sdf_node(
                "sdf3d_boolean",
                {sphere_leaf, make_sdf_node("sdf3d_translate", {sphere_leaf}, {{"x", sdf_float(0.3f)}})},
                {{"op", sdf_int(1)}}
            ),
            .buffer_entry_count = 1
        }
    };
    const std::vector<glm::vec3> positions = make_points(glm::vec3{-c_half_extent}, glm::vec3{c_half_extent});
    const float tolerance = (1.0e-4f * (2.0f * c_half_extent)) + (get_quantization_voxels(GetParam()) * 0.05f * 1.5f);
    for (const Test_tree& tree : trees) {
        SCOPED_TRACE(tree.label);
        erhe::sdf::Sdf_glsl_emitter emitter;
        EXPECT_EQ(emitter.emit(*tree.function).buffer_entries.size(), tree.buffer_entry_count);
        expect_sdf_map_matches(*tree.function, positions, tolerance, "Sdf_grid_glsl.cross_check " + tree.label, get_log());
    }
}

INSTANTIATE_TEST_SUITE_P(
    value_types,
    Sdf_grid_glsl,
    ::testing::Values(Nanovdb_value_type::float32, Nanovdb_value_type::half16, Nanovdb_value_type::fp8, Nanovdb_value_type::fp16),
    [](const ::testing::TestParamInfo<Nanovdb_value_type>& info) -> std::string { return get_value_type_name(info.param); }
);

// D5 of doc/plans/geometry_graph/nanovdb_preview.md: per value type and grid, the buffer size, the
// largest error against Grid::sample in voxels and the GPU samples per second. A measurement, run on request
// (--gtest_also_run_disabled_tests); cross_check asserts the error.
TEST_P(Sdf_grid_glsl, DISABLED_value_type_table)
{
    for (const char* shape : {"sphere", "box"}) {
        for (const float voxel_size : {0.02f, 0.01f, 0.005f}) {
            std::shared_ptr<const Grid> grid;
            if (std::string_view{shape} == "sphere") {
                grid = std::make_shared<const Grid>(
                    Grid::make_sphere(Grid_create_info{.voxel_size = voxel_size}, glm::vec3{0.1f, -0.2f, 0.05f}, 0.5f)
                );
            } else {
                erhe::geometry::Geometry box_geometry{"box"};
                erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 1.0f, 0.6f, 0.4f);
                grid = std::make_shared<const Grid>(Grid::from_geometry(Grid_create_info{.voxel_size = voxel_size}, box_geometry));
            }
            ASSERT_FALSE(grid->is_empty());
            const std::size_t buffer_bytes = grid->to_nanovdb(GetParam()).size() * sizeof(uint32_t);
            const Grid_function    leaf{grid, GetParam()};
            const erhe::math::Aabb bounds = leaf.get_bounds();
            const glm::vec3        grow{2.0f * grid->get_background()};
            const std::string      label = std::string{"Sdf_grid_glsl.value_type_table "} + get_value_type_name(GetParam()) + " " + shape;
            // Loose tolerance (one voxel): the table reports the error, the cross_check test asserts it.
            double best_rate = 0.0;
            double max_error = 0.0;
            for (int repeat = 0; repeat < 5; ++repeat) {
                const erhe::graphics::test::Sdf_cross_check_result result = expect_sdf_map_matches(
                    leaf, make_points(bounds.min - grow, bounds.max + grow), voxel_size, label, get_log()
                );
                best_rate = std::max(best_rate, static_cast<double>(result.gpu_samples_per_second));
                max_error = std::max(max_error, static_cast<double>(result.max_difference) / voxel_size);
            }
            get_log().info(
                "TABLE {} voxel_size {} bytes {} max_error_voxel {:.4g} gpu_samples_per_s {:.4g}",
                label, voxel_size, buffer_bytes, max_error, best_rate
            );
        }
    }
}

} // namespace erhe::voxel::test
