// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "scene/viewport_scene_views.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_rendering.hpp"
#include "app_settings.hpp"
#include "erhe_graphics/device.hpp"
#include "input_state.hpp"
#include "graphics/icon_set.hpp"
#include "renderers/id_renderer.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "rendergraph/overdraw_node.hpp"
#include "rendergraph/post_processing.hpp"
#include "rendergraph/viewport_overlay_node.hpp"
#include "scene/four_view.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"
#include "windows/viewport_config_window.hpp"
#include "windows/viewport_window.hpp"
#include "windows/window_placement.hpp"

#include "erhe_utility/bit_helpers.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/texture.hpp"
#include "scene/scene_save_service.hpp"

#include "erhe_hash/xxhash.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <charconv>

namespace editor{

using erhe::graphics::Vertex_input_state;
using erhe::graphics::Input_assembly_state;
using erhe::graphics::Rasterization_state;
using erhe::graphics::Depth_stencil_state;
using erhe::graphics::Color_blend_state;
using erhe::graphics::Render_pass;
using erhe::graphics::Texture;

namespace {

// Docks the four view windows as a 2 x 2 grid sharing one cross splitter
// (ImGuiDockNodeFlags_CrossSplit): top | front over right | source. The source
// window's dock node is split; the source window and its tab siblings are
// carried into the bottom-right cell by the splits, so only the three new
// windows are docked explicitly. Runs where the dock tree may be rebuilt
// (Window_imgui_host dock operation) and waits until ImGui knows all the
// windows - each has been submitted once - so they bind to the new dock nodes
// on their next Begin().
void queue_four_view_dock_operation(
    erhe::imgui::Window_imgui_host&                       window_imgui_host,
    const std::string&                                    source_title,
    const std::array<std::string, Four_view::axis_count>& window_titles,
    const int                                             attempt
)
{
    window_imgui_host.queue_dock_operation(
        [source_title, window_titles, attempt](erhe::imgui::Window_imgui_host& host) {
            constexpr int c_max_attempts = 30;
            bool windows_known = true;
            for (const std::string& title : window_titles) {
                if (ImGui::FindWindowByName(title.c_str()) == nullptr) {
                    windows_known = false;
                }
            }
            if (!windows_known) {
                if (attempt < c_max_attempts) {
                    queue_four_view_dock_operation(host, source_title, window_titles, attempt + 1);
                } else {
                    log_scene_view->warn("Four view: the new viewport windows were never submitted; they stay undocked");
                }
                return;
            }
            const ImGuiWindow* const source_window = ImGui::FindWindowByName(source_title.c_str());
            if ((source_window == nullptr) || (source_window->DockNode == nullptr) || !source_window->DockNode->IsLeafNode()) {
                log_scene_view->warn("Four view: the source viewport window is not docked; the new viewport windows stay undocked");
                return;
            }
            ImGuiID cell_node_ids[4] = { 0, 0, 0, 0 };
            ImGui::DockBuilderSplitNodeCross(source_window->DockNode->ID, ImGuiAxis_X, 0.5f, 0.5f, cell_node_ids);
            for (std::size_t i = 0; i < Four_view::axis_count; ++i) {
                ImGui::DockBuilderDockWindow(window_titles[i].c_str(), cell_node_ids[i]);
            }
        }
    );
}

// After a four view has closed (doc/editor/four_view.md "Docking").
void queue_four_view_undock_operation(
    erhe::imgui::Window_imgui_host& window_imgui_host,
    std::vector<std::string>        closed_titles,
    std::vector<std::string>        closed_cell_titles,
    std::vector<std::string>        open_titles
)
{
    window_imgui_host.queue_dock_operation(
        [closed_titles = std::move(closed_titles), closed_cell_titles = std::move(closed_cell_titles), open_titles = std::move(open_titles)](erhe::imgui::Window_imgui_host& host) {
            const ImGuiDockNode* const central_node = ImGui::DockBuilderGetCentralNode(host.get_root_dock_id());
            const auto is_closed = [&closed_titles](const ImGuiWindow* const window) -> bool {
                return std::any_of(closed_titles.begin(), closed_titles.end(), [window](const std::string& title) { return ImGui::FindWindowByName(title.c_str()) == window; });
            };
            // ImGui shows an empty central node; the other cells vanish with their last window.
            if ((central_node != nullptr) && std::all_of(central_node->Windows.begin(), central_node->Windows.end(), is_closed)) {
                for (const std::string& title : open_titles) {
                    const ImGuiWindow* const window = ImGui::FindWindowByName(title.c_str());
                    if ((window != nullptr) && (window->DockNode != nullptr) && (ImGui::DockNodeGetRootNode(window->DockNode)->ID == host.get_root_dock_id())) {
                        ImGui::DockBuilderDockWindow(title.c_str(), central_node->ID);
                    }
                }
            }
            for (const std::string& title : closed_cell_titles) {
                ImGui::ClearWindowSettings(title.c_str());
            }
        }
    );
}

} // anonymous namespace

#pragma region Commands
Open_new_viewport_scene_view_command::Open_new_viewport_scene_view_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Scene_views.open_new_viewport_scene_view"}
    , m_context{context}
{
}

auto Open_new_viewport_scene_view_command::try_call() -> bool
{
    m_context.scene_views->open_new_viewport_scene_view_node();
    return true;
}

Open_four_view_command::Open_four_view_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Scene_views.open_four_view"}
    , m_context{context}
{
}

auto Open_four_view_command::try_call() -> bool
{
    // Viewport creation constructs Imgui_windows and rendergraph nodes, so it
    // is deferred out of ImGui iteration (the command can come from a menu).
    m_context.imgui_windows->queue(
        [this]() {
            m_context.scene_views->open_four_view();
        }
    );
    return true;
}
#pragma endregion Commands

Scene_views::Scene_views(
    const Viewport_config_data& viewport_config_data,
    erhe::commands::Commands&   commands,
    App_context&                app_context,
    App_message_bus&            app_message_bus
)
    : m_app_context                         {app_context}
    , m_viewport_config_data                {viewport_config_data}
    , m_open_new_viewport_scene_view_command{commands, app_context}
    , m_open_four_view_command              {commands, app_context}
{
    ERHE_PROFILE_FUNCTION();

    Command_host::set_description("Scene_views");

    commands.register_command   (&m_open_new_viewport_scene_view_command);
    commands.bind_command_to_key(&m_open_new_viewport_scene_view_command, erhe::window::Key_f1);
    commands.register_command   (&m_open_four_view_command);

    m_graphics_settings_subscription = app_message_bus.graphics_settings.subscribe(
        [&](Graphics_settings_message& message) {
            handle_graphics_settings_changed(message.graphics_preset);
        }
    );

    m_active_scene_subscription = app_message_bus.active_scene.subscribe(
        [&](Active_scene_changed_message& message) {
            if (message.cause == Active_scene_changed_message::Cause::activation) {
                handle_active_scene_changed(message.scene_root);
            }
        }
    );

    m_open_new_viewport_scene_view_command.set_host(this);
    m_open_four_view_command.set_host(this);
}

Scene_views::~Scene_views() noexcept
{
    // Reset all references to Viewport_scene_view before destroying vectors.
    m_hover_scene_view.reset();
    m_last_scene_view.reset();
    m_pointer_capture_scene_view.reset();
    m_hover_stack.clear();

    // ~Viewport_scene_view calls erase() which modifies m_viewport_scene_views.
    // Swap to locals so the member is empty before any element destructors run;
    // erase() on the empty member is a no-op. Using clear() would corrupt the
    // vector because element destructors modify it mid-iteration.
    //
    // A view can also outlive us entirely: it is a Rendergraph_node and thus a
    // Texture_reference, which Imgui_renderer retains for the frames it drew
    // (Viewport_window::imgui() passes the rendergraph output node - the view
    // itself when post processing is disabled - as the image texture
    // reference). Imgui_renderer is declared before Scene_views in Editor, so
    // it is destroyed later and can drop the last reference then. Clear the
    // back-pointer flag so such a late destructor does not erase() from this
    // destroyed object.
    for (const std::shared_ptr<Viewport_scene_view>& viewport_scene_view : m_viewport_scene_views) {
        if (viewport_scene_view) {
            viewport_scene_view->forget_scene_views();
        }
    }
    {
        std::vector<std::shared_ptr<Viewport_scene_view>> views;
        views.swap(m_viewport_scene_views);
    }
    {
        std::vector<std::shared_ptr<Viewport_window>> windows;
        windows.swap(m_viewport_windows);
    }
    m_overdraw_chains.clear();
    m_post_processing_nodes.clear();
    m_overlay_nodes.clear();
}


void Scene_views::handle_graphics_settings_changed(Graphics_preset_entry* graphics_preset)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const int msaa_sample_count = (graphics_preset != nullptr) ? graphics_preset->msaa_sample_count : 0;
    // Reverse-Z is static (Device::get_reverse_depth()); the render target reads
    // it directly when (re)building its render pass, so only MSAA is applied
    // here, as a request: the render phase reconfigures the render target.
    for (const std::shared_ptr<Viewport_scene_view>& viewport_scene_view : m_viewport_scene_views) {
        viewport_scene_view->set_msaa_sample_count(msaa_sample_count);
    }
}

