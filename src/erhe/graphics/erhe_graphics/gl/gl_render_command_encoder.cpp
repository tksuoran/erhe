#include "erhe_graphics/gl/gl_render_command_encoder.hpp"
#include "erhe_gl/gl_helpers.hpp"
#include "erhe_gl/wrapper_enums.hpp"
#include "erhe_gl/wrapper_functions.hpp"
#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_graphics/gl/gl_buffer.hpp"
#include "erhe_graphics/gl/gl_device.hpp"
#include "erhe_graphics/gl/gl_render_pass.hpp"
#include "erhe_graphics/gl/gl_sampler.hpp"
#include "erhe_graphics/gl/gl_state_tracker.hpp"
#include "erhe_graphics/gl/gl_context_index.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/scoped_container_access.hpp"
#include "erhe_graphics/gl/gl_texture.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/state/viewport_state.hpp"
#include "erhe_verify/verify.hpp"

namespace erhe::graphics {

Render_command_encoder_impl::Render_command_encoder_impl(Device& device, Command_buffer& command_buffer)
    : Command_encoder_impl{device, command_buffer}
    , m_tracker{device.get_impl().get_state_tracker()}
{
    ERHE_VERIFY_GL_THREAD_MAIN_CONTEXT();
}

Render_command_encoder_impl::~Render_command_encoder_impl() noexcept = default;

void Render_command_encoder_impl::set_bind_group_layout(const Bind_group_layout* bind_group_layout)
{
    static_cast<void>(bind_group_layout);
}

void Render_command_encoder_impl::set_sampled_image(uint32_t binding_point, const Texture& texture, const Sampler& sampler)
{
    // Publication consumer: a worker-created texture must be waited on
    // before its first main-context bind (the bind is also rule 4's
    // attach). No-op for main-thread-created textures.
    texture.get_impl().wait_publication();
    gl::bind_texture_unit(binding_point, texture.get_impl().gl_name());
    gl::bind_sampler(binding_point, sampler.get_impl().gl_name());
}

void Render_command_encoder_impl::set_render_pipeline(const Render_pipeline& pipeline)
{
    const Render_pipeline_create_info&      ci            = pipeline.get_create_info();
    const Base_render_pipeline_create_info& base          = ci.base;
    const Shader_stages*                    shader_stages = ci.shader_stages;
    m_tracker.shader_stages       .execute(shader_stages);
    // Adoption point (pipeline bind, not per draw): ensure the pipeline's
    // vertex input state has a VAO on the calling thread's current context.
    unsigned int vertex_input_gl_name{0};
    if (ci.vertex_input != nullptr) {
        const Scoped_vertex_input_state scoped_vertex_input_state{m_device, *ci.vertex_input};
        vertex_input_gl_name = scoped_vertex_input_state.gl_name();
    }
    m_tracker.vertex_input        .execute(ci.vertex_input, vertex_input_gl_name);
    m_tracker.input_assembly      .execute(base.input_assembly);
    m_tracker.rasterization       .execute(base.rasterization);
    m_tracker.multisample         .execute(base.multisample);
    m_tracker.viewport_depth_range.execute(base.viewport_depth_range);
    m_tracker.depth_stencil       .execute(base.depth_stencil);
    const Color_blend_state& color_blend = (base.color_blend != nullptr) ? *base.color_blend : Color_blend_state::color_blend_disabled;
    m_tracker.color_blend         .execute(color_blend, base.color_blend_attachments);
}

void Render_command_encoder_impl::set_render_pipeline_state(const Render_pipeline_state& pipeline)
{
    m_tracker.execute_(pipeline, false);
}

void Render_command_encoder_impl::set_render_pipeline_state(
    const Render_pipeline_state& pipeline,
    const Shader_stages* const   override_shader_stages
)
{
    m_tracker.execute_(pipeline, true);
    m_tracker.shader_stages.execute(override_shader_stages);
}

void Render_command_encoder_impl::set_viewport_rect(const int x, const int y, const int width, const int height)
{
    m_tracker.viewport_rect.execute(
        Viewport_rect_state{
            .x      = static_cast<float>(x),
            .y      = static_cast<float>(y),
            .width  = static_cast<float>(width),
            .height = static_cast<float>(height),
        }
    );
}

void Render_command_encoder_impl::set_viewport_depth_range(const float min_depth, const float max_depth)
{
    m_tracker.viewport_depth_range.execute(
        Viewport_depth_range_state{
            .min_depth = min_depth,
            .max_depth = max_depth
        }
    );
}

void Render_command_encoder_impl::set_scissor_rect(const int x, const int y, const int width, const int height)
{
    m_tracker.scissor.execute(
        Scissor_state{
            .x      = x,
            .y      = y,
            .width  = width,
            .height = height
        }
    );
}

void Render_command_encoder_impl::set_depth_bias(const float constant_factor, const float slope_factor, const float clamp)
{
    // GL_POLYGON_OFFSET_FILL is enabled/disabled by the rasterization state
    // tracker (from Rasterization_state::depth_bias_enable). glPolygonOffset
    // takes (factor=slope, units=constant); the clamp is not portably
    // available before GL 4.6 / ARB_polygon_offset_clamp, so it is ignored.
    static_cast<void>(clamp);
    gl::polygon_offset(slope_factor, constant_factor);
}

void Render_command_encoder_impl::set_index_buffer(const Buffer* const buffer)
{
    m_tracker.vertex_input.set_index_buffer(buffer);
}

void Render_command_encoder_impl::set_vertex_buffer(
    const Buffer* const  buffer,
    const std::uintptr_t offset,
    const std::uintptr_t index
)
{
    m_tracker.vertex_input.set_vertex_buffer(index, buffer, offset);
}

[[nodiscard]] auto to_gl(const Primitive_type primitive_type) -> gl::Primitive_type
{
    switch (primitive_type) {
        case Primitive_type::point         : return gl::Primitive_type::points        ;
        case Primitive_type::line          : return gl::Primitive_type::lines         ;
        case Primitive_type::line_strip    : return gl::Primitive_type::line_strip    ;
        case Primitive_type::triangle      : return gl::Primitive_type::triangles     ;
        case Primitive_type::triangle_strip: return gl::Primitive_type::triangle_strip;
        default: {
            ERHE_FATAL("bad primitive type %u", static_cast<unsigned int>(primitive_type));
            return gl::Primitive_type::points;
        }
    }
}

void Render_command_encoder_impl::draw_primitives(
    const Primitive_type primitive_type,
    const std::uintptr_t vertex_start,
    const std::uintptr_t vertex_count,
    const std::uintptr_t instance_count
) const
{
    const gl::Primitive_type gl_primitive_type = to_gl(primitive_type);
    gl::draw_arrays_instanced(
        gl_primitive_type,
        static_cast<GLint>(vertex_start),
        static_cast<GLsizei>(vertex_count),
        static_cast<GLsizei>(instance_count)
    );
}

void Render_command_encoder_impl::draw_primitives(
    const Primitive_type primitive_type,
    const std::uintptr_t vertex_start,
    const std::uintptr_t vertex_count
) const
{
    const gl::Primitive_type gl_primitive_type = to_gl(primitive_type);
    gl::draw_arrays(
        gl_primitive_type,
        static_cast<GLint>(vertex_start),
        static_cast<GLsizei>(vertex_count)
    );
}

void Render_command_encoder_impl::draw_indexed_primitives(
    const Primitive_type           primitive_type,
    const std::uintptr_t           index_count,
    const erhe::dataformat::Format index_type,
    const std::uintptr_t           index_buffer_offset,
    const std::uintptr_t           instance_count
) const
{
    const gl::Primitive_type     gl_primitive_type = to_gl(primitive_type);
    const gl::Draw_elements_type gl_index_type     = gl_helpers::convert_to_gl_index_type(index_type).value();
    gl::draw_elements_instanced(
        gl_primitive_type,
        static_cast<GLsizei>(index_count),
        gl_index_type,
        reinterpret_cast<const void *>(index_buffer_offset),
        static_cast<GLsizei>(instance_count)
    );
}

void Render_command_encoder_impl::draw_indexed_primitives(
    const Primitive_type           primitive_type,
    const std::uintptr_t           index_count,
    const erhe::dataformat::Format index_type,
    const std::uintptr_t           index_buffer_offset
) const
{
    const gl::Primitive_type     gl_primitive_type = to_gl(primitive_type);
    const gl::Draw_elements_type gl_index_type     = gl_helpers::convert_to_gl_index_type(index_type).value();
    gl::draw_elements(
        gl_primitive_type,
        static_cast<GLsizei>(index_count),
        gl_index_type,
        reinterpret_cast<const void *>(index_buffer_offset)
    );
}

void Render_command_encoder_impl::multi_draw_indexed_primitives_indirect(
    const Primitive_type           primitive_type,
    const erhe::dataformat::Format index_type,
    const std::uintptr_t           indirect_offset,
    const std::uintptr_t           drawcount,
    const std::uintptr_t           stride
) const
{
    const gl::Primitive_type     gl_primitive_type = to_gl(primitive_type);
    const gl::Draw_elements_type gl_index_type     = gl_helpers::convert_to_gl_index_type(index_type).value();

    const Device_info& info = m_device.get_info();
    if (info.use_multi_draw_indirect_core || info.use_multi_draw_indirect_arb) {
        gl::multi_draw_elements_indirect(
            gl_primitive_type,
            gl_index_type,
            reinterpret_cast<const void *>(indirect_offset),
            static_cast<GLsizei>(drawcount),
            static_cast<GLsizei>(stride)
        );
        return;
    }

    if (info.emulate_multi_draw_indirect) {
        // A program that does not read ERHE_DRAW_ID (it names its records by
        // ERHE_PRIMITIVE_INDEX with Record_indexing::first_instance) has no
        // uniform location; its commands are still drawn.
        const GLint    draw_id_location = m_device.get_impl().get_draw_id_uniform_location();
        const size_t   type_byte_count  = erhe::dataformat::get_format_size_bytes(index_type);
        const uint64_t offset           = static_cast<uint64_t>(indirect_offset);
        GLintptr       gl_offset        = (GLintptr)offset;

        for (GLsizei draw_id = 0; draw_id < drawcount; draw_id++) {
            Draw_indexed_primitives_indirect_command draw_indirect_record = {};
            gl::get_buffer_sub_data(
                gl::Buffer_target::draw_indirect_buffer,
                gl_offset,
                sizeof(Draw_indexed_primitives_indirect_command),
                &draw_indirect_record
            );
            const void* gl_indices = reinterpret_cast<const void *>(
                static_cast<uintptr_t>(draw_indirect_record.first_index) * type_byte_count
            );

            if (draw_id_location >= 0) {
                gl::uniform_1i(draw_id_location, static_cast<GLint>(draw_id));
            }
            if (info.use_base_instance) {
                gl::draw_elements_instanced_base_vertex_base_instance(
                    gl_primitive_type,
                    draw_indirect_record.index_count,
                    gl_index_type,
                    gl_indices,
                    draw_indirect_record.instance_count,
                    draw_indirect_record.base_vertex,
                    draw_indirect_record.base_instance
                );
            } else {
                gl::draw_elements_instanced_base_vertex(
                    gl_primitive_type,
                    draw_indirect_record.index_count,
                    gl_index_type,
                    gl_indices,
                    draw_indirect_record.instance_count,
                    draw_indirect_record.base_vertex
                );
            }
            gl_offset += stride ? stride : sizeof(Draw_indexed_primitives_indirect_command);
        }
    }
}

void Render_command_encoder_impl::multi_draw_indexed_primitives_indirect_count(
    const Primitive_type           primitive_type,
    const erhe::dataformat::Format index_type,
    const std::uintptr_t           indirect_offset,
    const Buffer&                  count_buffer,
    const std::uintptr_t           count_offset,
    const std::uintptr_t           max_draw_count,
    const std::uintptr_t           stride
) const
{
    // GL 4.6 (Device_info::use_draw_indirect_count); the count is read from
    // the GL_PARAMETER_BUFFER binding.
    ERHE_VERIFY(m_device.get_info().use_draw_indirect_count);
    ERHE_VERIFY((count_offset % 4) == 0);

    const gl::Primitive_type     gl_primitive_type = to_gl(primitive_type);
    const gl::Draw_elements_type gl_index_type     = gl_helpers::convert_to_gl_index_type(index_type).value();

    gl::bind_buffer(gl::Buffer_target::parameter_buffer, count_buffer.get_impl().gl_name());
    gl::multi_draw_elements_indirect_count(
        gl_primitive_type,
        gl_index_type,
        reinterpret_cast<const void *>(indirect_offset),
        static_cast<GLintptr>(count_offset),
        static_cast<GLsizei>(max_draw_count),
        static_cast<GLsizei>(stride)
    );
    gl::bind_buffer(gl::Buffer_target::parameter_buffer, 0);
}

void Render_command_encoder_impl::dump_state(const char* label) const
{
    std::string dump = m_tracker.dump_state(
        label,
        m_device.get_impl().get_binding_state()
    );
    m_device.state_dump(dump);
}

} // namespace erhe::graphics
