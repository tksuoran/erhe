#pragma once

#include "grid/grid_frame.hpp"
#include "renderers/viewport_config.hpp"
#include "scene/mesh_form.hpp"
#include "config/generated/scene_and_camera_settings.hpp"
#include "scene/node_raytrace_mask.hpp"
#include "tools/debug_visualizations.hpp"

#include "erhe_item/unique_id.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_math/viewport.hpp"
#include "erhe_scene/camera_snapshot.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe              { class Item_base; }
namespace erhe::rendergraph { class Rendergraph_node; }
namespace erhe::geometry    { class Geometry; }
namespace erhe::graphics    { class Texture; }
namespace erhe::scene {
    class Camera;
    class Mesh;
}
namespace erhe::scene_renderer { class Light_projections; }

namespace erhe::scene_renderer {
    class Overdraw_statistics;
    enum class Shader_debug : uint16_t;
}

struct User_state_config;

namespace editor {

enum class Overdraw_mode : unsigned int; // scene/viewport_render_state.hpp
enum class Shader_cost_metric : unsigned int; // renderers/shader_analytics.hpp

class Analytic_hover_provider;
class App_context;
class App_message_bus;
class Editor_settings_store;
class Grid;
class Id_query_result;
class Render_context;
class Scene_root;
class Shadow_render_node;
class Viewport_scene_view;

class Hover_entry
{
public:
    static constexpr uint32_t content_slot      = 0;
    static constexpr uint32_t tool_slot         = 1;
    static constexpr uint32_t brush_slot        = 2;
    static constexpr uint32_t rendertarget_slot = 3;
    static constexpr uint32_t grid_slot         = 4;
    // Bone pick proxies. Its own slot so a bone hit never displaces the content
    // hit under it: in bone selection mode the bone slot is consulted, in object
    // mode it stays empty (the proxies carry no pick mask).
    static constexpr uint32_t bone_slot         = 5;
    static constexpr uint32_t slot_count        = 6;
    static constexpr uint32_t content_bit       = (1 << 0u);
    static constexpr uint32_t tool_bit          = (1 << 1u);
    static constexpr uint32_t brush_bit         = (1 << 2u);
    static constexpr uint32_t rendertarget_bit  = (1 << 3u);
    static constexpr uint32_t grid_bit          = (1 << 4u);
    static constexpr uint32_t bone_bit          = (1 << 5u);
    static constexpr uint32_t all_bits          = 0xffffffffu;

    static constexpr std::array<uint32_t, slot_count> raytrace_slot_masks = {
        Raytrace_node_mask::content,
        Raytrace_node_mask::tool,
        Raytrace_node_mask::brush,
        Raytrace_node_mask::rendertarget,
        Raytrace_node_mask::grid,
        Raytrace_node_mask::bone
    };

    static constexpr std::array<const char*, slot_count> slot_names = {
        "content",
        "tool",
        "brush",
        "rendertarget",
        "grid",
        "bone"
    };

    [[nodiscard]] auto get_name() const -> const std::string&;

    void reset();

    std::size_t                               slot                      {slot_count};
    uint32_t                                  mask                      {0};
    bool                                      valid                     {false};

    // For now, these are weak pointers to avoid dangling pointers
    std::weak_ptr<erhe::scene::Mesh>          scene_mesh_weak           {};
    std::weak_ptr<Grid>                       grid_weak                 {};
    Grid_frame                                grid_frame                {}; // the plane of the view the grid was hit in
    // Set for entries from an analytic hover source (no mesh); names it.
    Analytic_hover_provider*                  analytic_provider         {nullptr};
    // The picked item of an analytic entry that stands for one (a light).
    std::weak_ptr<erhe::Item_base>            item_weak                 {};