void Scene_views::erase(Viewport_scene_view* viewport_scene_view)
{
    const auto i = std::remove_if(
        m_viewport_scene_views.begin(),
        m_viewport_scene_views.end(),
        [viewport_scene_view](const auto& entry) {
            return entry.get() == viewport_scene_view;
        }
    );
    m_viewport_scene_views.erase(i, m_viewport_scene_views.end());
}

void Scene_views::destroy_viewport_scene_view(
    const std::shared_ptr<Viewport_scene_view>& viewport_scene_view
)
{
    if (!viewport_scene_view) {
        return;
    }
    // Before the lock: leaving the count may rebuild terrain chunk meshes.
    viewport_scene_view->close_terrain_walkability_view();
    viewport_scene_view->close_settings();
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    // Drop any cached references that point at this viewport. The
    // ~Viewport_scene_view dtor only removes from m_viewport_scene_views;
    // hover bookkeeping is our responsibility.
    if (m_hover_scene_view == viewport_scene_view) {
        m_hover_scene_view.reset();
    }
    if (m_last_scene_view.lock() == viewport_scene_view) {
        m_last_scene_view.reset();
    }
    if (m_pointer_capture_scene_view.lock() == viewport_scene_view) {
        m_pointer_capture_scene_view.reset();
    }
    const auto hover_end = std::remove_if(
        m_hover_stack.begin(),
        m_hover_stack.end(),
        [&viewport_scene_view](const std::weak_ptr<Viewport_scene_view>& entry) {
            return entry.lock() == viewport_scene_view;
        }
    );
    m_hover_stack.erase(hover_end, m_hover_stack.end());

    // The render thread (Viewport_overlay_node) and ImGui may hold the view and its output node
    // for a while yet; no later frame prepares the view, so none may name these nodes.
    erhe::rendergraph::Rendergraph& rendergraph = *m_app_context.rendergraph;
    rendergraph.remove_node(*viewport_scene_view);

    // The shadow node refers to the view: it goes first.
    static_cast<void>(
        m_app_context.app_rendering->destroy_shadow_node(m_app_context.app_rendering->get_shadow_node_for_view(*viewport_scene_view))
    );

    const std::shared_ptr<Post_processing_node> post_processing_node = viewport_scene_view->get_post_processing_node();
    if (post_processing_node) {
        rendergraph.remove_node(*post_processing_node);
        const auto pp = std::find(m_post_processing_nodes.begin(), m_post_processing_nodes.end(), post_processing_node);
        if (pp != m_post_processing_nodes.end()) {
            m_post_processing_nodes.erase(pp);
        }
    }

    // Drop the overlay node belonging to this viewport (issue #230) so its
    // Rendergraph_node dtor unregisters it and disconnects its links.
    const auto overlay_end = std::remove_if(
        m_overlay_nodes.begin(),
        m_overlay_nodes.end(),
        [&viewport_scene_view, &rendergraph](const std::shared_ptr<Viewport_overlay_node>& entry) {
            if (entry && (entry->get_viewport_scene_view() != viewport_scene_view)) {
                return false;
            }
            if (entry) {
                rendergraph.remove_node(*entry);
            }
            return true;
        }
    );
    m_overlay_nodes.erase(overlay_end, m_overlay_nodes.end());

    // And its overdraw visualization node, when the mode was on.
    const auto overdraw_end = std::remove_if(
        m_overdraw_chains.begin(),
        m_overdraw_chains.end(),
        [&viewport_scene_view, &rendergraph](const Overdraw_chain& entry) {
            if (entry.overdraw_node && (entry.overdraw_node->get_source() != viewport_scene_view)) {
                return false;
            }
            if (entry.overdraw_node) {
                rendergraph.remove_node(*entry.overdraw_node);
            }
            return true;
        }
    );
    m_overdraw_chains.erase(overdraw_end, m_overdraw_chains.end());

    // Erase from m_viewport_scene_views explicitly so the only remaining
    // strong reference is the caller's. When the caller releases it, the
    // Viewport_scene_view dtor's erase(this) call becomes a no-op (the
    // entry is already gone), then the Rendergraph_node dtor unregisters
    // the node and disconnects its links.
    const auto vsv = std::find(m_viewport_scene_views.begin(), m_viewport_scene_views.end(), viewport_scene_view);
    if (vsv != m_viewport_scene_views.end()) {
        m_viewport_scene_views.erase(vsv);
    }

    // Tools cache raw Scene_view* from hover / render messages (Tool's hover
    // scene view, Handle_visualizations' render scene view); broadcast
    // messages so no tool keeps a pointer to the viewport being destroyed. The
    // hover message also carries destroyed_scene_view so handlers that keep a
    // persistent "last hovered" Scene_view* (Tool, Operations, Clipboard) drop
    // it -- a plain null hover intentionally leaves that cache intact (#256).
    // The hover of another viewport stays: update_pointer() announces changes only.
    m_app_context.app_message_bus->hover_scene_view.send_message(
        Hover_scene_view_message{.scene_view = m_hover_scene_view.get(), .destroyed_scene_view = viewport_scene_view.get()}
    );
    m_app_context.app_message_bus->render_scene_view.send_message(Render_scene_view_message{.scene_view = nullptr});
}

