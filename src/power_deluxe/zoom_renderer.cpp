#include "zoom_renderer.hpp"

#include "power_deluxe_log.hpp"
#include "icon_levels.hpp"

#include "erhe_file/program_directories.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_verify/verify.hpp"

#include <array>
#include <filesystem>

namespace power_deluxe {

namespace {

constexpr std::size_t vertices_per_quad   = 6;
constexpr std::size_t texture_count       = 2; // the map and the tileset
constexpr std::size_t projection_binding  = 0;
constexpr uint32_t    icon_binding        = 0; // samplers count on their own

}

Zoom_renderer::Zoom_renderer(erhe::graphics::Device& graphics_device, const erhe::graphics::Texture& tileset_texture)
    : m_graphics_device{graphics_device}
    , m_tileset_texture{tileset_texture}
    , m_fragment_outputs{
        erhe::graphics::Fragment_output{
            .name     = "out_color",
            .type     = erhe::graphics::Glsl_type::float_vec4,
            .location = 0
        }
    }
    , m_vertex_format{
        {
            0,
            {
                { erhe::dataformat::Format::format_32_vec2_float,   erhe::dataformat::Vertex_attribute_usage::position     },
                { erhe::dataformat::Format::format_32_vec2_float,   erhe::dataformat::Vertex_attribute_usage::tex_coord, 0 },
                { erhe::dataformat::Format::format_32_vec4_float,   erhe::dataformat::Vertex_attribute_usage::tex_coord, 1 },
                { erhe::dataformat::Format::format_32_scalar_float, erhe::dataformat::Vertex_attribute_usage::custom,    0 },
                { erhe::dataformat::Format::format_8_vec4_unorm,    erhe::dataformat::Vertex_attribute_usage::color,     0 },
                { erhe::dataformat::Format::format_32_scalar_float, erhe::dataformat::Vertex_attribute_usage::custom,    1 },
                { erhe::dataformat::Format::format_8_vec4_unorm,    erhe::dataformat::Vertex_attribute_usage::color,     1 },
                { erhe::dataformat::Format::format_32_vec2_float,   erhe::dataformat::Vertex_attribute_usage::custom,    2 }
            }
        }
    }
    , m_fetch_sampler{ // zoom.frag reads texels with texelFetch and does its own filtering
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::nearest,
            .mag_filter   = erhe::graphics::Filter::nearest,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "Zoom_renderer"
        }
    }
    , m_icon_sampler{ // zoom.frag names a whole level
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter   = erhe::graphics::Filter::linear,
            .mag_filter   = erhe::graphics::Filter::linear,
            .mipmap_mode  = erhe::graphics::Sampler_mipmap_mode::nearest,
            .address_mode = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .debug_label  = "Zoom_renderer icons"
        }
    }
    , m_projection_block{
        graphics_device,
        "projection",
        projection_binding,
        erhe::graphics::Shader_resource::Type::uniform_block
    }
    , m_clip_from_window_offset   {m_projection_block.add_mat4 ("clip_from_window")->get_offset_in_parent()}
    , m_fetch_from_texel_offset   {m_projection_block.add_vec4 ("fetch_from_texel")->get_offset_in_parent()} // scale, offset
    , m_texture_offset            {m_projection_block.add_uvec2("texture")->get_offset_in_parent()}
    , m_zoom_offset               {m_projection_block.add_vec2 ("zoom")->get_offset_in_parent()}
    , m_bind_group_layout{
        graphics_device,
        erhe::graphics::Bind_group_layout_create_info{
            .bindings    = {
                erhe::graphics::Bind_group_layout_binding{
                    .binding_point = projection_binding,
                    .type          = erhe::graphics::Binding_type::uniform_buffer,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::vertex | erhe::graphics::Shader_stage_flags::fragment
                },
                erhe::graphics::Bind_group_layout_binding{ // slots of the texture heap are sampler2D
                    .binding_point = icon_binding,
                    .type          = erhe::graphics::Binding_type::combined_image_sampler,
                    .name          = "s_icons",
                    .glsl_type     = erhe::graphics::Glsl_type::sampler_2d_array,
                    .stage_flags   = erhe::graphics::Shader_stage_flags::fragment
                }
            },
            .debug_label = "Zoom_renderer"
        }
    }
    , m_shader_stages    {make_shader_stages()}
    , m_vertex_buffer    {graphics_device, erhe::graphics::Buffer_target::vertex, "Zoom_renderer::m_vertex_buffer"}
    , m_projection_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Zoom_renderer::m_projection_buffer",
        m_projection_block.get_binding_point()
    }
    , m_vertex_input{graphics_device, erhe::graphics::Vertex_input_state_data::make(m_vertex_format)}
    , m_pipeline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Zoom_renderer"},
            .input_assembly = erhe::graphics::Input_assembly_state::triangle,
            .rasterization  = erhe::graphics::Rasterization_state::cull_mode_none,
            .depth_stencil  = erhe::graphics::Depth_stencil_state::depth_test_disabled_stencil_test_disabled,
        }
    }
    , m_texture_heap{graphics_device, tileset_texture, m_fetch_sampler, &m_bind_group_layout, texture_count}
{
    ERHE_VERIFY(m_vertex_format.streams.front().stride == sizeof(Vertex));
}

