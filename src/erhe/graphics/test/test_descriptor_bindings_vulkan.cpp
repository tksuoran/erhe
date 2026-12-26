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
#include "erhe_graphics/vulkan/vulkan_descriptor_set_allocator.hpp"
#include "erhe_graphics/vulkan/vulkan_device.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Descriptor set 0 of draws; ERHE_VULKAN_DISABLE=pushDescriptor runs the cases with descriptor sets
// (doc/erhe/vulkan_backend.md "Without push descriptors"). Every draw fills one column of a target of one row:
// red is from the uniform block, green from the storage block and blue from the image.

namespace erhe::graphics::test {

namespace {

constexpr std::size_t c_stride        = 256; // no device needs a larger offset alignment
constexpr std::size_t c_value_size    = 16;
constexpr int         c_value_count   = 1000;
constexpr uint32_t    c_uniform_point = 0;
constexpr uint32_t    c_storage_point = 1;

constexpr std::string_view c_vertex_source = R"glsl(
void main()
{
    gl_Position = vec4((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0, 0.0, 1.0);
}
)glsl";

constexpr std::string_view c_fragment_source_all = R"glsl(
void main()
{
    out_color = vec4(float(Params.value.x) / 255.0, float(Stored.value.x) / 255.0, texture(s_image, vec2(0.5)).b, 1.0);
}
)glsl";

constexpr std::string_view c_fragment_source_uniform = R"glsl(
void main()
{
    out_color = vec4(float(Params.value.x) / 255.0, 0.0, 0.0, 1.0);
}
)glsl";

constexpr std::string_view c_fragment_source_storage = R"glsl(
void main()
{
    out_color = vec4(0.0, float(Stored.value.x) / 255.0, 0.0, 1.0);
}
)glsl";

using Color = std::array<uint8_t, 4>;

constexpr Color c_clear_color{ 0u, 0u, 0u, 0u };

[[nodiscard]] auto get_uniform_value(const int index) -> uint8_t { return static_cast<uint8_t>( 1 + ((index *  7) % 250)); }
[[nodiscard]] auto get_storage_value(const int index) -> uint8_t { return static_cast<uint8_t>( 2 + ((index * 11) % 250)); }

class Program
{
public:
    std::unique_ptr<Shader_stages>   shader_stages;
    std::unique_ptr<Render_pipeline> pipeline;
};

} // anonymous namespace

class Descriptor_bindings_vulkan : public Gpu_test
{
protected:
    void SetUp() override
    {
        Gpu_test::SetUp();
        Device& graphics_device = device();

        m_uniform_block = make_block("Params", c_uniform_point, Shader_resource::Type::uniform_block);
        m_storage_block = make_block("Stored", c_storage_point, Shader_resource::Type::shader_storage_block);
        const Bind_group_layout_binding uniform_binding{ .binding_point = c_uniform_point, .type = Binding_type::uniform_buffer, .stage_flags = Shader_stage_flags::fragment };
        const Bind_group_layout_binding storage_binding{ .binding_point = c_storage_point, .type = Binding_type::storage_buffer, .stage_flags = Shader_stage_flags::fragment };
        const Bind_group_layout_binding image_binding{
            .binding_point = 0,
            .type          = Binding_type::combined_image_sampler,
            .name          = "s_image",
            .glsl_type     = Glsl_type::sampler_2d,
            .stage_flags   = Shader_stage_flags::fragment
        };
        m_layout         = make_layout({uniform_binding, storage_binding, image_binding}, "descriptor test layout");
        m_storage_layout = make_layout({storage_binding},                                 "descriptor test storage layout");

        m_sampler = std::make_unique<Sampler>(
            graphics_device,
            Sampler_create_info{
                .min_filter  = Filter::nearest,
                .mag_filter  = Filter::nearest,
                .mipmap_mode = Sampler_mipmap_mode::not_mipmapped,
                .debug_label = erhe::utility::Debug_label{"descriptor test sampler"}
            }
        );
        for (std::size_t i = 0; i < m_textures.size(); ++i) {
            m_textures[i] = make_sampled_texture(Texture_type::texture_2d, 1, 1, 1, 0, "descriptor test texture");
            const Color color{0u, 0u, get_blue(i), 255u};
            seed_subresource_rgba8(*m_textures[i], 0, 0, color);
        }
        m_uniforms = make_values(Buffer_usage::uniform, get_uniform_value);
        m_storage  = make_values(Buffer_usage::storage, get_storage_value);

        set_target(8);
        m_program_all     = make_program(*m_layout,         {m_uniform_block.get(), m_storage_block.get()}, c_fragment_source_all);
        m_program_uniform = make_program(*m_layout,         {m_uniform_block.get(), m_storage_block.get()}, c_fragment_source_uniform);
        m_program_storage = make_program(*m_storage_layout, {m_storage_block.get()},                        c_fragment_source_storage);
    }

