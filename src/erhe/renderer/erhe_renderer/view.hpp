#pragma once

#include <array>
#include <cstddef>
#include <glm/glm.hpp>

namespace erhe::renderer {

class View
{
public:
    glm::mat4 clip_from_world       {1.0f};
    glm::vec4 viewport              {0.0f};
    glm::vec4 fov_sides             {-1.0f, 1.0f, 1.0f, -1.0f}; // left, right, up, down
    glm::vec4 view_position_in_world{0.0f}; // xyz used, w padding
    // Physical pixels per logical pixel of the render target this view draws
    // into (the window display scale for a desktop viewport, 1.0 for a
    // headset eye). A negative (screen-space) line thickness is in logical
    // pixels and is multiplied by this to get framebuffer pixels.
    float     pixel_scale           {1.0f};
    // Quads that a compositor draws over the frame, x and y in -1..1 on the quad. What a bucket with
    // Debug_renderer_config::clip_by_quads draws is not drawn behind them (doc/erhe/renderer.md "Compositor quads").
    static constexpr std::size_t max_clip_quad_count = 4;
    std::array<glm::mat4, max_clip_quad_count> world_from_clip_quads{};
    std::size_t                                clip_quad_count{0};
};

} // namespace erhe::renderer