void Scene_views::destroy_viewport_window(std::shared_ptr<Viewport_window> viewport_window)
{
    if (!viewport_window) {
        return;
    }
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    const auto i = std::find(m_viewport_windows.begin(), m_viewport_windows.end(), viewport_window);
    if (i != m_viewport_windows.end()) {
        m_viewport_windows.erase(i);
    }
    // The saved open state no longer names the window: a restart does not restore it.
    viewport_window.reset();
    m_app_context.imgui_windows->save_window_state();
}

auto Scene_views::find_remaining_empty_window() const -> std::shared_ptr<Viewport_window>
{
    const erhe::imgui::Imgui_host* const window_host = m_app_context.imgui_windows->get_window_imgui_host().get();
    std::shared_ptr<Viewport_window> remaining{};
    for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
        if (window->get_imgui_host() != window_host) {
            continue; // shown on a rendertarget mesh in a scene
        }
        const std::shared_ptr<Viewport_scene_view> view = window->viewport_scene_view();
        if (view && view->get_scene_root()) {
            return {};
        }
        const bool better =
            !remaining ||
            (window->is_window_visible() && !remaining->is_window_visible()) ||
            ((window->is_window_visible() == remaining->is_window_visible()) && (window->get_window_slot() < remaining->get_window_slot()));
        if (better) {
            remaining = window;
        }
    }
    return remaining;
}

void Scene_views::close_viewports_of_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!scene_root) {
        return;
    }
    std::erase_if(
        m_four_views,
        [&scene_root](const std::unique_ptr<Four_view>& four_view) {
            const std::shared_ptr<Scene_root> four_view_scene_root = four_view->get_scene_root();
            return !four_view_scene_root || (four_view_scene_root == scene_root);
        }
    );
    for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_viewport_scene_views) {
        if (scene_view->get_scene_root() == scene_root) {
            scene_view->set_camera(nullptr);
            scene_view->set_scene_root({});
        }
    }

    const std::shared_ptr<Viewport_window> remaining = find_remaining_empty_window();
    std::vector<std::shared_ptr<Viewport_window>> closing;
    for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
        const std::shared_ptr<Viewport_scene_view> view = window->viewport_scene_view();
        if ((window != remaining) && (!view || !view->get_scene_root())) {
            closing.push_back(window);
        }
    }
    std::vector<std::string> closed_titles;
    std::vector<std::string> closed_cell_titles;
    for (std::shared_ptr<Viewport_window>& window : closing) {
        closed_titles.push_back(window->get_title());
        if (std::erase(m_four_view_slots, window->get_window_slot()) > 0) {
            closed_cell_titles.push_back(window->get_title());
        }
        destroy_viewport_scene_view(window->viewport_scene_view());
        destroy_viewport_window(std::move(window));
    }
    if (!closed_cell_titles.empty()) {
        std::vector<std::string> open_titles;
        for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
            open_titles.push_back(window->get_title());
        }
        queue_four_view_undock_operation(
            *m_app_context.imgui_windows->get_window_imgui_host(), std::move(closed_titles), std::move(closed_cell_titles), std::move(open_titles)
        );
    }
    log_scene_view->info(
        "Closed {} viewport window(s) with scene '{}', {} left{}",
        closing.size(), scene_root->get_name(), m_viewport_windows.size(), remaining ? " (one empty)" : ""
    );
}

void Scene_views::update_shadow_node(Viewport_scene_view& viewport_scene_view)
{
    const auto entry = std::find_if(
        m_viewport_scene_views.begin(),
        m_viewport_scene_views.end(),
        [&viewport_scene_view](const std::shared_ptr<Viewport_scene_view>& view) { return view.get() == &viewport_scene_view; }
    );
    if (entry == m_viewport_scene_views.end()) {
        return; // destroyed
    }
    App_rendering&                            app_rendering = *m_app_context.app_rendering;
    const std::shared_ptr<Shadow_render_node> shadow_node   = app_rendering.get_shadow_node_for_view(viewport_scene_view);
    const bool                                wanted        = static_cast<bool>(viewport_scene_view.get_scene_root());
    if (wanted == static_cast<bool>(shadow_node)) {
        return;
    }
    if (m_app_context.current_command_buffer == nullptr) {
        // The ImGui phase (the "Scene and Camera" dialog): no upload command
        // buffer is open. The queue runs at the start of the next prepare
        // phase, before anything prepares or renders the view's new scene.
        m_app_context.imgui_windows->queue(
            [this, weak_view = std::weak_ptr<Viewport_scene_view>{*entry}]() {
                const std::shared_ptr<Viewport_scene_view> view = weak_view.lock();
                if (view) {
                    update_shadow_node(*view);
                }
            }
        );
        return;
    }
    if (!wanted) {
        static_cast<void>(app_rendering.destroy_shadow_node(shadow_node));
        return;
    }
    // The node also owns the view's Light_projections (the light UBO slot
    // assignment the forward pass shades with), so it is created even when the
    // preset has shadows disabled: it then allocates no shadow render passes
    // and only runs the slot / projection pass.
    const std::shared_ptr<Shadow_render_node> new_shadow_node = app_rendering.create_shadow_node_for_scene_view(
        *m_app_context.graphics_device,
        *m_app_context.rendergraph,
        *m_app_context.app_settings,
        viewport_scene_view
    );
    m_app_context.rendergraph->connect(
        erhe::rendergraph::Rendergraph_node_key::shadow_maps,
        new_shadow_node.get(),
        &viewport_scene_view
    );
}