    void TearDown() override
    {
        m_program_all     = {};
        m_program_uniform = {};
        m_program_storage = {};
        m_descriptor = Render_pass_descriptor{};
        m_target.reset();
        m_uniforms.reset();
        m_storage.reset();
        for (std::shared_ptr<Texture>& texture : m_textures) {
            texture.reset();
        }
        m_sampler.reset();
        m_layout.reset();
        m_storage_layout.reset();
        m_uniform_block.reset();
        m_storage_block.reset();
        Gpu_test::TearDown();
    }

    [[nodiscard]] static auto get_blue(const std::size_t texture_index) -> uint8_t
    {
        return static_cast<uint8_t>(100 + (texture_index * 50));
    }

    [[nodiscard]] auto make_block(const char* name, const uint32_t binding_point, const Shader_resource::Type type) -> std::unique_ptr<Shader_resource>
    {
        std::unique_ptr<Shader_resource> block = std::make_unique<Shader_resource>(
            device(),
            Shader_resource::Block_create_info{ .name = name, .binding_point = static_cast<int>(binding_point), .type = type }
        );
        block->add_uvec4("value");
        return block;
    }

    [[nodiscard]] auto make_layout(const std::vector<Bind_group_layout_binding>& bindings, const char* debug_label) -> std::unique_ptr<Bind_group_layout>
    {
        return std::make_unique<Bind_group_layout>(
            device(),
            Bind_group_layout_create_info{ .bindings = bindings, .debug_label = erhe::utility::Debug_label{debug_label}, .uses_texture_heap = false }
        );
    }

    [[nodiscard]] auto make_values(const Buffer_usage usage, uint8_t (*get_value)(int)) -> std::shared_ptr<Buffer>
    {
        std::shared_ptr<Buffer>    buffer = make_host_buffer(c_stride * c_value_count, usage, "descriptor test values");
        const std::span<std::byte> mapped = buffer->map_bytes(0, c_stride * c_value_count);
        for (int i = 0; i < c_value_count; ++i) {
            const std::array<uint32_t, 4> value{get_value(i), 0u, 0u, 0u};
            std::memcpy(mapped.data() + (static_cast<std::size_t>(i) * c_stride), value.data(), c_value_size);
        }
        buffer->unmap();
        return buffer;
    }

    void set_target(const int width)
    {
        m_target = make_color_target(width, 1);
        set_descriptor(m_descriptor, *m_target);
    }

    static void set_descriptor(Render_pass_descriptor& descriptor, Texture& target)
    {
        descriptor.color_attachments[0].texture       = &target;
        descriptor.color_attachments[0].clear_value   = std::array<double, 4>{ 0.0, 0.0, 0.0, 0.0 };
        descriptor.color_attachments[0].load_action   = Load_action::Clear;
        descriptor.color_attachments[0].store_action  = Store_action::Store;
        descriptor.color_attachments[0].usage_before  = Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_before = Image_layout::transfer_src_optimal;
        descriptor.color_attachments[0].usage_after   = Image_usage_flag_bit_mask::transfer_src;
        descriptor.color_attachments[0].layout_after  = Image_layout::transfer_src_optimal;
        descriptor.render_target_width  = target.get_width();
        descriptor.render_target_height = 1;
        descriptor.debug_label          = erhe::utility::Debug_label{"descriptor test pass"};
    }

