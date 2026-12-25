// The numbers of a stage that no shape or animation can be made from: the prim stays, and what needs the number is left out.

#include "test_temporary_directory.hpp"

#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_usd/usd.hpp"

#include <gtest/gtest.h>

#include <fmt/format.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

namespace {

class Loaded_stage
{
public:
    explicit Loaded_stage(const std::string_view prims, const std::string_view metadata = {})
    {
        const std::filesystem::path path = erhe_usd_test::process_temporary_directory() / "numbers.usda";
        std::ofstream{path, std::ios::binary} << "#usda 1.0\n(\n    defaultPrim = \"prim\"\n" << metadata << ")\n" << prims;
        root   = std::make_shared<erhe::scene::Xform>("import_root");
        result = erhe::usd::load_usd(erhe::usd::Usd_load_arguments{.path = path, .root_node = root, .mesh_layer_id = 0});
    }

    [[nodiscard]] auto get_shape_count() const -> std::size_t
    {
        std::size_t count = 0;
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : result.data.meshes) {
            count += mesh->get_primitives().size();
        }
        return count;
    }

    std::shared_ptr<erhe::scene::Node> root;
    erhe::usd::Usd_load_result         result;
};

[[nodiscard]] auto make_shape(const std::string_view type, const std::string_view attributes) -> std::string
{
    return fmt::format("def {} \"prim\"\n{{\n{}\n}}\ndef Cube \"other\"\n{{\n    double size = 1\n}}\n", type, attributes);
}

TEST(Usd_unusable_numbers, a_shape_without_a_usable_size_has_no_geometry)
{
    class Case
    {
    public:
        const char* type;
        const char* attributes;
        std::size_t shape_count; // with the cube beside it
    };
    for (const Case& c : {
        Case{"Capsule",    "double radius = 0.5", 2},
        Case{"Capsule",    "double radius = 0",   1},
        Case{"Capsule",    "double radius = -1",  1},
        Case{"Capsule",    "double radius = nan", 1},
        Case{"Capsule_1",  "double radiusTop = 0\ndouble radiusBottom = 0.5", 1},
        Case{"Cone",       "double radius = 1",   2},
        Case{"Cone",       "double radius = 0",   1},
        Case{"Cone",       "double radius = nan", 1},
        Case{"Cone",       "double height = inf", 1},
        Case{"Cylinder",   "double radius = 0",   1},
        Case{"Cylinder_1", "double radiusTop = 0\ndouble radiusBottom = 0.5", 2},
        Case{"Cylinder_1", "double radiusTop = 0.5\ndouble radiusBottom = 0", 2},
        Case{"Cylinder_1", "double radiusTop = 0\ndouble radiusBottom = 0", 1},
        Case{"Sphere",     "double radius = nan", 1},
        Case{"Cube",       "double size = 1e300", 1}
    }) {
        const Loaded_stage stage{make_shape(c.type, c.attributes)};
        EXPECT_EQ(stage.result.error, "") << c.type << " " << c.attributes;
        EXPECT_EQ(stage.get_shape_count(), c.shape_count) << c.type << " " << c.attributes;
        EXPECT_EQ(stage.root->get_child_count(), 2u) << c.type << " " << c.attributes;
    }
}

TEST(Usd_unusable_numbers, a_time_sample_at_no_time_is_left_out)
{
    // A pivot stack is not translate, rotate, scale, so its samples are read at each time of all of them.
    for (const std::string_view time : {"12", "nan", "inf"}) {
        const Loaded_stage stage{fmt::format(R"(def Xform "prim"
{{
    float3 xformOp:rotateXYZ.timeSamples = {{ 0: (0, 0, 0), {}: (0, 45, 0), 24: (0, 90, 0) }}
    float3 xformOp:translate:pivot = (1, 0, 0)
    uniform token[] xformOpOrder = ["xformOp:translate:pivot", "xformOp:rotateXYZ", "!invert!xformOp:translate:pivot"]
}}
)", time)};
        EXPECT_EQ(stage.result.error, "") << time;
        for (const std::shared_ptr<erhe::scene::Animation>& animation : stage.result.data.animations) {
            for (const erhe::scene::Animation_sampler& sampler : animation->samplers) {
                for (const float timestamp : sampler.timestamps) {
                    EXPECT_TRUE(std::isfinite(timestamp)) << time;
                }
            }
        }
    }
}

TEST(Usd_unusable_numbers, stage_units_that_are_no_scale_have_their_fallback)
{
    const std::string cube = make_shape("Cube", "double size = 1");
    EXPECT_EQ(Loaded_stage(cube, "    metersPerUnit = 0.01\n    timeCodesPerSecond = 30\n").result.data.meters_per_unit, 0.01);
    const Loaded_stage stage{cube, "    metersPerUnit = 0\n    timeCodesPerSecond = 0\n"};
    EXPECT_EQ(stage.result.error, "");
    EXPECT_EQ(stage.result.data.meters_per_unit, 1.0);
    EXPECT_EQ(stage.result.data.time_codes.time_codes_per_second, 24.0);
}

} // namespace