auto Scene_views::is_settings_key_in_use(const std::string_view key) const -> bool
{
    return std::any_of(
        m_viewport_scene_views.begin(),
        m_viewport_scene_views.end(),
        [key](const std::shared_ptr<Viewport_scene_view>& view) { return view->get_settings_key() == key; }
    );
}

auto Scene_views::make_viewport_scene_view_name() const -> std::string
{
    for (std::size_t i = 0; ; ++i) {
        std::string name = fmt::format("Viewport_scene_view {}", i);
        if (!is_settings_key_in_use(name)) {
            return name;
        }
    }
}

auto Scene_views::make_unique_settings_key(const std::string_view name) const -> std::string
{
    std::string key{name};
    for (std::size_t i = 2; is_settings_key_in_use(key); ++i) {
        key = fmt::format("{} ({})", name, i);
    }
    return key;
}

auto Scene_views::create_viewport_scene_view(
    const Viewport_config_data&                           viewport_config_data,
    erhe::graphics::Device&                               graphics_device,
    erhe::rendergraph::Rendergraph&                       rendergraph,
    erhe::imgui::Imgui_windows&                           imgui_windows,
    App_settings&                                         app_settings,
    Post_processing&                                      post_processing,
    const std::string_view                                name,
    const std::shared_ptr<Scene_root>&                    scene_root,
    const std::shared_ptr<erhe::scene::Camera>&           camera,
    const int                                             msaa_sample_count,
    std::shared_ptr<erhe::rendergraph::Rendergraph_node>& out_rendergraph_output_node,
    bool                                                  enable_post_processing
) -> std::shared_ptr<Viewport_scene_view>
{
    // --no-post-processing: every viewport creation funnels through here, so
    // this one clamp overrides both the editor-settings value the
    // Scene_builder path passes and the callers that default to enabled.
    enable_post_processing = enable_post_processing && !m_app_context.force_post_processing_off;

    const std::shared_ptr<Viewport_scene_view> new_viewport = erhe::rendergraph::make_rendergraph_node<Viewport_scene_view>(
        &app_settings.settings_store(),
        viewport_config_data,
        m_app_context,
        rendergraph,
        make_unique_settings_key(name),
        nullptr, // no ini for viewport windows for now
        scene_root,
        camera,
        msaa_sample_count,
        enable_post_processing
    );

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    {
        m_viewport_scene_views.push_back(new_viewport);
    }

    update_shadow_node(*new_viewport);

    std::shared_ptr<erhe::rendergraph::Rendergraph_node> viewport_producer;
    if (enable_post_processing) {
        std::shared_ptr<Post_processing_node> post_processing_node = erhe::rendergraph::make_rendergraph_node<Post_processing_node>(
            graphics_device,
            rendergraph,
            post_processing,
            Post_processing_output::window,
            erhe::utility::Debug_label{fmt::format("Post processing for {}", name)}
        );
        m_post_processing_nodes.push_back(post_processing_node);
        new_viewport->set_post_processing_node(post_processing_node);
        rendergraph.connect(erhe::rendergraph::Rendergraph_node_key::viewport_texture, new_viewport.get(), post_processing_node.get());

        // Overlay node draws the tool gizmo / hotbar rendertarget meshes on top
        // of the post-processed image, depth-testing against the content depth.
        // It becomes the viewport's output node. See issue #230.
        std::shared_ptr<Viewport_overlay_node> overlay_node = erhe::rendergraph::make_rendergraph_node<Viewport_overlay_node>(
            rendergraph,
            new_viewport,
            erhe::utility::Debug_label{fmt::format("Overlay for {}", name)}
        );
        m_overlay_nodes.push_back(overlay_node);
        rendergraph.connect(erhe::rendergraph::Rendergraph_node_key::viewport_texture, post_processing_node.get(), overlay_node.get());
        out_rendergraph_output_node = overlay_node;
    } else {
        out_rendergraph_output_node = new_viewport;
    }

    rendergraph.connect(
        erhe::rendergraph::Rendergraph_node_key::viewport_texture,
        out_rendergraph_output_node.get(),
        imgui_windows.get_window_imgui_host().get()
    );

    return new_viewport;
}

void Scene_views::set_mesh_form(const Viewport_scene_view* const viewport_scene_view, const Mesh_form form)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::shared_ptr<Viewport_scene_view>& view : m_viewport_scene_views) {
        if (view.get() == viewport_scene_view) {
            view->set_mesh_form(form);
            return;
        }
    }
}

