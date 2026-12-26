#include "gpu_test_environment.hpp"
#include "gpu_test_fixture.hpp"

#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/enums.hpp"
#include "erhe_graphics/fragment_output.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/color_blend_state.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/texture_heap.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Texture_heap on the Vulkan paths; ERHE_VULKAN_DISABLE=descriptorIndexing runs the cases on the sampler array.
// Every draw fills one column of the target with the one texel of the texture that its uniform block names.

namespace erhe::graphics::test {

namespace {

constexpr int         c_column_count  = 8;
constexpr std::size_t c_params_stride = 256; // no device needs a larger uniform buffer offset alignment
constexpr std::size_t c_params_size   = 16;

constexpr std::string_view c_vertex_source = R"glsl(
layout(location = 0) flat out uint v_texture_index;
void main()
{
    vec2 position   = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    v_texture_index = Params.texture_handle.x;
    gl_Position     = vec4(position, 0.0, 1.0);
}
)glsl";

constexpr std::string_view c_fragment_source = R"glsl(
layout(location = 0) flat in uint v_texture_index;
void main()
{
    out_color = texture(erhe_texture_heap[v_texture_index], vec2(0.5));
}
)glsl";

using Color = std::array<uint8_t, 4>;

constexpr Color c_clear_color   {   0u, 0u,   0u,   0u };
constexpr Color c_fallback_color{ 255u, 0u, 255u, 255u };

[[nodiscard]] auto get_color(const int index) -> Color
{
    return Color{ static_cast<uint8_t>(10 + (index * 20)), static_cast<uint8_t>(200 - (index * 20)), static_cast<uint8_t>(index), 255u };
}

} // anonymous namespace

