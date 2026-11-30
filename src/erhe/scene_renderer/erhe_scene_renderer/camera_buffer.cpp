// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"

#include "erhe_graphics/span.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/transform.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_verify/verify.hpp"

#include <cmath>
#include <cstring>

namespace erhe::scene_renderer {

Camera_interface::Camera_interface(erhe::graphics::Device& graphics_device, const int max_camera_count, const int view_count)
    : camera_block{graphics_device, "camera", camera_buffer_binding_point, erhe::graphics::Shader_resource::Type::uniform_block}
    , camera_struct{graphics_device, "Camera"}
    , offsets{
        .world_from_node          = camera_struct.add_mat4 ("world_from_node"         )->get_offset_in_parent(),
        .world_from_clip          = camera_struct.add_mat4 ("world_from_clip"         )->get_offset_in_parent(),
        .clip_from_world          = camera_struct.add_mat4 ("clip_from_world"         )->get_offset_in_parent(),
        .world_from_node_for_grid = camera_struct.add_mat4 ("world_from_node_for_grid")->get_offset_in_parent(),
        .world_from_clip_for_grid = camera_struct.add_mat4 ("world_from_clip_for_grid")->get_offset_in_parent(),
        .clip_from_world_for_grid = camera_struct.add_mat4 ("clip_from_world_for_grid")->get_offset_in_parent(),
        .grid_from_world          = camera_struct.add_mat4 ("grid_from_world"         )->get_offset_in_parent(),
        .world_from_grid          = camera_struct.add_mat4 ("world_from_grid"         )->get_offset_in_parent(),
        .viewport                 = camera_struct.add_vec4 ("viewport"                )->get_offset_in_parent(),
        .fov                      = camera_struct.add_vec4 ("fov"                     )->get_offset_in_parent(),
        .clip_depth_direction     = camera_struct.add_float("clip_depth_direction"    )->get_offset_in_parent(),
        .view_depth_near          = camera_struct.add_float("view_depth_near"         )->get_offset_in_parent(),
        .view_depth_far           = camera_struct.add_float("view_depth_far"          )->get_offset_in_parent(),
        .exposure                 = camera_struct.add_float("exposure"                )->get_offset_in_parent(),
        .grid_size                = camera_struct.add_vec4 ("grid_size"               )->get_offset_in_parent(),
        .grid_line_width          = camera_struct.add_vec4 ("grid_line_width"         )->get_offset_in_parent(),
        .grid_label               = camera_struct.add_vec4 ("grid_label"              )->get_offset_in_parent(),
        .grid_color               = camera_struct.add_vec4 ("grid_color", 4           )->get_offset_in_parent(),
        .grid_label_color         = camera_struct.add_vec4 ("grid_label_color"        )->get_offset_in_parent(),
        .grid_offset              = camera_struct.add_vec4 ("grid_offset"             )->get_offset_in_parent(),
        .grid_flags               = camera_struct.add_vec4 ("grid_flags"              )->get_offset_in_parent(),
        .grid_view_position       = camera_struct.add_vec4 ("grid_view_position"      )->get_offset_in_parent(),
        .sky_checker              = camera_struct.add_vec4 ("sky_checker"             )->get_offset_in_parent(),
        .sky_horizon_color        = camera_struct.add_vec4 ("sky_horizon_color"       )->get_offset_in_parent(),
        .sky_zenith_color         = camera_struct.add_vec4 ("sky_zenith_color"        )->get_offset_in_parent(),
        .ground_horizon_color     = camera_struct.add_vec4 ("ground_horizon_color"    )->get_offset_in_parent(),
        .ground_nadir_color       = camera_struct.add_vec4 ("ground_nadir_color"      )->get_offset_in_parent(),
        .ortho_sky_color          = camera_struct.add_vec4 ("ortho_sky_color"         )->get_offset_in_parent(),
        .ortho_ground_color       = camera_struct.add_vec4 ("ortho_ground_color"      )->get_offset_in_parent(),
        .sun_direction            = camera_struct.add_vec4 ("sun_direction"           )->get_offset_in_parent(),
        .atmosphere               = camera_struct.add_vec4 ("atmosphere"              )->get_offset_in_parent(),
        .frame_number             = camera_struct.add_uvec2("frame_number"            )->get_offset_in_parent(),
        .depth_pull               = camera_struct.add_float("depth_pull"              )->get_offset_in_parent(),
        .view_origin              = camera_struct.add_vec4 ("view_origin"             )->get_offset_in_parent(),
        .clip_from_view_relative  = camera_struct.add_mat4 ("clip_from_view_relative" )->get_offset_in_parent(),
        .wind                     = camera_struct.add_vec4 ("wind"                    )->get_offset_in_parent(),
        .wind_time                = camera_struct.add_vec4 ("wind_time"               )->get_offset_in_parent(),
        .wind_frequency_ratios    = camera_struct.add_vec4 ("wind_frequency_ratios", c_wind_branch_level_count)->get_offset_in_parent(),
        .wind_amplitudes          = camera_struct.add_vec4 ("wind_amplitudes",       c_wind_branch_level_count)->get_offset_in_parent(),
        .wind_gust_waves          = camera_struct.add_vec4 ("wind_gust_waves",       c_wind_gust_wave_count)->get_offset_in_parent(),
        .wind_leaf_waves          = camera_struct.add_vec4 ("wind_leaf_waves",       c_wind_leaf_wave_count)->get_offset_in_parent(),
        .wind_leaf_amplitudes     = camera_struct.add_vec4 ("wind_leaf_amplitudes"    )->get_offset_in_parent(),
    }
    , max_camera_count{static_cast<std::size_t>(max_camera_count)}
    , view_count{static_cast<std::size_t>(view_count)}
{
    ERHE_VERIFY(view_count >= 1);
    camera_block.add_struct("cameras", &camera_struct, static_cast<std::size_t>(view_count));
}

Camera_buffer::Camera_buffer(erhe::graphics::Device& graphics_device, Camera_interface& camera_interface)
    : Ring_buffer_client{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Camera_buffer",
        camera_interface.camera_block.get_binding_point()
    }
    , m_camera_interface{camera_interface}
{
}

auto get_view_origin(const glm::mat4& world_from_camera) -> glm::vec3
{
    return glm::vec3{world_from_camera[3]};
}

auto get_clip_from_view_relative(
    const glm::mat4& clip_from_camera,
    const glm::mat4& world_from_camera,
    const glm::vec3& view_origin
) -> glm::dmat4
{
    const glm::dmat4 camera_from_world = glm::inverse(glm::dmat4{world_from_camera});
    glm::dmat4 world_from_view_relative{1.0};
    world_from_view_relative[3] = glm::dvec4{glm::dvec3{view_origin}, 1.0};
    return glm::dmat4{clip_from_camera} * camera_from_world * world_from_view_relative;
}

namespace {

void write_camera_entry(
    std::span<std::byte>                      gpu_data,
    std::size_t                               write_offset,
    const Camera_struct&                      offsets,
    const erhe::scene::Projection&            camera_projection,
    const erhe::scene::Trs_transform&         world_from_camera,
    erhe::math::Viewport                      viewport,
    float                                     exposure,
    const Grid_parameters&                    grid_parameters,
    const Sky_parameters&                     sky_parameters,
    const Wind_parameters&                    wind_parameters,
    uint64_t                                  frame_number,
    const bool                                reverse_depth,
    const erhe::math::Depth_range             depth_range,
    const erhe::math::Coordinate_conventions& conventions,
    const glm::vec3&                          view_origin,
    const float                               depth_pull
)
{
    const glm::mat4&              world_from_camera_node     = world_from_camera.get_matrix();
    const glm::mat4&              camera_node_from_world     = world_from_camera.get_inverse_matrix();
    const erhe::scene::Transform& clip_from_camera_transform = camera_projection.clip_from_node_transform(viewport, reverse_depth, depth_range, conventions);
    const glm::mat4               world_from_clip            = world_from_camera_node * clip_from_camera_transform.get_inverse_matrix();
    const glm::mat4               clip_from_world            = clip_from_camera_transform.get_matrix() * camera_node_from_world;
    const glm::mat4               clip_from_view_relative    = glm::mat4{get_clip_from_view_relative(clip_from_camera_transform.get_matrix(), world_from_camera_node, view_origin)};
    const glm::vec4               view_origin_vec4           = glm::vec4{view_origin, 0.0f};
    const float     viewport_floats[4] {
        static_cast<float>(viewport.x),
        static_cast<float>(viewport.y),
        static_cast<float>(viewport.width),
        static_cast<float>(viewport.height)
    };
    const auto      fov_sides            = camera_projection.get_fov_sides(viewport);
    const float     fov_floats[4]        { fov_sides.left, fov_sides.right, fov_sides.up, fov_sides.down };
    const float     clip_depth_direction = reverse_depth ? -1.0f : 1.0f;
    const float     view_depth_near      = camera_projection.get_z_near();
    const float     view_depth_far       = camera_projection.get_z_far();

    const glm::mat4 world_from_grid       = grid_parameters.world_from_grid;
    const glm::mat4 grid_from_world       = glm::inverse(world_from_grid);
    const glm::vec4 camera_in_world       = glm::vec4{world_from_camera.get_translation(), 1.0f};
    const glm::vec4 camera_in_grid        = grid_from_world * camera_in_world;
    const double    level0_cell_size      = static_cast<double>(grid_parameters.grid_size.x);
    const double    grid_offset_x_in_grid = level0_cell_size * std::round(static_cast<double>(camera_in_grid.x) / level0_cell_size);
    //const double    grid_offset_y_in_grid = level0_cell_size * std::floor(static_cast<double>(camera_in_grid.y) / level0_cell_size);
    const double    grid_offset_z_in_grid = level0_cell_size * std::round(static_cast<double>(camera_in_grid.z) / level0_cell_size);
    const glm::vec4 grid_offset_in_grid   = glm::vec4{static_cast<float>(grid_offset_x_in_grid), 0.0f, static_cast<float>(grid_offset_z_in_grid), 0.0f};
    const glm::vec3 grid_offset_in_world  = glm::vec3{world_from_grid * grid_offset_in_grid};
    const erhe::scene::Trs_transform world_from_camera_node_transform_for_grid{
        world_from_camera.get_translation() - grid_offset_in_world,
        world_from_camera.get_rotation()
    };
    const glm::vec3 grid_view_position              = world_from_camera_node_transform_for_grid.get_translation();
    const glm::mat4 world_from_node_matrix_for_grid = world_from_camera_node_transform_for_grid.get_matrix();
    const glm::mat4 world_from_clip_matrix_for_grid = world_from_node_matrix_for_grid * clip_from_camera_transform.get_inverse_matrix();
    const glm::mat4 clip_from_world_for_grid        = glm::inverse(world_from_clip_matrix_for_grid);

    using erhe::graphics::as_span;
    using erhe::graphics::write;
    write(gpu_data, write_offset + offsets.world_from_node,          as_span(world_from_camera_node         ));
    write(gpu_data, write_offset + offsets.world_from_clip,          as_span(world_from_clip                ));
    write(gpu_data, write_offset + offsets.clip_from_world,          as_span(clip_from_world                ));
    write(gpu_data, write_offset + offsets.world_from_node_for_grid, as_span(world_from_node_matrix_for_grid));
    write(gpu_data, write_offset + offsets.world_from_clip_for_grid, as_span(world_from_clip_matrix_for_grid));
    write(gpu_data, write_offset + offsets.clip_from_world_for_grid, as_span(clip_from_world_for_grid       ));
    write(gpu_data, write_offset + offsets.world_from_grid,          as_span(world_from_grid                ));
    write(gpu_data, write_offset + offsets.grid_from_world,          as_span(grid_from_world                ));
    write(gpu_data, write_offset + offsets.viewport,                 as_span(viewport_floats                ));
    write(gpu_data, write_offset + offsets.fov,                      as_span(fov_floats                     ));
    write(gpu_data, write_offset + offsets.clip_depth_direction,     as_span(clip_depth_direction           ));
    write(gpu_data, write_offset + offsets.view_depth_near,          as_span(view_depth_near                ));
    write(gpu_data, write_offset + offsets.view_depth_far,           as_span(view_depth_far                 ));
    write(gpu_data, write_offset + offsets.exposure,                 as_span(exposure                       ));
    write(gpu_data, write_offset + offsets.grid_size,                as_span(grid_parameters.grid_size      ));
    write(gpu_data, write_offset + offsets.grid_line_width,          as_span(grid_parameters.grid_line_width));
    write(gpu_data, write_offset + offsets.grid_label,               as_span(grid_parameters.grid_label     ));
    for (std::size_t i = 0; i < grid_parameters.grid_color.size(); ++i) {
        // std140 vec4 array: 16 byte element stride
        write(gpu_data, write_offset + offsets.grid_color + (i * sizeof(glm::vec4)), as_span(grid_parameters.grid_color[i]));
    }
    write(gpu_data, write_offset + offsets.grid_label_color,     as_span(grid_parameters.grid_label_color    ));
    write(gpu_data, write_offset + offsets.grid_offset,          as_span(grid_offset_in_grid                 ));
    write(gpu_data, write_offset + offsets.grid_flags,           as_span(grid_parameters.grid_flags          ));
    write(gpu_data, write_offset + offsets.grid_view_position,   as_span(grid_view_position                  ));
    write(gpu_data, write_offset + offsets.sky_checker,          as_span(sky_parameters.sky_checker          ));
    write(gpu_data, write_offset + offsets.sky_horizon_color,    as_span(sky_parameters.sky_horizon_color    ));
    write(gpu_data, write_offset + offsets.sky_zenith_color,     as_span(sky_parameters.sky_zenith_color     ));
    write(gpu_data, write_offset + offsets.ground_horizon_color, as_span(sky_parameters.ground_horizon_color ));
    write(gpu_data, write_offset + offsets.ground_nadir_color,   as_span(sky_parameters.ground_nadir_color   ));
    write(gpu_data, write_offset + offsets.ortho_sky_color,      as_span(sky_parameters.ortho_sky_color      ));
    write(gpu_data, write_offset + offsets.ortho_ground_color,   as_span(sky_parameters.ortho_ground_color   ));
    write(gpu_data, write_offset + offsets.sun_direction,        as_span(sky_parameters.sun_direction        ));
    write(gpu_data, write_offset + offsets.atmosphere,           as_span(sky_parameters.atmosphere           ));
    write(gpu_data, write_offset + offsets.frame_number,         as_span(frame_number                        ));
    write(gpu_data, write_offset + offsets.depth_pull,           as_span(depth_pull                          ));
    write(gpu_data, write_offset + offsets.view_origin,             as_span(view_origin_vec4       ));
    write(gpu_data, write_offset + offsets.clip_from_view_relative, as_span(clip_from_view_relative));
    write(gpu_data, write_offset + offsets.wind,                    as_span(wind_parameters.wind     ));
    write(gpu_data, write_offset + offsets.wind_time,               as_span(wind_parameters.wind_time));
    for (std::size_t level = 0; level < c_wind_branch_level_count; ++level) {
        write(gpu_data, write_offset + offsets.wind_frequency_ratios + (level * sizeof(glm::vec4)), as_span(wind_parameters.wind_frequency_ratios[level]));
        write(gpu_data, write_offset + offsets.wind_amplitudes       + (level * sizeof(glm::vec4)), as_span(wind_parameters.wind_amplitudes[level]));
    }
    for (std::size_t wave = 0; wave < c_wind_gust_wave_count; ++wave) {
        write(gpu_data, write_offset + offsets.wind_gust_waves + (wave * sizeof(glm::vec4)), as_span(wind_parameters.wind_gust_waves[wave]));
    }
    for (std::size_t wave = 0; wave < c_wind_leaf_wave_count; ++wave) {
        write(gpu_data, write_offset + offsets.wind_leaf_waves + (wave * sizeof(glm::vec4)), as_span(wind_parameters.wind_leaf_waves[wave]));
    }
    write(gpu_data, write_offset + offsets.wind_leaf_amplitudes, as_span(wind_parameters.wind_leaf_amplitudes));
}

} // anonymous namespace

auto Camera_buffer::update(
    const erhe::scene::Camera_snapshot&       camera,
    erhe::math::Viewport                      viewport,
    float                                     exposure,
    const Grid_parameters&                    grid_parameters,
    const Sky_parameters&                     sky_parameters,
    const Wind_parameters&                    wind_parameters,
    uint64_t                                  frame_number,
    const bool                                reverse_depth,
    const erhe::math::Depth_range             depth_range,
    const erhe::math::Coordinate_conventions& conventions,
    const float                               depth_pull
) -> erhe::graphics::Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    SPDLOG_LOGGER_TRACE(log_render, "write_offset = {}", m_writer.write_offset);

