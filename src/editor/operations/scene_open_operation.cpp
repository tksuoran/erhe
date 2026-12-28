#include "operations/scene_open_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "assets/asset_manager.hpp"
#include "assets/prepared_asset.hpp"
#include "assets/scene_export.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "parsers/gltf.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "scene/viewport_scene_views.hpp"
#include "windows/item_tree_window.hpp"
#include "windows/window_placement.hpp"

#include "erhe_file/file.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

namespace editor {

Scene_open_operation::Scene_open_operation(
    const std::filesystem::path&                path,
    const std::shared_ptr<Prepared_gltf_parse>& prepared_parse
)
    : m_path          {path}
    , m_prepared_parse{prepared_parse}
{
    set_description(
        fmt::format("[{}] Scene_open_operation(path = {})", get_serial(), m_path.string())
    );
}

void Scene_open_operation::execute(App_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const bool first_time = !m_scene_root;
    if (first_time) {
        m_content_library = std::make_shared<Content_library>();

        const bool enable_physics = context.editor_settings->scene.enable_physics;
        const Draw_list_scene_dependencies draw_list_dependencies = make_draw_list_scene_dependencies(context);
        m_scene_root = std::make_shared<Scene_root>(
            context.app_message_bus,
            m_content_library,
            erhe::file::to_string(m_path.filename()),
            enable_physics,
            &draw_list_dependencies,
            make_scene_root_material_set_create_info(context, "Scene forward material set")
        );
        reset_scene_settings_groups(m_scene_root->get_scene_settings(), *context.editor_settings);
        // Save Scene writes back here and propagates prefab edits to
        // instances when the file is a loaded prefab.
        m_scene_root->set_source_path(m_path, Scene_source_format::gltf);
    }
    m_scene_root->register_to_editor_scenes(*context.app_scenes);

    // The content library is shown nested under the Scene row in the Hierarchy
    // (browser) window (#240); the standalone Content Library window was removed
    // (#241). Re-create the browser window every time the operation executes
    // (initial run + redo); undo() drops it via remove_browser_window().
    auto browser_window = m_scene_root->make_browser_window(
        *context.imgui_renderer,
        *context.imgui_windows,
        context,
        *context.app_settings
    );
    browser_window->show_window();
    // Dock (tab) the new scene's Hierarchy window with the existing one
    // instead of leaving it floating at ImGui's default cascade position
    // (#258). ImGuiCond_FirstUseEver keeps a remembered layout intact when
    // the window identity already has persisted ini state (e.g. redo).
    apply_hierarchy_window_placement(*context.imgui_windows, *browser_window);

    if (first_time) {
        // Execute the import compound inline as part of this operation
        // instead of queueing it: an executing operation must not re-enter
        // the Operation_stack (except to queue()), and "Open scene" must be
        // a single undo entry. The compound is one-shot: undo() only
        // unregisters the scene -- the imported content stays alive inside
        // m_scene_root, so redo re-registers it without re-importing.
        // fit_view_to_content: the file becomes a scene of its own here, so
        // the camera depth range and shadow range are sized to it instead of
        // the room-sized import defaults (a large scene is otherwise clipped
        // away entirely at the fixed 80 unit far plane).
        std::shared_ptr<Operation> import_operation = make_import_gltf_operation(
            context, make_import_build_info(context), m_scene_root, m_path, false, true,
            m_prepared_parse.get()
        );
        // Consumed: a redo must not try to re-use a moved-from parse (it does
        // not re-import at all - see the class comment).
        m_prepared_parse.reset();
        const erhe::property::Sealed_write_scope load_scope; // finishes the items that the file locks
        import_operation->execute(context);
    }

    // Show the opened scene in a viewport window, like "Create Scene" does:
    // an empty viewport window when one exists, else a new one. Pre-existing
    // viewport windows showing a scene keep the scene and camera they were
    // showing. (Historically an Open_scene_message rebound every live
    // viewport to the opened scene -- while keeping its old camera, leaving
    // a cross-scene camera binding.) Redo does the same: undo()
    // closed the scene's viewports as a scene close does. On OpenXR the
    // headset path renders the scene and there is no desktop window host for a viewport window to feed, so no
    // viewport is opened (same rule as the startup scene, Scene_builder).
    if ((context.scene_views != nullptr) && !context.OpenXR) {
        context.scene_views->open_new_viewport_scene_view_node(m_scene_root);
    }

    // Homes the global tools here when they have no scene.
    context.app_message_bus->scene_created.send_message(Scene_created_message{m_scene_root});
    // After the tools are homed: their meshes are content of the scene too.
    if (first_time) {
        context.app_message_bus->scene_content_ready.send_message(Scene_content_ready_message{m_scene_root});
    }
}

void Scene_open_operation::undo(App_context& context)
{
    ERHE_VERIFY(m_scene_root);
    // Same order as Editor::on_close_scene(): the viewports showing the
    // scene let go of it before it leaves the editor's scene list. A bound
    // view keeps preparing and rendering its scene every frame, and only a
    // registered scene gets its per-frame render snapshot
    // (App_scenes::snapshot_render_settings).
    if (context.scene_views != nullptr) {
        context.scene_views->close_viewports_of_scene(m_scene_root);
    }
    m_scene_root->unregister_from_editor_scenes(*context.app_scenes);
    m_scene_root->remove_browser_window();
    context.app_message_bus->release_tools.queue_message(Release_tools_message{.scene_root = m_scene_root});
}

void queue_open_scene_gltf(
    App_context&                                            context,
    const std::filesystem::path&                            path,
    const Erhe_scene_open                                   erhe_scene_open,
    std::function<void(const std::shared_ptr<Scene_root>&)> on_erhe_scene_opened,
    std::shared_ptr<Prepared_open>                          prepared_open
)
{
    if (context.operation_stack->refuse_during_play("Open scene")) {
        return;
    }
    // Asynchronous path (doc/editor/async_asset_loading_design.md step 6):
    // the task runs the scan AND the parse on workers and spreads residency
    // over frames, so nothing here reads the file on the main thread. The
    // erhe-vs-foreign decision comes back through the completion callback.
    if (context.asset_manager != nullptr) {
        std::shared_ptr<Asset_load_handle> handle = context.asset_manager->queue_load(
            Asset_load_request{
                .path            = path,
                .erhe_scene_open = erhe_scene_open,
                .prepared_open   = prepared_open
            },
            [&context, path, on_erhe_scene_opened](const Asset_load_result& result) {
                if (result.state != Asset_load_state::done) {
                    log_operations->info(
                        "Open scene: '{}' {} - nothing opened",
                        erhe::file::to_string(path),
                        (result.state == Asset_load_state::cancelled) ? "cancelled" : "failed"
                    );
                    return;
                }
                if (result.foreign_gltf) {
                    log_operations->info(
                        "Open scene: '{}' opens as foreign glTF{}",
                        erhe::file::to_string(path),
                        result.prepared_parse ? " (parse already done)" : ""
                    );
                    context.operation_stack->queue(
                        std::make_shared<Scene_open_operation>(path, result.prepared_parse)
                    );
                    return;
                }
                if (result.scene_root && on_erhe_scene_opened) {
                    on_erhe_scene_opened(result.scene_root);
                }
            }
        );
        if (handle) {
            return;
        }
    }

    // Blocking path (async_gltf_load off), scan included.
    const auto report_failure = [&context, &path](const std::string_view error) {
        if (context.asset_manager != nullptr) {
            context.asset_manager->report_failed_load(path, error);
        }
    };
    const auto finish = [&report_failure, &on_erhe_scene_opened](const std::shared_ptr<Scene_root>& scene_root) {
        if (!scene_root) {
            report_failure("the file does not read as an erhe scene");
        } else if (on_erhe_scene_opened) {
            on_erhe_scene_opened(scene_root);
        }
    };
    if (is_prepared_asset_path(path)) {
        if (!prepared_open) {
            prepared_open = std::make_shared<Prepared_open>(resolve_prepared_open(path, get_prepared_build_formats(context)));
        }
        if (prepared_open->kind == Prepared_open_kind::failed) {
            log_operations->error("Open scene: '{}' failed: {}", erhe::file::to_string(path), prepared_open->error);
            report_failure(prepared_open->error);
            return;
        }
        log_prepared_open(path, *prepared_open);
        if (prepared_open->kind == Prepared_open_kind::open_source) {
            queue_open_scene_gltf(context, prepared_open->source_path, erhe_scene_open, std::move(on_erhe_scene_opened));
            return;
        }
        std::shared_ptr<Scene_root> scene_root = editor::open_scene_gltf(context, path, prepared_open.get());
        finish(scene_root);
        return;
    }
    const Gltf_scan_summary summary = editor::scan_gltf(path);
    if (!summary.errors.empty()) {
        log_operations->error("Open scene: '{}' failed: {}", erhe::file::to_string(path), summary.errors.front());
        report_failure(summary.errors.front());
        return;
    }
    if ((erhe_scene_open == Erhe_scene_open::full_scene) && is_erhe_scene(summary.extensions_used)) {
        std::shared_ptr<Scene_root> scene_root = editor::open_scene_gltf(context, path);
        finish(scene_root);
        return;
    }
    log_operations->info("Open scene: '{}' opens as foreign glTF", erhe::file::to_string(path));
    context.operation_stack->queue(std::make_shared<Scene_open_operation>(path));
}

}
