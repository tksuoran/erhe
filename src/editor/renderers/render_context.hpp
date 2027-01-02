#pragma once

#include "scene/mesh_form.hpp"

#include "erhe_item/item_flags.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_renderer/primitive_renderer.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/draw_list.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <cstdint>
#include <memory>
#include <span>

namespace erhe::graphics {
    class Buffer;
    class Command_buffer;
    class Render_pass;
    class Shader_stages;
    class Texture;
}
namespace erhe::scene {
    class Camera;
    class Xformable; using Node = Xformable;
    class Scene;
}
namespace erhe::scene_renderer {
    class Draw_list_scene;
    class Indirect_light_binding;
}

struct Viewport_config;

namespace editor {

class App_context;
class Composer_prepared;
class Scene_root;
class Scene_view;
class Viewport_render_state;
class Viewport_scene_view;

// Which composition passes a render draws. scene_only leaves out the passes
// marked Composition_pass_kind::editor_aid (grid, selection outline, ghost
// edge lines, brush preview, solid bones): the offscreen scene image render
// (MCP render_scene_image, scene/scene_image_capture.hpp) uses it.
// scene_surfaces also leaves out the Composition_pass_kind::background passes
// (sky), so pixels no surface covers keep the render target's clear value:
// render_scene_image's linear debug renders mark them from that.
enum class Render_content : unsigned int {
    scene_and_editor_aids = 0,
    scene_only,
    scene_surfaces,
    viewport_scene_only // scene_only in a viewport, which goes on with its culling
};

[[nodiscard]] constexpr auto is_viewport_content(const Render_content content) -> bool
{
    return (content == Render_content::scene_and_editor_aids) || (content == Render_content::viewport_scene_only);
}

// One composition pass's culling view and GPU command selection of a frame,
// registered before the frame's classification by a view that renders its
// passes where it prepares them (the headset: Composer::
// add_immediate_cull_views(); Render_context::immediate_pass_views).
class Composition_pass_views
{
public:
    erhe::scene_renderer::Cull_view            cull_view        {erhe::scene_renderer::Cull_view::none};
    erhe::scene_renderer::Command_selection_id command_selection{erhe::scene_renderer::Command_selection_id::none};
};

class Render_context
{
public:
    [[nodiscard]] auto get_camera_node() const -> const erhe::scene::Node*;
    [[nodiscard]] auto get_scene      () const -> const erhe::scene::Scene*;
    [[nodiscard]] auto get            (const erhe::renderer::Debug_renderer_config& config) const -> erhe::renderer::Primitive_renderer;
    // For what the user grabs: in the headset it shows before the Hud and Hotbar, and never behind them.
    [[nodiscard]] auto get_gizmo      (erhe::renderer::Debug_renderer_config config) const -> erhe::renderer::Primitive_renderer;
    // The same without depth, for a backdrop in one plane with what is drawn on it.
    [[nodiscard]] auto get_gizmo_backdrop(erhe::renderer::Debug_renderer_config config) const -> erhe::renderer::Primitive_renderer;

    erhe::graphics::Command_buffer*         command_buffer     {nullptr};
    erhe::graphics::Render_command_encoder* encoder            {nullptr};
    erhe::graphics::Render_pass*            render_pass        {nullptr};
    App_context&                            app_context;
    Scene_view&                             scene_view;
    Viewport_config&                        viewport_config;
    // The live view camera: valid on the main thread only (the tools'
    // CPU phase, the previews); null in a render phase context, where the
    // renderers read camera_snapshot, the render phase's copy
    // (doc/editor/editor.md "Frame phases and the render thread").
    erhe::scene::Camera*                    camera             {nullptr};
    const erhe::scene::Camera_snapshot*     camera_snapshot    {nullptr};
    Viewport_scene_view*                    viewport_scene_view{nullptr};
    // The scene root the context renders. A render phase context takes the
    // frame's copy (Viewport_render_state::scene_root,
    // Scene_view::get_render_scene_root()); the render phase reads it
    // instead of Scene_view::get_scene_root(), the live weak reference.
    std::shared_ptr<Scene_root>             scene_root         {};
    // The viewport's render state copy of the frame (prepare or render
    // phase); null for the other views (previews, scene images, headset),
    // whose consumers read the live state on the thread that renders them.
    const Viewport_render_state*            render_state       {nullptr};
    // Time::get_host_system_time_ns() of the frame, for a context whose passes prepare where they render
    // (composer_prepared is null): App_context::render_phase_host_system_time_ns in the render phase.
    int64_t                                 host_system_time_ns{0};
    // App_context::render_phase_indirect_light in the render phase; null for the previews.
    const erhe::scene_renderer::Indirect_light_binding* indirect_light{nullptr};
    erhe::math::Viewport                    viewport           {0, 0, 0, 0};
    erhe::scene_renderer::Shader_debug      shader_debug       {erhe::scene_renderer::Shader_debug::none};
    // Light slot Shader_debug::shadow_visibility shows
    // (Base_render_parameters::shadow_debug_light_index).
    uint32_t                                shadow_debug_light_index{0};
    // Base_render_parameters::shader_debug_range
    float                                   shader_debug_range {erhe::scene_renderer::c_shader_debug_range_default};
    std::span<const erhe::scene_renderer::Camera_view_input> views{}; // multiview
    // The view's overdraw counting (Viewport_render_state::overdraw): not
    // off, the passes counts_overdraw() accepts draw with those overdraw
    // variants. The render phase context carries the view's count buffer of
    // the frame (Overdraw_view_state::begin_frame()), which those passes bind.
    erhe::scene_renderer::Overdraw_count    overdraw           {erhe::scene_renderer::Overdraw_count::off};
    const erhe::graphics::Buffer*           overdraw_count_buffer{nullptr};
    Render_content                          content            {Render_content::scene_and_editor_aids};
    // The view's composition prepared for this frame in the prepare phase
    // (Composer_frame_slots); null makes Composer::render() prepare each
    // pass where it renders (previews, headset).
    const Composer_prepared*                composer_prepared  {nullptr};
    // The culling view Composition_pass::render_immediate() draws a
    // draw-list pass with when the pass draws immediate_cull_draw_list_scene:
    // the headset's color passes (Headset_view::add_render_cull_view(), from
    // its rendergraph node's pre-execute hook, before the frame's
    // classification). Cull_view::none, or a pass that draws another draw
    // list scene: unculled. Composer::render() with composer_prepared uses
    // the prepared passes' own views instead.
    const erhe::scene_renderer::Draw_list_scene* immediate_cull_draw_list_scene{nullptr};
    erhe::scene_renderer::Cull_view         immediate_cull_view{erhe::scene_renderer::Cull_view::none};
    // The headset's per-pass views of the frame (Composer::
    // add_immediate_cull_views(), from the same hook), indexed like
    // Composer::composition_passes: render_immediate() draws a draw-list
    // pass with its entry's culling view and GPU command selection, and an
    // occlusion test pass with its entry's occlusion view. Empty: the
    // immediate_cull_view rule above.
    std::span<const Composition_pass_views> immediate_pass_views{};
    // The form of the world-space bake's mesh nodes the view draws (get_view_filter()).
    Mesh_form                               mesh_form{Mesh_form::source};
};

// A content pass filter of the view: the source meshes or their world-space
// form (doc/editor/world_space_bake.md "Two forms").
[[nodiscard]] auto get_view_filter(const erhe::Item_filter& filter, Mesh_form mesh_form) -> erhe::Item_filter;

}
