#include "erhe_renderer/text_renderer.hpp"
#include "erhe_renderer/renderer_log.hpp"

#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_ui/font.hpp"

namespace erhe::renderer {

static constexpr std::string_view c_text_renderer_initialize_component{"Text_renderer::initialize_component()"};

auto Text_renderer::build_shader_stages() -> erhe::graphics::Shader_stages_prototype
{
    using namespace erhe::graphics;

    const std::filesystem::path shader_path = erhe::file::get_resource_path("res/shaders");
    const std::filesystem::path vs_path = shader_path / std::filesystem::path{"text.vert"};
    const std::filesystem::path fs_path = shader_path / std::filesystem::path{"text.frag"};
    Shader_stages_create_info create_info{
        .name             = "text",
        .interface_blocks = { &m_projection_block, &m_vertex_ssbo_block },
        .fragment_outputs = &m_fragment_outputs,
        .vertex_format    = nullptr,
        .shaders = {
            { Shader_type::vertex_shader,   vs_path },
            { Shader_type::fragment_shader, fs_path }
        },
        .bind_group_layout = &m_bind_group_layout,
    };

    // Named sampler declaration (s_texture) comes from the
    // bind_group_layout's combined_image_sampler binding above.

    Shader_stages_prototype prototype{m_graphics_device, create_info};
    prototype.compile_shaders();
    prototype.link_program();
    if (!prototype.is_valid()) {
        log_startup->error("Text renderer shader compilation failed");
        config.enabled = false;
    }

    return prototype;
}

auto Text_renderer::build_multiview_shader_stages() -> erhe::graphics::Shader_stages_prototype
{
    using namespace erhe::graphics;

    const std::filesystem::path shader_path = erhe::file::get_resource_path("res/shaders");
    const std::filesystem::path vs_path = shader_path / std::filesystem::path{"text.vert"};
    const std::filesystem::path fs_path = shader_path / std::filesystem::path{"text.frag"};
    Shader_stages_create_info create_info{
        .name             = "text_multiview",
        .interface_blocks = { &m_projection_block, &m_vertex_ssbo_block },
        .fragment_outputs = &m_fragment_outputs,
        .vertex_format    = nullptr,
        .shaders = {
            { Shader_type::vertex_shader,   vs_path },
            { Shader_type::fragment_shader, fs_path }
        },
        .bind_group_layout = &m_bind_group_layout,
    };

    create_info.view_count = m_view_count;

    Shader_stages_prototype prototype{m_graphics_device, create_info};
    prototype.compile_shaders();
    prototype.link_program();
    if (!prototype.is_valid()) {
        log_startup->error("Text renderer multiview shader compilation failed");
    }

    return prototype;
}

// A font and the heap its atlas is bound through.
class Text_renderer::Font_resources
{
public:
    std::unique_ptr<erhe::ui::Font>               font;
    std::unique_ptr<erhe::graphics::Texture_heap> texture_heap;
};

Text_renderer::Text_renderer(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    const bool                      enabled,
    const int                       font_size,
    const int                       view_count,
    const float                     outline_ratio
)
    : m_graphics_device  {graphics_device}
    , m_view_count       {std::max(1, view_count)}
    , m_projection_block {graphics_device, "projection", 0, erhe::graphics::Shader_resource::Type::uniform_block}
    , m_vertex_ssbo_block{
        graphics_device,
        {
            .name          = "vertex_ssbo",
            .binding_point = 1,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , m_clip_from_window_resource  {m_projection_block.add_mat4 ("clip_from_window")}
    , m_texture_resource           {m_projection_block.add_uvec2("texture")}
    , m_color_scale_resource       {m_projection_block.add_float("color_scale")}
    , m_padding_resource           {m_projection_block.add_float("padding")}
    , m_vertex_data_resource{
        m_vertex_ssbo_block.add_uvec4("data", erhe::graphics::Shader_resource::unsized_array)
    } // x,y | z,w | color | u,v
    , m_u_clip_from_window_size        {m_clip_from_window_resource    ->get_size_bytes()}
    , m_u_clip_from_window_offset      {m_clip_from_window_resource    ->get_offset_in_parent()}
    , m_u_texture_size                 {m_texture_resource             ->get_size_bytes()}
    , m_u_texture_offset               {m_texture_resource             ->get_offset_in_parent()}
    , m_u_color_scale_offset           {m_color_scale_resource         ->get_offset_in_parent()}
    , m_u_vertex_data_size             {m_vertex_data_resource         ->get_size_bytes()}
    , m_u_vertex_data_offset           {m_vertex_data_resource         ->get_offset_in_parent()}
    , m_fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , m_nearest_sampler{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::nearest,
            .mag_filter   = erhe::graphics::Filter::nearest,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::nearest,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "Text_renderer::m_nearest_sampler"
        }
    }
    , m_bind_group_layout{
        graphics_device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings = {
                {.binding_point = m_projection_block.get_binding_point(),
                    .type = erhe::graphics::Binding_type::uniform_buffer,
                    // clip_from_window and texture read in text.vert, color_scale in text.frag.
                    .stage_flags = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment},
                {.binding_point = m_vertex_ssbo_block.get_binding_point(),
                    .type = erhe::graphics::Binding_type::storage_buffer,
                    // Vertex pulling: vertex data read in text.vert only.
                    .stage_flags = erhe::graphics::Shader_stage_flags::vertex},
                // s_texture: bound via Render_command_encoder::set_sampled_image()
                // before each draw. Declared on the layout so the Vulkan
                // pipeline layout has matching descriptor slots, the shader
                // preamble gets the uniform declaration, and the Metal
                // backend knows the Sampler_aspect.
                {
                    .binding_point   = 0,
                    .type            = erhe::graphics::Binding_type::combined_image_sampler,
                    .sampler_aspect  = erhe::graphics::Sampler_aspect::color,
                    .name            = "s_texture",
                    .glsl_type       = erhe::graphics::Glsl_type::sampler_2d,
                    .is_texture_heap = false,
                    // Glyph atlas sampled in the fragment stage (text.frag).
                    .stage_flags     = erhe::graphics::Shader_stage_flags::fragment
                }
            },
            .debug_label = "Text renderer"
        }
    }
    , m_shader_stages     {graphics_device, build_shader_stages()}
    , m_vertex_ssbo_buffer{
        graphics_device,
        m_vertex_ssbo_block.get_binding_target(),
        "Text_renderer::m_vertex_buffer",
        m_vertex_ssbo_block.get_binding_point()
    }
    , m_projection_buffer {
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Text_renderer::m_projection_buffer",
        m_projection_block .get_binding_point()
    }
    , m_vertex_input      {graphics_device, {}}
    , m_pipeline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Text renderer"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
            // Text is overlay labels: always on top of 3D content, so no depth
            // test and no depth write. The z callers pass still participates in
            // nothing here; overlapping text layers by submission order.
            .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled,
        }
    }
    , m_frames{graphics_device.get_number_of_frames_in_flight()}
{
    ERHE_VERIFY(!m_frames.empty());
    ERHE_PROFILE_FUNCTION();

    config.enabled       = enabled;
    config.font_size     = font_size;
    config.outline_ratio = outline_ratio;

    if (m_view_count >= 2) {
        m_multiview_shader_stages.emplace(
            graphics_device,
            build_multiview_shader_stages()
        );
    }

    if (!config.enabled) {
        log_startup->info("Text renderer disabled due to config setting");
        return;
    }

#if defined(ERHE_FONT_RASTERIZATION_LIBRARY_NONE) || defined(ERHE_TEXT_LAYOUT_LIBRARY_NONE)
    log_startup->info("Text renderer disabled: freetype and/or harfbuzz not enabled");
    config.enabled = false;
    return;
#endif

    m_font_resources = make_font_resources(init_command_buffer);
}