    const std::size_t entry_size  = m_camera_interface.camera_struct.get_size_bytes();
    // Bind the full block (cameras[view_count]) so the shader can read
    // any cameras[c_view_index] within range. Ring-buffer storage is
    // recycled, so trailing entries past index 0 must be explicitly zeroed.
    const std::size_t block_size  = entry_size * m_camera_interface.view_count;
    const auto&       offsets     = m_camera_interface.offsets;

    erhe::graphics::Ring_buffer_range buffer_range = acquire(erhe::graphics::Ring_buffer_usage::CPU_write, block_size);
    std::span<std::byte>              gpu_data     = buffer_range.get_span();

    const erhe::scene::Trs_transform& world_from_camera = camera.world_from_node_transform();
    write_camera_entry(
        gpu_data, 0, offsets,
        camera.projection(), world_from_camera,
        viewport,
        exposure, grid_parameters, sky_parameters, wind_parameters, frame_number,
        reverse_depth, depth_range, conventions,
        get_view_origin(world_from_camera.get_matrix()),
        depth_pull
    );
    if (block_size > entry_size) {
        std::memset(gpu_data.data() + entry_size, 0, block_size - entry_size);
    }

    buffer_range.bytes_written(block_size);
    buffer_range.close();

    return buffer_range;
}

