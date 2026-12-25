#pragma once

#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/content_wide_line_feed.hpp"
#include "erhe_scene_renderer/draw_list.hpp"
#include "erhe_scene_renderer/content_wide_line_view_writer.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace erhe::graphics {
    class Base_render_pipeline;
    class Color_blend_state;
    class Device;
    class Render_command_encoder;
    class Render_pass;
    class Sampler;
    class Shader_stages;
    class Texture;
}
namespace erhe::primitive {
    class Buffer_mesh;
}
namespace erhe::scene {
    class Mesh;
}

namespace erhe::scene_renderer {

class Content_wide_line_interface;
class Draw_list_scene;
class Mesh_memory;
class Primitive_interface_settings;

// The draw lists a prepared feed's records name their color entries in
// (Content_wide_line_renderer::prepare_mesh(); doc/editor/lod.md "Edge
// lines and the selection outline"): the scene's Draw_list_scene and the
// frame it published (prepare phase, after Draw_list_scene::publish()).
class Content_wide_line_draw_lists
{
public:
    const Draw_list_scene* draw_list_scene{nullptr};
    uint64_t               frame_index    {0};
};

// The view whose level of detail Content_wide_line_renderer::add_feed()
// draws the records at: the Draw_list_scene the records' color entries
// belong to, the frame, and the view's color culling view of that frame
// (none: the view has no culling view, every record draws the level it
// was prepared with). Render phase, after the frame's classification.
class Content_wide_line_lod_view
{
public:
    const Draw_list_scene* draw_list_scene{nullptr};
    uint64_t               frame_index    {0};
    Cull_view              cull_view      {Cull_view::none};
};

// Abstract owner of the content wide-line rendering path; the editor
// constructs the implementation with make_content_wide_line_renderer below.
//
// Frame protocol:
//   renderer.begin_frame();
//   renderer.set_view_params(views, reverse_depth, depth_range, line_bias_margin, conventions);
//   renderer.set_joint_buffer(client, std::move(range));    // optional
//   renderer.set_wind_parameters(wind_parameters);         // optional, no wind without it
//   renderer.add_feed(feed, lod_view); // prepared by prepare_mesh(), or add_mesh() per mesh
//   renderer.render (render_encoder, render_pass, pipeline_state, blend, group, multiview);
//   renderer.end_frame();
//
// The view UBO contents and the cached joint buffer are owned by the
// base: one set of view-block writes and one joint-range lifetime.
// end_frame() releases the cached joint range and any per-dispatch
// ranges stashed by the subclass.
class Content_wide_line_renderer
{
public:
    virtual ~Content_wide_line_renderer() noexcept;

    // Kept callable so existing call sites `if (renderer &&
    // renderer->is_enabled())` stay valid. The factory returns
    // nullptr on construction failure, so a live pointer means enabled.
    [[nodiscard]] auto is_enabled() const -> bool { return true; }

    void begin_frame();

    // Cache the per-frame views and depth conventions: the Per_view_camera
    // array the view blocks are written from. line_bias_margin is the depth
    // bias headroom in depth buffer ULPs (doc/erhe/scene_renderer.md "Edge
    // line depth"). Call once per frame between begin_frame() and the first render().
    void set_view_params(
        std::span<const Camera_view_input>        views,
        bool                                      reverse_depth,
        erhe::math::Depth_range                   depth_range,
        float                                     line_bias_margin,
        const erhe::math::Coordinate_conventions& conventions = erhe::math::Coordinate_conventions{}
    );

    // Take ownership of the per-frame joint UBO range. Pass an empty
    // (default-constructed) range and a null client when no skinned
    // meshes will be queued. The range is released in end_frame().
    void set_joint_buffer(
        erhe::graphics::Ring_buffer_client* joint_buffer_client,
        erhe::graphics::Ring_buffer_range&& joint_buffer_range
    );

