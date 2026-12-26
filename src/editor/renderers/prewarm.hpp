#pragma once

#include <functional>
#include <memory>
#include <string_view>

namespace editor {

class App_context;
class Scene_root;

// The init-time need walk over every Scene_root, its content library and the previews: collect, parallel build,
// resolve (doc/editor/prewarm.md). Main thread, in editor init after the startup script's operations;
// init_message, when set, gets each scene name for the loading screen.
void prewarm_all(
    App_context&                                 context,
    const std::function<void(std::string_view)>& init_message = {}
);

// The need walk over one scene whose content became ready after init, before its first draw (doc/editor/prewarm.md
// "Scene walk"). Main thread; blocks until the scene's keys are built.
void prewarm_scene(App_context& context, const std::shared_ptr<Scene_root>& scene_root);

} // namespace editor
