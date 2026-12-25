#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_renderer/debug_renderer_bucket.hpp"

#include "erhe_graphics/compute_command_encoder.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_verify/verify.hpp"

#include <cstring>

namespace erhe::renderer {

using glm::mat4;
using glm::vec2;
using glm::vec3;
using glm::vec4;

bool operator==(const Debug_renderer_config& lhs, const Debug_renderer_config& rhs)
{
    return
        (lhs.primitive_type    == rhs.primitive_type   ) &&
        (lhs.stencil_reference == rhs.stencil_reference) &&
        (lhs.draw_visible      == rhs.draw_visible     ) &&
        (lhs.draw_hidden       == rhs.draw_hidden      ) &&
        (lhs.thin_lines        == rhs.thin_lines       ) &&
        (lhs.xray              == rhs.xray             ) &&
        (lhs.write_depth       == rhs.write_depth      ) &&
        (lhs.clip_by_quads     == rhs.clip_by_quads    );
}

auto Debug_renderer_shader_key::derive(const Debug_renderer_config& config) -> Debug_renderer_shader_key
{
    // Only lines and triangles have a shader path: points would need a
    // point-size output (undefined on Vulkan and invalid on Metal without it)
    // and strips do not fit the per-primitive vertex allocation.
    ERHE_VERIFY(
        (config.primitive_type == erhe::graphics::Primitive_type::line) ||
        (config.primitive_type == erhe::graphics::Primitive_type::triangle)
    );
    Debug_renderer_shader_key key;
    key.primitive_type = config.primitive_type;
    if ((config.primitive_type == erhe::graphics::Primitive_type::line) && !config.thin_lines) {
        // Wide lines are expanded to triangles by the compute shader.
        key.tier = Tier::compute;
    } else {
        // Triangles and thin lines render directly; there is no
        // wide-line expansion to do, so the compute tier does not apply.
        key.tier = Tier::simple;
    }
    return key;
}

auto Debug_renderer_bucket::Debug_renderer_bucket::make_pipeline(const Pass_kind pass, const Draw_kind draw) -> erhe::graphics::Base_render_pipeline
{
    const bool visible       = (pass == Pass_kind::visible);
    const bool reverse_depth = (m_graphics_device.get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one);
    using namespace erhe::graphics;

    // Two tiers: compute (wide lines) and simple (direct draw).
    // The compute tier expands lines into triangles, so it draws GL_TRIANGLES;
    // the simple tier draws that primitive's topology directly.
    // The shader stages and vertex input vary across tiers but live outside the
    // base pipeline state -- they are passed to get_pipeline_for() at draw time
    // (see render_compute_draws / render_line_draws below).
    Input_assembly_state input_assembly = Input_assembly_state::line;
    switch (m_shader_key.tier) {
        case Debug_renderer_shader_key::Tier::compute:  input_assembly = Input_assembly_state::triangle; break;
        case Debug_renderer_shader_key::Tier::simple:
        default: {
            switch (m_shader_key.primitive_type) {
                case erhe::graphics::Primitive_type::triangle: input_assembly = Input_assembly_state::triangle; break;
                case erhe::graphics::Primitive_type::line:
                default:                                       input_assembly = Input_assembly_state::line;     break;
            }
            break;
        }
    }

    // Filled-triangle overlays are coplanar with the surface they highlight,
    // so the visible pass (depth compare less / reversed greater) would reject
    // them on equal depth. Enabling depth bias (polygon offset) nudges them
    // toward the viewer; the magnitudes are dynamic state set per pass in
    // render() (sign matched to the reverse-depth convention there).
    const Rasterization_state rasterization =
        (m_shader_key.primitive_type == erhe::graphics::Primitive_type::triangle)
            ? Rasterization_state::cull_mode_none.with_depth_bias()
            : Rasterization_state::cull_mode_none;

    const Compare_operation depth_compare_op0 = visible ? Compare_operation::less : Compare_operation::greater_or_equal;
    const Compare_operation depth_compare_op  = reverse_depth ? reverse(depth_compare_op0) : depth_compare_op0;

    // Stencil layering: a fragment draws only where the stencil holds a
    // reference below its own (fringe draw) or at or below it (core draw),
    // and then writes its reference. Across buckets a higher
    // stencil_reference wins regardless of draw order and a lower one never
    // overdraws it. Inside a bucket the core draw's greater_or_equal makes
    // the last fully covered fragment win (translucent lines blend where
    // they overlap), while the fringe draw's greater makes the first
    // partial fragment win a pixel and keeps it off every core pixel, so
    // overlapping fringes (polyline joints) do not blend twice
    // (doc/erhe/renderer.md "Line anti-aliasing").
    //
    const Compare_operation stencil_compare = (draw == Draw_kind::fringe) ? Compare_operation::greater : Compare_operation::greater_or_equal;
    // Bit 7 is the selection silhouette mask, written by the "Polygon Fill
    // Selected" composition pass (app_rendering.cpp) over every pixel of a
    // selected mesh. It is not part of the debug renderer's own layering --
    // the write mask has always excluded it -- so the test must exclude it
    // too. The hidden pass used to test with 0xff, which made the comparison
    // stencil_reference (2..11) > 128 fail for every fragment inside a
    // selected mesh: hidden debug lines (skin bones in particular) vanished
    // exactly over the selected object and nowhere else.
    constexpr unsigned int stencil_mask = 0b01111111u;
    return Base_render_pipeline{
        m_graphics_device,
        Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Line Renderer"},
            .input_assembly = input_assembly,
            .rasterization  = rasterization,
            .depth_stencil  = {
                .depth_test_enable   = true,
                .depth_write_enable  = m_config.write_depth && visible && (draw == Draw_kind::core),
                .depth_compare_op    = depth_compare_op,
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = Stencil_op::keep,
                    .z_fail_op       = Stencil_op::keep,
                    .z_pass_op       = Stencil_op::replace,
                    .function        = stencil_compare,
                    .reference       = m_config.stencil_reference,
                    .test_mask       = stencil_mask,
                    .write_mask      = stencil_mask
                },
                .stencil_back = {
                    .stencil_fail_op = Stencil_op::keep,
                    .z_fail_op       = Stencil_op::keep,
                    .z_pass_op       = Stencil_op::replace,
                    .function        = stencil_compare,
                    .reference       = m_config.stencil_reference,
                    .test_mask       = stencil_mask,
                    .write_mask      = stencil_mask
                },
            },
        }
    };
}

