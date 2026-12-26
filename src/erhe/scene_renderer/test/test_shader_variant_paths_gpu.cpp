// The resolution paths of Shader_variant_cache: a key draws with its generic shader, its specialized variant builds on an
// executor and replaces it at a frame boundary with its pipeline made (doc/erhe/shader_variants.md "Resolution paths").

#include "gpu_test_fixture.hpp"
#include "scene_renderer_test_logging.hpp"

#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_task/executor.hpp"
#include "erhe_task/task_log.hpp"

#include <gtest/gtest.h>
#include <taskflow/taskflow.hpp>

#include <filesystem>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

namespace erhe::scene_renderer::test {

namespace {

class Recording_listener : public IShader_variant_listener
{
public:
    void on_variants_changed(const std::span<const Shader_variant_change> changes) override
    {
        changes_seen.insert(changes_seen.end(), changes.begin(), changes.end());
    }

    std::vector<Shader_variant_change> changes_seen;
};

}

class Shader_variant_paths : public erhe::graphics::test::Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        initialize_scene_renderer_test_logging();
        static std::once_flag s_task_logging;
        std::call_once(s_task_logging, []() { erhe::task::initialize_logging(); });

        m_mesh_memory = std::make_unique<Mesh_memory>(m_mesh_memory_config, device());
        m_program_interface_config.shader_paths = {std::filesystem::path{ERHE_SCENE_RENDERER_TEST_REPO_ROOT} / "res" / "shaders"};
        m_program_interface = std::make_unique<Program_interface>(device(), *m_mesh_memory, m_program_interface_config);
        m_executor = erhe::task::make_executor(erhe::task::Executor_create_info{.name = "Variant build", .thread_count = 2});
        m_cache    = std::make_unique<Shader_variant_cache>(device(), *m_program_interface);
        m_pipeline = std::make_unique<erhe::graphics::Base_render_pipeline>(
            device(),
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label       = erhe::utility::Debug_label{"shader variant paths"},
                .input_assembly    = erhe::graphics::Input_assembly_state::triangle,
                .rasterization     = erhe::graphics::Rasterization_state::cull_mode_back_ccw,
                .depth_stencil     = erhe::graphics::Depth_stencil_state::depth_test_enabled_stencil_test_disabled(device().get_reverse_depth()),
                .bind_group_layout = m_program_interface->bind_group_layout.get(),
                .color_blend       = &erhe::graphics::Color_blend_state::color_blend_disabled
            }
        );
        m_format.color_attachment_count      = 1;
        m_format.color_attachment_formats[0] = erhe::dataformat::Format::format_8_vec4_srgb;
        m_format.depth_attachment_format     = erhe::dataformat::Format::format_d32_sfloat;
    }

    void TearDown() override
    {
        m_pipeline.reset();
        m_cache.reset();
        m_executor.reset();
        m_program_interface.reset();
        m_mesh_memory.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto vertex_input() -> const Vertex_input_entry&
    {
        return m_mesh_memory->get_vertex_input_from_vertex_format(m_mesh_memory->vertex_format_not_skinned);
    }

    [[nodiscard]] auto make_key() -> Shader_key
    {
        return Shader_key{}.derive(&m_material, &vertex_input().vertex_format, Vertex_space::node, Vertex_motion::rest);
    }

    // The pipeline a draw of stages makes; the cache records it as a use of the generic shader.
    [[nodiscard]] auto draw_pipeline(const erhe::graphics::Reloadable_shader_stages* stages) -> erhe::graphics::Render_pipeline*
    {
        const Vertex_input_entry& entry = vertex_input();
        return m_pipeline->get_pipeline_for(m_format, &stages->shader_stages, entry.vertex_input.get(), &entry.vertex_format, erhe::graphics::Front_face_flip::disabled);
    }

    [[nodiscard]] auto find_pipeline(const erhe::graphics::Reloadable_shader_stages* stages) -> erhe::graphics::Render_pipeline*
    {
        const Vertex_input_entry& entry = vertex_input();
        return m_pipeline->find_pipeline_for(m_format, &stages->shader_stages, entry.vertex_input.get(), &entry.vertex_format, erhe::graphics::Front_face_flip::disabled);
    }

    void use_generic_then_specialized()
    {
        m_cache->set_build_executor(*m_executor, 1);
        m_cache->set_path(Shader_variant_path::generic_then_specialized);
        m_cache->frame_boundary(0, Shader_variant_pace::within_budget);
        ASSERT_EQ(m_cache->get_path(), Shader_variant_path::generic_then_specialized);
    }

    Mesh_memory_config                                    m_mesh_memory_config{};
    Program_interface_config                              m_program_interface_config{};
    std::unique_ptr<Mesh_memory>                          m_mesh_memory;
    std::unique_ptr<Program_interface>                    m_program_interface;
    std::unique_ptr<tf::Executor>                         m_executor;
    std::unique_ptr<Shader_variant_cache>                 m_cache;
    std::unique_ptr<erhe::graphics::Base_render_pipeline> m_pipeline;
    erhe::graphics::Render_pass_format                    m_format{};
    const erhe::primitive::Material                       m_material{std::string_view{"plain"}};
};