    [[nodiscard]] auto make_program(
        const Bind_group_layout&                   layout,
        const std::vector<const Shader_resource*>& blocks,
        const std::string_view                     fragment_source
    ) -> Program
    {
        const Fragment_outputs fragment_outputs{
            { Fragment_output{ .name = "out_color", .type = Glsl_type::float_vec4, .location = 0 } }
        };
        Shader_stages_create_info create_info{
            .name              = "descriptor_test",
            .interface_blocks  = blocks,
            .fragment_outputs  = &fragment_outputs,
            .no_vertex_input   = true,
            .shaders           = {
                { Shader_type::vertex_shader,   c_vertex_source },
                { Shader_type::fragment_shader, fragment_source }
            },
            .bind_group_layout = &layout
        };
        Program                 program;
        Shader_stages_prototype prototype = build_shader_stages(device(), create_info);
        EXPECT_TRUE(prototype.is_valid());
        program.shader_stages = std::make_unique<Shader_stages>(device(), std::move(prototype));

        Render_pipeline_create_info pipeline_info;
        pipeline_info.base.input_assembly                    = Input_assembly_state::triangle;
        pipeline_info.base.rasterization                     = Rasterization_state::cull_mode_none;
        pipeline_info.base.depth_stencil.depth_test_enable   = false;
        pipeline_info.base.depth_stencil.depth_write_enable  = false;
        pipeline_info.base.depth_stencil.stencil_test_enable = false;
        pipeline_info.base.bind_group_layout                 = &layout;
        pipeline_info.base.color_blend                       = &Color_blend_state::color_blend_disabled;
        pipeline_info.shader_stages                          = program.shader_stages.get();
        pipeline_info.set_format_from_render_pass(m_descriptor);
        program.pipeline = std::make_unique<Render_pipeline>(device(), pipeline_info);
        EXPECT_TRUE(program.pipeline->is_valid());
        return program;
    }

    // record gets the encoder with the layout and the pipeline of m_program_all.
    template <typename Record>
    void record_pass(Command_buffer& command_buffer, const Render_pass_descriptor& descriptor, Record record)
    {
        Render_pass              render_pass{device(), descriptor};
        Render_command_encoder   encoder = device().make_render_command_encoder(command_buffer);
        const Scoped_render_pass scoped{render_pass, command_buffer};
        encoder.set_viewport_rect(0, 0, descriptor.render_target_width, 1);
        encoder.set_bind_group_layout(m_layout.get());
        encoder.set_render_pipeline(*m_program_all.pipeline);
        record(encoder);
    }

    template <typename Record>
    void render(Record record)
    {
        submit_and_wait([&](Command_buffer& command_buffer) { record_pass(command_buffer, m_descriptor, record); });
    }

    void bind_uniform(Render_command_encoder& encoder, const int index) const
    {
        encoder.set_buffer(Buffer_target::uniform, m_uniforms.get(), static_cast<std::size_t>(index) * c_stride, c_value_size, c_uniform_point);
    }

    void bind_storage(Render_command_encoder& encoder, const int index) const
    {
        encoder.set_buffer(Buffer_target::storage, m_storage.get(), static_cast<std::size_t>(index) * c_stride, c_value_size, c_storage_point);
    }

    void bind_image(Render_command_encoder& encoder, const std::size_t index) const
    {
        encoder.set_sampled_image(0, *m_textures[index], *m_sampler);
    }

    static void draw_column(Render_command_encoder& encoder, const int column)
    {
        encoder.set_scissor_rect(column, 0, 1, 1);
        encoder.draw_primitives(Primitive_type::triangle, 0, 3);
    }

    [[nodiscard]] static auto get_color(const int uniform_index, const int storage_index, const std::size_t texture_index) -> Color
    {
        return Color{ get_uniform_value(uniform_index), get_storage_value(storage_index), get_blue(texture_index), 255u };
    }

    void expect_columns(const Texture& target, const std::vector<Color>& expected)
    {
        const std::vector<uint8_t> pixels       = read_texture_rgba8(target);
        const std::size_t          column_count = static_cast<std::size_t>(target.get_width());
        ASSERT_EQ(pixels.size(), column_count * 4u);
        for (std::size_t column = 0; column < column_count; ++column) {
            Color color{};
            std::memcpy(color.data(), pixels.data() + (column * 4u), 4u);
            ASSERT_EQ(color, (column < expected.size()) ? expected[column] : c_clear_color) << "column " << column;
        }
    }

    std::unique_ptr<Shader_resource>        m_uniform_block;
    std::unique_ptr<Shader_resource>        m_storage_block;
    std::unique_ptr<Bind_group_layout>      m_layout;
    std::unique_ptr<Bind_group_layout>      m_storage_layout;
    std::unique_ptr<Sampler>                m_sampler;
    std::array<std::shared_ptr<Texture>, 2> m_textures;
    std::shared_ptr<Buffer>                 m_uniforms;
    std::shared_ptr<Buffer>                 m_storage;
    std::shared_ptr<Texture>                m_target;
    Render_pass_descriptor                  m_descriptor;
    Program                                 m_program_all;
    Program                                 m_program_uniform; // m_layout, reads the uniform block alone
    Program                                 m_program_storage; // m_storage_layout
};