// Note that this relies on bucket being stable, as in etl::vector<> when elements are never removed.

Debug_renderer_bucket::Debug_renderer_bucket(
    erhe::graphics::Device& graphics_device,
    Debug_renderer&         debug_renderer,
    Debug_renderer_config   config
)
    : m_graphics_device   {graphics_device}
    , m_debug_renderer    {debug_renderer}
    , m_shader_key{Debug_renderer_shader_key::derive(config)}
    , m_view_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Debug_renderer::m_view_buffer",
        debug_renderer.get_program_interface().view_block->get_binding_point()
    }
    , m_config            {config}
    , m_pipeline_visible        {make_pipeline(Pass_kind::visible, Draw_kind::core  )}
    , m_pipeline_hidden         {make_pipeline(Pass_kind::hidden,  Draw_kind::core  )}
    , m_pipeline_visible_fringe {make_pipeline(Pass_kind::visible, Draw_kind::fringe)}
    , m_pipeline_hidden_fringe  {make_pipeline(Pass_kind::hidden,  Draw_kind::fringe)}
    , m_frames                  (graphics_device.get_number_of_frames_in_flight())
{
    ERHE_VERIFY(!m_frames.empty());
    const auto& program_interface = debug_renderer.get_program_interface();
    if (uses_compute()) {
        m_vertex_ssbo_buffer.emplace(
            graphics_device,
            erhe::graphics::Buffer_target::storage,
            "Debug_renderer_bucket::m_vertex_ssbo_buffer",
            program_interface.line_vertex_buffer_block->get_binding_point()
        );
        m_triangle_vertex_buffer.emplace(
            graphics_device,
            erhe::graphics::Buffer_target::storage,
            "Debug_renderer_bucket::m_triangle_vertex_buffer",
            program_interface.triangle_vertex_buffer_block->get_binding_point()
        );
    } else {
        m_line_vertex_buffer.emplace(
            graphics_device,
            erhe::graphics::Buffer_target::vertex,
            "Debug_renderer_bucket::m_line_vertex_buffer",
            0 // binding point not used for vertex buffers
        );
    }
}