    std::size_t                               scene_mesh_primitive_index{std::numeric_limits<std::size_t>::max()};
    std::shared_ptr<erhe::geometry::Geometry> geometry                  {};
    std::optional<glm::vec3>                  position                  {};
    std::optional<glm::vec3>                  normal                    {};
    std::optional<glm::vec2>                  uv                        {};
    uint32_t                                  triangle                  {std::numeric_limits<uint32_t>::max()};
    GEO::index_t                              facet                     {GEO::NO_INDEX};
    // Where what is drawn begins along the control ray, when that is not at the position: an arrow head around its axis.
    std::optional<float>                      front_distance            {};
};

class Scene_view
{
public:
    // settings_key is the stable name under which this view's settings are
    // persisted in Editor_settings_config::scene_views ("Default Viewport",
    // "Headset", ...). Pass a null editor_settings_store or an empty key for
    // views whose settings should not persist (previews). Views sharing a
    // key also share the persisted entry; the last collected view wins.
    Scene_view(
        App_context&           context,
        Editor_settings_store* editor_settings_store,
        std::string_view       settings_key,
        Viewport_config        viewport_config
    );
    virtual ~Scene_view() noexcept;

    // Virtual interface
    //
    // get_camera() returns THE camera representing this whole view - the one
    // implementation of the view's frustum that every whole-view consumer must
    // use. For a Viewport_scene_view it is the viewport camera; for
    // Headset_view it is the root camera at the head pose, whose projection
    // Headset_view maintains each frame as the UNION of the per-eye frusta
    // (perspective_xr; see Headset_view::cache_combined_eye_frustum). Existing
    // whole-view consumers: the shadow fit (Shadow_render_node), the hotbar
    // placement, the transform tool's off-screen indicator. Per-eye rendering
    // uses Render_context::views instead - do not derive a combined frustum
    // from those; use this camera.
    [[nodiscard]] virtual auto get_camera            () const -> std::shared_ptr<erhe::scene::Camera> = 0;
    // World units per unit of gizmo size, for content at view_distance from the
    // camera. Perspective projections scale with view_distance; orthographic
    // projections scale with the projection size only.
    [[nodiscard]] virtual auto get_projection_scale  (float view_distance) const -> float = 0;
    [[nodiscard]] virtual auto get_shadow_render_node() const -> Shadow_render_node* { return nullptr; }
    // Main thread: the form of the world-space bake's mesh nodes the view draws now.
    [[nodiscard]] virtual auto get_drawn_mesh_form   () const -> Mesh_form { return Mesh_form::source; }
    [[nodiscard]] virtual auto get_shadow_texture    () const -> erhe::graphics::Texture*;
    [[nodiscard]] virtual auto get_rendergraph_node  () -> erhe::rendergraph::Rendergraph_node* = 0;
    // The light projections the view's forward passes shade with. Render
    // phase: the shadow render node's result of the frame being rendered
    // (written by its execute earlier in the same frame); null without a
    // shadow render node. The previews (main thread, M2) own theirs.
    [[nodiscard]] virtual auto get_light_projections () const -> const erhe::scene_renderer::Light_projections*;
    [[nodiscard]] virtual auto as_viewport_scene_view() -> Viewport_scene_view*;
    [[nodiscard]] virtual auto as_viewport_scene_view() const -> const Viewport_scene_view*;
    // The viewport get_camera()'s projection is evaluated with (its aspect
    // ratio shapes the view frustum the shadow fit covers). Empty for a view
    // without one - the headset, whose perspective_xr camera ignores it.
    [[nodiscard]] virtual auto get_camera_viewport() const -> erhe::math::Viewport;

