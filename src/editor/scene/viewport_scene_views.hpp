#pragma once

#include "erhe_rendergraph/rendergraph_node.hpp"
#include "erhe_commands/command.hpp"
#include "app_message.hpp"
#include "scene/viewport_render_state.hpp"
#include "erhe_message_bus/message_bus.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/camera.hpp"

#include <memory>
#include <mutex>

namespace erhe::graphics { class Device; }

namespace erhe::imgui {
    class Imgui_host;
    class Imgui_windows;
    class Imgui_renderer;
}
namespace erhe::scene_renderer {
    class Shadow_renderer;
}

struct Viewport_config_data;

struct Graphics_preset_entry;

namespace editor {

class App_context;
class App_message_bus;
class Four_view;
class App_settings;
class Post_processing;
class Overdraw_node;
class Post_processing_node;
class Viewport_overlay_node;
class Scene_root;
class Scene_views;
class Tools;
class Viewport_config_window;
class Viewport_scene_view;
class Viewport_window;

class Open_new_viewport_scene_view_command : public erhe::commands::Command
{
public:
    Open_new_viewport_scene_view_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

class Open_four_view_command : public erhe::commands::Command
{
public:
    Open_four_view_command(erhe::commands::Commands& commands, App_context& context);
    auto try_call() -> bool override;

private:
    App_context& m_context;
};

// Manages set of Viewport_scene_view instances
//
// All Viewport_scene_view instances should be created using Scene_views.
// Keeps track of the Viewport_scene_view that is currently under pointer
// (mouse cursor).
class Scene_views : erhe::commands::Command_host
{
public:
    Scene_views(const Viewport_config_data& viewport_config_data, erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus);
    ~Scene_views() noexcept;

    // Public API

    [[nodiscard]] auto get_viewport_config_data() const -> const Viewport_config_data& { return m_viewport_config_data; }

    auto create_viewport_scene_view(
        const Viewport_config_data&                           viewport_config_data,
        erhe::graphics::Device&                               graphics_device,
        erhe::rendergraph::Rendergraph&                       rendergraph,
        erhe::imgui::Imgui_windows&                           imgui_windows,
        App_settings&                                         app_settings,
        Post_processing&                                      post_processing,
        std::string_view                                      name,
        const std::shared_ptr<Scene_root>&                    scene_root,
        const std::shared_ptr<erhe::scene::Camera>&           camera,
        int                                                   msaa_sample_count,
        std::shared_ptr<erhe::rendergraph::Rendergraph_node>& out_rendergraph_output_node,
        bool                                                  enable_post_processing = true
    ) -> std::shared_ptr<Viewport_scene_view>;

    // window_slot 0 picks the lowest free slot; a positive slot is used as
    // given (callers restoring persisted windows pass the recorded slot).
    auto create_viewport_window(
        erhe::imgui::Imgui_renderer&                                imgui_renderer,
        erhe::imgui::Imgui_windows&                                 imgui_windows,
        const std::shared_ptr<Viewport_scene_view>&                 viewport_scene_view,
        const std::shared_ptr<erhe::rendergraph::Rendergraph_node>& rendergraph_output_node,
        std::string_view                                            name,
        int                                                         window_slot = 0
    ) -> std::shared_ptr<Viewport_window>;

    // Recreate the viewport windows recorded open in the persisted window
    // state (what was open when the previous run last saved), regardless of
    // scene state: viewport windows exist independent of scenes, showing
    // nothing until a scene binds into them (see
    // try_repurpose_empty_viewport_window). Slots already in use (e.g. the
    // startup script's scene created its viewport) are left alone.
    void restore_persistent_viewport_windows();

    // Main thread, M2: the scene closes (or its Open scene is undone). Its
    // four views end, and the viewport windows showing it and the empty ones
    // are destroyed with their views. One window always remains: when none
    // shows another scene, one of them stays, empty. See
    // doc/editor/rendergraph.md "Viewport windows and scenes".
    void close_viewports_of_scene(const std::shared_ptr<Scene_root>& scene_root);

    // The owner of the rule "a viewport showing a scene has a shadow render
    // node, an empty one has none" (doc/editor/rendergraph.md "Viewport
    // windows and scenes"). Main thread; Viewport_scene_view::set_scene_root()
    // calls it at every bind and unbind.
    void update_shadow_node(Viewport_scene_view& viewport_scene_view);

