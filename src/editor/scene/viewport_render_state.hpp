#pragma once

#include "scene/mesh_form.hpp"

#include "erhe_math/viewport.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <limits>
#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace erhe::scene {
    class Camera;
    class Xformable; using Node = Xformable;
}

namespace editor {

class Scene_root;

// A viewport's overdraw visualization (doc/plans/overdraw_visualization.md):
// not off, the view's content passes count per pixel (Overdraw_view_state)
// and the view shows and reports the counts. shaded counts the fragment
// shader invocations the frame runs (after the early depth test);
// rasterized counts every rasterized fragment (ignoring the depth test);
// cost adds each shaded fragment's static shader cost (Shader_analytics,
// doc/plans/shader_cost.md B2). The values are erhe::scene_renderer::Overdraw_count's.
enum class Overdraw_mode : unsigned int
{
    off        = 0,
    shaded     = 1,
    rasterized = 2,
    cost       = 3
};
static_assert(static_cast<unsigned int>(Overdraw_mode::shaded)     == static_cast<unsigned int>(erhe::scene_renderer::Overdraw_count::shaded));
static_assert(static_cast<unsigned int>(Overdraw_mode::rasterized) == static_cast<unsigned int>(erhe::scene_renderer::Overdraw_count::rasterized));
static_assert(static_cast<unsigned int>(Overdraw_mode::cost)       == static_cast<unsigned int>(erhe::scene_renderer::Overdraw_count::cost));
inline constexpr const char* c_overdraw_mode_strings[] = { "Off", "Shaded", "Rasterized", "Shader cost" };
// The heat map of overdraw_visualize.frag: the count steps, or a continuous ramp (cost).
enum class Overdraw_ramp : uint32_t
{
    counts     = 0,
    continuous = 1
};
[[nodiscard]] inline auto get_overdraw_ramp(const Overdraw_mode mode) -> Overdraw_ramp
{
    return (mode == Overdraw_mode::cost) ? Overdraw_ramp::continuous : Overdraw_ramp::counts;
}
[[nodiscard]] inline auto to_overdraw_count(const Overdraw_mode mode) -> erhe::scene_renderer::Overdraw_count
{
    return static_cast<erhe::scene_renderer::Overdraw_count>(static_cast<unsigned int>(mode));
}

// The grid composition pass inputs of one view: whether the grid draws and
// its camera UBO parameters (grid.frag). Written by Grid::render() when the
// grid tool records the view.
class Grid_pass_state
{
public:
    bool                                  enabled   {false};
    erhe::scene_renderer::Grid_parameters parameters{};
};

// What the render phase reads of one Viewport_scene_view for one frame, one
// copy per frame in flight (Viewport_scene_view::prepare_render() fills the
// copy of the frame it prepares, the render phase reads the copy of the
// frame it renders; doc/editor/editor.md "Frame phases and the render
// thread").
class Viewport_render_state
{
public:
    // The frame this copy was filled for.
    uint64_t                             frame_index          {std::numeric_limits<uint64_t>::max()};
    bool                                 do_render            {false};
    // The view's rendergraph node was enabled when prepare_render() ran.
    // The frame's composition is prepared, and its render phase renders,
    // only then, even when the node is enabled later in the frame (the
    // Viewport window sets the flag while it draws).
    bool                                 node_enabled         {false};
    // The scene root and camera the frame renders (strong references).
    std::shared_ptr<Scene_root>          scene_root           {};
    std::shared_ptr<erhe::scene::Camera> camera               {};
    // The content render target's size and MSAA sample count for the
    // frame; the render phase applies them to the render target.
    erhe::math::Viewport                 projection_viewport  {0, 0, 0, 0};
    int                                  msaa_sample_count    {0};
    // The content render target's clear color, premultiplied (shows where the sky is off).
    std::array<double, 4>                clear_color          {0.0, 0.0, 0.0, 0.0};
    erhe::scene_renderer::Shader_debug   shader_debug         {erhe::scene_renderer::Shader_debug::none};
    float                                shader_debug_range   {erhe::scene_renderer::c_shader_debug_range_default};
    Overdraw_mode                        overdraw             {Overdraw_mode::off};
    Mesh_form                            mesh_form            {Mesh_form::source}; // what the view draws
    uint32_t                             overdraw_max_count   {8};
    // The hover flag and pointer position (the ID pass), and whether the
    // pick probe fires this frame.
    bool                                 is_scene_view_hovered{false};
    std::optional<glm::vec2>             position_in_viewport {};
    bool                                 pick_probe           {false};
    // The running gesture hides what is not the scene (doc/editor/mesh_modeling.md "Gesture window").
    bool                                 is_scene_only        {false};
    // The debug / text renderer frame slot the tools recorded this view's
    // lines and labels into; none when the view recorded nothing.
    std::optional<std::size_t>           tools_frame_slot     {};
    // The view's grid, recorded by the grid tool.
    Grid_pass_state                      grid                 {};
    // Weight_display's joint weight ramp inputs (App_rendering).
    glm::uvec4                           debug_joint_indices  {0xffffffffu, 0, 0, 0};
    std::shared_ptr<erhe::scene::Node>   debug_target_joint   {};
    std::vector<glm::vec4>               debug_joint_colors   {};
};

}