    // The render phase's copies of this view's scene root, camera, shadow
    // fit override camera, viewport configuration and camera viewport, one
    // Render_view per frame in flight. snapshot_render_view() fills the copy
    // of the calling role's frame (Device::get_frame_index(): the prepare
    // frame on the main thread in M2 for a viewport, the render frame for
    // the headset in its render phase update); the getters read the copy of
    // the calling role's frame, so the render phase of frame N reads what
    // the prepare phase of frame N copied while the prepare phase of frame
    // N+1 fills another copy. The render phase reads these, never the live
    // scene root, camera or config. Each getter verifies that the calling
    // role's frame copied the view; the camera getters return null when
    // the copy has no such camera.
    [[nodiscard]] auto get_render_scene_root       () const -> std::shared_ptr<Scene_root>;
    [[nodiscard]] auto get_render_camera           () const -> const erhe::scene::Camera_snapshot*;
    [[nodiscard]] auto get_render_shadow_fit_camera() const -> const erhe::scene::Camera_snapshot*;
    [[nodiscard]] auto get_render_config           () const -> const Viewport_config&;
    [[nodiscard]] auto get_render_camera_viewport  () const -> erhe::math::Viewport;
    // The form of the world-space bake's mesh nodes the view draws this frame (its shadow passes' casters too).
    [[nodiscard]] auto get_render_mesh_form        () const -> Mesh_form;

    // The view's serial id: unique over the run, never reused by a later
    // view (unlike the view's address), so it keys the view's level of
    // detail selection across frames (erhe::scene_renderer::Lod_view::lod_key,
    // doc/plans/lod_gpu_selection.md section 6).
    [[nodiscard]] auto get_serial_id() const -> uint64_t;

    // The stable name this view persists its settings under ("Default Viewport",
    // "Headset", ...); empty for views that do not persist (previews). Used to
    // label per-view diagnostics.
    [[nodiscard]] auto get_settings_key() const -> const std::string& { return m_settings_key; }

    virtual void set_scene_root(const std::shared_ptr<Scene_root>& scene_root);
    // Main thread, at each change of the view's shader debug mode or scene: the view is counted in its scene's
    // Terrain_system while it shows Terrain Walkability (doc/editor/terrain.md "Walkability").
    void update_terrain_walkability_view();
    // Main thread, when the view is closed: it leaves the count for good.
    void close_terrain_walkability_view();
    // Main thread, when the view is closed: it writes its settings a last time. Its entry keeps the visual style for
    // the next view of the same name and forgets the scene and camera, so that view is not bound to them.
    void close_settings();
    [[nodiscard]] auto get_scene_root        () const -> std::shared_ptr<Scene_root>;
    [[nodiscard]] auto get_reverse_depth     () const -> bool;
    [[nodiscard]] auto get_depth_range       () const -> erhe::math::Depth_range;
    [[nodiscard]] auto get_framebuffer_origin() const -> erhe::math::Framebuffer_origin;
    [[nodiscard]] auto get_conventions       () const -> erhe::math::Coordinate_conventions;

    // Optional camera used instead of the view camera as the shadow frustum
    // fit target (and thus for the shadow fit debug visualizations). Allows
    // observing the fit for a static camera while flying around with the
    // viewport camera. Empty / expired = use the view camera.
    void set_shadow_fit_override_camera(const std::weak_ptr<erhe::scene::Camera>& camera);
    [[nodiscard]] auto get_shadow_fit_override_camera() const -> std::weak_ptr<erhe::scene::Camera>;

    // "Pointing"
    void set_world_from_control(glm::vec3 near_position_in_world, glm::vec3 far_position_in_world);

    [[nodiscard]] virtual auto get_closest_point_on_line (glm::vec3 P0, glm::vec3 P1) -> std::optional<glm::vec3>;
    [[nodiscard]] virtual auto get_closest_point_on_plane(glm::vec3 N,  glm::vec3 P ) -> std::optional<glm::vec3>;

