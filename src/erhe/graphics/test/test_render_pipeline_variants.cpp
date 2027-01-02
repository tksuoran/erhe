#include "gpu_test_fixture.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/texture.hpp"

#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_output.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/device.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <vector>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>

namespace erhe::graphics::test {

namespace {

constexpr const char* c_vertex_source = R"glsl(
void main()
{
    gl_Position = vec4(a_position, 0.0, 1.0);
}
)glsl";

constexpr const char* c_fragment_source = R"glsl(
void main()
{
    out_color = vec4(0.0, 1.0, 0.0, 1.0);
}
)glsl";

} // namespace

class Base_render_pipeline_variants : public Gpu_test
{
public:
    void SetUp() override
    {
        Gpu_test::SetUp();
        m_vertex_format.reset(new erhe::dataformat::Vertex_format{
            erhe::dataformat::Vertex_stream{
                0,
                { erhe::dataformat::Vertex_attribute{
                      .format      = erhe::dataformat::Format::format_32_vec2_float,
                      .usage_type  = erhe::dataformat::Vertex_attribute_usage::position,
                      .usage_index = 0
                  } }
            }
        });
        m_vertex_input = std::make_unique<Vertex_input_state>(device(), Vertex_input_state_data::make(*m_vertex_format));
        m_layout = std::make_unique<Bind_group_layout>(
            device(),
            Bind_group_layout_create_info{
                .bindings          = {},
                .debug_label       = erhe::utility::Debug_label{"variants empty layout"},
                .uses_texture_heap = false
            }
        );
        m_fragment_outputs.reset(new Fragment_outputs{
            { Fragment_output{ .name = "out_color", .type = Glsl_type::float_vec4, .location = 0 } }
        });
        Shader_stages_create_info shader_create_info{
            .name             = "variants",
            .fragment_outputs = m_fragment_outputs.get(),
            .vertex_format    = m_vertex_format.get(),
            .shaders = {
                { Shader_type::vertex_shader,   std::string_view{c_vertex_source}   },
                { Shader_type::fragment_shader, std::string_view{c_fragment_source} }
            },
            .bind_group_layout = m_layout.get()
        };
        Shader_stages_prototype prototype = build_shader_stages(device(), shader_create_info);
        ASSERT_TRUE(prototype.is_valid());
        m_shader_stages = std::make_unique<Shader_stages>(device(), std::move(prototype));
        m_reload_prototype = std::make_unique<Shader_stages_prototype>(build_shader_stages(device(), shader_create_info));

        m_output = make_color_target(16, 16);
        m_descriptor.color_attachments[0].texture       = m_output.get();
        m_descriptor.color_attachments[0].load_action   = Load_action::Clear;
        m_descriptor.color_attachments[0].store_action  = Store_action::Store;
        m_descriptor.color_attachments[0].usage_before  = Image_usage_flag_bit_mask::transfer_src;
        m_descriptor.color_attachments[0].layout_before = Image_layout::transfer_src_optimal;
        m_descriptor.color_attachments[0].usage_after   = Image_usage_flag_bit_mask::transfer_src;
        m_descriptor.color_attachments[0].layout_after  = Image_layout::transfer_src_optimal;
        m_descriptor.render_target_width  = 16;
        m_descriptor.render_target_height = 16;
        m_descriptor.debug_label = erhe::utility::Debug_label{"variants"};

        Base_render_pipeline_create_info base_create_info;
        base_create_info.input_assembly                   = Input_assembly_state::triangle;
        base_create_info.rasterization                    = Rasterization_state::cull_mode_none;
        base_create_info.depth_stencil.depth_test_enable  = false;
        base_create_info.depth_stencil.depth_write_enable = false;
        base_create_info.bind_group_layout                = m_layout.get();
        base_create_info.color_blend                      = &Color_blend_state::color_blend_disabled;
        m_base = std::make_unique<Base_render_pipeline>(device(), base_create_info);
        m_format = make_render_pass_format(m_descriptor);
    }

    void TearDown() override
    {
        m_base.reset();
        m_shader_stages.reset();
        m_reload_prototype.reset();
        Gpu_test::TearDown();
    }