namespace {

// Window x, y and 1 to: the position on the quad scaled by z, z (positive before the camera), and the quad's window
// depth, which is linear in x and y on a plane. All zero, which clips nothing, for a quad seen from its edge.
[[nodiscard]] auto get_clip_quad_from_window(const View& view, const mat4& world_from_quad, const float vp_y_sign, const float window_to_ndc_scale) -> mat4
{
    const mat4      clip_from_quad = view.clip_from_world * world_from_quad;
    const vec4&     u              = clip_from_quad[0];
    const vec4&     v              = clip_from_quad[1];
    const vec4&     o              = clip_from_quad[3];
    const glm::mat3 ndc_from_quad{vec3{u.x, u.y, u.w}, vec3{v.x, v.y, v.w}, vec3{o.x, o.y, o.w}};
    const float     scale          = glm::length(ndc_from_quad[0]) * glm::length(ndc_from_quad[1]) * glm::length(ndc_from_quad[2]);
    if (std::abs(glm::determinant(ndc_from_quad)) <= (1.0e-6f * scale)) {
        return mat4{0.0f};
    }
    const float     sx = 2.0f / view.viewport.z;
    const float     sy = vp_y_sign * 2.0f / view.viewport.w;
    const glm::mat3 ndc_from_window{
        vec3{sx, 0.0f, 0.0f},
        vec3{0.0f, sy, 0.0f},
        vec3{-1.0f - (sx * view.viewport.x), -vp_y_sign - (sy * view.viewport.y), 1.0f}
    };
    const glm::mat3 quad_from_window = glm::inverse(ndc_from_quad) * ndc_from_window;
    vec3            depth            = vec3{u.z, v.z, o.z} * quad_from_window;
    depth.z += window_to_ndc_scale - 1.0f;
    depth   /= window_to_ndc_scale;
    return mat4{
        vec4{quad_from_window[0], depth.x},
        vec4{quad_from_window[1], depth.y},
        vec4{quad_from_window[2], depth.z},
        vec4{0.0f}
    };
}

} // anonymous namespace

auto Debug_renderer_bucket::update_view_buffer(
    std::span<const View> views,
    std::size_t           primitive_count
) -> erhe::graphics::Ring_buffer_range
{
    const Debug_renderer_program_interface& program_interface = m_debug_renderer.get_program_interface();
    const erhe::graphics::Shader_resource&  view_block        = *program_interface.view_block.get();
    const std::size_t                       view_block_size   = view_block.get_size_bytes();
    erhe::graphics::Ring_buffer_range       view_buffer_range = m_view_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, view_block_size);
    const std::span<std::byte>              view_gpu_data     = view_buffer_range.get_span();

    // Zero the whole block so unused cameras[k>views.size()] entries
    // (and any padding) read as zeros on the GPU. MoltenVK descriptor
    // validation requires the bound range to cover the full block
    // size; leaving tail bytes uninitialised here would expose
    // ring-buffer leftovers from a prior frame to the shader.
    std::memset(view_gpu_data.data(), 0, view_gpu_data.size_bytes());

    using erhe::graphics::write;
    using erhe::graphics::as_span;

    // Populate cameras[0..views.size()-1]. Single-view = 1 entry.
    // Multiview = N entries (must equal view_count for the
    // multiview vertex shader to index correctly).
    const std::size_t cam_stride = program_interface.view_camera_stride;
    for (std::size_t i = 0; i < views.size(); ++i) {
        const std::size_t base = i * cam_stride;
        write(view_gpu_data, base + program_interface.view_camera_clip_from_world_offset,        as_span(views[i].clip_from_world       ));
        write(view_gpu_data, base + program_interface.view_camera_viewport_offset,               as_span(views[i].viewport              ));
        write(view_gpu_data, base + program_interface.view_camera_fov_offset,                    as_span(views[i].fov_sides             ));
        write(view_gpu_data, base + program_interface.view_camera_view_position_in_world_offset, as_span(views[i].view_position_in_world));
        write(view_gpu_data, base + program_interface.view_camera_pixel_scale_offset,            as_span(views[i].pixel_scale           ));
    }

    const uint32_t view_count_uint      = static_cast<uint32_t>(views.size());
    // stride_per_view is in vertices: each line emits 12 vertices (a
    // 4-triangle surface tent). The SSBO holds view_count contiguous slabs
    // of this size; the multiview vertex shader indexes
    //     gl_VertexID + gl_ViewIndex * stride_per_view
    // and the compute shader's loop over view.view_count writes one
    // slab per iteration at out_triangle_index = v * (stride/3) + 4*i.
    // Single-view: stride_per_view is unused (view_count = 1, only the
    // v=0 iteration runs); zero is fine and the caller passes 0.
    const uint32_t stride_per_view_uint = (views.size() >= 2)
        ? static_cast<uint32_t>(12u * primitive_count)
        : 0u;
    // Thread-count guard for compute_before_line.comp: the dispatch rounds up
    // to whole 32-thread workgroups, so the tail invocations of the last group
    // have no line to expand and must not write to the triangle SSBO (which is
    // sized for exactly primitive_count lines). Unused on the direct path.
    const uint32_t line_count_uint = static_cast<uint32_t>(primitive_count);
    write(view_gpu_data, program_interface.view_count_offset,      as_span(view_count_uint     ));
    write(view_gpu_data, program_interface.stride_per_view_offset, as_span(stride_per_view_uint));
    write(view_gpu_data, program_interface.line_count_offset,      as_span(line_count_uint     ));

    const bool  top_left  = (m_graphics_device.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left);
    const float vp_y_sign = top_left ? -1.0f : 1.0f;
    write(view_gpu_data, program_interface.vp_y_sign_offset, as_span(vp_y_sign));

    // +1.0 forward depth, -1.0 reverse depth. Lets the line shaders push a
    // surface-aligned line toward the viewer regardless of depth convention.
    const bool  reverse_depth        = (m_graphics_device.get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one);
    const float clip_depth_direction = reverse_depth ? -1.0f : 1.0f;
    write(view_gpu_data, program_interface.clip_depth_direction_offset, as_span(clip_depth_direction));

    // Surface-line bias headroom (ULPs) and the depth-range mapping factor.
    // zero_to_one: window depth == ndc z (scale 1). minus_one_to_one: window =
    // 0.5*ndc + 0.5 (scale 2). The line shaders measure the depth ULP in
    // window space and convert with this factor.
    const float line_bias_margin    = m_debug_renderer.get_line_bias_margin();
    const float window_to_ndc_scale = reverse_depth ? 1.0f : 2.0f;
    write(view_gpu_data, program_interface.line_bias_margin_offset,    as_span(line_bias_margin));
    write(view_gpu_data, program_interface.window_to_ndc_scale_offset, as_span(window_to_ndc_scale));

    if (m_config.clip_by_quads) {
        for (std::size_t i = 0; i < views.size(); ++i) {
            for (std::size_t j = 0; j < views[i].clip_quad_count; ++j) {
                const mat4 clip_quad = get_clip_quad_from_window(views[i], views[i].world_from_clip_quads[j], vp_y_sign, window_to_ndc_scale);
                write(view_gpu_data, (i * cam_stride) + program_interface.view_camera_clip_quads_offset + (j * sizeof(mat4)), as_span(clip_quad));
            }
        }
    }

    // Anti-aliasing: on extends the ribbon by half a pixel and outputs the
    // analytic coverage; off keeps the ribbon at the geometric width and
    // takes the edge from its rasterization (binary edge).
    const bool  anti_aliasing = (m_debug_renderer.get_anti_aliasing() == Anti_aliasing::on);
    const float fringe        = anti_aliasing ? 0.5f : 0.0f;
    const float binary_edge   = anti_aliasing ? 0.0f : 1.0f;
    write(view_gpu_data, program_interface.fringe_offset,      as_span(fringe));
    write(view_gpu_data, program_interface.binary_edge_offset, as_span(binary_edge));

    // Hidden-pass strength for the compute tier's fragment shader variant.
    const float hidden_dim = m_config.xray ? 1.0f : Debug_renderer_program_interface::c_hidden_dim;
    write(view_gpu_data, program_interface.hidden_dim_offset, as_span(hidden_dim));

    view_buffer_range.bytes_written(view_block_size);
    view_buffer_range.close();
    return view_buffer_range;
}

