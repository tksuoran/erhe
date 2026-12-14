#include "gpu_test_fixture.hpp"

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_output.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/shader_stages.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

// doc/erhe/graphics.md "Portable programs".
namespace erhe::graphics::test {

namespace {

constexpr const char* c_vertex_source =
    "void main()\n"
    "{\n"
    "    vec2 positions[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));\n"
    "    gl_Position = vec4(positions[gl_VertexID], 0.0, 1.0);\n"
    "}\n";
constexpr const char* c_fragment_source =
    "void main()\n"
    "{\n"
    "    out_color = vec4(0.25, 0.5, 0.75, 1.0);\n"
    "}\n";
constexpr const char* c_broken_source = "this is not GLSL\n";

} // namespace

class Portable_program_test : public Gpu_test
{
public:
    [[nodiscard]] auto make_create_info(const std::string_view fragment_source) const -> Shader_stages_create_info
    {
        return Shader_stages_create_info{
            .name             = "portable_program",
            .fragment_outputs = &m_fragment_outputs,
            .no_vertex_input  = true,
            .shaders = {
                { Shader_type::vertex_shader,   std::string_view{c_vertex_source} },
                { Shader_type::fragment_shader, fragment_source }
            },
            .bind_group_layout = &m_layout
        };
    }

    Bind_group_layout m_layout{
        device(),
        Bind_group_layout_create_info{
            .bindings          = {},
            .debug_label       = erhe::utility::Debug_label{"portable program layout"},
            .uses_texture_heap = false
        }
    };
    Fragment_outputs m_fragment_outputs{
        { Fragment_output{ .name = "out_color", .type = Glsl_type::float_vec4, .location = 0 } }
    };
};

TEST_F(Portable_program_test, hash_follows_the_source)
{
    const Portable_program_source source = make_portable_program_source(make_create_info(c_fragment_source));
    ASSERT_EQ(source.stages.size(), 2u);
    EXPECT_EQ(source.get_hash(), make_portable_program_source(make_create_info(c_fragment_source)).get_hash());
    EXPECT_NE(source.get_hash(), make_portable_program_source(make_create_info(std::string{c_fragment_source} + "// more\n")).get_hash());
}

TEST_F(Portable_program_test, stage_modules_replace_the_compile)
{
    if (!uses_stage_modules(device())) {
        GTEST_SKIP() << "the backend compiles every program";
    }
    const Portable_program_source source = make_portable_program_source(make_create_info(c_fragment_source));
    std::vector<Shader_stage_module> modules = compile_portable_program(device(), source);
    ASSERT_EQ(modules.size(), 2u);

    // The fragment source does not compile, so a valid program is made of the modules.
    Shader_stages_create_info create_info = make_create_info(c_broken_source);
    create_info.stage_modules = std::move(modules);
    Shader_stages_prototype prototype = build_shader_stages(device(), create_info);
    ASSERT_TRUE(prototype.is_valid());
    const Shader_stages shader_stages{device(), std::move(prototype)};
    EXPECT_TRUE(shader_stages.is_valid());
}

TEST_F(Portable_program_test, a_stage_that_does_not_compile_gives_no_modules)
{
    EXPECT_TRUE(compile_portable_program(device(), make_portable_program_source(make_create_info(c_broken_source))).empty());
}

} // namespace erhe::graphics::test