class Texture_heap_vulkan : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        Device& graphics_device = device();

        m_params_block = std::make_unique<Shader_resource>(
            graphics_device,
            Shader_resource::Block_create_info{ .name = "Params", .binding_point = 0, .type = Shader_resource::Type::uniform_block }
        );
        m_params_block->add_uvec2("texture_handle");
        m_layout = std::make_unique<Bind_group_layout>(
            graphics_device,
            Bind_group_layout_create_info{
                .bindings    = { Bind_group_layout_binding{ .binding_point = 0u, .type = Binding_type::uniform_buffer, .stage_flags = Shader_stage_flags::vertex } },
                .debug_label = erhe::utility::Debug_label{"texture heap test layout"}
            }
        );
        m_sampler = std::make_unique<Sampler>(
            graphics_device,
            Sampler_create_info{
                .min_filter  = Filter::nearest,
                .mag_filter  = Filter::nearest,
                .mipmap_mode = Sampler_mipmap_mode::not_mipmapped,
                .debug_label = erhe::utility::Debug_label{"texture heap test sampler"}
            }
        );
        m_fallback = make_texture(c_fallback_color, "texture heap test fallback");
        for (int i = 0; i < c_column_count; ++i) {
            m_textures.push_back(make_texture(get_color(i), "texture heap test texture"));
        }
        m_params = make_host_buffer(c_params_stride * c_column_count, Buffer_usage::uniform, "texture heap test params");
        m_target = make_color_target(c_column_count, 1);

        m_descriptor.color_attachments[0].texture       = m_target.get();
        m_descriptor.color_attachments[0].clear_value   = std::array<double, 4>{ 0.0, 0.0, 0.0, 0.0 };
        m_descriptor.color_attachments[0].load_action   = Load_action::Clear;
        m_descriptor.color_attachments[0].store_action  = Store_action::Store;
        m_descriptor.color_attachments[0].usage_before  = Image_usage_flag_bit_mask::transfer_src;
        m_descriptor.color_attachments[0].layout_before = Image_layout::transfer_src_optimal;
        m_descriptor.color_attachments[0].usage_after   = Image_usage_flag_bit_mask::transfer_src;
        m_descriptor.color_attachments[0].layout_after  = Image_layout::transfer_src_optimal;
        m_descriptor.render_target_width  = c_column_count;
        m_descriptor.render_target_height = 1;
        m_descriptor.debug_label          = erhe::utility::Debug_label{"texture heap test pass"};

        const Fragment_outputs fragment_outputs{
            { Fragment_output{ .name = "out_color", .type = Glsl_type::float_vec4, .location = 0 } }
        };
        Shader_stages_create_info create_info{
            .name              = "texture_heap_test",
            .interface_blocks  = { m_params_block.get() },
            .fragment_outputs  = &fragment_outputs,
            .no_vertex_input   = true,
            .shaders           = {
                { Shader_type::vertex_shader,   c_vertex_source   },
                { Shader_type::fragment_shader, c_fragment_source }
            },
            .bind_group_layout = m_layout.get()
        };
        Shader_stages_prototype prototype = build_shader_stages(graphics_device, create_info);
        ASSERT_TRUE(prototype.is_valid());
        m_shader_stages = std::make_unique<Shader_stages>(graphics_device, std::move(prototype));

        Render_pipeline_create_info pipeline_info;
        pipeline_info.base.input_assembly                    = Input_assembly_state::triangle;
        pipeline_info.base.rasterization                     = Rasterization_state::cull_mode_none;
        pipeline_info.base.depth_stencil.depth_test_enable   = false;
        pipeline_info.base.depth_stencil.depth_write_enable  = false;
        pipeline_info.base.depth_stencil.stencil_test_enable = false;
        pipeline_info.base.bind_group_layout                 = m_layout.get();
        pipeline_info.base.color_blend                       = &Color_blend_state::color_blend_disabled;
        pipeline_info.shader_stages                          = m_shader_stages.get();
        pipeline_info.set_format_from_render_pass(m_descriptor);
        m_pipeline = std::make_unique<Render_pipeline>(graphics_device, pipeline_info);
        ASSERT_TRUE(m_pipeline->is_valid());
    }

    void TearDown() override
    {
        m_pipeline.reset();
        m_shader_stages.reset();
        m_descriptor = Render_pass_descriptor{};
        m_target.reset();
        m_params.reset();
        m_textures.clear();
        m_fallback.reset();
        m_sampler.reset();
        m_layout.reset();
        m_params_block.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] auto make_texture(const Color& color, const char* debug_label) -> std::shared_ptr<Texture>
    {
        std::shared_ptr<Texture> texture = make_sampled_texture(Texture_type::texture_2d, 1, 1, 1, 0, debug_label);
        seed_subresource_rgba8(*texture, 0, 0, color);
        return texture;
    }

    [[nodiscard]] auto make_heap(const std::size_t max_textures) -> Texture_heap
    {
        return Texture_heap{device(), *m_fallback, *m_sampler, m_layout.get(), max_textures};
    }

    // Records one pass; record gets the command buffer and the encoder with the pipeline bound.
    template <typename Record>
    void render(Record record)
    {
        submit_and_wait(
            [&](Command_buffer& command_buffer) {
                Render_pass              render_pass{device(), m_descriptor};
                Render_command_encoder   encoder = device().make_render_command_encoder(command_buffer);
                const Scoped_render_pass scoped{render_pass, command_buffer};
                encoder.set_viewport_rect(0, 0, c_column_count, 1);
                encoder.set_bind_group_layout(m_layout.get());
                encoder.set_render_pipeline(*m_pipeline);
                record(command_buffer, encoder);
            }
        );
    }

    void draw_column(Render_command_encoder& encoder, const int column, const uint64_t handle)
    {
        const std::size_t          offset = static_cast<std::size_t>(column) * c_params_stride;
        const std::span<std::byte> mapped = m_params->map_bytes(offset, c_params_size);
        std::memcpy(mapped.data(), &handle, sizeof(handle));
        m_params->unmap();
        encoder.set_scissor_rect(column, 0, 1, 1);
        encoder.set_buffer(Buffer_target::uniform, m_params.get(), offset, c_params_size, 0);
        encoder.draw_primitives(Primitive_type::triangle, 0, 3);
    }

    void expect_columns(const std::vector<Color>& expected)
    {
        const std::vector<uint8_t> pixels = read_texture_rgba8(*m_target);
        ASSERT_EQ(pixels.size(), static_cast<std::size_t>(c_column_count) * 4u);
        for (std::size_t column = 0; column < static_cast<std::size_t>(c_column_count); ++column) {
            Color color{};
            std::memcpy(color.data(), pixels.data() + (column * 4u), 4u);
            EXPECT_EQ(color, (column < expected.size()) ? expected[column] : c_clear_color) << "column " << column;
        }
    }

    std::unique_ptr<Shader_resource>      m_params_block;
    std::unique_ptr<Bind_group_layout>    m_layout;
    std::unique_ptr<Sampler>              m_sampler;
    std::shared_ptr<Texture>              m_fallback;
    std::vector<std::shared_ptr<Texture>> m_textures;
    std::shared_ptr<Buffer>               m_params;
    std::shared_ptr<Texture>              m_target;
    Render_pass_descriptor                m_descriptor;
    std::unique_ptr<Shader_stages>        m_shader_stages;
    std::unique_ptr<Render_pipeline>      m_pipeline;
};

TEST_F(Texture_heap_vulkan, draws_of_one_pass_sample_their_own_slot)
{
    Texture_heap heap = make_heap(max_texture_heap_size);
    render(
        [&](Command_buffer& command_buffer, Render_command_encoder& encoder) {
            heap.reset_heap(command_buffer);
            std::vector<uint64_t> handles;
            for (const std::shared_ptr<Texture>& texture : m_textures) {
                handles.push_back(heap.allocate(texture.get(), m_sampler.get()));
                EXPECT_EQ(heap.allocate(texture.get(), m_sampler.get()), handles.back());
            }
            heap.bind(encoder);
            for (int i = 0; i < c_column_count; ++i) {
                draw_column(encoder, i, handles[static_cast<std::size_t>(i)]);
            }
            heap.unbind(command_buffer);
        }
    );
    std::vector<Color> expected;
    for (int i = 0; i < c_column_count; ++i) {
        expected.push_back(get_color(i));
    }
    expect_columns(expected);
}

