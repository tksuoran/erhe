#pragma once

#include "animation/scene_animation.hpp"
#include "assets/asset_reference.hpp"
#include "operations/operation.hpp"

#include "erhe_scene/animation_edit.hpp"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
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

// Changes the animation, or returns why it does not, with nothing changed then.
using Animation_edit_function = std::function<std::string(App_context& context, erhe::scene::Animation& animation)>;

// Undoable structural edit of an animation, which can add and remove channels and touch many samplers: what keying and the
// removal of channels record. The first execute runs the function on the keys and channels the animation has then, so edits
// queued in one frame build on each other, and keeps the snapshots before and after. It refuses itself when the function does.
class Animation_structure_operation : public Operation
{
public:
    // The keyed items that are session_only until then become authored content.
    Animation_structure_operation(
        std::string_view                               label,
        const std::shared_ptr<erhe::scene::Animation>& animation,
        Animation_edit_function                        edit,
        Pose_after_edit                                pose,
        std::vector<std::shared_ptr<erhe::Item_base>>  keyed_items = {}
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void on_changed(App_context& context) const;

    std::shared_ptr<erhe::scene::Animation>       m_animation;
    Animation_edit_function                       m_edit; // empty once it has run
    erhe::scene::Animation_state                  m_before;
    erhe::scene::Animation_state                  m_after;
    Pose_after_edit                               m_pose;
    std::vector<std::shared_ptr<erhe::Item_base>> m_authored_items; // once the function has run: session_only before the edit, saved after it
    // See Animation_edit_operation::m_usership.
    Asset_reference                               m_usership;
};

// Takes the channels `is_removed` accepts out of the animation when it executes; null when it accepts none now.
[[nodiscard]] auto make_channel_removal_operation(
    const std::shared_ptr<erhe::scene::Animation>&             animation,
    std::function<bool(const erhe::scene::Animation_channel&)> is_removed
) -> std::shared_ptr<Operation>;

}