    auto find(const Front_face_flip flip) const -> Render_pipeline*
    {
        return m_base->find_pipeline_for(m_format, m_shader_stages.get(), m_vertex_input.get(), m_vertex_format.get(), flip);
    }

    auto get(const Front_face_flip flip) -> Render_pipeline*
    {
        return m_base->get_pipeline_for(m_format, m_shader_stages.get(), m_vertex_input.get(), m_vertex_format.get(), flip);
    }

    std::unique_ptr<erhe::dataformat::Vertex_format> m_vertex_format;
    std::unique_ptr<Vertex_input_state>              m_vertex_input;
    std::unique_ptr<Bind_group_layout>               m_layout;
    std::unique_ptr<Fragment_outputs>                m_fragment_outputs;
    std::unique_ptr<Shader_stages>                   m_shader_stages;
    std::unique_ptr<Shader_stages_prototype>         m_reload_prototype;
    std::shared_ptr<Texture>                         m_output;
    Render_pass_descriptor                           m_descriptor;
    Render_pass_format                               m_format;
    std::unique_ptr<Base_render_pipeline>            m_base;
};

// A copy of a state may have other padding bytes than its original.
TEST(Render_pipeline_create_info_hash, padding_bytes_do_not_change_it)
{
    constexpr std::size_t padding_offset = offsetof(Rasterization_state, face_cull_enable) + sizeof(bool);
    static_assert(padding_offset < offsetof(Rasterization_state, cull_face_mode));

    Render_pipeline_create_info create_info;
    const uint64_t hash = create_info.get_hash();
    reinterpret_cast<unsigned char*>(&create_info.base.rasterization)[padding_offset] ^= 0xffu;
    EXPECT_EQ(create_info.get_hash(), hash);

    create_info.base.rasterization.face_cull_enable = !create_info.base.rasterization.face_cull_enable;
    EXPECT_NE(create_info.get_hash(), hash);
}

TEST_F(Base_render_pipeline_variants, find_is_null_before_and_equals_get_after)
{
    EXPECT_EQ(m_format.color_attachment_count, 1u);
    EXPECT_EQ(find(Front_face_flip::disabled), nullptr);
    EXPECT_EQ(find(Front_face_flip::disabled), nullptr);
    Render_pipeline* created = get(Front_face_flip::disabled);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(find(Front_face_flip::disabled), created);
    EXPECT_EQ(get(Front_face_flip::disabled), created);
    EXPECT_EQ(find(Front_face_flip::enabled), nullptr);
}

TEST_F(Base_render_pipeline_variants, descriptor_overload_returns_the_same_variant)
{
    Render_pipeline* created = get(Front_face_flip::disabled);
    ASSERT_NE(created, nullptr);
    Render_pipeline* by_descriptor = m_base->get_pipeline_for(
        m_descriptor, &Color_blend_state::color_blend_disabled, m_shader_stages.get(), m_vertex_input.get(), m_vertex_format.get()
    );
    EXPECT_EQ(by_descriptor, created);
}

TEST_F(Base_render_pipeline_variants, two_threads_creating_one_key_leave_one_variant)
{
    std::array<Render_pipeline*, 2> results{nullptr, nullptr};
    {
        std::thread t0{[&]() { results[0] = get(Front_face_flip::enabled); }};
        std::thread t1{[&]() { results[1] = get(Front_face_flip::enabled); }};
        t0.join();
        t1.join();
    }
    ASSERT_NE(results[0], nullptr);
    EXPECT_EQ(results[0], results[1]);
    EXPECT_EQ(find(Front_face_flip::enabled), results[0]);
    EXPECT_EQ(find(Front_face_flip::disabled), nullptr);
}

// The variant made before a reload is of the replaced shader modules.
TEST_F(Base_render_pipeline_variants, a_reload_of_the_stages_leaves_the_old_variant_unused)
{
    Render_pipeline* const before = get(Front_face_flip::disabled);
    ASSERT_NE(before, nullptr);
    ASSERT_TRUE(m_reload_prototype->is_valid());
    m_shader_stages->reload(std::move(*m_reload_prototype));
    EXPECT_EQ(find(Front_face_flip::disabled), nullptr);
    Render_pipeline* const after = get(Front_face_flip::disabled);
    ASSERT_NE(after, nullptr);
    EXPECT_NE(after, before);
    EXPECT_EQ(find(Front_face_flip::disabled), after);
}

