#pragma once

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/shader_resource.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"

#include <array>
#include <span>

namespace erhe::graphics { class Device; }
#include "erhe_scene/camera_snapshot.hpp"

namespace erhe::scene {
    class Projection;
    class Trs_transform;
}

namespace erhe::scene_renderer {

class Camera_struct
{
public:
    std::size_t world_from_node;          // mat4
    std::size_t world_from_clip;          // mat4
    std::size_t clip_from_world;          // mat4
    std::size_t world_from_node_for_grid; // mat4
    std::size_t world_from_clip_for_grid; // mat4
    std::size_t clip_from_world_for_grid; // mat4
    std::size_t grid_from_world;          // mat4
    std::size_t world_from_grid;          // mat4
    std::size_t viewport;                 // vec4
    std::size_t fov;                      // vec4
    std::size_t clip_depth_direction;     // float 1.0 = forward depth, -1.0 = reverse depth
    std::size_t view_depth_near;          // float
    std::size_t view_depth_far;           // float
    std::size_t exposure;                 // float
    std::size_t grid_size;                // vec4
    std::size_t grid_line_width;          // vec4
    std::size_t grid_label;               // vec4 x = enable, y = text height fraction, z = label spacing, w = fade threshold (pixels per em)
    std::size_t grid_color;               // vec4[4] per-LOD-level line color (rgb, a = opacity)
    std::size_t grid_label_color;         // vec4 axis label color (rgb, a = opacity)
    // World-space translation snapped to the level-0 grid (xyz, y = 0,
    // w unused). The grid pass runs all line math in wrapped world space
    // (world - grid_offset) so coordinates stay small near the camera
    // (fp32 jitter fix far from origin): grid.vert adds the offset to
    // its wrapped-space plane geometry to get world positions for
    // gl_Position, grid.frag adds it back when computing axis label
    // world coordinates. A multiple of the level-0 cell size keeps
    // every LOD level's line pattern invariant under the shift
    // (level k cell size = level0 / div^k).
    std::size_t grid_offset;          // vec4, in grid space
    std::size_t grid_flags;           // vec4
    // Camera position in wrapped world space (xyz = camera position
    // minus grid_offset, w unused), computed in double on the CPU so
    // the grid shader gets a small, exact ray origin without doing the
    // large-magnitude subtraction itself.
    std::size_t grid_view_position;   // vec4
    std::size_t sky_checker;          // vec4 x, y = checker frequency, z = intensity a, w = intensity b
    std::size_t sky_horizon_color;    // vec4 rgb, w = horizon-to-zenith falloff power
    std::size_t sky_zenith_color;     // vec4 rgb, w unused
    std::size_t ground_horizon_color; // vec4 rgb, w = horizon-to-nadir falloff power
    std::size_t ground_nadir_color;   // vec4 rgb, w unused
    std::size_t ortho_sky_color;      // vec4 rgb = orthographic canvas color above world Y = 0, w = checker intensity a
    std::size_t ortho_ground_color;   // vec4 rgb = orthographic canvas color below world Y = 0, w = checker intensity b
    // Atmosphere (Hillaire) sky mode. Read by sky_atmosphere.frag; ignored by
    // the gradient sky and other passes.
    std::size_t sun_direction;        // vec4 xyz = world dir toward sun, w = sun illuminance
    std::size_t atmosphere;           // vec4 x = march steps, y = observer altitude (km), z = cos(sun angular radius), w = sun disc brightness
    std::size_t frame_number;         // uvec2
    std::size_t depth_pull;           // float meters the pass's vertices are pulled toward the camera (erhe_depth_pull.glsl)
    // View-relative space (doc/erhe/shadows.md "View-relative positions"):
    // world space translated so that the pass's view origin is at the
    // origin. standard.vert computes its vertex positions in this space
    // (Primitive_struct::view_relative_translation), so their fp32 rounding
    // scales with the distance from the view origin rather than from the
    // world origin. view_origin is the same in every cameras[] entry of a
    // pass (the first view's position, get_view_origin()).
    std::size_t view_origin;              // vec4 xyz = view origin in world, w = 0
    std::size_t clip_from_view_relative;  // mat4 clip_from_world * translate(view_origin), composed in double
    std::size_t wind;                     // vec4 xyz = world-space wind velocity (m/s), w = turbulence factor
    std::size_t wind_time;                // vec4 x = wind time as a fraction of the period, y = the period (s), zw unused
    std::size_t wind_frequency_ratios;    // vec4[2] per branch level the K frequency ratios
    std::size_t wind_amplitudes;          // vec4[2] per branch level the K amplitudes
    std::size_t wind_gust_waves;          // vec4[3] per gust wave xy = wave vector (cycles/m), z = advected phase (turns), w = amplitude
    std::size_t wind_leaf_waves;          // vec4[4] per leaf wave xyz = wave vector (cycles/m), w = advected phase (turns)
    std::size_t wind_leaf_amplitudes;     // vec4 the leaf waves' amplitudes
};

// The view origin of a pass whose (first) camera has this world_from_camera:
// the camera position, taken from the fp32 matrix as is, so the value is
// exactly representable and every consumer (camera block, primitive records,
// light block) reads the same bits.
[[nodiscard]] auto get_view_origin(const glm::mat4& world_from_camera) -> glm::vec3;

// clip_from_camera * inverse(world_from_camera) * translate(view_origin),
// composed in double precision from the fp32 inputs: the translation to the
// view origin cancels there instead of in fp32, so the result has entries of
// the magnitude of the view origin's distance from the camera, not of the
// camera's distance from the world origin. Shared by the camera block and the
// light block (Light_buffer::update()) so that a shadow pass camera and the
// receiver's light matrices are composed identically.
[[nodiscard]] auto get_clip_from_view_relative(
    const glm::mat4& clip_from_camera,
    const glm::mat4& world_from_camera,
    const glm::vec3& view_origin
) -> glm::dmat4;

// Grid rendering parameters written to the camera UBO; read by the
// editor's grid composition pass fragment shader (grid.frag). Other
// passes ignore these fields, so renderers that do not draw the grid
// can pass a default-constructed instance.
class Grid_parameters
{
public:
    // Cell size for each of the 4 grid LOD levels, in world units.
    glm::vec4                grid_size      {10.0f,   1.0f,  0.1f,  0.01f};
    // Line width for each of the 4 grid LOD levels.
    glm::vec4                grid_line_width{ 0.006f, 0.02f, 0.02f, 0.02f};
    // Axis coordinate labels: x = enable, y = text height as a fraction
    // of label spacing, z = label spacing in world units, w = fade
    // threshold: glyph size in pixels per em at which labels are fully
    // visible (fade starts at half of it; smaller = visible further).
    glm::vec4                grid_label     { 1.0f,   0.15f, 1.0f,  4.0f};
    // Per-LOD-level line colors (rgb, a = line opacity). Defaults match
    // the historical hardcoded grid shader tints.
    std::array<glm::vec4, 4> grid_color{
        glm::vec4{0.0f,  0.0f,  0.01f, 1.0f},
        glm::vec4{0.0f,  0.0f,  0.0f,  1.0f},
        glm::vec4{0.01f, 0.0f,  0.0f,  1.0f},
        glm::vec4{0.0f,  0.01f, 0.0f,  1.0f}
    };
    // Axis label color (rgb, a = opacity).
    glm::vec4                grid_label_color{0.0f, 0.0f, 0.0f, 1.0f};
    // Placement of the grid plane (grid y = 0) for this view.
    glm::mat4                world_from_grid{1.0f};
    // x, y = sign of the world axis that grid x / grid z run along (the
    // labels print world coordinates), z = 1 draws the grid at far depth
    // (behind all content) instead of depth tested at its plane.
    glm::vec4                grid_flags{1.0f, 1.0f, 0.0f, 0.0f};
};

// Sky rendering parameters written to the camera UBO; read by the
// editor's sky composition pass fragment shader (sky.frag). Other
// passes ignore these fields, so renderers that do not draw the sky
// can pass a default-constructed instance. Defaults match the
// historical hardcoded sky shader values.
class Sky_parameters
{
public:
    // x, y = checkerboard frequency in heading and elevation,
    // z = checker intensity a, w = checker intensity b.
    glm::vec4 sky_checker         {18.0f, 18.0f, 0.92f, 1.0f};
    // rgb = color at the horizon, w = horizon-to-zenith falloff power.
    glm::vec4 sky_horizon_color   { 0.3f,  0.3f, 0.33f, 10.0f};
    glm::vec4 sky_zenith_color    { 0.2f,  0.2f, 0.22f,  0.0f};
    // rgb = color at the horizon, w = horizon-to-nadir falloff power.
    glm::vec4 ground_horizon_color{ 0.2f,  0.2f, 0.2f,   8.0f};
    glm::vec4 ground_nadir_color  { 0.1f,  0.1f, 0.1f,   0.0f};
    // Orthographic cameras draw a checkerboard canvas in the grid plane
    // instead of the sky, one checker cell per grid cell (grid_size[1]).
    // rgb = canvas color above / below world Y = 0, w = checker intensity
    // a (sky) / b (ground).
    glm::vec4 ortho_sky_color     { 0.3f,  0.3f, 0.33f, 0.92f};
    glm::vec4 ortho_ground_color  { 0.2f,  0.2f, 0.2f,  1.0f};
    // Atmosphere (Hillaire) sky mode parameters. xyz = world-space direction
    // toward the sun, w = sun illuminance. Read by sky_atmosphere.frag only;
    // the gradient sky ignores these. Defaults give a mid-morning sun.
    glm::vec4 sun_direction       { 0.0f,  0.7071f, 0.7071f, 20.0f};
    // x = ray-march step count, y = observer altitude above sea level (km),
    // z = cos(sun angular radius), w = sun disc brightness multiplier.
    glm::vec4 atmosphere          {32.0f,  0.5f,    0.99996f, 30.0f};
};

// Branch spectrum levels of Wind_parameters: level 0 (trunk) and level 1 (branch).
inline constexpr std::size_t c_wind_branch_level_count = 2;
// Plane waves of the gust field (doc/erhe/scene_renderer.md "Gusts").
inline constexpr std::size_t c_wind_gust_wave_count = 3;
// Plane waves of the leaf turbulence field (doc/erhe/scene_renderer.md "Leaf flutter").
inline constexpr std::size_t c_wind_leaf_wave_count = 4;

// Wind of the foliage animation (doc/erhe/scene_renderer.md "Wind"), written
// to the camera UBO of every pass that draws scene meshes. The default is no wind.
class Wind_parameters
{
public:
    // xyz = world-space wind velocity (heading times speed, m/s), w = turbulence factor.
    glm::vec4 wind     {0.0f, 0.0f, 0.0f, 0.0f};
    // x = wind time as a fraction [0, 1) of the period, y = the period in seconds (make_wind_time()), zw unused.
    glm::vec4 wind_time{0.0f, 0.0f, 0.0f, 0.0f};
    // Per branch level (0, 1) the K frequency ratios and amplitudes of set_wind_spectra(); zero is no sway.
    std::array<glm::vec4, c_wind_branch_level_count> wind_frequency_ratios{};
    std::array<glm::vec4, c_wind_branch_level_count> wind_amplitudes{};
    // Per gust wave of set_wind_gusts(): xy = world xz wave vector (cycles per metre), z = advected phase (turns,
    // set_wind_advection_phases()), w = amplitude (the amplitudes sum to the gust strength); zero is a steady wind.
    std::array<glm::vec4, c_wind_gust_wave_count> wind_gust_waves{};
    // Per leaf wave of set_wind_leaf_waves(): xyz = world wave vector (cycles per metre), w = advected phase
    // (turns, set_wind_advection_phases()); and the waves' amplitudes. Zero is no flutter.
    std::array<glm::vec4, c_wind_leaf_wave_count> wind_leaf_waves{};
    glm::vec4                                     wind_leaf_amplitudes{0.0f};