TEST_F(Descriptor_bindings_vulkan, two_buffers_and_an_image_in_one_draw)
{
    render(
        [&](Render_command_encoder& encoder) {
            bind_uniform(encoder, 3);
            bind_storage(encoder, 4);
            bind_image  (encoder, 1);
            draw_column (encoder, 0);
        }
    );
    expect_columns(*m_target, { get_color(3, 4, 1) });
}

TEST_F(Descriptor_bindings_vulkan, a_changed_binding_keeps_the_others)
{
    render(
        [&](Render_command_encoder& encoder) {
            bind_uniform(encoder, 0);
            bind_storage(encoder, 0);
            bind_image  (encoder, 0);
            draw_column (encoder, 0);
            bind_uniform(encoder, 1);
            draw_column (encoder, 1);
            bind_storage(encoder, 2);
            draw_column (encoder, 2);
            bind_image  (encoder, 1);
            draw_column (encoder, 3);
            draw_column (encoder, 4);
        }
    );
    expect_columns(*m_target, { get_color(0, 0, 0), get_color(1, 0, 0), get_color(1, 2, 0), get_color(1, 2, 1), get_color(1, 2, 1) });
}

TEST_F(Descriptor_bindings_vulkan, a_pipeline_change_keeps_the_bindings_of_its_layout)
{
    render(
        [&](Render_command_encoder& encoder) {
            bind_uniform(encoder, 5);
            // The storage block and the image are not bound yet, and this program does not read them.
            encoder.set_render_pipeline(*m_program_uniform.pipeline);
            draw_column (encoder, 0);
            encoder.set_render_pipeline(*m_program_all.pipeline);
            bind_storage(encoder, 6);
            bind_image  (encoder, 0);
            draw_column (encoder, 1);
            encoder.set_render_pipeline(*m_program_uniform.pipeline);
            draw_column (encoder, 2);
            encoder.set_render_pipeline(*m_program_all.pipeline);
            draw_column (encoder, 3);
        }
    );
    const Color uniform_color{ get_uniform_value(5), 0u, 0u, 255u };
    expect_columns(*m_target, { uniform_color, get_color(5, 6, 0), uniform_color, get_color(5, 6, 0) });
}

TEST_F(Descriptor_bindings_vulkan, a_layout_change_and_back)
{
    render(
        [&](Render_command_encoder& encoder) {
            for (int i = 0; i < 4; i += 2) {
                encoder.set_bind_group_layout(m_layout.get());
                encoder.set_render_pipeline(*m_program_all.pipeline);
                bind_uniform(encoder, i);
                bind_storage(encoder, i);
                bind_image  (encoder, 0);
                draw_column (encoder, i);
                encoder.set_bind_group_layout(m_storage_layout.get());
                encoder.set_render_pipeline(*m_program_storage.pipeline);
                bind_storage(encoder, i + 1);
                draw_column (encoder, i + 1);
            }
        }
    );
    expect_columns(
        *m_target,
        { get_color(0, 0, 0), Color{0u, get_storage_value(1), 0u, 255u}, get_color(2, 2, 0), Color{0u, get_storage_value(3), 0u, 255u} }
    );
}

TEST_F(Descriptor_bindings_vulkan, more_sets_in_a_frame_than_a_pool_has)
{
    constexpr int draw_count = 800;
    static_assert(static_cast<uint32_t>(draw_count) > 3 * descriptor_pool_set_count);
    static_assert(draw_count + 5 <= c_value_count);
    set_target(draw_count);
    // Every frame slot is used again, with other values.
    for (int frame = 0; frame < 5; ++frame) {
        render(
            [&](Render_command_encoder& encoder) {
                bind_storage(encoder, frame);
                bind_image  (encoder, 0);
                for (int i = 0; i < draw_count; ++i) {
                    bind_uniform(encoder, i + frame);
                    draw_column (encoder, i);
                }
            }
        );
        std::vector<Color> expected;
        for (int i = 0; i < draw_count; ++i) {
            expected.push_back(get_color(i + frame, frame, 0));
        }
        expect_columns(*m_target, expected);
    }
}