TEST_F(Shader_variant_paths, specialized_only_builds_before_use)
{
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    EXPECT_FALSE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 1u);
    EXPECT_EQ(counts.generic,   0u);
    EXPECT_EQ(counts.queued,    0u);
    EXPECT_EQ(counts.stand_in,  0u);
    m_cache->release(resolution.variant);
}

TEST_F(Shader_variant_paths, stand_in_then_specialized)
{
    use_generic_then_specialized();
    Recording_listener listener;
    m_cache->add_listener(listener);

    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.stages, nullptr);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_TRUE(resolution.stand_in);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued);
    EXPECT_EQ(m_cache->get_counts().generic, 1u);
    ASSERT_NE(draw_pipeline(resolution.stages), nullptr);

    m_cache->frame_boundary(1, Shader_variant_pace::within_budget);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    EXPECT_TRUE(listener.changes_seen.empty());
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages) << "built, not yet published";

    m_cache->frame_boundary(2, Shader_variant_pace::within_budget);
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::published);
    ASSERT_EQ(listener.changes_seen.size(), 1u);
    const Shader_variant_change& change = listener.changes_seen.front();
    EXPECT_EQ(change.variant, resolution.variant);
    EXPECT_FALSE(change.stand_in);
    ASSERT_NE(change.stages, nullptr);
    EXPECT_NE(change.stages, resolution.stages);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), change.stages);
    EXPECT_NE(find_pipeline(change.stages), nullptr) << "the build makes the pipeline of the recorded use";

    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.published, 1u);
    EXPECT_EQ(counts.stand_in,  0u);
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u);

    m_cache->release(resolution.variant);
    m_cache->remove_listener(listener);
}

TEST_F(Shader_variant_paths, generic_only_builds_nothing)
{
    m_cache->set_build_executor(*m_executor, 1);
    m_cache->set_path(Shader_variant_path::generic_only);
    m_cache->frame_boundary(0, Shader_variant_pace::within_budget);

    const erhe::graphics::Reloadable_shader_stages* const stages = m_cache->get(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(stages, nullptr);
    for (uint64_t frame = 1; frame < 4; ++frame) {
        m_cache->frame_boundary(frame, Shader_variant_pace::within_budget);
    }
    m_cache->wait_for_builds();
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.queued + counts.building + counts.built + counts.published, 0u);
    EXPECT_EQ(counts.stand_in, 1u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), stages);
}

TEST_F(Shader_variant_paths, over_budget_frame_starts_no_build)
{
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);

    m_cache->frame_boundary(1, Shader_variant_pace::over_budget);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::queued);

    m_cache->frame_boundary(2, Shader_variant_pace::within_budget);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::built);
    m_cache->release(resolution.variant);
}

TEST_F(Shader_variant_paths, stop_builds_empties_the_queue)
{
    use_generic_then_specialized();
    const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
    ASSERT_NE(resolution.variant, nullptr);
    EXPECT_EQ(m_cache->get_counts().queued, 1u);

    m_cache->stop_builds();
    EXPECT_EQ(m_cache->get_state(*resolution.variant), Shader_variant_state::unbuilt);
    m_cache->frame_boundary(1, Shader_variant_pace::within_budget);
    m_cache->wait_for_builds();
    const Shader_variant_counts counts = m_cache->get_counts();
    EXPECT_EQ(counts.queued + counts.building + counts.built, 0u);
    EXPECT_EQ(m_cache->get(make_key(), &vertex_input().vertex_format), resolution.stages);
    m_cache->release(resolution.variant);
}

TEST_F(Shader_variant_paths, unheld_entry_of_need_none_returns_to_unbuilt)
{
    use_generic_then_specialized();
    Shader_variant* variant = nullptr;
    {
        const Shader_variant_resolution resolution = m_cache->acquire(make_key(), &vertex_input().vertex_format);
        variant = resolution.variant;
        ASSERT_NE(variant, nullptr);
        m_cache->release(variant);
    }
    // Never drawn, no holder, no walk tag: the next choice drops it.
    m_cache->frame_boundary(1, Shader_variant_pace::within_budget);
    m_cache->wait_for_builds();
    EXPECT_EQ(m_cache->get_state(*variant), Shader_variant_state::unbuilt);

    // A resolution by get() stamps the entry and queues it again.
    static_cast<void>(m_cache->get(make_key(), &vertex_input().vertex_format));
    EXPECT_EQ(m_cache->get_state(*variant), Shader_variant_state::queued);
}

} // namespace erhe::scene_renderer::test