auto Text_renderer::make_font_resources(erhe::graphics::Command_buffer& command_buffer) -> std::shared_ptr<Font_resources>
{
    std::shared_ptr<Font_resources> font_resources = std::make_shared<Font_resources>();
    font_resources->font = std::make_unique<erhe::ui::Font>(
        m_graphics_device,
        command_buffer,
        erhe::file::get_resource_path("res/fonts/SourceSansPro-Regular.otf"),
        config.font_size,
        config.outline_ratio * static_cast<float>(config.font_size)
    );
    font_resources->texture_heap = std::make_unique<erhe::graphics::Texture_heap>(
        m_graphics_device,
        *font_resources->font->texture(),
        m_nearest_sampler,
        &m_bind_group_layout
    );
    return font_resources;
}

void Text_renderer::set_font_size(erhe::graphics::Command_buffer& command_buffer, const int font_size)
{
    if (font_size == config.font_size) {
        return;
    }
    config.font_size = font_size;
    if (config.enabled) {
        m_font_resources = make_font_resources(command_buffer);
    }
}

Text_renderer::~Text_renderer() noexcept = default;

auto Text_renderer::get_recording_frame() -> Frame&
{
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        // First print of this device frame: the frame that used the entry
        // before has drawn or released its prints.
        ERHE_VERIFY(frame.vertex_buffer_ranges.empty());
        frame.frame_index    = frame_index;
        frame.frame_slot     = 0;
        frame.font_resources = m_font_resources;
    }
    return frame;
}