    void set_world_from_control    (const glm::mat4& world_from_control);
    void reset_control_transform   ();
    // Clears the slots only; the hover sources refill them within the same
    // hover update.
    void reset_hover_slots         ();
    // The view stops picking (pointer left it, HUD grab): clears the slots
    // and the per-view state of every analytic hover provider.
    void reset_hover               ();
    void update_transforms         ();
    // slot_bits (Hover_entry::*_bit): the slots traced; the other slots are
    // cleared (the raytrace owns every slot it writes). The default traces
    // all of them.
    void update_hover_with_raytrace(uint32_t slot_bits = Hover_entry::all_bits);
    // The unit world normal where the control ray meets the mesh's raytrace first among the content; empty when it meets
    // another mesh first, none, or a scene load is in flight. Called after update_hover_with_raytrace() committed.
    [[nodiscard]] auto get_raytrace_normal(const erhe::scene::Mesh& mesh) const -> std::optional<glm::vec3>;
    // Third hover source, after raytrace and ID render: every provider in
    // App_context::analytic_hover_providers picks against this view's control
    // ray and its entry is merged into Hover_entry::tool_slot by ray-t.
    void update_hover_with_analytic_tools();
    void update_grid_hover         ();

    auto icon_button(ImFont* icon_font, float font_size, const char* icon, const char* fallback_text, const char* tooltip, bool& toggle) -> bool;
    void popup_button(
        ImFont*                      icon_font,
        float                        font_size,
        const char*                  icon,
        const char*                  title,
        ImGuiID                      popup_id,
        bool&                        is_open,
        const std::function<void()>& content_fn
    );

    // The toolbar every scene view shows (viewport windows and the Headset
    // window): the Visual Style / Scene and Camera / Debug Visualization
    // popups, the shader debug combo (with the overdraw modes as its last
    // entries) and the tool toolbars. Viewport_scene_view puts its
    // navigation gizmo button in front.
    virtual void viewport_toolbar          ();
    void         shader_debug_toolbar_combo();
    // A disabled combo entry saying why no shader cost metric is listed.
    void         shader_cost_unavailable_entry();

    // The view's shader debug mode and overdraw visualization, for the
    // toolbar's shader debug combo. The base view has neither.
    [[nodiscard]] virtual auto get_shader_debug     () const -> erhe::scene_renderer::Shader_debug;
    virtual void               set_shader_debug     (erhe::scene_renderer::Shader_debug shader_debug);
    // The value the debug mode shows at full color; a value is_valid_shader_debug_range() rejects changes nothing.
    [[nodiscard]] virtual auto get_shader_debug_range() const -> float;
    virtual void               set_shader_debug_range(float range);
    [[nodiscard]] virtual auto get_overdraw_mode    () const -> Overdraw_mode;
    [[nodiscard]] virtual auto is_overdraw_supported() const -> bool;
    // Main thread, ImGui time: the overdraw mode change is queued (the
    // chain rewiring runs outside the ImGui iteration;
    // doc/editor/coding_rules.md "ImGui-time work").
    virtual void               queue_overdraw_mode  (Overdraw_mode mode);
    // Main thread, ImGui time: the cost overdraw mode weighted by metric
    // (doc/plans/shader_cost.md B2), the metric selection queued like the mode.
    void                       queue_shader_cost    (Shader_cost_metric metric);
    [[nodiscard]] virtual auto get_overdraw_max_count() const -> uint32_t;
    // Any thread: the newest retired counted frame's statistics (not valid
    // without one).
    [[nodiscard]] virtual auto get_overdraw_statistics() const -> erhe::scene_renderer::Overdraw_statistics;
    virtual void               set_overdraw_max_count(uint32_t max_count);

    // Per-frame: resolves any pending persisted "Scene and Camera" selection
    // (scene / camera / shadow-camera looked up by name) once the named scene
    // has been loaded. No-op once resolved or when nothing is pending. Driven
    // from update_transforms(), which runs every frame for every view type.
    void tick_scene_and_camera_restore();

    // Called by App_rendering::render_viewport_renderables() so that the
    // per-view Debug_visualizations renders alongside the globally
    // registered Renderables. The Render_context names the view being
    // rendered, so the correct instance is selected by construction.
    void render_debug_visualizations(const Render_context& context);

    // This view's Debug Visualizations toggles; read by the solid-bone
    // composition pass gate (App_rendering), which is per view through
    // Render_context::scene_view.
    [[nodiscard]] auto get_debug_visualizations_settings() const -> const Debug_visualizations_settings&;