void Scene_views::set_overdraw_mode(const Viewport_scene_view* const viewport_scene_view, const Overdraw_mode mode)
{
    using erhe::rendergraph::Rendergraph_node_key;

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    const auto view_entry = std::find_if(
        m_viewport_scene_views.begin(),
        m_viewport_scene_views.end(),
        [viewport_scene_view](const std::shared_ptr<Viewport_scene_view>& entry) { return entry.get() == viewport_scene_view; }
    );
    if (view_entry == m_viewport_scene_views.end()) {
        return;
    }
    const std::shared_ptr<Viewport_scene_view> view = *view_entry;
    view->set_overdraw_mode(mode);

    // The window showing the view, and the overlay node that follows the
    // post-processing node (none without post-processing).
    std::shared_ptr<Viewport_window> viewport_window{};
    for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
        if (window->viewport_scene_view() == view) {
            viewport_window = window;
            break;
        }
    }
    std::shared_ptr<Viewport_overlay_node> overlay_node{};
    for (const std::shared_ptr<Viewport_overlay_node>& entry : m_overlay_nodes) {
        if (entry && (entry->get_viewport_scene_view() == view)) {
            overlay_node = entry;
            break;
        }
    }
    erhe::rendergraph::Rendergraph&      rendergraph = *m_app_context.rendergraph;
    erhe::rendergraph::Rendergraph_node* window_host = m_app_context.imgui_windows->get_window_imgui_host().get();

    const auto chain = std::find_if(
        m_overdraw_chains.begin(),
        m_overdraw_chains.end(),
        [&view](const Overdraw_chain& entry) { return entry.overdraw_node->get_source() == view; }
    );

    if (mode != Overdraw_mode::off) {
        if (chain != m_overdraw_chains.end()) {
            return; // already in the chain (a change between the counting modes)
        }
        Overdraw_chain new_chain{
            .overdraw_node = erhe::rendergraph::make_rendergraph_node<Overdraw_node>(
                rendergraph,
                m_app_context,
                view,
                erhe::utility::Debug_label{fmt::format("Overdraw for {}", view->get_name())}
            )
        };
        Overdraw_node* const overdraw_node = new_chain.overdraw_node.get();
        if (overlay_node) {
            // view -> post-processing -> overlay  =>  view -> overdraw -> overlay
            erhe::rendergraph::Rendergraph_node* post_processing_node = overlay_node->get_consumer_input_node(Rendergraph_node_key::viewport_texture);
            ERHE_VERIFY(post_processing_node != nullptr);
            ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, view.get(),           post_processing_node));
            ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, post_processing_node, overlay_node.get()));
            ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, view.get(),           overdraw_node));
            ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, overdraw_node,        overlay_node.get()));
            new_chain.bypassed_node = post_processing_node;
        } else {
            // view -> window host  =>  view -> overdraw -> window host
            ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, view.get(),    window_host));
            ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, view.get(),    overdraw_node));
            ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, overdraw_node, window_host));
            if (viewport_window) {
                viewport_window->set_rendergraph_output_node(new_chain.overdraw_node);
            }
        }
        m_overdraw_chains.push_back(std::move(new_chain));
        return;
    }

    if (chain == m_overdraw_chains.end()) {
        return; // not in the chain
    }
    Overdraw_node* const overdraw_node = chain->overdraw_node.get();
    if (overlay_node) {
        ERHE_VERIFY(chain->bypassed_node != nullptr);
        ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, view.get(),           overdraw_node));
        ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, overdraw_node,        overlay_node.get()));
        ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, view.get(),           chain->bypassed_node));
        ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, chain->bypassed_node, overlay_node.get()));
    } else {
        ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, view.get(),    overdraw_node));
        ERHE_VERIFY(rendergraph.disconnect(Rendergraph_node_key::viewport_texture, overdraw_node, window_host));
        ERHE_VERIFY(rendergraph.connect   (Rendergraph_node_key::viewport_texture, view.get(),    window_host));
        if (viewport_window) {
            viewport_window->set_rendergraph_output_node(view);
        }
    }
    // The node leaves the rendergraph at once; it is destroyed when no frame
    // in flight names it.
    m_overdraw_chains.erase(chain);
}

auto Scene_views::create_viewport_window(
    erhe::imgui::Imgui_renderer&                                imgui_renderer,
    erhe::imgui::Imgui_windows&                                 imgui_windows,
    const std::shared_ptr<Viewport_scene_view>&                 viewport_scene_view,
    const std::shared_ptr<erhe::rendergraph::Rendergraph_node>& rendergraph_output_node,
    std::string_view                                            name,
    int                                                         window_slot
) -> std::shared_ptr<Viewport_window>
{
    // Scene-independent, slot-based window identity (issue #265): both the
    // ImGui window ID ("###Viewport_window N") and the ini label
    // ("Viewport_window N") carry the slot (1, 2, ...), so the imgui.ini
    // dock layout and the windows.json open state persist across sessions
    // regardless of which scene the viewport shows or the order the
    // viewports were created in. "###" makes the ImGui window ID depend only
    // on the suffix, so Viewport_window can retitle itself after the Scene
    // item it shows (initial bind, "Scene and Camera" dialog rebind, scene
    // rename) without losing its window identity (docking, position, size).
    // The slot is the lowest free one unless the caller passed an explicit
    // slot (restore_persistent_viewport_windows recreates recorded slots).
    if (window_slot <= 0) {
        window_slot = 1;
        for (;;) {
            const bool slot_in_use = std::any_of(
                m_viewport_windows.begin(),
                m_viewport_windows.end(),
                [window_slot](const std::shared_ptr<Viewport_window>& window) {
                    return window->get_window_slot() == window_slot;
                }
            );
            if (!slot_in_use) {
                break;
            }
            ++window_slot;
        }
    }
    std::string window_name = fmt::format("{}###Viewport_window {}", name, window_slot);
    std::string ini_label   = fmt::format("Viewport_window {}", window_slot);
    auto viewport_window = std::make_shared<Viewport_window>(
        imgui_renderer,
        imgui_windows,
        rendergraph_output_node,
        m_app_context,
        window_name,
        ini_label,
        window_slot,
        viewport_scene_view
    );
    const auto& window_imgui_host = imgui_windows.get_window_imgui_host();
    viewport_window->set_imgui_host(window_imgui_host.get());
    m_viewport_windows.push_back(viewport_window);
    return viewport_window;
}

void Scene_views::handle_active_scene_changed(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!scene_root) {
        return;
    }
    Viewport_window* first_match = nullptr;
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_viewport_windows) {
        const std::shared_ptr<Viewport_scene_view> viewport_scene_view = viewport_window->viewport_scene_view();
        if (!viewport_scene_view || (viewport_scene_view->get_scene_root() != scene_root)) {
            continue;
        }
        // A viewport of this scene already has ImGui focus: the activation
        // came from focusing it (Viewport_window::imgui() updates
        // m_was_focused before set_active_scene_root); focusing another
        // window showing the same scene would steal its focus.
        if (viewport_window->is_window_focused()) {
            return;
        }
        if (first_match == nullptr) {
            first_match = viewport_window.get();
        }
    }
    if (first_match != nullptr) {
        first_match->request_window_focus();
    }
}

auto Scene_views::choose_camera_for_scene(const std::shared_ptr<Scene_root>& scene_root) const -> std::shared_ptr<erhe::scene::Camera>
{
    if (!scene_root) {
        return {};
    }
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_app_context.selection->get_selected_items();
    for (const std::shared_ptr<erhe::Item_base>& item : selected_items) {
        const std::shared_ptr<erhe::scene::Camera> camera = std::dynamic_pointer_cast<erhe::scene::Camera>(item);
        // Only honor a selected camera that lives in the scene this viewport
        // is being opened for; a camera selected in another scene must not be
        // bound across scenes.
        const bool camera_in_scene =
            camera &&
            (camera->get_scene() == scene_root->get_hosted_scene());
        if (camera_in_scene) {
            return camera;
        }
    }
    // Case for when no camera found in selection
    const std::vector<std::shared_ptr<erhe::scene::Camera>> selectable_cameras = get_selectable_cameras(scene_root->get_scene());
    if (!selectable_cameras.empty()) {
        return selectable_cameras.front();
    }
    return {};
}