    // The frame's wind, which the wind variants sway the records of swaying
    // meshes with (the Wind_parameters of the scene's forward pass). Between
    // begin_frame() and the first render(); begin_frame() resets it to no wind.
    void set_wind_parameters(const Wind_parameters& wind_parameters);

    // Prepare phase (main thread, or wherever the mesh is owned): appends
    // the records of this mesh's edge-line primitives to out - the edge-line
    // ranges of the level the mesh's fill draws, world_from_node, the skin's
    // joint slot - and counts the mesh. lod_level is the level the caller's
    // fill draws the mesh with (doc/editor/lod.md, edge lines): for a
    // level above 0, a primitive whose drawn variant (the one the draw lists
    // resolve, Primitive::get_resolved_renderable_mesh() for the optimized
    // variant) has that LOD level, clamped to its chain like the draw list
    // entries, with edge lines, feeds that level's edge lines; otherwise the
    // original variant's. The record color is resolved from the pass's
    // primitive settings and the mesh's item flag bits by the rule of the
    // primitive record writers (Primitive_interface_settings::get_pass_color():
    // the color source, the selected / hovered / active item colors); the
    // id_offset source, whose id the edge lines carry only in the id pass,
    // writes the zero color the bucket path's edge-line records carry.
    // depth_pull is the record's pull toward the camera in meters
    // (doc/erhe/scene_renderer.md "Depth pull"). group partitions dispatches
    // across composition passes (selection outline, selected, not_selected, ...).
    //
    // A primitive whose drawn variant has a LOD chain also gets the edge
    // lines of every level of the chain (level 0 the original variant's, a
    // level without its own edge lines the original variant's too) in
    // out.level_edges, and with draw_lists its color entry in the lists
    // published for the frame (Draw_list_scene::find_published_color_entry()),
    // so add_feed() can draw the level the view's classification selects.
    static void prepare_mesh(
        Mesh_memory&                        mesh_memory,
        const erhe::scene::Mesh&            mesh,
        std::size_t                         lod_level,
        const Primitive_interface_settings& settings,
        float                               line_width,
        float                               depth_pull,
        uint32_t                            group,
        const Content_wide_line_draw_lists& draw_lists,
        Content_wide_line_feed&             out
    );

    // Render phase: queue the dispatches of a prepared feed. Reads no Mesh.
    // A record with level edges and a color entry draws the edge lines of
    // the level its entry draws in lod_view's culling view when the view's
    // LOD column selected it (Draw_list_scene::
    // get_published_entry_lod_level(), Drawn_lod_level_source::selected; or
    // retired, the GPU's level of the newest completed frame when the
    // frame's Lod_cpu_selection is on_demand, one or more frames late),
    // clamped to the record's levels; otherwise, and for a lod_view without
    // a Draw_list_scene, the level it was prepared with. A record whose
    // edge lines are empty queues nothing.
    void add_feed(const Content_wide_line_feed& feed, const Content_wide_line_lod_view& lod_view);

    // prepare_mesh() and add_feed() of one mesh on the calling thread: the
    // headset, which feeds where it renders.
    void add_mesh(
        Mesh_memory&                        mesh_memory,
        const erhe::scene::Mesh&            mesh,
        std::size_t                         lod_level,
        const Primitive_interface_settings& settings,
        float                               line_width,
        float                               depth_pull,
        uint32_t                            group
    );


    // Issue draw calls for all queued dispatches matching group in the active
    // render_pass.
    // pipeline_state supplies caller-controlled state (debug_label,
    // input_assembly, multisample, viewport_depth_range, rasterization,
    // depth_stencil); the renderer overrides shader stages, vertex
    // input, and bind group layout itself. color_blend_state
    // overrides pipeline_state's blend. The caller's
    // pipeline_state.data.shader_stages, vertex_input, and
    // bind_group_layout are ignored.
    virtual void render(
        erhe::graphics::Render_command_encoder& render_encoder,
        const erhe::graphics::Render_pass&      render_pass,
        erhe::graphics::Base_render_pipeline&   pipeline_state,
        erhe::graphics::Color_blend_state*      color_blend_state,
        uint32_t                                group        = 0,
        bool                                    multiview    = false
    ) = 0;

