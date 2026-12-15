#pragma once

#include "assets/asset_reference.hpp"
#include "operations/operation.hpp"

#include "erhe_scene/animation_edit.hpp"
#include "animation/animation_player.hpp"

#include <memory>
#include <string>
#include <vector>

namespace erhe        { class Item_base; }
namespace erhe::scene { class Animation; }

namespace editor {

// Undoable edit of animation keyframe data: holds before/after snapshots of
// the affected samplers' storage (timestamps + values). Used by the
// Animation window (keyframe move / insert / delete gestures) and the MCP
// animation edit tools. Snapshots are captured by the caller around the
// edit; execute() re-applies the "after" state (a no-op right after the
// edit) and undo() restores the "before" state.
class Animation_edit_operation : public Operation
{
public:
    Animation_edit_operation(
        std::string&&                           label,
        std::shared_ptr<erhe::scene::Animation> animation,
        std::vector<erhe::scene::Animation_sampler_state>&&  before,
        std::vector<erhe::scene::Animation_sampler_state>&&  after
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void apply(App_context& context, const std::vector<erhe::scene::Animation_sampler_state>& states);

    std::shared_ptr<erhe::scene::Animation> m_animation;
    std::vector<erhe::scene::Animation_sampler_state>    m_before;
    std::vector<erhe::scene::Animation_sampler_state>    m_after;
    // R5.4 declared usership (resolution 7 mechanism a); adopted at first
    // execute, m_animation carries the pin from construction on.
    Asset_reference                         m_usership;
};

// Undoable structural edit of an animation: full before/after snapshots of
// the samplers and channels arrays. Used by keying (autokey / Create Key /
// Delete Key), which can add channels and touch many samplers in one
// gesture - shapes the per-sampler snapshots of Animation_edit_operation
// cannot represent. The edit may also make session_only items authored.
class Animation_structure_operation : public Operation
{
public:
    Animation_structure_operation(
        std::string&&                           label,
        std::shared_ptr<erhe::scene::Animation> animation,
        erhe::scene::Animation_state&&                       before,
        erhe::scene::Animation_state&&                       after,
        Pose_after_edit                         pose = Pose_after_edit::sample,
        std::vector<std::shared_ptr<erhe::Item_base>>&&      authored_items = {}
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void apply(App_context& context, const erhe::scene::Animation_state& state);

    std::shared_ptr<erhe::scene::Animation> m_animation;
    erhe::scene::Animation_state                         m_before;
    erhe::scene::Animation_state                         m_after;
    Pose_after_edit                         m_pose;
    std::vector<std::shared_ptr<erhe::Item_base>>        m_authored_items; // session_only before the edit, saved after it
    // See Animation_edit_operation::m_usership.
    Asset_reference                         m_usership;
};

}