// A slot that nothing was allocated for has the fallback texture, also in a set that is used again.
TEST_F(Texture_heap_vulkan, free_slot_has_the_fallback)
{
    Texture_heap heap = make_heap(3);
    for (int frame = 0; frame < 6; ++frame) {
        const int used_count = (frame % 2 == 0) ? 3 : 1;
        render(
            [&](Command_buffer& command_buffer, Render_command_encoder& encoder) {
                heap.reset_heap(command_buffer);
                for (int i = 0; i < used_count; ++i) {
                    EXPECT_EQ(heap.allocate(m_textures[static_cast<std::size_t>(frame % 4 + i)].get(), m_sampler.get()), static_cast<uint64_t>(i));
                }
                heap.bind(encoder);
                for (int i = 0; i < 3; ++i) {
                    draw_column(encoder, i, static_cast<uint64_t>(i));
                }
                heap.unbind(command_buffer);
            }
        );
        std::vector<Color> expected;
        for (int i = 0; i < 3; ++i) {
            expected.push_back((i < used_count) ? get_color((frame % 4) + i) : c_fallback_color);
        }
        expect_columns(expected);
    }
}

// The ImGui renderer does this: a draw list allocates after the draws of the list before it were recorded.
TEST_F(Texture_heap_vulkan, allocate_after_bind_keeps_the_slots)
{
    Texture_heap heap = make_heap(max_texture_heap_size);
    render(
        [&](Command_buffer& command_buffer, Render_command_encoder& encoder) {
            heap.reset_heap(command_buffer);
            for (int i = 0; i < c_column_count; ++i) {
                const uint64_t handle = heap.allocate(m_textures[static_cast<std::size_t>(i)].get(), m_sampler.get());
                EXPECT_EQ(handle, static_cast<uint64_t>(i));
                heap.bind(encoder);
                draw_column(encoder, i, (i == c_column_count - 1) ? uint64_t{0} : handle);
            }
            heap.unbind(command_buffer);
        }
    );
    std::vector<Color> expected;
    for (int i = 0; i < c_column_count - 1; ++i) {
        expected.push_back(get_color(i));
    }
    expected.push_back(get_color(0));
    expect_columns(expected);
}

TEST_F(Texture_heap_vulkan, full_heap_gives_no_slot_until_the_reset)
{
    Texture_heap heap = make_heap(2);
    render(
        [&](Command_buffer& command_buffer, Render_command_encoder& encoder) {
            for (int batch = 0; batch < 2; ++batch) {
                const int first = batch * 2;
                heap.reset_heap(command_buffer);
                EXPECT_EQ(heap.allocate(m_textures[static_cast<std::size_t>(first)    ].get(), m_sampler.get()), 0u);
                EXPECT_EQ(heap.allocate(m_textures[static_cast<std::size_t>(first + 1)].get(), m_sampler.get()), 1u);
                EXPECT_EQ(heap.allocate(m_textures[static_cast<std::size_t>(first + 2)].get(), m_sampler.get()), invalid_texture_handle);
                EXPECT_EQ(heap.allocate(m_textures[static_cast<std::size_t>(first + 1)].get(), m_sampler.get()), 1u);
                heap.bind(encoder);
                draw_column(encoder, first,     0);
                draw_column(encoder, first + 1, 1);
            }
            heap.unbind(command_buffer);
        }
    );
    expect_columns({ get_color(0), get_color(1), get_color(2), get_color(3) });
}

TEST_F(Texture_heap_vulkan, heap_that_needs_more_slots_than_the_sampler_array_has_is_an_error)
{
    const Device_info& info = device().get_info();
    if ((info.texture_heap_path != Texture_heap_path::vulkan_sampler_array) || (info.texture_heap_size + 1 >= max_texture_heap_size)) {
        GTEST_SKIP() << "the texture heap of this device has " << info.texture_heap_size << " slots";
    }
    EXPECT_THROW(static_cast<void>(make_heap(info.texture_heap_size + 1)), std::runtime_error);
    // The device message of the error, which the fixture would count as a failure
    const std::vector<Gpu_test_environment::Message> messages = Gpu_test_environment::get().take_messages();
    const auto is_expected = [](const Gpu_test_environment::Message& message) { return message.first && (message.second.find("texture heap needs") != std::string::npos); };
    EXPECT_TRUE(std::any_of(messages.begin(), messages.end(), is_expected));
}

} // namespace erhe::graphics::test