    // Issue #265 follow-up: opening a viewport for a scene first repurposes an
    // existing viewport window that shows no scene (e.g. the one
    // a scene close leaves), binding the scene and camera to its live scene
    // view instead of creating a new window. The repurposed window is brought
    // to the front (its dock tab selected): an empty viewport is often a
    // background tab behind another viewport, and a scene bound there would
    // not be seen. Returns the repurposed window, or null when every existing
    // viewport already shows a scene. A null
    // camera picks one the same way open_new_viewport_scene_view does (a
    // selected camera in the scene, else the scene's first selectable one).
    auto try_repurpose_empty_viewport_window(
        const std::shared_ptr<Scene_root>&          scene_root,
        const std::shared_ptr<erhe::scene::Camera>& camera = {}
    ) -> std::shared_ptr<Viewport_window>;

    void open_new_viewport_scene_view_node();
    // Issue #252: open a new viewport window bound to a specific scene (the
    // scene "Open Editor" entry), instead of cloning the current view.
    void open_new_viewport_scene_view_node(const std::shared_ptr<Scene_root>& scene_root);

    // Turns the source viewport (the last hovered one, else the only one) into
    // a four view: three linked orthographic viewports (top, front, right) of
    // the same scene are created and the four windows are docked as a 2 x 2
    // grid sharing one cross splitter, the source viewport bottom-right.
    // Returns the new Four_view, or nullptr when there is no source viewport
    // showing a scene. See doc/editor/four_view.md.
    auto open_four_view() -> Four_view*;

    // The four view whose orthographic cameras include the camera, if any.
    [[nodiscard]] auto find_four_view(const erhe::scene::Camera* camera) const -> Four_view*;
    [[nodiscard]] auto get_four_views() const -> const std::vector<std::unique_ptr<Four_view>>&;

    // Tear-down, main thread and outside ImGui iteration; null does nothing.
    // destroy_viewport_scene_view() releases the view with every rendergraph
    // node of its chain (shadow, post-processing, overlay, overdraw) and
    // clears the cached references to it; the nodes leave the rendergraph
    // when the caller releases its own shared_ptr and are destroyed once no
    // frame in flight names them. destroy_viewport_window() takes the last
    // reference to the window and saves the open state without it.
    void destroy_viewport_scene_view(const std::shared_ptr<Viewport_scene_view>& viewport_scene_view);
    void destroy_viewport_window    (std::shared_ptr<Viewport_window> viewport_window);

    void erase(Viewport_scene_view* viewport_scene_view);

    auto open_new_viewport_scene_view(
        std::shared_ptr<erhe::rendergraph::Rendergraph_node>& out_rendergraph_output_node,
        const std::shared_ptr<Scene_root>&                    scene_root = {}
    ) -> std::shared_ptr<Viewport_scene_view>;

    void update_pointer(erhe::imgui::Imgui_host* imgui_host);

    void update_hover_info(erhe::imgui::Imgui_host* imgui_host);

    void update_transforms();

    // M2: every view copies its render state and records its tools for the
    // render phase (Viewport_scene_view::prepare_render).
    void prepare_render(erhe::graphics::Command_buffer& upload_command_buffer);

    void debug_imgui();

    // Returns the Viewport_scene_view instance which is currently under pointer (mouse cursor).
    [[nodiscard]] auto hover_scene_view() -> std::shared_ptr<Viewport_scene_view>;
    [[nodiscard]] auto last_scene_view () -> std::shared_ptr<Viewport_scene_view>;

