#pragma once

#include <cstddef>
#include <memory>
#include <optional>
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

// The edit target of an item is that of its own scene, and the playhead that scene's (doc/editor/editor.md "Keyframing").
// Whether the keys can be inserted into it, or into a new animation when there is none, at `time`; the playhead when empty.
class Insert_key_offer
{
public:
    std::string refusal;                   // empty: insert_keys() keys every request
    std::size_t removable_body_count{0};   // the bodies whose removal is all the keys need
};
[[nodiscard]] auto get_insert_key_offer (App_context& context, const std::vector<Keying_request>& requests, std::optional<float> time = {}) -> Insert_key_offer;
[[nodiscard]] auto get_remove_body_label(std::size_t body_count) -> std::string;

// How insert_keys() hands its entry to the undo stack.
enum class Key_entry : unsigned int {
    queued = 0, // runs in the next update of the stack, for a caller inside the ImGui iteration
    immediate   // has run when insert_keys() returns
};

class Insert_keys_parameters
{
public:
    Keying_bodies        bodies{Keying_bodies::refuse};
    Key_entry            entry {Key_entry::queued};
    std::optional<float> time  {}; // on the axis of the playhead of the items' scene; the playhead when empty
};

class Insert_keys_result
{
public:
    std::string                             refusal         {}; // empty: every request is keyed
    std::shared_ptr<erhe::scene::Animation> animation       {}; // what was keyed, null after a refusal
    std::size_t                             channels_created{0};
    float                                   time            {0.0f}; // on the playhead's axis
    float                                   key_time        {0.0f}; // in the animation
};

// Keys the requests as one undo entry, with the removal of the bodies, the new animation and the edit of the sequence it
// takes. Asks
// get_insert_key_offer() itself; a refusal is the status bar's notice, is returned, and leaves nothing behind.
auto insert_keys(App_context& context, const std::vector<Keying_request>& requests, const Insert_keys_parameters& parameters) -> Insert_keys_result;

// Takes the channels of the requested properties out of the edit target of each item when the operation executes; null
// when there is none, and with the reason in `out_refusal` when an animation or an item cannot be edited.
[[nodiscard]] auto make_remove_channels_operation(
    const App_context&                 context,
    const std::vector<Keying_request>& requests,
    std::string&                       out_refusal
) -> std::shared_ptr<Operation>;

// Autokey of a finished edit: keys the edited properties at the playhead into each item's edit target, as the autokey
// mode says. The items hold the edited values. A property that takes no key is left out with a notice, since the edit
// stands. Null when autokey is off or nothing is keyed; the caller adds the operation to the edit's own undo entry.
[[nodiscard]] auto make_autokey_operation(App_context& context, std::vector<Keying_request> edits) -> std::shared_ptr<Operation>;

// Deletes the keys at (approximately) `time`, the playhead when empty, from the channels of the requested properties in
// the edit target of each item; a request without properties names every channel of its item. Applies and returns as key_items() does.
[[nodiscard]] auto delete_keys(
    const App_context&                 context,
    const std::vector<Keying_request>& requests,
    std::optional<float>               time,
    std::string&                       out_refusal
) -> std::shared_ptr<Operation>;

// Whether an edit of the item may adopt the pose it shows: a scene whose animation plays keeps its pose and the edit
// writes the base under it, and a physics play freezes the authored state.
[[nodiscard]] auto can_adopt_playback_pose(const App_context& context, const erhe::Item_base& item) -> bool;

// The start of an edit that can_adopt_playback_pose() allows: the pose becomes the node's authored transform and its
// animated layer goes, so the edit shows (doc/editor/editor.md "Adopting a pose"). False when the node holds no pose.
auto adopt_playback_pose(erhe::scene::Node& node) -> bool;

// The same for one property of any item; the other components of a node's pose keep their layer. False, with nothing
// changed, when the property holds no animated value, the item is sealed, or an expression drives the property under it.
auto adopt_playback_value(erhe::Item_base& item, const erhe::property::Dependency_property& property) -> bool;

}