class Recording_pipeline_observer : public IRender_pipeline_observer
{
public:
    void on_render_pipeline_created(Base_render_pipeline& base, const Render_pipeline_create_info& create_info) override
    {
        const std::lock_guard<std::mutex> lock{mutex};
        created_base  = &base;
        create_infos.push_back(create_info);
    }
    void on_base_render_pipeline_destroyed(Base_render_pipeline& base) override
    {
        const std::lock_guard<std::mutex> lock{mutex};
        destroyed.push_back(&base);
    }

    std::mutex                               mutex;
    Base_render_pipeline*                    created_base{nullptr};
    std::vector<Render_pipeline_create_info> create_infos;
    std::vector<Base_render_pipeline*>       destroyed;
};

class Render_pipeline_observer : public Base_render_pipeline_variants
{
public:
    void SetUp() override
    {
        Base_render_pipeline_variants::SetUp();
        device().add_render_pipeline_observer(m_observer);
    }

    void TearDown() override
    {
        device().remove_render_pipeline_observer(m_observer);
        Base_render_pipeline_variants::TearDown();
    }

    Recording_pipeline_observer m_observer;
};

TEST_F(Render_pipeline_observer, a_created_variant_is_observed_once)
{
    Render_pipeline* const created = get(Front_face_flip::disabled);
    ASSERT_NE(created, nullptr);
    EXPECT_EQ(get(Front_face_flip::disabled), created);
    EXPECT_EQ(find(Front_face_flip::disabled), created);
    ASSERT_EQ(m_observer.create_infos.size(), 1u);
    EXPECT_EQ(m_observer.created_base, m_base.get());
    EXPECT_EQ(m_observer.create_infos.front().shader_stages, m_shader_stages.get());

    std::array<Render_pipeline*, 2> results{nullptr, nullptr};
    {
        std::thread t0{[&]() { results[0] = get(Front_face_flip::enabled); }};
        std::thread t1{[&]() { results[1] = get(Front_face_flip::enabled); }};
        t0.join();
        t1.join();
    }
    EXPECT_EQ(m_observer.create_infos.size(), 2u);
}

TEST_F(Render_pipeline_observer, create_pipeline_like_returns_the_variant_get_pipeline_for_finds)
{
    ASSERT_TRUE(m_reload_prototype->is_valid());
    Shader_stages other_stages{device(), std::move(*m_reload_prototype)};

    // A state a draw can ask for: every override of the descriptor overload that changes it.
    const auto get_drawn = [this](const Shader_stages* stages) -> Render_pipeline* {
        return m_base->get_pipeline_for(
            m_descriptor, &Color_blend_state::color_blend_disabled, stages, m_vertex_input.get(), m_vertex_format.get(),
            true, true
        );
    };
    ASSERT_NE(get_drawn(m_shader_stages.get()), nullptr);
    ASSERT_EQ(m_observer.create_infos.size(), 1u);
    const Render_pipeline_create_info use = m_observer.create_infos.front();

    Render_pipeline* const like = m_base->create_pipeline_like(use, &other_stages);
    ASSERT_NE(like, nullptr);
    EXPECT_EQ(like->get_create_info().shader_stages, &other_stages);
    EXPECT_EQ(m_observer.create_infos.size(), 2u);
    EXPECT_EQ(get_drawn(&other_stages), like);
    EXPECT_EQ(m_base->create_pipeline_like(use, &other_stages), like);
    EXPECT_EQ(m_observer.create_infos.size(), 2u);
}

TEST_F(Render_pipeline_observer, a_destroyed_pipeline_is_observed_and_a_removed_observer_hears_nothing)
{
    ASSERT_NE(get(Front_face_flip::disabled), nullptr);
    Base_render_pipeline* const address = m_base.get();
    m_base.reset();
    ASSERT_EQ(m_observer.destroyed.size(), 1u);
    EXPECT_EQ(m_observer.destroyed.front(), address);

    device().remove_render_pipeline_observer(m_observer);
    {
        Base_render_pipeline_create_info create_info;
        Base_render_pipeline unobserved{device(), create_info};
    }
    EXPECT_EQ(m_observer.destroyed.size(), 1u);
}

} // namespace erhe::graphics::test
