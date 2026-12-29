#pragma once

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/bind_group_layout.hpp"
#include "erhe_graphics/fragment_outputs.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_math/viewport.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace erhe::graphics {
    class Device;
    class Render_command_encoder;
    class Render_pass;
    class Texture;
}

namespace power_deluxe {

// A part of the tileset or a layer of the icons in the window, enlarged
class Zoom_quad
{
public:
    glm::vec2  window_position{0.0f, 0.0f}; // of the top left corner
    glm::ivec2 source_position{0, 0};       // in texels; not used by an icon
    glm::ivec2 source_size    {0, 0};       // of an icon the texels of a tile
    float      opacity        {1.0f};
    uint32_t   fill           {0}; // linear 0xAABBGGRR in place of the image; 0 is the image
    float      scale          {1.0f}; // of the image, besides the zoom
    uint32_t   tint           {0xffffffffu}; // linear 0xAABBGGRR, multiplies the image
    int        icon_layer     {-1};   // of the texture of the icons; -1 is an image of the tileset
};

// Enlarges texels to pixels, each pixel the average of the texels it covers; icons have mip levels in place of that (doc/power_deluxe.md "Drawing the map")
class Zoom_renderer
{
public:
    Zoom_renderer(erhe::graphics::Device& graphics_device, const erhe::graphics::Texture& tileset_texture);

    // The map from a texture that was rendered to, and over it the quads in their order
    void render(
        erhe::graphics::Render_command_encoder& render_encoder,
        const erhe::graphics::Render_pass&      render_pass,
        erhe::math::Viewport                    viewport,
        float                                   zoom,
        const erhe::graphics::Texture&          map_texture,
        const Zoom_quad&                        map_quad,
        std::span<const Zoom_quad>              quads,
        const erhe::graphics::Texture&          icon_texture // array with the levels of core/icon_levels.hpp
    );

private:
    class Vertex
    {
    public:
        glm::vec2 position;
        glm::vec2 origin;
        glm::vec4 source;
        float     opacity;
        uint32_t  fill;
        float     scale;
        uint32_t  tint;
        glm::vec2 icon; // layer, or -1, and level
    };

    enum class Texture_rows : unsigned int {
        top_first = 0,
        bottom_first
    };

    [[nodiscard]] auto make_shader_stages() -> erhe::graphics::Shader_stages;

    static void write_quad(const Zoom_quad& quad, float zoom, std::span<Vertex> vertices);

    void draw(
        erhe::graphics::Render_command_encoder& render_encoder,
        erhe::math::Viewport                    viewport,
        float                                   zoom,
        const erhe::graphics::Texture&          texture,
        Texture_rows                            texture_rows,
        std::size_t                             first_quad,
        std::size_t                             quad_count
    );

    erhe::graphics::Device&              m_graphics_device;
    const erhe::graphics::Texture&       m_tileset_texture;
    erhe::graphics::Fragment_outputs     m_fragment_outputs;
    erhe::dataformat::Vertex_format      m_vertex_format;
    erhe::graphics::Sampler              m_fetch_sampler;
    erhe::graphics::Sampler              m_icon_sampler;
    erhe::graphics::Shader_resource      m_projection_block;
    std::size_t                          m_clip_from_window_offset;
    std::size_t                          m_fetch_from_texel_offset;
    std::size_t                          m_texture_offset;
    std::size_t                          m_zoom_offset;
    erhe::graphics::Bind_group_layout    m_bind_group_layout;
    erhe::graphics::Shader_stages        m_shader_stages;
    erhe::graphics::Ring_buffer_client   m_vertex_buffer;
    erhe::graphics::Ring_buffer_client   m_projection_buffer;
    erhe::graphics::Vertex_input_state   m_vertex_input;
    erhe::graphics::Base_render_pipeline m_pipeline;
    erhe::graphics::Texture_heap         m_texture_heap;
};

} // namespace power_deluxe
