#pragma once

#include <memory>
#include <string>
#include <vector>

namespace erhe {
    class Item_base;
}
namespace erhe::property {
    class Dependency_property;
}
namespace erhe::scene {
    class Animation;
    class Xformable; using Node = Xformable;
}

namespace editor {

class App_context;
class Operation;

// The one place that makes and removes keys: "+ Key" and "Delete Key" of the Animation window, autokey and the MCP
// keying tools (doc/editor/editor.md "Keyframing").

// Autokey modes, after LightWave Layout's Auto Key. "Modified" keys only the
// properties an edit actually changed; note that a glTF channel keys a whole
// path, so per-axis granularity (LightWave's X/Y/Z/H/P/B channels) does not apply.
enum class Autokey_mode : int {
    off            = 0,
    modified_paths = 1,
    all_paths      = 2  // a node's translation, rotation and scale as well
};

[[nodiscard]] auto c_str(Autokey_mode mode) -> const char*;

// One item and the properties to key.
class Keying_request
{
public:
    std::shared_ptr<erhe::Item_base>                        item;
    std::vector<const erhe::property::Dependency_property*> properties;
};

// Whether the funnel asks the rule against bodies, or the caller's entry removes the bodies before it records the keys.
enum class Keying_bodies : unsigned int {
    refuse = 0,
    removed_by_entry
};

// Why the requests cannot be keyed into `animation`, or into a new one when it is null; empty when every one can (doc/editor/editor.md "Keyframing" lists the questions).
[[nodiscard]] auto get_keying_refusal(
    App_context&                       context,
    const erhe::scene::Animation*      animation,
    const std::vector<Keying_request>& requests,
    Keying_bodies                      bodies = Keying_bodies::refuse
) -> std::string;

// Removes every rigid body in the way; none when a character, a pickup or a node that cannot be edited is in the way too.
[[nodiscard]] auto make_remove_body_operations(const std::vector<Keying_request>& requests) -> std::vector<std::shared_ptr<Operation>>;

// Keys the effective value of each requested property at `time`, creating the missing channels. Applied at once; the
// returned operation holds the snapshots for undo and redo. Null when there is nothing to key, and with nothing
// changed and the reason in `out_refusal` when get_keying_refusal() has one.
[[nodiscard]] auto key_items(
    App_context&                                   context,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const std::vector<Keying_request>&             requests,
    float                                          time,
    std::string&                                   out_refusal,
    Keying_bodies                                  bodies = Keying_bodies::refuse
) -> std::shared_ptr<Operation>;

// Autokey of a finished edit: keys the edited properties at the playhead into the player's animation, as the autokey
// mode says. The items hold the edited values. A property that takes no key is left out with a notice, since the edit
// stands. Null when autokey is off or nothing is keyed; the caller adds the operation to the edit's own undo entry.
[[nodiscard]] auto make_autokey_operation(App_context& context, std::vector<Keying_request> edits) -> std::shared_ptr<Operation>;

// Deletes the keys at (approximately) `time` from the channels of the requested properties; a request without
// properties names every channel of its item. Applies and returns as key_items() does.
[[nodiscard]] auto delete_keys(
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const std::vector<Keying_request>&             requests,
    float                                          time,
    std::string&                                   out_refusal
) -> std::shared_ptr<Operation>;

// An interactive edit (fly camera, gizmo drag) of a node that holds a paused
// playback pose: the pose becomes the node's authored transform and the
// animated layer is dropped, so the edit shows; the next seek, play or key
// edit samples the pose again. Returns false when the node holds no pose.
auto adopt_playback_pose(erhe::scene::Node& node) -> bool;

// The same for one property of any item; a transform component adopts the whole pose. False, with nothing changed,
// when the property holds no animated value, the item is sealed, or an expression drives the property under the value.
auto adopt_playback_value(erhe::Item_base& item, const erhe::property::Dependency_property& property) -> bool;

}
