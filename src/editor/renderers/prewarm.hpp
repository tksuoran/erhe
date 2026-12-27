#pragma once

#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_task/parallel_batch.hpp"

#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Scene_root;

// The init-time need walk over the draws of every Scene_root: collect, parallel build, resolve
// (doc/editor/prewarm.md). Main thread, in editor init after the startup script's operations;
// init_message, when set, gets each scene name for the loading screen.
void prewarm_all(
    App_context&                                 context,
    const std::function<void(std::string_view)>& init_message = {}
);

// The content library materials and the previews, which the first frame does not draw: collected after the init
// walk and built in the background (doc/editor/prewarm.md "Library walk").
class Library_prewarm
{
public:
    Library_prewarm();
    ~Library_prewarm() noexcept; // stop()
    Library_prewarm(const Library_prewarm&) = delete;
    void operator=  (const Library_prewarm&) = delete;

    // Main thread, right after prewarm_all(): collects the keys and starts their builds on executor; on OpenGL, or
    // without an executor, builds them here.
    void start(App_context& context, tf::Executor* executor);
    // Drops the builds no worker has begun and waits for the running ones (shutdown, before the executors' wait).
    void stop();

private:
    std::vector<erhe::scene_renderer::Shader_variant_request> m_requests;
    erhe::task::Parallel_batch                                m_builds;
};

// The need walk over one scene whose content became ready after init, before its first draw (doc/editor/prewarm.md
// "Scene walk"). Main thread; blocks until the scene's keys are built.
void prewarm_scene(App_context& context, const std::shared_ptr<Scene_root>& scene_root);

} // namespace editor