    void end_frame();

    [[nodiscard]] auto get_interface() -> Content_wide_line_interface&;

protected:
    Content_wide_line_renderer(
        erhe::graphics::Device&      graphics_device,
        Content_wide_line_interface& interface_
    );

    // Subclass entry point for per-primitive dispatch construction from a
    // prepared record; the subclass decides whether the dispatch takes the
    // skinned path.
    virtual void add_record(const Content_wide_line_record& record) = 0;

    // Subclass hook for end_frame() -- release any per-dispatch ring
    // buffer ranges and clear dispatch queues. Called after the base
    // releases its own joint range.
    virtual void release_backend_state() = 0;

    // Shared per-frame state accessible to subclasses.
    [[nodiscard]] auto get_frame_params       () const -> const Dispatch_per_frame_params&;
    [[nodiscard]] auto get_joint_buffer_client()       -> erhe::graphics::Ring_buffer_client*;
    [[nodiscard]] auto get_joint_buffer_range ()       -> erhe::graphics::Ring_buffer_range&;
    [[nodiscard]] auto get_wind_parameters    () const -> const Wind_parameters&;

    erhe::graphics::Device&            m_graphics_device;
    Content_wide_line_interface&       m_interface;

    // Shared view UBO ring buffer client. The subclass acquires per-
    // dispatch view-block ranges from this client and holds the ranges
    // alive until end_frame().
    erhe::graphics::Ring_buffer_client m_view_buffer;

private:
    std::vector<Per_view_camera>       m_per_view_cameras;
    Dispatch_per_frame_params          m_frame_params{};
    bool                               m_view_params_set{false};

    erhe::graphics::Ring_buffer_client* m_joint_buffer_client{nullptr};
    erhe::graphics::Ring_buffer_range   m_joint_buffer_range;
    bool                                m_joint_buffer_set{false};
    Wind_parameters                     m_wind_parameters{};
};

// The compiled content_line_ribbon.vert + content_line_after_compute.frag
// variants. single_view is required; a null skinned variant draws skinned
// meshes in bind pose, a null multiview variant leaves multiview draws empty.
// The wind variants (ERHE_USE_WIND, and with ERHE_USE_WIND_VERTEX_STREAM the
// edge-line wind words) draw swaying meshes; a null one draws them at rest.
class Content_wide_line_shader_set
{
public:
    erhe::graphics::Shader_stages* single_view            {nullptr};
    erhe::graphics::Shader_stages* single_view_skinned    {nullptr};
    erhe::graphics::Shader_stages* multiview              {nullptr};
    erhe::graphics::Shader_stages* multiview_skinned      {nullptr};
    erhe::graphics::Shader_stages* single_view_wind       {nullptr};
    erhe::graphics::Shader_stages* single_view_wind_stream{nullptr};
    erhe::graphics::Shader_stages* multiview_wind         {nullptr};
    erhe::graphics::Shader_stages* multiview_wind_stream  {nullptr};
    // ERHE_USE_INDEXED_EDGES: indexed edge lines over the mesh's positions; a null one leaves them undrawn.
    erhe::graphics::Shader_stages* single_view_indexed    {nullptr};
    erhe::graphics::Shader_stages* multiview_indexed      {nullptr};
};

// Returns nullptr when shaders.single_view is null or not valid.
auto make_content_wide_line_renderer(
    erhe::graphics::Device&             graphics_device,
    Content_wide_line_interface&        interface_,
    const Content_wide_line_shader_set& shaders
) -> std::unique_ptr<Content_wide_line_renderer>;

} // namespace erhe::scene_renderer