auto Zoom_renderer::make_shader_stages() -> erhe::graphics::Shader_stages
{
    erhe::graphics::Shader_stages_create_info create_info{
        .name                = "zoom",
        .interface_blocks    = { &m_projection_block },
        .fragment_outputs    = &m_fragment_outputs,
        .vertex_format       = &m_vertex_format,
        .shaders = {
            { erhe::graphics::Shader_type::vertex_shader,   std::filesystem::path{"zoom.vert"} },
            { erhe::graphics::Shader_type::fragment_shader, std::filesystem::path{"zoom.frag"} }
        },
        .extra_include_paths = {
            erhe::file::get_resource_path("res/shaders"),
            erhe::file::get_resource_path("res/power_deluxe/shaders")
        },
        .bind_group_layout   = &m_bind_group_layout
    };
    if (m_graphics_device.get_info().uses_bindless_texture()) {
        create_info.defines.emplace_back("ERHE_BINDLESS_TEXTURE", "1");
        create_info.extensions.push_back({erhe::graphics::Shader_type::fragment_shader, "GL_ARB_bindless_texture"});
    }
    erhe::graphics::Shader_stages_prototype prototype = erhe::graphics::build_shader_stages(m_graphics_device, std::move(create_info));
    if (!prototype.is_valid()) {
        log_startup->error("Compiling shader program {} failed", prototype.name());
        return erhe::graphics::Shader_stages{m_graphics_device, prototype.name()};
    }
    return erhe::graphics::Shader_stages{m_graphics_device, std::move(prototype)};
}

// A pixel larger on each side: a pixel that the image covers in part is drawn too
void Zoom_renderer::write_quad(const Zoom_quad& quad, const float zoom, const std::span<Vertex> vertices)
{
    const glm::vec2 p0 = quad.window_position - 1.0f;
    const glm::vec2 p1 = quad.window_position + (zoom * quad.scale * glm::vec2{quad.source_size}) + 1.0f;
    const bool      is_icon = quad.icon_layer >= 0;
    const glm::vec2 icon{quad.icon_layer, is_icon ? choose_icon_level(zoom * quad.scale) : 0};
    const std::array<glm::vec2, vertices_per_quad> positions{p0, glm::vec2{p1.x, p0.y}, p1, p0, p1, glm::vec2{p0.x, p1.y}};
    for (std::size_t i = 0; i < vertices_per_quad; ++i) {
        vertices[i] = Vertex{
            .position = positions[i],
            .origin   = quad.window_position,
            .source   = glm::vec4{quad.source_position, quad.source_size},
            .opacity  = quad.opacity,
            .fill     = quad.fill,
            .scale    = quad.scale,
            .tint     = quad.tint,
            .icon     = icon
        };
    }
}