    [[nodiscard]] auto operator==(const Wind_parameters& other) const -> bool = default;
};

class Camera_interface
{
public:
    // max_camera_count: per-frame cap on the number of distinct cameras
    //   recorded into the ring buffer (size of the underlying allocation).
    // view_count:   size N of the cameras[N] array inside the UBO
    //   block. 1 = single-view (default). 2 = stereo / OpenXR multiview.
    //   The shader reads camera.cameras[c_view_index]; c_view_index is 0
    //   for non-multiview shaders and gl_ViewIndex (from
    //   GL_EXT_multiview / SPV_KHR_multiview) for multiview ones.
    Camera_interface(erhe::graphics::Device& graphics_device, int max_camera_count, int view_count);

    erhe::graphics::Shader_resource camera_block;
    erhe::graphics::Shader_resource camera_struct;
    Camera_struct                   offsets{};
    std::size_t                     max_camera_count;
    std::size_t                     view_count;
};

// One view of a pass: the camera as the render phase's copy
// (erhe::scene::Camera_snapshot, captured by the thread that owns the camera)
// and the viewport it renders to. The renderers read no live camera node.
class Camera_view_input
{
public:
    const erhe::scene::Camera_snapshot* camera     {nullptr};
    erhe::math::Viewport                viewport   {};
    // Physical pixels per logical pixel of the render target (the window
    // display scale for a desktop viewport, 1.0 for a headset eye). Scales
    // the content wide-line renderer's negative (screen-space) line widths.
    float                          pixel_scale{1.0f};
};

class Camera_buffer : public erhe::graphics::Ring_buffer_client
{
public:
    Camera_buffer(erhe::graphics::Device& graphics_device, Camera_interface& camera_interface);