    // True while the given viewport holds the mouse-drag pointer capture (a drag that
    // started inside it is in progress). Used to keep the viewport "hovered" so the drag
    // keeps tracking the cursor even after it leaves the viewport rect.
    [[nodiscard]] auto owns_pointer_capture(const Viewport_scene_view* scene_view) const -> bool;
    [[nodiscard]] auto get_post_processing_nodes() const -> const std::vector<std::shared_ptr<Post_processing_node>>&;
    // Main thread, outside the ImGui iteration (the UI queues it,
    // Imgui_windows::queue): the viewport's overdraw visualization
    // (doc/plans/overdraw_visualization.md O4). Not off, the view counts its
    // content passes' fragments (Overdraw_mode) and an Overdraw_node
    // takes the post-processing node's place in its chain (between the view
    // and the window host without post-processing, where it also becomes
    // the window's output node); off restores the chain and drops the node.
    // The post-processing node stays alive, disconnected, meanwhile. A view
    // that is no longer one of the tracked views (closed before a queued
    // call ran) is left alone.
    void set_overdraw_mode(const Viewport_scene_view* viewport_scene_view, Overdraw_mode mode);
    void set_mesh_form    (const Viewport_scene_view* viewport_scene_view, Mesh_form form);
    [[nodiscard]] auto get_viewport_windows() const -> const std::vector<std::shared_ptr<Viewport_window>>&;
    // All live viewport scene views. Used by the Visual Style shadow-mode <->
    // Lightmap window render-with-lightmaps mirror (Viewport_config_window).
    [[nodiscard]] auto get_viewport_scene_views() const -> const std::vector<std::shared_ptr<Viewport_scene_view>>&;

private:
    // "Viewport_scene_view N" with the lowest N no live view uses: the name is
    // the view's settings key.
    [[nodiscard]] auto make_viewport_scene_view_name() const -> std::string;
    [[nodiscard]] auto is_settings_key_in_use(std::string_view key) const -> bool;
    // The name, numbered while a live view uses it: a view with the key of
    // another one would take over that view's saved scene and camera.
    [[nodiscard]] auto make_unique_settings_key(std::string_view name) const -> std::string;

    // The window close_viewports_of_scene() keeps when no window of the
    // desktop window host shows a scene: of the visible ones, else of all,
    // the lowest slot. Null when a window shows a scene.
    [[nodiscard]] auto find_remaining_empty_window() const -> std::shared_ptr<Viewport_window>;

    // Camera to show when binding a scene to a viewport: a selected camera
    // living in the scene, else the scene's first selectable camera, else null.
    [[nodiscard]] auto choose_camera_for_scene(const std::shared_ptr<Scene_root>& scene_root) const -> std::shared_ptr<erhe::scene::Camera>;

    void handle_graphics_settings_changed(Graphics_preset_entry* graphics_preset);

    // Bring a viewport window showing the newly active scene to the front
    // (select its dock tab), so the active scene is also the scene shown.
    // No-op when a viewport window of that scene is already focused (the
    // activation then came from focusing that window).
    void handle_active_scene_changed(const std::shared_ptr<Scene_root>& scene_root);

    void update_pointer_from_imgui_viewport_windows(erhe::imgui::Imgui_host* imgui_host);
    [[nodiscard]] auto is_hover_blocked(const Viewport_window& window) const -> bool;

    erhe::message_bus::Subscription<Graphics_settings_message>    m_graphics_settings_subscription;
    erhe::message_bus::Subscription<Active_scene_changed_message> m_active_scene_subscription;
    App_context&                m_app_context;
    const Viewport_config_data& m_viewport_config_data;

    // Commands
    Open_new_viewport_scene_view_command m_open_new_viewport_scene_view_command;
    Open_four_view_command               m_open_four_view_command;

    ERHE_PROFILE_MUTEX(std::mutex,                      m_mutex);
    std::vector<std::shared_ptr<Viewport_window>>       m_viewport_windows;
    std::vector<std::shared_ptr<Viewport_scene_view>>   m_viewport_scene_views;
    std::vector<std::unique_ptr<Four_view>>             m_four_views;
    std::vector<int> m_four_view_slots; // windows that open_four_view() docked
    std::vector<std::shared_ptr<Post_processing_node>>  m_post_processing_nodes;
    // Overlay nodes for post-processing viewports (issue #230). One per viewport
    // that has post-processing enabled; owns the after-post-processing overlay
    // rendergraph node.
    std::vector<std::shared_ptr<Viewport_overlay_node>> m_overlay_nodes;
    // The overdraw visualization nodes of the viewports whose mode is on,
    // with the node each one bypasses (the post-processing node, owned by
    // m_post_processing_nodes; null without post-processing).
    class Overdraw_chain
    {
    public:
        std::shared_ptr<Overdraw_node>        overdraw_node;
        erhe::rendergraph::Rendergraph_node*  bypassed_node{nullptr};
    };
    std::vector<Overdraw_chain>                         m_overdraw_chains;
    std::vector<std::weak_ptr<Viewport_scene_view>>     m_hover_stack;
    std::shared_ptr<Viewport_scene_view>                m_hover_scene_view;
    std::weak_ptr<Viewport_scene_view>                  m_last_scene_view;

    // Viewport that owns the pointer while a mouse-drag command is active. Empty when no
    // drag is in progress. weak_ptr so it self-expires if the viewport is destroyed.
    std::weak_ptr<Viewport_scene_view>                  m_pointer_capture_scene_view;
};

}