void Text_renderer::set_frame_slot(const std::size_t frame_slot)
{
    get_recording_frame().frame_slot = frame_slot;
}

void Text_renderer::print(const glm::vec3 text_position, const uint32_t text_color, const std::string_view text)
{
    ERHE_PROFILE_FUNCTION();

    if (!config.enabled || !m_font_resources) {
        return;
    }

    Frame&                frame                = get_recording_frame();
    const erhe::ui::Font& font                 = *frame.font_resources->font;
    const std::size_t     quad_count_requested = font.get_quad_count(text);
    if (quad_count_requested == 0) {
        return;
    }

    const std::size_t vertex_stride     = m_u_vertex_data_size;
    const std::size_t vertex_byte_count = quad_count_requested * 4 * vertex_stride;
    const std::size_t min_range_size    = 4096;
    // See note in joint_buffer.cpp: if the vertex SSBO block has an unsized
    // trailing array, the acquire must always cover prefix + one element so
    // MoltenVK's Metal argument validation holds at the ring tail.
    const std::size_t ssbo_min_byte_count = m_vertex_ssbo_block.get_size_bytes();
    const std::size_t acquire_byte_count  = std::max({vertex_byte_count, min_range_size, ssbo_min_byte_count});

    std::vector<Vertex_range>& vertex_buffer_ranges = frame.vertex_buffer_ranges;

    // A range serves one frame slot: the first print of a slot, and a print
    // that does not fit the slot's last range, open a new one.
    const bool need_new_range =
        vertex_buffer_ranges.empty() ||
        (vertex_buffer_ranges.back().frame_slot != frame.frame_slot) ||
        (vertex_buffer_ranges.back().range.get_writable_byte_count() < vertex_byte_count);
    if (need_new_range) {
        vertex_buffer_ranges.push_back(
            Vertex_range{
                .frame_slot = frame.frame_slot,
                .range      = m_vertex_ssbo_buffer.acquire(
                    erhe::graphics::Ring_buffer_usage::CPU_write,
                    acquire_byte_count
                )
            }
        );
    }
    erhe::graphics::Ring_buffer_range& vertex_buffer_range = vertex_buffer_ranges.back().range;
    std::size_t                        span_write_offset   = vertex_buffer_range.get_written_byte_count();
    const auto                         vertex_gpu_data     = vertex_buffer_range.get_span();
    std::byte* const                   start               = vertex_gpu_data.data();
    const std::size_t                  word_count          = vertex_byte_count / sizeof(float);
    const std::span<uint32_t>          gpu_uint_data {reinterpret_cast<uint32_t*>(start + span_write_offset), word_count};

    erhe::ui::Rectangle bounding_box;
    const glm::vec3     snapped_position{
        std::floor(text_position.x + 0.5f),
        std::floor(text_position.y + 0.5f),
        text_position.z
    };
    const bool  top_left = (m_graphics_device.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left);
    const float y_scale  = top_left ? -1.0f : 1.0f;
    const std::size_t quad_count_printed = font.print(
        gpu_uint_data,
        text,
        snapped_position,
        text_color,
        bounding_box,
        y_scale
    );
    ERHE_VERIFY(quad_count_printed <= quad_count_requested);
    vertex_buffer_range.bytes_written(quad_count_printed * 4 * vertex_stride);
}