    auto update(
        const erhe::scene::Camera_snapshot&       camera,
        erhe::math::Viewport                      viewport,
        float                                     exposure,
        const Grid_parameters&                    grid_parameters,
        const Sky_parameters&                     sky_parameters,
        const Wind_parameters&                    wind_parameters,
        uint64_t                                  frame_number,
        bool                                      reverse_depth,
        erhe::math::Depth_range                   depth_range,
        const erhe::math::Coordinate_conventions& conventions = erhe::math::Coordinate_conventions{},
        float                                     depth_pull  = 0.0f
    ) -> erhe::graphics::Ring_buffer_range;

    // Overload taking a precomputed world<->camera Transform instead of
    // a Node. Used by the shadow pass, where the directional-light
    // "camera" is the snapped pose from Light_projection_transforms
    // (see Light::stable_directional_light_projection_transforms): the
    // shadow map is rasterized using that snapped pose, and the shading
    // pass samples it via the matching snapped texture_from_world in
    // light_buffer.cpp -- both sides must derive clip_from_world from
    // the SAME snapped transform, not from the raw light node.
    auto update(
        const erhe::scene::Projection&            camera_projection,
        const erhe::scene::Trs_transform&         world_from_camera,
        erhe::math::Viewport                      viewport,
        float                                     exposure,
        const Grid_parameters&                    grid_parameters,
        const Sky_parameters&                     sky_parameters,
        const Wind_parameters&                    wind_parameters,
        uint64_t                                  frame_number,
        bool                                      reverse_depth,
        erhe::math::Depth_range                   depth_range,
        const erhe::math::Coordinate_conventions& conventions = erhe::math::Coordinate_conventions{},
        float                                     depth_pull  = 0.0f
    ) -> erhe::graphics::Ring_buffer_range;

    // Multi-view variant: writes one Camera_struct entry per view into
    // the cameras[] array. The number of views must equal
    // Camera_interface::view_count (the array size declared in the
    // UBO block); shaders read camera.cameras[u_view_index]. Used for
    // single-pass stereo / OpenXR multiview rendering.
    auto update_views(
        std::span<const Camera_view_input>        views,
        float                                     exposure,
        const Grid_parameters&                    grid_parameters,
        const Sky_parameters&                     sky_parameters,
        const Wind_parameters&                    wind_parameters,
        uint64_t                                  frame_number,
        bool                                      reverse_depth,
        erhe::math::Depth_range                   depth_range,
        const erhe::math::Coordinate_conventions& conventions = erhe::math::Coordinate_conventions{},
        float                                     depth_pull  = 0.0f
    ) -> erhe::graphics::Ring_buffer_range;

private:
    Camera_interface& m_camera_interface;
};

} // namespace erhe::scene_renderer