auto Scene_views::try_repurpose_empty_viewport_window(
    const std::shared_ptr<Scene_root>&          scene_root,
    const std::shared_ptr<erhe::scene::Camera>& camera
) -> std::shared_ptr<Viewport_window>
{
    if (!scene_root) {
        return {};
    }
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_viewport_windows) {
        const std::shared_ptr<Viewport_scene_view> viewport_scene_view = viewport_window->viewport_scene_view();
        if (!viewport_scene_view || viewport_scene_view->get_scene_root()) {
            continue;
        }
        // Rebinding a live scene view uses the same mechanism as the
        // viewport's "Scene and Camera" dialog: plain set_scene_root +
        // set_camera. The window retitles itself to the scene name on its
        // next frame (update_title_from_scene).
        viewport_scene_view->set_scene_root(scene_root);
        viewport_scene_view->set_camera(camera ? camera : choose_camera_for_scene(scene_root));
        // show_window() alone leaves a docked window behind the selected tab
        // of its dock node; focusing selects its tab and shows it.
        viewport_window->request_window_focus();
        return viewport_window;
    }
    return {};
}

auto Scene_views::open_new_viewport_scene_view(
    std::shared_ptr<erhe::rendergraph::Rendergraph_node>& out_rendergraph_output_node,
    const std::shared_ptr<Scene_root>&                    scene_root
) -> std::shared_ptr<Viewport_scene_view>
{
    const std::string name = make_viewport_scene_view_name();

    const int msaa_sample_count = m_app_context.app_settings->graphics.current_graphics_preset.msaa_sample_count;
    // The scene is bound even when it has no camera to look through: the
    // window then carries the scene's name and its "Scene and Camera" dialog
    // offers the scene's cameras once one exists, instead of the window being
    // an unbound viewport that shows nothing and says nothing.
    const std::shared_ptr<erhe::scene::Camera> camera = choose_camera_for_scene(scene_root);
    return create_viewport_scene_view(
        m_viewport_config_data,
        *m_app_context.graphics_device,
        *m_app_context.rendergraph,
        *m_app_context.imgui_windows,
        *m_app_context.app_settings,
        *m_app_context.post_processing,
        name,
        scene_root,
        camera,
        msaa_sample_count,
        out_rendergraph_output_node
    );
}

void Scene_views::open_new_viewport_scene_view_node()
{
    // Clone the scene and camera for the new viewport from a source scene view:
    //  1. the latest hovered scene view, if it is still alive;
    //  2. otherwise the single existing scene view, if exactly one exists;
    //  3. otherwise none - the new viewport is created empty (no scene to clone).
    std::shared_ptr<Viewport_scene_view> source = m_last_scene_view.lock();
    if (!source && (m_viewport_scene_views.size() == 1)) {
        source = m_viewport_scene_views.front();
    }

    const std::shared_ptr<Scene_root>          scene_root = source ? source->get_scene_root() : std::shared_ptr<Scene_root>{};
    const std::shared_ptr<erhe::scene::Camera> camera     = source ? source->get_camera()     : std::shared_ptr<erhe::scene::Camera>{};

    const std::string name              = make_viewport_scene_view_name();
    const int         msaa_sample_count = m_app_context.app_settings->graphics.current_graphics_preset.msaa_sample_count;

    std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node{};
    std::shared_ptr<Viewport_scene_view> viewport_scene_view = create_viewport_scene_view(
        m_viewport_config_data,
        *m_app_context.graphics_device,
        *m_app_context.rendergraph,
        *m_app_context.imgui_windows,
        *m_app_context.app_settings,
        *m_app_context.post_processing,
        name,
        scene_root,
        camera,
        msaa_sample_count,
        rendergraph_output_node
    );
    std::shared_ptr<Viewport_window> viewport_window = create_viewport_window(
        *m_app_context.imgui_renderer,
        *m_app_context.imgui_windows,
        viewport_scene_view,
        rendergraph_output_node,
        "Viewport"
    );
    apply_editor_window_placement(*m_app_context.imgui_windows, *viewport_window);
}

void Scene_views::restore_persistent_viewport_windows()
{
    // Recreate the viewport windows that were open when the previous run
    // last saved its window state, regardless of scenes: viewport windows
    // exist independent of scenes and show nothing until one binds into them
    // (try_repurpose_empty_viewport_window). Runs after the startup script
    // has executed, so a viewport the script's scene created keeps its slot
    // and only the remaining recorded slots are restored. No placement is
    // requested: the windows restore position and dock state from the
    // imgui ini by their slot-based identity.
    constexpr std::string_view prefix{"Viewport_window "};
    std::vector<int> slots;
    const std::vector<std::string> labels = m_app_context.imgui_windows->get_persistent_open_window_labels();
    for (const std::string& label : labels) {
        if ((label.size() <= prefix.size()) || (label.compare(0, prefix.size(), prefix) != 0)) {
            continue;
        }
        int slot = 0;
        const char* const first = label.c_str() + prefix.size();
        const char* const last  = label.c_str() + label.size();
        const std::from_chars_result result = std::from_chars(first, last, slot);
        if ((result.ec != std::errc{}) || (result.ptr != last) || (slot < 1)) {
            continue;
        }
        slots.push_back(slot);
    }
    std::sort(slots.begin(), slots.end());

    for (const int slot : slots) {
        const bool slot_in_use = std::any_of(
            m_viewport_windows.begin(),
            m_viewport_windows.end(),
            [slot](const std::shared_ptr<Viewport_window>& window) {
                return window->get_window_slot() == slot;
            }
        );
        if (slot_in_use) {
            continue;
        }
        std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node{};
        std::shared_ptr<Viewport_scene_view> viewport_scene_view = open_new_viewport_scene_view(rendergraph_output_node);
        create_viewport_window(
            *m_app_context.imgui_renderer,
            *m_app_context.imgui_windows,
            viewport_scene_view,
            rendergraph_output_node,
            "Viewport",
            slot
        );
    }
}

void Scene_views::open_new_viewport_scene_view_node(const std::shared_ptr<Scene_root>& scene_root)
{
    // Issue #252: like open_new_viewport_scene_view_node(), but binds the new
    // viewport to the given scene (open_new_viewport_scene_view picks a camera
    // from the selection or the scene's cameras) instead of cloning the last
    // hovered / single scene view.

    // Issue #265 follow-up: prefer repurposing an existing viewport window
    // that shows no scene over creating a new window.
    //
    // The viewport window for the opened scene is brought to the front
    // (dock tab selected; try_repurpose_empty_viewport_window does this for
    // a repurposed window): the scene may have become the active scene while
    // this window did not exist yet (import runs before the viewport is
    // created), in which case the Active_scene_changed_message handler found
    // no window to focus.
    if (try_repurpose_empty_viewport_window(scene_root)) {
        return;
    }

    std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node{};
    std::shared_ptr<Viewport_scene_view> viewport_scene_view = open_new_viewport_scene_view(
        rendergraph_output_node,
        scene_root
    );
    std::shared_ptr<Viewport_window> viewport_window = create_viewport_window(
        *m_app_context.imgui_renderer,
        *m_app_context.imgui_windows,
        viewport_scene_view,
        rendergraph_output_node,
        "Viewport"
    );
    apply_editor_window_placement(*m_app_context.imgui_windows, *viewport_window);
    viewport_window->request_window_focus();
}

