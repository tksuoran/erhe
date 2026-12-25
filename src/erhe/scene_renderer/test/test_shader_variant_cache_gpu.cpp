// Shader_variant_cache used by two threads at once, as the render phase and the previews of the prepare phase use it
// (doc/erhe/shader_variants.md).

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_primitive/material.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <thread>

namespace erhe::scene_renderer::test {

class Shader_variant_cache_gpu_test : public erhe::graphics::test::Gpu_test
{
};

TEST_F(Shader_variant_cache_gpu_test, two_threads_get_the_same_stages)
{
    if (!device().supports_worker_contexts()) {
        GTEST_SKIP() << "no worker contexts in this configuration";
    }
    initialize_scene_renderer_test_logging();
    Mesh_memory_config       mesh_memory_config{};
    Mesh_memory              mesh_memory{mesh_memory_config, device()};
    Program_interface_config program_interface_config{};
    program_interface_config.shader_paths = {std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders"};
    Program_interface        program_interface{device(), mesh_memory, program_interface_config};
    Shader_variant_cache     cache{device(), program_interface};

    constexpr std::size_t key_count = 12;
    using Stages = std::array<const erhe::graphics::Reloadable_shader_stages*, key_count>;
    std::array<Stages, 2>                  results{};
    const erhe::primitive::Material        material{std::string_view{"plain"}};
    const erhe::dataformat::Vertex_format& format = mesh_memory.vertex_format_not_skinned;
    const auto get_all = [&](Stages& out) {
        for (std::size_t i = 0; i < key_count; ++i) {
            Shader_key environment{};
            environment.set(Shader_int::SHADER_DEBUG, static_cast<uint32_t>(i));
            out[i] = cache.get(environment.derive(&material, &format, Vertex_space::node, Vertex_motion::rest), &format);
        }
    };
    std::thread other{
        [&]() {
            const erhe::graphics::Scoped_worker_context worker_context{device()};
            get_all(results[1]);
        }
    };
    get_all(results[0]);
    other.join();
    for (std::size_t i = 0; i < key_count; ++i) {
        EXPECT_NE(results[0][i], nullptr) << "key " << i;
        EXPECT_EQ(results[0][i], results[1][i]) << "key " << i;
    }
}

} // namespace erhe::scene_renderer::test
