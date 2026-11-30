#pragma once

// Internal helper for Content_wide_line_compute_renderer. The data laid
// out by write_view_block matches the Content_wide_line_view_offsets
// that Content_wide_line_interface publishes: the compute shader reads
// cameras[] and the per-dispatch fields before writing the triangle
// SSBO, and the graphics stages read cameras[] when drawing it.

#include "erhe_graphics/span.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene_renderer/content_wide_line_interface.hpp"
#include "erhe_scene_renderer/primitive_buffer.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <span>

namespace erhe::scene_renderer {

class Per_view_camera
{
public:
    glm::mat4 clip_from_world;
    glm::vec4 viewport;
    glm::vec4 fov;
    glm::vec4 view_position_in_world;
    float     pixel_scale;
    float     view_depth_near;
};

[[nodiscard]] inline auto build_per_view_camera(
    const erhe::scene::Camera_snapshot&       camera,
    const erhe::math::Viewport&               viewport,
    const float                               pixel_scale,
    const bool                                reverse_depth,
    const erhe::math::Depth_range             depth_range,
    const erhe::math::Coordinate_conventions& conventions
) -> Per_view_camera
{
    const erhe::scene::Projection& projection       = camera.projection();
    const erhe::scene::Transform   clip_from_camera = projection.clip_from_node_transform(viewport, reverse_depth, depth_range, conventions);
    const glm::mat4                clip_from_world  = clip_from_camera.get_matrix() * camera.node_from_world();
    const glm::mat4&               world_from_node  = camera.world_from_node();
    const glm::vec4                view_position_in_world{world_from_node[3]};
    const erhe::scene::Projection::Fov_sides fov    = projection.get_fov_sides(viewport);
    return Per_view_camera{
        .clip_from_world        = clip_from_world,
        .viewport               = glm::vec4{
            static_cast<float>(viewport.x),
            static_cast<float>(viewport.y),
            static_cast<float>(viewport.width),
            static_cast<float>(viewport.height)
        },
        .fov                    = glm::vec4{fov.left, fov.right, fov.up, fov.down},
        .view_position_in_world = view_position_in_world,
        .pixel_scale            = pixel_scale,
        .view_depth_near        = projection.get_z_near()
    };
}

class Dispatch_per_frame_params
{
public:
    std::span<const Per_view_camera> per_view_cameras;
    uint32_t                         view_count_runtime;
    float                            vp_y_sign;
    float                            clip_depth_direction;
    float                            line_bias_margin;
    float                            window_to_ndc_scale;
};

// The wind fields of a view block (Content_wide_line_view_offsets); zero for a record that does not sway.
class Content_wide_line_view_wind
{
public:
    uint32_t  base_word    {0};
    uint32_t  stride_words {0};
    glm::vec4 wind_response{0.0f};
    glm::vec4 wind_branch  {0.0f};
};

// The indexed edge fields of a view block (Content_wide_line_view_offsets); zero for endpoint pairs.
class Content_wide_line_view_indexed
{
public:
    uint32_t first_edge           {0};
    uint32_t position_base_word   {0};
    uint32_t position_stride_words{0};
};

inline void write_view_block(
    std::span<std::byte>                  view_data,
    const Content_wide_line_view_offsets& offsets,
    const Dispatch_per_frame_params&      frame_params,
    const glm::mat4&                      world_from_node,
    const glm::vec4&                      color,
    float                                 line_width,
    float                                 depth_pull,
    uint32_t                              edge_count,
    uint32_t                              base_joint_index,
    // Vertex position dequantization affine for this dispatch. The compute
    // renderer reads the separate, never quantized edge-line stream and
    // passes the identity.
    const Position_quantization&          position_quantization,
    const Content_wide_line_view_wind&    wind,
    const Content_wide_line_view_indexed& indexed
)
{
    using erhe::graphics::as_span;
    using erhe::graphics::write;

    for (std::size_t v = 0; v < frame_params.per_view_cameras.size(); ++v) {
        const std::size_t base = v * offsets.camera_stride;
        write(view_data, base + offsets.clip_from_world,        as_span(frame_params.per_view_cameras[v].clip_from_world       ));
        write(view_data, base + offsets.viewport,               as_span(frame_params.per_view_cameras[v].viewport              ));
        write(view_data, base + offsets.fov,                    as_span(frame_params.per_view_cameras[v].fov                   ));
        write(view_data, base + offsets.view_position_in_world, as_span(frame_params.per_view_cameras[v].view_position_in_world));
        write(view_data, base + offsets.pixel_scale,            as_span(frame_params.per_view_cameras[v].pixel_scale           ));
        write(view_data, base + offsets.view_depth_near,        as_span(frame_params.per_view_cameras[v].view_depth_near       ));
    }

    const glm::vec4 line_color_with_width{color.x, color.y, color.z, line_width};

    write(view_data, offsets.world_from_node,      as_span(world_from_node                ));
    write(view_data, offsets.line_color,           as_span(line_color_with_width          ));
    write(view_data, offsets.edge_count,           as_span(edge_count                     ));
    write(view_data, offsets.view_count,           as_span(frame_params.view_count_runtime));
    write(view_data, offsets.vp_y_sign,            as_span(frame_params.vp_y_sign         ));
    write(view_data, offsets.clip_depth_direction, as_span(frame_params.clip_depth_direction));
    write(view_data, offsets.base_joint_index,     as_span(base_joint_index               ));
    write(view_data, offsets.position_scale,       as_span(position_quantization.scale     ));
    write(view_data, offsets.position_offset,      as_span(position_quantization.offset    ));
    write(view_data, offsets.wind_base_word,       as_span(wind.base_word                  ));
    write(view_data, offsets.wind_stride_words,    as_span(wind.stride_words               ));
    write(view_data, offsets.wind_response,        as_span(wind.wind_response              ));
    write(view_data, offsets.wind_branch,          as_span(wind.wind_branch                ));
    write(view_data, offsets.first_edge,           as_span(indexed.first_edge              ));
    write(view_data, offsets.position_base_word,   as_span(indexed.position_base_word      ));
    write(view_data, offsets.position_stride_words, as_span(indexed.position_stride_words  ));
    write(view_data, offsets.line_bias_margin,     as_span(frame_params.line_bias_margin    ));
    write(view_data, offsets.window_to_ndc_scale,  as_span(frame_params.window_to_ndc_scale ));
    write(view_data, offsets.depth_pull,           as_span(depth_pull                       ));
}

} // namespace erhe::scene_renderer
