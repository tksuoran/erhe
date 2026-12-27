#pragma once

#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_task/parallel_batch.hpp"

#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class App_message_bus;
class Background_work_owner;
class Scene_root;

// The init-time need walk over the draws of every Scene_root: collect, parallel build, resolve
// (doc/editor/prewarm.md). Main thread, in editor init after the startup script's operations;
// init_message, when set, gets each scene name for the loading screen.
void prewarm_all(
    App_context&                                 context,
    const std::function<void(std::string_view)>& init_message = {}
);

// The content library materials and the previews, which the first frames do not draw: collected after the init walk
// and after the first draw of each scene opened later, built in the background (doc/editor/prewarm.md "Library walk").
class Library_prewarm
{
public:
    Library_prewarm();
    ~Library_prewarm() noexcept; // stop()
    Library_prewarm(const Library_prewarm&) = delete;
    void operator=  (const Library_prewarm&) = delete;

    // Main thread, right after prewarm_all(): collects the keys of every scene root's library and the previews; on
    // OpenGL, or without an executor, builds them here.
    void start(App_context& context, tf::Executor* executor);
    // Main thread, after prewarm_scene(): the scene's content library is collected after its draw-list pipelines.
    void add_scene(const std::shared_ptr<Scene_root>& scene_root);
    // Main thread, Library_prewarm_collect_message: collects the libraries of the scenes add_scene() took.
    void collect_added_scenes(App_context& context);
    // Render thread: a scene's draw lists added or found color pipelines (Draw_list_scene_create_info).
    void on_scene_content_pipelines();
    // Render thread, after each frame's pipeline batch: starts the collected builds once scene content made pipelines.
    void after_frame_pipelines();
    // Drops the builds no worker has begun and waits for the running ones (shutdown, before the executors' wait).
    void stop();

private:
    enum class Previews : unsigned int { skip = 0, include = 1 };
    [[nodiscard]] auto collect(App_context& context, std::span<const std::shared_ptr<Scene_root>> scene_roots, Previews previews) -> std::vector<erhe::scene_renderer::Shader_variant_request>;
    void start_pending_locked();

    mutable std::mutex                                        m_mutex; // the main thread's collects against the render thread's start
    erhe::scene_renderer::Shader_variant_cache*               m_shader_variant_cache{nullptr};
    App_message_bus*                                          m_app_message_bus{nullptr};
    tf::Executor*                                             m_executor{nullptr};          // m_mutex
    bool                                                      m_content_pipelines{false};   // render thread
    bool                                                      m_collect_queued{false};      // m_mutex
    std::vector<std::weak_ptr<Scene_root>>                    m_added_scenes;               // m_mutex
    std::vector<erhe::scene_renderer::Shader_variant_request> m_pending;                    // m_mutex
    std::vector<std::unique_ptr<erhe::task::Parallel_batch>>  m_batches;                    // m_mutex
    std::size_t                                               m_running_builds{0};          // m_mutex
    // Reports the started builds; collected builds wait for scene content and are not reported.
    std::unique_ptr<Background_work_owner>                    m_background_work;
};

// The need walk over one scene whose content became ready after init, before its first draw (doc/editor/prewarm.md
// "Scene walk"). Main thread; blocks until the scene's keys are built.
void prewarm_scene(App_context& context, const std::shared_ptr<Scene_root>& scene_root);

} // namespace editor