    // This view's Debug Visualizations, for the MCP tools that set its
    // toggles and read what it drew.
    [[nodiscard]] auto get_debug_visualizations() -> Debug_visualizations& { return m_debug_visualizations; }

    [[nodiscard]] auto get_config                               () -> Viewport_config&;
    [[nodiscard]] auto get_world_from_control                   () const -> std::optional<glm::mat4>;
    [[nodiscard]] auto get_control_ray_origin_in_world          () const -> std::optional<glm::vec3>;
    [[nodiscard]] auto get_control_ray_direction_in_world       () const -> std::optional<glm::vec3>;
    [[nodiscard]] auto get_control_position_in_world_at_distance(float distance) const -> std::optional<glm::vec3>;
    [[nodiscard]] auto get_hover                                (std::size_t slot) const -> const Hover_entry&;
    [[nodiscard]] auto get_nearest_hover                        (uint32_t slot_mask) const -> const Hover_entry*;
    // The pointer is on the Hotbar quad, which the desktop draws over everything else in the view.
    [[nodiscard]] auto is_pointer_on_hotbar                     () const -> bool;
    // A UI quad is in front of what the control ray meets at the position: the Hotbar on the desktop, wherever that is, and
    // a nearer Hud or Hotbar in the headset, which draws them depth tested.
    [[nodiscard]] auto is_behind_ui_quad                        (const glm::vec3& position) const -> bool;
    // Along the control ray to the nearest Hud or Hotbar in the headset; none on the desktop.
    [[nodiscard]] virtual auto get_ui_quad_distance             () const -> std::optional<float>;
    // Along the control ray to where the drawn thing begins; none without a hit.
    [[nodiscard]] auto get_front_distance                       (const Hover_entry& entry) const -> std::optional<float>;
    [[nodiscard]] auto is_analytic_drag_held                    () const -> bool;

    // Adjusts a caller's get_nearest_hover() mask for the active selection
    // mode. Pass the slots the caller wants in ordinary object mode; in bone
    // selection mode content is replaced by bone, because there a viewport
    // click selects the hovered bone's joint and nothing else. Everything that
    // resolves "what is the pointer on" - the hovered-node highlight, the hover
    // ray indicator's position and normal, the camera orbit anchor - must then
    // land on the bone rather than on the mesh surface in front of it, or they
    // disagree with each other and with the click. Masks without content_bit,
    // and every other mode, pass through unchanged.
    [[nodiscard]] auto get_pickable_slot_mask                   (uint32_t slot_mask) const -> uint32_t;

protected:
    // One frame's copy of what the render phase reads of a view (see
    // get_render_camera()).
    class Render_view
    {
    public:
        uint64_t                     frame_index            {std::numeric_limits<uint64_t>::max()};
        std::shared_ptr<Scene_root>  scene_root             {};
        erhe::scene::Camera_snapshot camera                 {};
        bool                         camera_valid           {false};
        erhe::scene::Camera_snapshot shadow_fit_camera      {};
        bool                         shadow_fit_camera_valid{false};
        Viewport_config              viewport_config        {};
        erhe::math::Viewport         camera_viewport        {0, 0, 0, 0};
        Mesh_form                    mesh_form              {Mesh_form::source};
    };

    // Captures the scene root, camera (none when null), the shadow fit
    // override camera when it belongs to the view's scene, the viewport
    // configuration and get_camera_viewport() into out.
    void capture_render_view(const erhe::scene::Camera* camera, Render_view& out) const;
    // capture_render_view() into the copy of the calling role's frame.
    void snapshot_render_view(const erhe::scene::Camera* camera);
    // Stores view as the copy of the calling role's frame (a view that
    // captured once and renders that capture on later frames).
    void publish_render_view(const Render_view& view);
    // The copy of the calling role's frame; verifies the frame copied the
    // view.
    [[nodiscard]] auto get_render_view() const -> const Render_view&;
    [[nodiscard]] auto get_render_view() -> Render_view&;