auto Debug_renderer_bucket::make_draw(
    const uint64_t    frame_index,
    const std::size_t vertex_byte_count,
    const std::size_t primitive_count
) -> std::span<std::byte>
{
    constexpr std::size_t min_range_size = 8192; // TODO
    // Debug_renderer::get() opened a view span of this frame (start_view).
    Frame* const frame = find_frame(frame_index);
    ERHE_VERIFY(frame != nullptr);
    ERHE_VERIFY(!frame->view_spans.empty());
    std::vector<Debug_draw_entry>&     draws      = frame->draws;
    std::vector<Debug_draw_view_span>& view_spans = frame->view_spans;

    auto& buffer_client = uses_compute() ? m_vertex_ssbo_buffer.value() : m_line_vertex_buffer.value();

    // When the buffer_client is an SSBO (compute path), also clamp to the
    // block's reported size so MoltenVK's Metal argument validation holds.
    // See note in joint_buffer.cpp.
    const std::size_t ssbo_min_byte_count = uses_compute()
        ? m_debug_renderer.get_program_interface().line_vertex_buffer_block->get_size_bytes()
        : std::size_t{0};
    const std::size_t acquire_byte_count = std::max({vertex_byte_count, min_range_size, ssbo_min_byte_count});

    if (draws.empty() || frame->start_new_draw) {
        frame->start_new_draw = false;
        draws.emplace_back(Debug_draw_entry{
            .input_buffer_range = buffer_client.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, acquire_byte_count),
            .draw_buffer_range  = erhe::graphics::Ring_buffer_range{},
            .view_buffer_range  = erhe::graphics::Ring_buffer_range{},
            .primitive_count    = 0
        });
        ++view_spans.back().end;
        ERHE_VERIFY(view_spans.back().end == draws.size());
    }
    if (draws.back().input_buffer_range.get_writable_byte_count() < vertex_byte_count) {
        draws.emplace_back(Debug_draw_entry{
            .input_buffer_range = buffer_client.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, acquire_byte_count),
            .draw_buffer_range  = erhe::graphics::Ring_buffer_range{},
            .view_buffer_range  = erhe::graphics::Ring_buffer_range{},
            .primitive_count    = 0
        });
        ++view_spans.back().end;
        ERHE_VERIFY(view_spans.back().end == draws.size());
    }

    Debug_draw_entry& draw                = draws.back();
    std::size_t       buffer_range_offset = draw.input_buffer_range.get_written_byte_count();
    const auto        buffer_range_span   = draw.input_buffer_range.get_span();
    draw.input_buffer_range.bytes_written(vertex_byte_count);
    draw.primitive_count += primitive_count;
    draw.compute_dispatched = false;

    return buffer_range_span.subspan(buffer_range_offset, vertex_byte_count);
}