void Zoom_renderer::render(
    erhe::graphics::Render_command_encoder& render_encoder,
    const erhe::graphics::Render_pass&      render_pass,
    const erhe::math::Viewport              viewport,
    const float                             zoom,
    const erhe::graphics::Texture&          map_texture,
    const Zoom_quad&                        map_quad,
    const std::span<const Zoom_quad>        quads,
    const erhe::graphics::Texture&          icon_texture
)
{
    erhe::graphics::Scoped_debug_group pass_scope{render_encoder.get_command_buffer(), "Zoom_renderer::render()"};

    erhe::graphics::Render_pipeline* const pipeline = m_pipeline.get_pipeline_for(
        render_pass.get_descriptor(),
        &erhe::graphics::Color_blend_state::color_blend_premultiplied,
        &m_shader_stages,
        &m_vertex_input,
        &m_vertex_format
    );
    if (pipeline == nullptr) {
        return;
    }

    const std::size_t                 vertex_count        = (1 + quads.size()) * vertices_per_quad;
    const std::size_t                 vertex_byte_count   = vertex_count * sizeof(Vertex);
    erhe::graphics::Ring_buffer_range vertex_buffer_range = m_vertex_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, vertex_byte_count);
    const std::span<Vertex>           vertices{reinterpret_cast<Vertex*>(vertex_buffer_range.get_span().data()), vertex_count};
    write_quad(map_quad, zoom, vertices.first(vertices_per_quad));
    for (std::size_t i = 0; i < quads.size(); ++i) {
        write_quad(quads[i], zoom, vertices.subspan((1 + i) * vertices_per_quad, vertices_per_quad));
    }
    vertex_buffer_range.bytes_written(vertex_byte_count);
    vertex_buffer_range.close();

    // All textures enter the heap before it is bound
    m_texture_heap.reset_heap(render_encoder.get_command_buffer());
    static_cast<void>(m_texture_heap.allocate(&map_texture, &m_fetch_sampler));
    static_cast<void>(m_texture_heap.allocate(&m_tileset_texture, &m_fetch_sampler));

    render_encoder.set_bind_group_layout(&m_bind_group_layout);
    render_encoder.set_render_pipeline(*pipeline);
    render_encoder.set_viewport_rect(viewport.x, viewport.y, viewport.width, viewport.height);
    render_encoder.set_scissor_rect(viewport.x, viewport.y, viewport.width, viewport.height);
    render_encoder.set_vertex_buffer(vertex_buffer_range.get_buffer()->get_buffer(), vertex_buffer_range.get_byte_start_offset_in_buffer(), 0);
    render_encoder.set_sampled_image(icon_binding, icon_texture, m_icon_sampler);
    m_texture_heap.bind(render_encoder);

    const bool is_bottom_first = m_graphics_device.get_info().coordinate_conventions.texture_origin == erhe::math::Texture_origin::bottom_left;
    draw(render_encoder, viewport, zoom, map_texture, is_bottom_first ? Texture_rows::bottom_first : Texture_rows::top_first, 0, 1);
    if (!quads.empty()) {
        draw(render_encoder, viewport, zoom, m_tileset_texture, Texture_rows::top_first, 1, quads.size()); // the vertices tell the icons
    }

    vertex_buffer_range.release();
    m_texture_heap.unbind(render_encoder.get_command_buffer());
}

void Zoom_renderer::draw(
    erhe::graphics::Render_command_encoder& render_encoder,
    const erhe::math::Viewport              viewport,
    const float                             zoom,
    const erhe::graphics::Texture&          texture,
    const Texture_rows                      texture_rows,
    const std::size_t                       first_quad,
    const std::size_t                       quad_count
)
{
    using erhe::graphics::as_span;
    using erhe::graphics::write;

    const uint64_t  handle           = m_texture_heap.get_shader_handle(&texture, &m_fetch_sampler);
    const glm::vec4 fetch_from_texel = (texture_rows == Texture_rows::bottom_first)
        ? glm::vec4{1.0f, -1.0f, 0.0f, static_cast<float>(texture.get_height() - 1)}
        : glm::vec4{1.0f,  1.0f, 0.0f, 0.0f};
    const glm::mat4 clip_from_window = erhe::math::create_orthographic(
        0.0f, static_cast<float>(viewport.width),
        static_cast<float>(viewport.height), 0.0f, // y goes down
        0.0f, 1.0f
    );

    const std::size_t                 byte_count = m_projection_block.get_size_bytes();
    erhe::graphics::Ring_buffer_range range      = m_projection_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
    const std::span<std::byte>        gpu_data   = range.get_span();
    write(gpu_data, m_clip_from_window_offset,    as_span(clip_from_window));
    write(gpu_data, m_texture_offset,             as_span(handle));
    write(gpu_data, m_zoom_offset,                as_span(glm::vec2{zoom, zoom}));
    write(gpu_data, m_fetch_from_texel_offset,    as_span(fetch_from_texel));
    range.bytes_written(byte_count);
    range.close();
    m_projection_buffer.bind(render_encoder, range);
    render_encoder.draw_primitives(
        m_pipeline.data.input_assembly.primitive_topology,
        first_quad * vertices_per_quad,
        quad_count * vertices_per_quad
    );
    range.release();
}

} // namespace power_deluxe