TEST_F(Descriptor_bindings_vulkan, a_buffer_and_a_texture_destroyed_between_draws)
{
    render(
        [&](Render_command_encoder& encoder) {
            bind_storage(encoder, 0);
            {
                const std::shared_ptr<Buffer> uniforms = make_values(Buffer_usage::uniform, get_storage_value);
                encoder.set_buffer(Buffer_target::uniform, uniforms.get(), c_stride, c_value_size, c_uniform_point);
                bind_image (encoder, 0);
                draw_column(encoder, 0);
                m_textures[0].reset();
            }
            bind_uniform(encoder, 1);
            bind_image  (encoder, 1);
            draw_column (encoder, 1);
        }
    );
    expect_columns(*m_target, { Color{get_storage_value(1), get_storage_value(0), get_blue(0), 255u}, get_color(1, 0, 1) });
}

TEST_F(Descriptor_bindings_vulkan, two_threads_record_command_buffers_of_one_frame)
{
    constexpr int draw_count = 300;
    std::array<std::shared_ptr<Texture>, 2> targets;
    std::array<Render_pass_descriptor, 2>   descriptors;
    std::array<Command_buffer*, 2>          command_buffers{};
    for (std::size_t i = 0; i < targets.size(); ++i) {
        targets[i] = make_color_target(draw_count, 1);
        set_descriptor(descriptors[i], *targets[i]);
    }
    ASSERT_TRUE(device().wait_frame());
    for (std::size_t i = 0; i < targets.size(); ++i) {
        command_buffers[i] = &device().get_command_buffer(static_cast<unsigned int>(i));
        command_buffers[i]->begin();
    }
    const auto record = [&](const std::size_t thread_index) {
        record_pass(
            *command_buffers[thread_index],
            descriptors[thread_index],
            [&](Render_command_encoder& encoder) {
                bind_storage(encoder, static_cast<int>(thread_index));
                bind_image  (encoder, thread_index);
                for (int i = 0; i < draw_count; ++i) {
                    bind_uniform(encoder, i + static_cast<int>(thread_index));
                    draw_column (encoder, i);
                }
            }
        );
    };
    std::thread worker{record, std::size_t{1}};
    record(0);
    worker.join();
    for (Command_buffer* const command_buffer : command_buffers) {
        command_buffer->end();
    }
    device().submit_command_buffers(std::span<Command_buffer* const>{command_buffers});
    device().wait_idle();
    ASSERT_TRUE(device().end_frame());

    for (std::size_t thread_index = 0; thread_index < targets.size(); ++thread_index) {
        std::vector<Color> expected;
        for (int i = 0; i < draw_count; ++i) {
            expected.push_back(get_color(i + static_cast<int>(thread_index), static_cast<int>(thread_index), thread_index));
        }
        expect_columns(*targets[thread_index], expected);
    }
}

TEST_F(Descriptor_bindings_vulkan, a_draw_with_an_unset_binding_is_skipped_with_an_error)
{
    if (device().get_impl().has_push_descriptor()) {
        GTEST_SKIP() << "with push descriptors the validation layer reports it";
    }
    render(
        [&](Render_command_encoder& encoder) {
            bind_uniform(encoder, 1);
            draw_column (encoder, 0);
            bind_storage(encoder, 1);
            bind_image  (encoder, 0);
            draw_column (encoder, 1);
            encoder.set_bind_group_layout(m_storage_layout.get());
            encoder.set_render_pipeline(*m_program_storage.pipeline);
            draw_column (encoder, 2); // bindings of another layout do not count
            bind_uniform(encoder, 1); // this layout has none
        }
    );
    expect_columns(*m_target, { c_clear_color, get_color(1, 1, 0) });

    // The device messages of the errors, which the fixture would count as failures
    const std::vector<Gpu_test_environment::Message> messages = Gpu_test_environment::get().take_messages();
    for (const std::string_view text : {
        "nothing is bound to set 0 binding 1 (storage buffer), 2 (combined image sampler) of Bind_group_layout 'descriptor test layout'",
        "nothing is bound to set 0 binding 1 (storage buffer) of Bind_group_layout 'descriptor test storage layout'",
        "Bind_group_layout 'descriptor test storage layout' has no uniform buffer at set 0 binding 0"
    }) {
        const auto is_expected = [text](const Gpu_test_environment::Message& message) { return message.first && (message.second.find(text) != std::string::npos); };
        EXPECT_EQ(std::count_if(messages.begin(), messages.end(), is_expected), 1) << text;
    }
    // Each error has its message and the callstack that the environment adds
    EXPECT_EQ(messages.size(), 6u);
}

} // namespace erhe::graphics::test