auto Debug_renderer_bucket::match(const Debug_renderer_config& config) const -> bool
{
    return m_config == config;
}

auto Debug_renderer_bucket::find_frame(const uint64_t frame_index) -> Frame*
{
    Frame& frame = m_frames[frame_index % m_frames.size()];
    return (frame.frame_index == frame_index) ? &frame : nullptr;
}

void Debug_renderer_bucket::start_view(std::span<const View> views, const uint64_t frame_index, const std::size_t frame_slot)
{
    Frame& frame = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        // First view span of this device frame: the frame that used the
        // entry before has released its draws (release_buffers()).
        ERHE_VERIFY(frame.draws.empty());
        ERHE_VERIFY(frame.view_spans.empty());
        ERHE_VERIFY(frame.span_views.empty());
        frame.frame_index = frame_index;
    }
    if (!frame.view_spans.empty()) {
        ERHE_VERIFY(frame.view_spans.back().end == frame.draws.size());
    }
    const std::size_t first_view = frame.span_views.size();
    frame.span_views.insert(frame.span_views.end(), views.begin(), views.end());
    frame.view_spans.push_back(
        Debug_draw_view_span{
            .first_view = first_view,
            .view_count = views.size(),
            .begin      = frame.draws.size(),
            .end        = frame.draws.size(),
            .frame_slot = frame_slot
        }
    );
    frame.start_new_draw = true;
}

void Debug_renderer_bucket::set_slot_views(const std::span<const View> views, const uint64_t frame_index, const std::size_t frame_slot)
{
    Frame* const frame = find_frame(frame_index);
    if (frame == nullptr) {
        return;
    }
    for (const Debug_draw_view_span& view_span : frame->view_spans) {
        if (view_span.frame_slot == frame_slot) {
            ERHE_VERIFY(view_span.view_count == views.size());
            std::copy(views.begin(), views.end(), frame->span_views.begin() + view_span.first_view);
        }
    }
}

auto Debug_renderer_bucket::get_span_views(const Frame& frame, const Debug_draw_view_span& view_span) -> std::span<const View>
{
    return std::span<const View>{frame.span_views}.subspan(view_span.first_view, view_span.view_count);
}

[[nodiscard]] auto vertex_count_from_primitive_count(
    std::size_t                    primitive_count,
    erhe::graphics::Primitive_type primitive_type
) -> std::size_t
{
    switch (primitive_type) {
        case erhe::graphics::Primitive_type::line:     return 2 * primitive_count;
        case erhe::graphics::Primitive_type::triangle: return 3 * primitive_count;
        default: {
            ERHE_FATAL("TODO");
            return 0;
        }
    }
}