auto Camera_buffer::update(
    const erhe::scene::Projection&            camera_projection,
    const erhe::scene::Trs_transform&         world_from_camera,
    erhe::math::Viewport                      viewport,
    float                                     exposure,
    const Grid_parameters&                    grid_parameters,
    const Sky_parameters&                     sky_parameters,
    const Wind_parameters&                    wind_parameters,
    uint64_t                                  frame_number,
    const bool                                reverse_depth,
    const erhe::math::Depth_range             depth_range,
    const erhe::math::Coordinate_conventions& conventions,
    const float                               depth_pull
) -> erhe::graphics::Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    const std::size_t entry_size = m_camera_interface.camera_struct.get_size_bytes();
    const std::size_t block_size = entry_size * m_camera_interface.view_count;
    const auto&       offsets    = m_camera_interface.offsets;

    erhe::graphics::Ring_buffer_range buffer_range = acquire(erhe::graphics::Ring_buffer_usage::CPU_write, block_size);
    std::span<std::byte>              gpu_data     = buffer_range.get_span();

    write_camera_entry(
        gpu_data, 0, offsets,
        camera_projection,
        world_from_camera,
        viewport,
        exposure, grid_parameters, sky_parameters, wind_parameters, frame_number,
        reverse_depth, depth_range, conventions,
        get_view_origin(world_from_camera.get_matrix()),
        depth_pull
    );
    if (block_size > entry_size) {
        std::memset(gpu_data.data() + entry_size, 0, block_size - entry_size);
    }

    buffer_range.bytes_written(block_size);
    buffer_range.close();

    return buffer_range;
}