auto Text_renderer::font_size() -> float
{
    return static_cast<float>(config.font_size);
}

auto Text_renderer::measure(const std::string_view text) const -> erhe::ui::Rectangle
{
    return m_font_resources ? m_font_resources->font->measure(text) : erhe::ui::Rectangle{};
}

void Text_renderer::render(
    erhe::graphics::Render_command_encoder& encoder,
    const erhe::graphics::Render_pass&      render_pass,
    erhe::math::Viewport                    viewport,
    const bool                              multiview,
    const std::size_t                       frame_slot,
    const float                             color_scale
)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    // The calling role's device frame; a frame nothing was printed into has
    // nothing to draw.
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        ERHE_VERIFY(frame.vertex_buffer_ranges.empty()); // the entry's earlier frame was drawn or released
        return;
    }
    std::vector<Vertex_range>& vertex_buffer_ranges = frame.vertex_buffer_ranges;

    bool any_range_in_slot = false;
    for (const Vertex_range& vertex_range : vertex_buffer_ranges) {
        if (vertex_range.frame_slot == frame_slot) {
            any_range_in_slot = true;
            break;
        }
    }
    if (!any_range_in_slot) {
        return;
    }

    erhe::graphics::Scoped_debug_group pass_scope{encoder.get_command_buffer(), "Text_renderer::render()"};

    const erhe::ui::Font&         font         = *frame.font_resources->font;
    erhe::graphics::Texture_heap& texture_heap = *frame.font_resources->texture_heap;
    texture_heap.reset_heap(encoder.get_command_buffer());

    const bool      top_left         = (m_graphics_device.get_info().coordinate_conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left);
    const glm::mat4 clip_from_window = erhe::math::create_orthographic(
        static_cast<float>(viewport.x),
        static_cast<float>(viewport.width),
        top_left ? static_cast<float>(viewport.height) : static_cast<float>(viewport.y),
        top_left ? static_cast<float>(viewport.y)      : static_cast<float>(viewport.height),
        0.0f,
        1.0f
    );

    // Allocate the font texture in the heap only on the backends whose
    // text.frag actually samples through the heap: GL bindless builds a
    // sampler2D from the uvec2 handle, Vulkan indexes erhe_texture_heap[]
    // with it. The GL sampler-array and Metal argument-buffer builds take
    // the #else branch and sample the dedicated s_texture bound below by
    // set_sampled_image(), so projection.texture is never read there.
    //
    // On Metal the dedicated s_texture binding also suppresses the implicit
    // texture-heap sampler that Bind_group_layout_impl would otherwise add,
    // leaving the heap with zero slots -- allocating from it would only
    // report the heap as full.
    const erhe::graphics::Texture_heap_path texture_heap_path = m_graphics_device.get_info().texture_heap_path;
    const bool shader_reads_texture_heap =
        (texture_heap_path == erhe::graphics::Texture_heap_path::opengl_bindless_textures) ||
        (texture_heap_path == erhe::graphics::Texture_heap_path::vulkan_descriptor_indexing) ||
        (texture_heap_path == erhe::graphics::Texture_heap_path::vulkan_sampler_array);
    const uint64_t shader_handle = shader_reads_texture_heap
        ? texture_heap.allocate(font.texture(), &m_nearest_sampler)
        : uint64_t{0};

    encoder.set_viewport_rect(viewport.x, viewport.y, viewport.width, viewport.height);
    encoder.set_bind_group_layout(&m_bind_group_layout);

    erhe::graphics::Render_pipeline* pipeline = m_pipeline.get_pipeline_for(
        render_pass.get_descriptor(),
        &erhe::graphics::Color_blend_state::color_blend_premultiplied,
        multiview ? &m_multiview_shader_stages.value() : &m_shader_stages,
        &m_vertex_input,
        nullptr
    );
    if (pipeline == nullptr) {
        return;
    }
    encoder.set_render_pipeline(*pipeline);

    texture_heap.bind(encoder);

    encoder.set_sampled_image(0, *font.texture(), m_nearest_sampler);

    // Write and bind the projection UBO once; its content is the same for
    // every draw.
    {
        using erhe::graphics::as_span;
        using erhe::graphics::write;
        erhe::graphics::Ring_buffer_range projection_buffer_range = m_projection_buffer.acquire(
            erhe::graphics::Ring_buffer_usage::CPU_write,
            m_projection_block.get_size_bytes()
        );
        const std::span<std::byte> gpu_data = projection_buffer_range.get_span();
        write(gpu_data, m_u_clip_from_window_offset, as_span(clip_from_window));
        write(gpu_data, m_u_texture_offset,          as_span(shader_handle));
        write(gpu_data, m_u_color_scale_offset,      as_span(color_scale));
        projection_buffer_range.bytes_written(m_projection_block.get_size_bytes());
        projection_buffer_range.close();
        m_projection_buffer.bind(encoder, projection_buffer_range);
        projection_buffer_range.release();
    }

    const std::size_t vertex_ssbo_stride = m_u_vertex_data_size;
    const std::size_t bytes_per_quad     = 4 * vertex_ssbo_stride;

    for (Vertex_range& vertex_range : vertex_buffer_ranges) {
        if (vertex_range.frame_slot != frame_slot) {
            continue;
        }
        erhe::graphics::Ring_buffer_range& vertex_buffer_range = vertex_range.range;
        vertex_buffer_range.close();

        const std::size_t byte_count = vertex_buffer_range.get_written_byte_count();
        const std::size_t quad_count = byte_count / bytes_per_quad;

        m_vertex_ssbo_buffer.bind(encoder, vertex_buffer_range);

        encoder.draw_primitives(
            m_pipeline.data.input_assembly.primitive_topology,
            0,
            6 * quad_count
        );

        vertex_buffer_range.release();
    }

    texture_heap.unbind(encoder.get_command_buffer());

    // Drop the drawn slot's ranges; the others stay for their own render().
    std::erase_if(
        vertex_buffer_ranges,
        [frame_slot](const Vertex_range& vertex_range) { return vertex_range.frame_slot == frame_slot; }
    );
}

void Text_renderer::release_frames()
{
    erhe::utility::Thread_roles::assert_render_thread();
    erhe::utility::Thread_roles::assert_frame_phase(erhe::utility::Frame_phase::r_render);

    // Releases the calling role's device frame.
    const uint64_t frame_index = m_graphics_device.get_frame_index();
    Frame&         frame       = m_frames[frame_index % m_frames.size()];
    if (frame.frame_index != frame_index) {
        ERHE_VERIFY(frame.vertex_buffer_ranges.empty()); // the entry's earlier frame was drawn or released
        return;
    }
    for (Vertex_range& vertex_range : frame.vertex_buffer_ranges) {
        vertex_range.range.close();
        vertex_range.range.release();
    }
    frame.vertex_buffer_ranges.clear();
}

} // namespace erhe::renderer