    // Schedules the settings autosave for a persisted view (no-op otherwise).
    // Call from every site that changes state written by this view's collect
    // callback: scene / camera / renderer selection setters and the toolbar
    // popups (Visual Style, Debug Visualization, Scene and Camera).
    void touch_settings() const;

    void set_hover  (std::size_t slot, const Hover_entry& entry);
    // Set the slot to `candidate` only when it is closer (smaller ray-t)
    // than what is already there, or when there is no valid hit yet.
    // Invalid / position-less candidates never override. Used by the
    // hybrid picker that runs both raytrace (static meshes) and the
    // ID renderer (deformed meshes by default; everything when the
    // id_renderer.enabled config is true) per frame and keeps whichever
    // result is closest to the camera along the picking ray.
    void merge_hover(std::size_t slot, const Hover_entry& candidate);

    // Merges a valid ID renderer pick at its world position into the slot of the mesh's role; the raytrace hover ran before.
    void merge_id_hover(const Id_query_result& id_query, const std::optional<glm::vec3>& position);

    // Per-view "Scene and Camera" persistence. The base handles the scene and
    // the shadow-camera override (both owned by Scene_view); Viewport_scene_view
    // overrides to also persist camera, shader_debug and renderer_choice.
    // write_ and resolve_ run per frame (object fully constructed), so virtual
    // dispatch reaches the most-derived override. The read side is consumed
    // directly from m_pending_scene_and_camera in each class's constructor to
    // avoid calling a virtual from a base constructor.
    virtual void write_scene_and_camera_settings(Scene_and_camera_settings& out) const;
    // This view's settings entry, added when missing.
    void write_settings(User_state_config& user_state) const;
    // Resolves the staged names to live objects. Returns false while the named
    // scene is not yet loaded, so the caller retries on a later frame.
    virtual auto resolve_pending_scene_and_camera() -> bool;

    [[nodiscard]] static auto find_camera_in_scene(
        const Scene_root&  scene_root,
        const std::string& name
    ) -> std::shared_ptr<erhe::scene::Camera>;

    App_context&                       m_context;
    Editor_settings_store*             m_editor_settings_store{nullptr};
    std::string                        m_settings_key;
    std::optional<std::size_t>         m_collect_callback_id;
    std::optional<glm::mat4>           m_world_from_control;
    Viewport_config                    m_viewport_config;
    Debug_visualizations               m_debug_visualizations;
    bool                               m_hover_update_pending{true};
    // Edge tracking for the raytrace hover gate in
    // update_hover_with_raytrace(): logged when it flips, never per frame.
    bool                               m_hover_gated_by_load {false};
    std::weak_ptr<Scene_root>          m_scene_root;
    std::weak_ptr<erhe::scene::Camera> m_shadow_fit_override_camera;
    // The scene whose Terrain_system counts this view as showing Terrain Walkability; a closed scene's count ends with it.
    std::weak_ptr<Scene_root>          m_terrain_walkability_scene;
    bool                               m_terrain_walkability_closed{false};

    // One Render_view per frame in flight, indexed by frame index modulo
    // their count; sized at the first snapshot.
    std::vector<Render_view>           m_render_views                   {};

    // Persisted "Scene and Camera" selection, staged at construction and
    // applied (by name) on a later frame once the scene is available; see
    // tick_scene_and_camera_restore(). While restore is pending the collect
    // callback writes these staged names back verbatim so the baseline collect
    // cannot clobber the saved selection before it is resolved.
    Scene_and_camera_settings          m_pending_scene_and_camera       {};
    bool                               m_scene_and_camera_restore_pending{false};

    bool                               m_show_visual_style_popup        {false};
    bool                               m_show_scene_and_camera_popup    {false};
    bool                               m_show_debug_visualizations_popup{false};

private:
    std::array<Hover_entry, Hover_entry::slot_count> m_hover_entries;
    erhe::Unique_id<Scene_view>                      m_serial_id;
};

}