auto Camera_buffer::update_views(
    std::span<const Camera_view_input>        views,
    float                                     exposure,
    const Grid_parameters&                    grid_parameters,
    const Sky_parameters&                     sky_parameters,
    const Wind_parameters&                    wind_parameters,
    uint64_t                                  frame_number,
    const bool                                reverse_depth,
    const erhe::math::Depth_range             depth_range,
    const erhe::math::Coordinate_conventions& conventions,
    const float                               depth_pull
) -> erhe::graphics::Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    // The number of input views must match the cameras[N] array size
    // declared in the UBO block; otherwise shader reads of
    // cameras[c_view_index] would alias entries we never wrote.
    ERHE_VERIFY(views.size() == m_camera_interface.view_count);

    const std::size_t entry_size = m_camera_interface.camera_struct.get_size_bytes();
    const std::size_t block_size = entry_size * m_camera_interface.view_count;
    const auto&       offsets    = m_camera_interface.offsets;

    erhe::graphics::Ring_buffer_range buffer_range = acquire(erhe::graphics::Ring_buffer_usage::CPU_write, block_size);
    std::span<std::byte>              gpu_data     = buffer_range.get_span();

    // One view origin for the whole pass: the primitive records carry one
    // view-relative translation per primitive, shared by every view.
    ERHE_VERIFY(!views.empty() && (views.front().camera != nullptr));
    const glm::vec3 view_origin = get_view_origin(views.front().camera->world_from_node());

    std::size_t write_offset = 0;
    for (const Camera_view_input& view : views) {
        ERHE_VERIFY(view.camera != nullptr);
        write_camera_entry(
            gpu_data, write_offset, offsets,
            view.camera->projection(),
            view.camera->world_from_node_transform(),
            view.viewport,
            exposure, grid_parameters, sky_parameters, wind_parameters, frame_number,
            reverse_depth, depth_range, conventions,
            view_origin,
            depth_pull
        );
        write_offset += entry_size;
    }

    buffer_range.bytes_written(block_size);
    buffer_range.close();

    return buffer_range;
}

} // namespace erhe::scene_renderer
