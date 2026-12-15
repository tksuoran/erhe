#pragma once

#include "operations/operation.hpp"

#include "scene/generated/scene_settings.hpp"

#include <memory>
#include <string_view>

namespace editor {

class Scene_root;

// Writes a scene's Scene_settings and runs what follows from each change
// (doc/editor/scene.md "Undo of scene settings"). `before` is the state the undo
// restores; `what` names the edit in the history.
class Scene_settings_operation : public Operation
{
public:
    Scene_settings_operation(const std::shared_ptr<Scene_root>& scene_root, Scene_settings before, Scene_settings after, std::string_view what);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void apply(App_context& context, const Scene_settings& from, const Scene_settings& to);

    std::shared_ptr<Scene_root> m_scene_root;
    Scene_settings              m_before;
    Scene_settings              m_after;
};

// True when the two hold the same settings; the scene_id, which is identity and not a setting, is left out.
[[nodiscard]] auto is_same_scene_settings(const Scene_settings& lhs, const Scene_settings& rhs) -> bool;

}
