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

class Sdf_grid_glsl : public erhe::graphics::test::Sdf_gpu_test
{
protected:
    void SetUp() override
    {
        Sdf_gpu_test::SetUp();
        initialize_voxel_gpu_test_once();
    }
};

TEST_F(Sdf_grid_glsl, cross_check)
{
    const std::shared_ptr<const Grid> sphere = std::make_shared<const Grid>(
        Grid::make_sphere(Grid_create_info{.voxel_size = 0.05f}, glm::vec3{0.1f, -0.2f, 0.05f}, 0.5f)
    );
    erhe::geometry::Geometry box_geometry{"box"};
    erhe::geometry::shapes::make_box(box_geometry.get_mesh(), 1.0f, 0.6f, 0.4f);
    const std::shared_ptr<const Grid> box = std::make_shared<const Grid>(Grid::from_geometry(Grid_create_info{.voxel_size = 0.03f}, box_geometry));
    ASSERT_FALSE(sphere->is_empty());
    ASSERT_FALSE(box->is_empty());

    const std::shared_ptr<const Grid_function> sphere_leaf = std::make_shared<const Grid_function>(sphere);
    const std::shared_ptr<const Grid_function> box_leaf    = std::make_shared<const Grid_function>(box);

    // D17 first bullet: each leaf alone over its bounds grown by twice the background, within 1e-3 voxel.
    for (const std::shared_ptr<const Grid_function>& leaf : {sphere_leaf, box_leaf}) {
        const Grid&            grid       = *leaf->get_grid();
        const float            voxel_size = grid.get_voxel_size();
        const erhe::math::Aabb bounds     = leaf->get_bounds();
        const glm::vec3        grow{2.0f * grid.get_background()};
        const std::string      label = "Sdf_grid_glsl.cross_check leaf, voxel size " + std::to_string(voxel_size);
        SCOPED_TRACE(label);
        const erhe::graphics::test::Sdf_cross_check_result result = expect_sdf_map_matches(
            *leaf, make_points(bounds.min - grow, bounds.max + grow), 1.0e-3f * voxel_size, label, get_log()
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
            .function           = make_sdf_node("twist", {box_leaf}, {{"axis", sdf_int(1)}, {"angle", sdf_float(90.0f)}}),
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
    const float tolerance = 1.0e-4f * (2.0f * c_half_extent);
    for (const Test_tree& tree : trees) {
        SCOPED_TRACE(tree.label);
        erhe::sdf::Sdf_glsl_emitter emitter;
        EXPECT_EQ(emitter.emit(*tree.function).buffer_entries.size(), tree.buffer_entry_count);
        expect_sdf_map_matches(*tree.function, positions, tolerance, "Sdf_grid_glsl.cross_check " + tree.label, get_log());
    }
}

} // namespace erhe::voxel::test