void Debug_renderer_bucket::dispatch_compute(erhe::graphics::Compute_command_encoder& encoder, const uint64_t frame_index)
{
    if (!uses_compute()) {
        return;
    }
    Frame* const frame = find_frame(frame_index);
    if (frame == nullptr) {
        return; // nothing of this bucket recorded in the frame
    }

    // The compute tier is only ever derived for the line primitive (the
    // wide-line expansion); triangle buckets never reach here.
    ERHE_VERIFY(m_config.primitive_type == erhe::graphics::Primitive_type::line);

    const std::size_t triangle_vertex_stride = m_debug_renderer.get_program_interface().triangle_vertex_format.streams.front().stride;

    for (const Debug_draw_view_span& view_span : frame->view_spans) {
        const std::span<const View> views      = get_span_views(*frame, view_span);
        const std::size_t           view_count = views.size();

        // Always populate a per-draw view UBO range and hold it on the
        // Debug_draw_entry. Single-view fills stride_per_view with the
        // draw's primitive_count (matching multiview's layout) so the
        // vertex shader's gl_VertexID + c_view_index * stride_per_view
        // expression resolves to gl_VertexID with c_view_index = 0.
        // render() re-binds the same per-draw range on the graphics
        // encoder so the fragment shader can read the per-eye viewport.
        for (size_t i = view_span.begin; i < view_span.end; ++i) {
            Debug_draw_entry& draw = frame->draws[i];
            ERHE_VERIFY(draw.primitive_count > 0);
            if (draw.compute_dispatched) {
                continue; // dispatched by an earlier compute() of this frame
            }

            draw.view_buffer_range = update_view_buffer(views, draw.primitive_count);
            m_view_buffer.bind(encoder, draw.view_buffer_range);

            draw.input_buffer_range.close();
            m_vertex_ssbo_buffer->bind(encoder, draw.input_buffer_range);

            // Triangle SSBO must hold view_count contiguous slabs of
            // 12 * primitive_count vertices each (4-triangle tent per line).
            // Single-view: 1 slab.
            const std::size_t per_view_triangle_byte_count = 12 * draw.primitive_count * triangle_vertex_stride;
            const std::size_t triangle_byte_count          = view_count * per_view_triangle_byte_count;
            // See note in joint_buffer.cpp.
            const std::size_t triangle_acquire_byte_count = std::max(
                triangle_byte_count,
                m_debug_renderer.get_program_interface().triangle_vertex_buffer_block->get_size_bytes()
            );

            draw.draw_buffer_range = m_triangle_vertex_buffer->acquire(erhe::graphics::Ring_buffer_usage::GPU_access, triangle_acquire_byte_count);
            ERHE_VERIFY(draw.draw_buffer_range.get_buffer() != nullptr);
            draw.draw_buffer_range.bytes_gpu_used(triangle_byte_count);
            draw.draw_buffer_range.close();

            m_triangle_vertex_buffer->bind(encoder, draw.draw_buffer_range);

            // dispatch_compute() takes workgroup COUNTS, and
            // compute_before_line.comp declares local_size_x = 32: one thread
            // per line means ceil(primitive_count / 32) groups. Passing the
            // line count directly launched 32x the threads, and with no tail
            // guard in the shader every extra invocation wrote 12 vertices
            // past the acquired triangle range, into whatever the triangle
            // ring buffer handed out next. Metal's compute encoder is serial,
            // so the following dispatch overwrote the garbage before anything
            // read it; Vulkan dispatches within an encoder have no implicit
            // ordering, so the overrun raced live draw data (visible as
            // shredded triangles wherever a bucket submitted many lines).
            const std::size_t workgroup_count = (draw.primitive_count + 31) / 32;
            encoder.dispatch_compute(workgroup_count, 1, 1);

            draw.input_buffer_range.release();
            draw.compute_dispatched = true;
        }
    }
}

void Debug_renderer_bucket::release_buffers(const uint64_t frame_index)
{
    Frame* const frame = find_frame(frame_index);
    if (frame == nullptr) {
        return; // nothing of this bucket recorded in the frame
    }
    // Every range a draw still holds goes back to its ring buffer: the
    // input range of a draw whose compute never ran (its view was recorded
    // but not rendered this frame) and the input range of a direct-path
    // draw that was never drawn are still open, so they are closed first.
    auto release_range = [](erhe::graphics::Ring_buffer_range& range) {
        if ((range.get_buffer() == nullptr) || range.is_released()) {
            return;
        }
        if (!range.is_closed()) {
            range.close();
        }
        range.release();
    };
    for (Debug_draw_entry& draw : frame->draws) {
        release_range(draw.input_buffer_range);
        release_range(draw.draw_buffer_range);
        // Multiview path holds a per-draw view UBO range across the
        // compute and render encoders; release here once both have run.
        release_range(draw.view_buffer_range);
    }
    frame->draws.clear();
    frame->view_spans.clear();
    frame->span_views.clear();
}

