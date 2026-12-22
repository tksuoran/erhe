#pragma once

#include "operations/operation.hpp"

#include <memory>
#include <string>

namespace erhe::scene {
    class Camera;
}

namespace editor {

class Scene_root;
class Viewport_scene_view;
class Viewport_window;

// Wraps the eager Scene_views / App_rendering side-effects that
// Scene_builder::add_cameras used to perform after queuing the
// camera-insertion Compound_operation. execute() builds the desktop
// viewport (Viewport_scene_view with its rendergraph nodes, and
// Viewport_window) via the Scene_views API; undo() destroys them the same
// way. Scene_views owns them: the operation holds weak references, so a
// window closed with its scene is not kept alive by the undo history.
//
// Redo re-creates fresh instances; the user-visible window name
// ("Default Viewport") and bound camera stay the same, but the
// Viewport_scene_view / Viewport_window
// identities (Unique_id<...>) change between redo cycles. That is
// fine for the add_cameras use case where nothing in saved state
// (including imgui.ini layout) keys off those identities.
class Scene_builder_viewport_resources_operation : public Operation
{
public:
    class Parameters
    {
    public:
        std::shared_ptr<Scene_root>          scene_root;
        std::shared_ptr<erhe::scene::Camera> camera;
        std::string                          name;
        bool                                 enable_post_processing{true};
    };

    explicit Scene_builder_viewport_resources_operation(Parameters parameters);
    ~Scene_builder_viewport_resources_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    Parameters                         m_parameters;
    std::weak_ptr<Viewport_scene_view> m_viewport_scene_view;
    std::weak_ptr<Viewport_window>     m_viewport_window;
};

} // namespace editor