auto Scene_views::find_four_view(const erhe::scene::Camera* const camera) const -> Four_view*
{
    for (const std::unique_ptr<Four_view>& four_view : m_four_views) {
        if (four_view->contains(camera)) {
            return four_view.get();
        }
    }
    return nullptr;
}

auto Scene_views::get_four_views() const -> const std::vector<std::unique_ptr<Four_view>>&
{
    return m_four_views;
}

auto Scene_views::open_four_view() -> Four_view*
{
    // Source viewport: same rule as open_new_viewport_scene_view_node().
    std::shared_ptr<Viewport_scene_view> source = m_last_scene_view.lock();
    if (!source && (m_viewport_scene_views.size() == 1)) {
        source = m_viewport_scene_views.front();
    }
    const std::shared_ptr<Scene_root> scene_root = source ? source->get_scene_root() : std::shared_ptr<Scene_root>{};
    std::shared_ptr<Viewport_window> source_window;
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_viewport_windows) {
        if (source && (viewport_window->viewport_scene_view() == source)) {
            source_window = viewport_window;
        }
    }
    const std::shared_ptr<erhe::scene::Camera> source_camera = source ? source->get_camera() : std::shared_ptr<erhe::scene::Camera>{};
    if (!scene_root || !source_window || !source_camera) {
        log_scene_view->warn("Four view: there is no viewport showing a scene through a camera to start from");
        return nullptr;
    }

    // Frame the scene content: the focus is the point ahead of the source
    // camera at the distance of the mesh bounds center, the orthographic views
    // are sized to the bounds and their cameras sit outside the bounding
    // sphere.
    erhe::math::Aabb bounds{};
    scene_root->get_scene().get_root_node()->for_each<erhe::scene::Mesh>(
        [&bounds](erhe::scene::Mesh& mesh) -> bool {
            const erhe::math::Aabb mesh_bounds = mesh.get_aabb_world();
            if (mesh.is_active() && mesh_bounds.is_valid_3d()) {
                bounds.include(mesh_bounds.min);
                bounds.include(mesh_bounds.max);
            }
            return true;
        }
    );
    const glm::vec3 center         = bounds.is_valid_3d() ? bounds.center() : glm::vec3{0.0f, 0.0f, 0.0f};
    const float     radius         = bounds.is_valid_3d() ? glm::max(0.5f * glm::length(bounds.diagonal()), 1.0e-3f) : 5.0f;
    const float     view_height    = 2.2f * radius;
    const float     distance       = (4.0f * radius) + 1.0f;
    const float     focus_distance = glm::max(glm::length(center - glm::vec3{source_camera->position_in_world()}), 0.1f * radius);

    std::unique_ptr<Four_view> four_view = std::make_unique<Four_view>(scene_root, source_camera, focus_distance, view_height, distance);

    const int msaa_sample_count = m_app_context.app_settings->graphics.current_graphics_preset.msaa_sample_count;
    std::array<std::string, Four_view::axis_count> window_titles;
    for (std::size_t i = 0; i < Four_view::axis_count; ++i) {
        const std::string name = make_viewport_scene_view_name();
        std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node{};
        std::shared_ptr<Viewport_scene_view> viewport_scene_view = create_viewport_scene_view(
            m_viewport_config_data,
            *m_app_context.graphics_device,
            *m_app_context.rendergraph,
            *m_app_context.imgui_windows,
            *m_app_context.app_settings,
            *m_app_context.post_processing,
            name,
            scene_root,
            four_view->get_camera(static_cast<Four_view_axis>(i)),
            msaa_sample_count,
            rendergraph_output_node
        );
        std::shared_ptr<Viewport_window> viewport_window = create_viewport_window(
            *m_app_context.imgui_renderer,
            *m_app_context.imgui_windows,
            viewport_scene_view,
            rendergraph_output_node,
            "Viewport"
        );
        window_titles[i] = viewport_window->get_title();
        m_four_view_slots.push_back(viewport_window->get_window_slot());
    }

    // Dock the four windows as a 2 x 2 grid with a cross splitter.
    const std::shared_ptr<erhe::imgui::Window_imgui_host> window_imgui_host = m_app_context.imgui_windows->get_window_imgui_host();
    if (window_imgui_host) {
        queue_four_view_dock_operation(*window_imgui_host, source_window->get_title(), window_titles, 0);
    }

    m_four_views.push_back(std::move(four_view));
    return m_four_views.back().get();
}

void Scene_views::debug_imgui()
{
    if (m_hover_scene_view) {
        m_hover_scene_view->viewport_toolbar();
    }
    ImGui::TextUnformatted("Window hover stack:");
    for (auto& i : m_hover_stack) {
        auto window = i.lock();
        if (!window) {
            continue;
        }
        ImGui::BulletText("%s", window->get_name().c_str());
    }
    ImGui::Text("Hover scene view: %s", m_hover_scene_view ? m_hover_scene_view->get_name().c_str() : "");
    const auto last_scene_view = m_last_scene_view.lock();
    ImGui::Text("Last scene view: %s", last_scene_view ? last_scene_view->get_name().c_str() : "");

    if (ImGui::TreeNodeEx("ImGui window scene view nodes", ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_viewport_windows) {
            const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
            ImGui::BulletText(
                "%s hosting %s",
                viewport_window->get_title().c_str(),
                scene_view ? scene_view->get_name().c_str() : ""
            );
        }
        ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("Viewport scene views", ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const auto& viewport_scene_view : m_viewport_scene_views) {
            if (ImGui::TreeNodeEx(viewport_scene_view->get_name().c_str(), ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen)) {
                const std::shared_ptr<Scene_root> root = viewport_scene_view->get_scene_root();
                if (root) {
                    ImGui::Text("Scene: %s", root->get_name().c_str());
                }
                const std::shared_ptr<erhe::scene::Camera> camera = viewport_scene_view->get_camera();
                if (camera) {
                    ImGui::Text("Camera: %s", camera->get_name().c_str());
                }
                const erhe::math::Viewport& viewport = viewport_scene_view->get_window_viewport();
                ImGui::Text("Viewport: %d, %d, %d, %d", viewport.x, viewport.y, viewport.width, viewport.height);
                ImGui::TreePop();
            }
        }
        ImGui::TreePop();
    }
}