void Debug_renderer_bucket::render(
    erhe::graphics::Render_command_encoder& render_encoder,
    const erhe::graphics::Render_pass&      render_pass,
    bool                                    draw_hidden,
    bool                                    draw_visible,
    bool                                    multiview,
    uint64_t                                frame_index,
    std::size_t                             frame_slot
)
{
    // Nothing was submitted to this bucket for this frame or this slot (the
    // frame's draws are cleared by release_buffers(), while the bucket
    // object persists for the Debug_renderer lifetime).
    Frame* const frame = find_frame(frame_index);
    if (frame == nullptr) {
        return;
    }
    bool any_draw_in_slot = false;
    for (const Debug_draw_view_span& view_span : frame->view_spans) {
        if ((view_span.frame_slot == frame_slot) && (view_span.end > view_span.begin)) {
            any_draw_in_slot = true;
            break;
        }
    }
    if (!any_draw_in_slot) {
        return;
    }

    if (uses_compute()) {
        // Compute path. Both single-view and multiview read pre-transformed
        // triangle vertices from the triangle SSBO (binding 1, read-only
        // declaration) and per-eye viewport from the view UBO (binding 3).
        // The multiview vertex shader resolves c_view_index to
        // gl_ViewIndex; the single-view variant uses 0u. The Base_render_pipeline
        // cache (m_pipeline_visible/hidden) is keyed on single-view shader
        // stages, so both compiles bypass it via set_render_pipeline_state()
        // -- the encoder's internal pipeline cache handles VkPipeline reuse.
        const Debug_renderer_program_interface& pi = m_debug_renderer.get_program_interface();

        using Line_pass = Debug_renderer_program_interface::Line_pass;
        using Line_draw = Debug_renderer_program_interface::Line_draw;
        using Line_view = Debug_renderer_program_interface::Line_view;
        const Line_view line_view =
            !multiview               ? Line_view::single :
            m_config.clip_by_quads   ? Line_view::multiview_clip_by_quads :
                                       Line_view::multiview;
        auto render_compute_draws = [&](const Line_pass pass, const Line_draw draw_kind, erhe::graphics::Base_render_pipeline& pipeline) {
            // The hidden variant scales its output by view.hidden_dim (0.1,
            // or 1.0 for an xray bucket), so both passes blend premultiplied
            // and the dim factor follows the anti-aliased coverage. The
            // fringe variant keeps the partial-coverage fragments the core
            // variant discards.
            erhe::graphics::Shader_stages* shader_stages = pi.get_line_stages(pass, draw_kind, line_view);
            if ((shader_stages == nullptr) || !shader_stages->is_valid()) {
                return;
            }
            // Temp pipeline state mirrors the cached pipeline's
            // depth/stencil/blend etc. but overrides shader_stages.
            // pipeline.data is Render_pipeline_create_info (the cache
            // key); it has no scissor field, so the temp
            // Render_pipeline_data leaves scissor default-initialised.
            erhe::graphics::Render_pipeline_state temp_state{
                erhe::graphics::Render_pipeline_data{
                    .debug_label          = pipeline.data.debug_label,
                    .shader_stages        = shader_stages,
                    // Empty (no attributes) but non-null: OpenGL core
                    // profile requires a non-default VAO bound for the
                    // draw to fire. The triangles are read from the SSBO
                    // via gl_VertexID, not through the input assembler.
                    .vertex_input         = m_debug_renderer.get_empty_vertex_input(),
                    .input_assembly       = pipeline.data.input_assembly,
                    .multisample          = pipeline.data.multisample,
                    .viewport_depth_range = pipeline.data.viewport_depth_range,
                    .rasterization        = pipeline.data.rasterization,
                    .depth_stencil        = pipeline.data.depth_stencil,
                    .color_blend          = pi.color_blend_visible
                }
            };

            render_encoder.set_bind_group_layout(pi.graphics_bind_group_layout.get());
            render_encoder.set_render_pipeline_state(temp_state);

            for (const Debug_draw_view_span& view_span : frame->view_spans) {
                if (view_span.frame_slot != frame_slot) {
                    continue;
                }
                for (size_t i = view_span.begin; i < view_span.end; ++i) {
                    const Debug_draw_entry& draw = frame->draws[i];
                    if (!draw.compute_dispatched) {
                        continue;
                    }
                    // Re-bind the per-draw view UBO carried across from
                    // dispatch_compute(): the vertex shader reads
                    // stride_per_view from it, and the fragment shader reads
                    // view.cameras[c_view_index].viewport.xy.
                    m_view_buffer.bind(render_encoder, draw.view_buffer_range);
                    // Triangle SSBO at binding 1 (read-only declaration).
                    // Same descriptor binding the compute side wrote to;
                    // triangle_vertex_buffer_read_block declares it readonly
                    // so the vertex shader can index without colliding with
                    // the compute's writeonly declaration.
                    m_triangle_vertex_buffer->bind(render_encoder, draw.draw_buffer_range);
                    render_encoder.draw_primitives(
                        pipeline.data.input_assembly.primitive_topology,
                        0,
                        static_cast<uint32_t>(12 * draw.primitive_count)
                    );
                }
            }
        };

        // Per pass: core draw, then fringe draw (anti-aliasing on only; off
        // has no partial fragments). Hidden before visible, so a visible core
        // overwrites a hidden one at the same pixel and a hidden fringe is
        // kept off every visible pixel of this bucket.
        const bool fringe = (m_debug_renderer.get_anti_aliasing() == Anti_aliasing::on);
        if (draw_hidden && m_config.draw_hidden) {
            render_compute_draws(Line_pass::hidden, Line_draw::core, m_pipeline_hidden);
            if (fringe) {
                render_compute_draws(Line_pass::hidden, Line_draw::fringe, m_pipeline_hidden_fringe);
            }
        }
        if (draw_visible && m_config.draw_visible) {
            render_compute_draws(Line_pass::visible, Line_draw::core, m_pipeline_visible);
            if (fringe) {
                render_compute_draws(Line_pass::visible, Line_draw::fringe, m_pipeline_visible_fringe);
            }
        }
    } else {
        // Direct path: close input ranges (upload CPU data to GPU), then render
        // GL_LINES / GL_TRIANGLES directly from the vertex buffer.
        // This serves every triangle / thin-line bucket (which never
        // use compute).
        // Multiview draws the same world-space vertex buffer once into the
        // layered render pass with the line_simple_multiview stages, whose
        // c_view_index resolves to gl_ViewIndex, picking the per-eye camera
        // from the view UBO (update_view_buffer below writes all views).
        // Close all input ranges first (can only be done once)
        for (Debug_draw_entry& draw : frame->draws) {
            if (draw.primitive_count > 0 && !draw.input_buffer_range.is_closed()) {
                draw.input_buffer_range.close();
            }
        }

        auto render_line_draws = [&](const bool visible, erhe::graphics::Base_render_pipeline& pipeline) {
            const Debug_renderer_program_interface& pi = m_debug_renderer.get_program_interface();
            // The simple shader (line_simple.{vert,frag}) only transforms
            // position and passes color through, so it serves line and
            // triangle topologies alike from the shared line_vertex_format.
            erhe::graphics::Shader_stages* line_shader_stages = multiview
                ? (m_config.clip_by_quads ? pi.multiview_clip_line_shader_stages.get() : pi.multiview_line_shader_stages.get())
                : pi.line_shader_stages.get();
            if ((line_shader_stages == nullptr) || !line_shader_stages->is_valid()) {
                return;
            }
            erhe::graphics::Render_pipeline* p = pipeline.get_pipeline_for(
                render_pass.get_descriptor(),
                (visible || m_config.xray) ? &pi.color_blend_visible : &pi.color_blend_hidden,
                line_shader_stages,
                m_debug_renderer.get_line_vertex_input(),
                &pi.line_vertex_format
            );
            if (p == nullptr) {
                return;
            }
            render_encoder.set_bind_group_layout(pi.bind_group_layout.get());
            render_encoder.set_render_pipeline(*p);
            // Triangle pipelines enable depth bias (polygon offset) so the
            // coplanar fill wins the depth test against the surface it
            // overlays. Reverse depth (near = 1) needs a positive offset to
            // move toward the viewer; standard depth (near = 0) a negative one.
            if (m_shader_key.primitive_type == erhe::graphics::Primitive_type::triangle) {
                const bool  reverse_depth = (m_graphics_device.get_info().coordinate_conventions.native_depth_range == erhe::math::Depth_range::zero_to_one);
                const float bias_sign     = reverse_depth ? 1.0f : -1.0f;
                render_encoder.set_depth_bias(bias_sign * 4.0f, bias_sign * 1.0f, 0.0f);
            }
            for (const Debug_draw_view_span& view_span : frame->view_spans) {
                if (view_span.frame_slot != frame_slot) {
                    continue;
                }
                // Writes cameras[0..N-1]; the vertex shader picks its eye
                // via c_view_index. stride_per_view is a compute-path
                // concept (SSBO slab offset); the direct path fetches
                // vertices through the input assembler, so 0 is passed.
                erhe::graphics::Ring_buffer_range view_buffer_range = update_view_buffer(get_span_views(*frame, view_span), /*primitive_count*/ 0);
                m_view_buffer.bind(render_encoder, view_buffer_range);

                for (size_t i = view_span.begin; i < view_span.end; ++i) {
                    Debug_draw_entry& draw = frame->draws[i];
                    if (draw.primitive_count == 0) {
                        continue;
                    }
                    erhe::graphics::Buffer* line_vertex_buffer       = draw.input_buffer_range.get_buffer()->get_buffer();
                    size_t                  line_vertex_buffer_offset = draw.input_buffer_range.get_byte_start_offset_in_buffer();
                    render_encoder.set_vertex_buffer(line_vertex_buffer, line_vertex_buffer_offset, 0);
                    render_encoder.draw_primitives(
                        pipeline.data.input_assembly.primitive_topology,
                        0,
                        vertex_count_from_primitive_count(draw.primitive_count, m_shader_key.primitive_type)
                    );
                }
                view_buffer_range.release();
            }
        };

        if (draw_hidden && m_config.draw_hidden) {
            render_line_draws(false, m_pipeline_hidden);
        }
        if (draw_visible && m_config.draw_visible) {
            render_line_draws(true, m_pipeline_visible);
        }
    }
}

} // namespace erhe::renderer
