#pragma once

#include "operations/compound_operation.hpp"

#include <memory>

namespace editor {

class Scene_root;

// The kept result of a play: its Node_transform_operations record the stopped scene, so the first execute changes nothing.
class Physics_play_operation : public Compound_operation
{
public:
    Physics_play_operation(const std::shared_ptr<Scene_root>& scene_root, Parameters&& parameters);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void place_bodies();

    std::weak_ptr<Scene_root> m_scene_root;
    bool                      m_recorded{false};
};

}
