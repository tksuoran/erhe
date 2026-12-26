#pragma once

#include "operations/operation.hpp"

#include <memory>

namespace editor {

class Scene_root;

// The last step of an import compound: tells the editor the scene's content is ready (doc/editor/prewarm.md
// "Scene walk"). Its undo does nothing.
class Scene_content_ready_operation : public Operation
{
public:
    explicit Scene_content_ready_operation(std::shared_ptr<Scene_root> scene_root);
    ~Scene_content_ready_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    std::weak_ptr<Scene_root> m_scene_root;
};

} // namespace editor