auto Scene_views::is_hover_blocked(const Viewport_window& window) const -> bool
{
    // A viewport of a scene being saved finds no hover: the tools, hover
    // and selection write the scene. The pointer still reaches it, so the
    // session-only viewport camera navigates (R9.6, Fly_camera_tool).
    if ((m_app_context.scene_save_service == nullptr) || !m_app_context.scene_save_service->is_active()) {
        return false;
    }
    const std::shared_ptr<Viewport_scene_view> scene_view = window.viewport_scene_view();
    if (!scene_view) {
        return false;
    }
    const std::shared_ptr<Scene_root> scene_root = scene_view->get_scene_root();
    return scene_root && m_app_context.scene_save_service->is_read_only(*scene_root);
}

void Scene_views::update_pointer(erhe::imgui::Imgui_host* imgui_host)
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(imgui_host != nullptr);

    std::shared_ptr<Viewport_scene_view> old_scene_view = m_hover_scene_view;
    m_hover_stack.clear();

    const glm::vec2 mouse_position = imgui_host->get_mouse_position();

    // While a mouse-drag command is active, the viewport that started the drag keeps the
    // pointer even after the cursor leaves its rect (e.g. moves over another panel), so the
    // drag is never interrupted and keeps tracking the cursor until the button is released.
    const bool mouse_drag_active =
        (m_app_context.commands != nullptr) &&
        (m_app_context.commands->get_active_mouse_command() != nullptr);

    std::shared_ptr<Viewport_scene_view> capture_target;
    if (mouse_drag_active) {
        capture_target = m_pointer_capture_scene_view.lock();
        if (!capture_target) {
            // Drag just became active: lock onto the viewport that was hovered at drag start.
            // m_last_scene_view is null-guarded - if no viewport was hovered we do not capture.
            capture_target = m_last_scene_view.lock();
            m_pointer_capture_scene_view = capture_target;
        }
    } else {
        m_pointer_capture_scene_view.reset();
    }

    if (capture_target) {
        // Pointer-capture path: route only to the capturing viewport, bypassing
        // is_viewport_hovered(). Skip the normal hover scan so a second viewport cannot steal
        // the pointer mid-drag. io.MousePos is the (-FLT_MAX, -FLT_MAX) sentinel only while the
        // cursor is outside the OS window (see Imgui_host::on_cursor_enter_event); feed any real
        // in-window position so the gizmo keeps tracking over other panels, and skip the
        // sentinel so it freezes (rather than jumping) until the cursor returns. Do NOT gate on
        // Imgui_host::has_cursor() here - it is driven only by cursor-enter events, which are
        // not reliably delivered, so it can read false while the cursor is genuinely inside the
        // window (which would wrongly freeze the drag).
        const bool mouse_position_valid = (mouse_position.x > -FLT_MAX) && (mouse_position.y > -FLT_MAX);
        for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
            if ((window->get_imgui_host() == imgui_host) && (window->viewport_scene_view() == capture_target)) {
                if (mouse_position_valid) {
                    window->on_mouse_move(mouse_position);
                }
                m_hover_stack.push_back(capture_target);
                break;
            }
        }
    } else {
        // Normal hover path.
        for (const std::shared_ptr<Viewport_window>& window : m_viewport_windows) {
            if (window->get_imgui_host() == imgui_host) {
                if (window->is_viewport_hovered()) {
                    window->on_mouse_move(mouse_position);
                }
            }
        }
        update_pointer_from_imgui_viewport_windows(imgui_host);
    }

    m_hover_scene_view = m_hover_stack.empty()
        ? std::shared_ptr<Viewport_scene_view>{}
        : m_hover_stack.back().lock();

    if (old_scene_view != m_hover_scene_view) {
        m_app_context.app_message_bus->hover_scene_view.send_message(
            Hover_scene_view_message{
                .scene_view = m_hover_scene_view.get()
            }
        );
    }
}

void Scene_views::update_hover_info(erhe::imgui::Imgui_host* imgui_host)
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(imgui_host != nullptr);

    for (auto& window : m_viewport_windows) {
        if ((window->get_imgui_host() != imgui_host) || !window->is_viewport_hovered()) {
            continue;
        }
        if (is_hover_blocked(*window)) {
            window->clear_hover_info();
        } else {
            window->update_hover_info();
        }
    }
}

void Scene_views::update_pointer_from_imgui_viewport_windows(erhe::imgui::Imgui_host* imgui_host)
{
    for (const auto& window : m_viewport_windows) {
        if (window->get_imgui_host() != imgui_host) {
            continue;
        }

        const auto viewport_scene_view = window->viewport_scene_view();
        if (!viewport_scene_view) {
            continue;
        }

        if (window->is_viewport_hovered()) {
            m_last_scene_view = viewport_scene_view;
            m_hover_stack.push_back(m_last_scene_view);
        }
    }
}

auto Scene_views::hover_scene_view() -> std::shared_ptr<Viewport_scene_view>
{
    if (m_hover_stack.empty()) {
        return {};
    }
    return m_hover_stack.back().lock();
}

auto Scene_views::last_scene_view() -> std::shared_ptr<Viewport_scene_view>
{
    return m_last_scene_view.lock();
}

auto Scene_views::owns_pointer_capture(const Viewport_scene_view* scene_view) const -> bool
{
    if (scene_view == nullptr) {
        return false;
    }
    // m_pointer_capture_scene_view is non-empty only while a mouse-drag is in progress.
    return m_pointer_capture_scene_view.lock().get() == scene_view;
}

auto Scene_views::get_post_processing_nodes() const -> const std::vector<std::shared_ptr<Post_processing_node>>&
{
    return m_post_processing_nodes;
}

auto Scene_views::get_viewport_windows() const -> const std::vector<std::shared_ptr<Viewport_window>>&
{
    return m_viewport_windows;
}

auto Scene_views::get_viewport_scene_views() const -> const std::vector<std::shared_ptr<Viewport_scene_view>>&
{
    return m_viewport_scene_views;
}

void Scene_views::update_transforms()
{
    for (auto& view : m_viewport_scene_views) {
        view->update_transforms();
    }
}

void Scene_views::prepare_render(erhe::graphics::Command_buffer& upload_command_buffer)
{
    ERHE_PROFILE_FUNCTION();
    for (const std::shared_ptr<Viewport_scene_view>& view : m_viewport_scene_views) {
        view->prepare_render(upload_command_buffer);
    }
    // The region scan the tools above requested belongs to this frame's ID
    // render.
    if (m_app_context.id_renderer != nullptr) {
        m_app_context.id_renderer->begin_frame();
    }
}

}
