// Mcp_server tools of the scene's animation sequence (doc/editor/editor.md "Sequences"): read it, and edit its tracks
// and clips as undo entries. The transport is animation_playback (mcp_server_animation.cpp).

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "animation/scene_animation.hpp"
#include "animation/timeline_window.hpp"
#include "app_context.hpp"
#include "content_library/content_library.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edits.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/item.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

namespace {

using erhe::scene::Animation;
using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_sequence;
using erhe::scene::Clip_direction;
using erhe::scene::Clip_hold;
using erhe::scene::Sequence_loop;

// The value, and the same as a hexadecimal float under "<name>_hex".
void add_time(json& out, const char* const name, const float value)
{
    out[name]                         = value;
    out[std::string{name} + "_hex"] = fmt::format("{:a}", value);
}

[[nodiscard]] auto c_str(const Clip_direction direction) -> const char*
{
    return (direction == Clip_direction::forward) ? "forward" : "reverse";
}

[[nodiscard]] auto c_str(const Clip_hold hold) -> const char*
{
    return (hold == Clip_hold::hold) ? "hold" : "release";
}

[[nodiscard]] auto clip_json(const Animation_sequence& sequence, const std::size_t index) -> json
{
    const Animation_clip&            clip      = sequence.get_arrangement().clips.at(index);
    const std::shared_ptr<Animation> animation = clip.animation.lock();
    json result{
        {"index",        index},
        {"label",        sequence.get_property_sub_object_label(index)},
        {"name",         clip.name},
        {"animation",    animation ? json(animation->get_name()) : json(nullptr)},
        {"animation_id", animation ? json(animation->get_id()) : json(nullptr)},
        {"track",        clip.track},
        {"speed",        clip.speed},
        {"direction",    c_str(clip.direction)},
        {"repeat_count", clip.repeat_count},
        {"before",       c_str(clip.before)},
        {"after",        c_str(clip.after)},
        {"muted",        clip.muted}
    };
    add_time(result, "start",      clip.start);
    add_time(result, "end",        clip.get_end_time());
    add_time(result, "source_in",  clip.source_in);
    add_time(result, "source_out", clip.source_out);
    return result;
}

[[nodiscard]] auto sequence_json(const Animation_sequence& sequence) -> json
{
    const Animation_arrangement& arrangement = sequence.get_arrangement();
    json tracks = json::array();
    for (std::size_t i = 0, end = arrangement.tracks.size(); i < end; ++i) {
        tracks.push_back({{"index", i}, {"name", arrangement.tracks[i].name}, {"muted", arrangement.tracks[i].muted}});
    }
    json clips = json::array();
    for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
        clips.push_back(clip_json(sequence, i));
    }
    json result{
        {"name",       sequence.get_name()},
        {"id",         sequence.get_id()},
        {"frame_rate", sequence.get_value(Animation_sequence::frame_rate_property)},
        {"loop",       (sequence.get_value(Animation_sequence::loop_property) == Sequence_loop::repeat) ? "repeat" : "once"},
        {"tracks",     tracks},
        {"clips",      clips}
    };
    add_time(result, "end_time",          sequence.get_end_time());
    add_time(result, "authored_end_time", sequence.get_value(Animation_sequence::end_time_property));
    return result;
}

[[nodiscard]] auto lanes_json(const Animation_sequence& sequence) -> json
{
    erhe::scene::Animation_lanes lanes;
    erhe::scene::build_animation_lanes(sequence.get_arrangement(), lanes);
    json result = json::array();
    for (const erhe::scene::Animation_lane& lane : lanes.lanes) {
        json clips = json::array();
        for (const erhe::scene::Animation_lane_clip& clip : lanes.get_clips(lane)) {
            clips.push_back(clip.clip_index);
        }
        result.push_back({
            {"target",    lane.target->get_name()},
            {"target_id", lane.target->get_id()},
            {"property",  erhe::property::Property_registry::get().qualified_name(*lane.target, *lane.property)},
            {"clips",     clips}
        });
    }
    return result;
}

[[nodiscard]] auto playback_json(const Scene_animation& playback) -> json
{
    const std::optional<std::size_t> edit_clip = playback.get_edit_clip();
    json result{
        {"source",    (playback.get_source() == Playback_source::sequence) ? "sequence" : "animation"},
        {"state",     editor::c_str(playback.get_state())},
        {"speed",     playback.get_speed()},
        {"edit_clip", edit_clip.has_value() ? json(edit_clip.value()) : json(nullptr)}
    };
    add_time(result, "time", playback.get_time());
    return result;
}

[[nodiscard]] auto index_json(const std::optional<std::size_t> index) -> json
{
    return index.has_value() ? json(index.value()) : json(nullptr);
}

[[nodiscard]] auto drag_json(const Timeline_drag& drag, const Animation_sequence& sequence) -> json
{
    if (!drag.is_open() || (drag.get_press().sequence.get() != &sequence)) {
        return nullptr;
    }
    const std::optional<float> snap_time = drag.get_snap_time();
    return json{
        {"gesture",       editor::c_str(drag.get_press().gesture)},
        {"clips",         std::vector<std::size_t>{drag.get_clips().begin(), drag.get_clips().end()}},
        {"clip",          index_json(drag.get_grabbed())},
        {"snap_time",     snap_time.has_value() ? json(snap_time.value()) : json(nullptr)},
        {"blocking_clip", index_json(drag.get_blocking_clip())}
    };
}

// What the Timeline window shows of the sequence; null when it has not shown it.
[[nodiscard]] auto timeline_json(const Timeline_window* const window, const Animation_sequence& sequence) -> json
{
    const Sequence_view* const view = (window != nullptr) ? window->find_view(sequence) : nullptr;
    return (view != nullptr)
        ? json{
            {"selected_clips", view->selection},
            {"time_min",       view->axis.get_time_min()},
            {"time_max",       view->axis.get_time_max()},
            {"drag",           drag_json(window->get_drag(), sequence)}
        }
        : json(nullptr);
}

// An item of the library of the scene by its name or session id.
template <typename T>
[[nodiscard]] auto find_in_library(const Scene_root& scene_root, const json& reference) -> std::shared_ptr<T>
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (!library) {
        return {};
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
    for (const std::shared_ptr<T>& item : library->get_all<T>()) {
        const bool matches = reference.is_string()
            ? (item->get_name() == reference.get<std::string>())
            : (reference.is_number_unsigned() && (item->get_id() == reference.get<std::size_t>()));
        if (matches) {
            return item;
        }
    }
    return {};
}

// The sequence 'sequence' names, else the one of the scene; null with the error text set when there is none.
[[nodiscard]] auto find_sequence(const Scene_root& scene_root, const json& args, std::string& out_error) -> std::shared_ptr<Animation_sequence>
{
    if (args.contains("sequence")) {
        const std::shared_ptr<Animation_sequence> sequence = find_in_library<Animation_sequence>(scene_root, args["sequence"]);
        if (!sequence) {
            out_error = fmt::format("the scene '{}' has no sequence {}", scene_root.get_name(), args["sequence"].dump());
        }
        return sequence;
    }
    const std::shared_ptr<Animation_sequence>& sequence = scene_root.get_scene_animation().get_sequence();
    if (!sequence) {
        out_error = fmt::format("the scene '{}' plays no sequence", scene_root.get_name());
    }
    return sequence;
}

// Reads typed arguments and keeps the first error.
class Sequence_arguments
{
public:
    explicit Sequence_arguments(const json& args) : m_args{args} {}

    [[nodiscard]] auto has(const char* const name) const -> bool
    {
        return m_args.contains(name);
    }
    void read(const char* const name, float& out_value)
    {
        if (has(name) && expect(m_args[name].is_number(), name, "a number")) {
            out_value = m_args[name].get<float>();
        }
    }
    void read(const char* const name, std::string& out_value)
    {
        if (has(name) && expect(m_args[name].is_string(), name, "a string")) {
            out_value = m_args[name].get<std::string>();
        }
    }
    void read(const char* const name, bool& out_value)
    {
        if (has(name) && expect(m_args[name].is_boolean(), name, "true or false")) {
            out_value = m_args[name].get<bool>();
        }
    }
    void read(const char* const name, std::size_t& out_value)
    {
        if (has(name) && expect(m_args[name].is_number_unsigned(), name, "an index")) {
            out_value = m_args[name].get<std::size_t>();
        }
    }
    template <typename T>
    void read_choice(const char* const name, const T first, const T second, T& out_value)
    {
        if (!has(name)) {
            return;
        }
        const std::string text     = m_args[name].is_string() ? m_args[name].get<std::string>() : std::string{};
        const std::string expected = fmt::format("\"{}\" or \"{}\"", c_str(first), c_str(second));
        if (expect((text == c_str(first)) || (text == c_str(second)), name, expected)) {
            out_value = (text == c_str(first)) ? first : second;
        }
    }
    void read_animation(const Scene_root& scene_root, std::weak_ptr<Animation>& out_value)
    {
        if (!has("animation")) {
            return;
        }
        const std::shared_ptr<Animation> animation = find_in_library<Animation>(scene_root, m_args["animation"]);
        if (!animation) {
            set_error(fmt::format("the scene '{}' has no animation {}", scene_root.get_name(), m_args["animation"].dump()));
        }
        out_value = animation;
    }
    void require(const char* const name)
    {
        if (!has(name)) {
            set_error(fmt::format("'{}' is required", name));
        }
    }
    void set_error(std::string error)
    {
        if (m_error.empty()) {
            m_error = std::move(error);
        }
    }
    [[nodiscard]] auto get_error() const -> const std::string&
    {
        return m_error;
    }

private:
    [[nodiscard]] auto expect(const bool holds, const char* const name, const std::string_view expected) -> bool
    {
        if (!holds) {
            set_error(fmt::format("'{}' must be {}; got {}", name, expected, m_args[name].dump()));
        }
        return holds;
    }

    const json& m_args;
    std::string m_error;
};

// The clip values the arguments name; the others stay.
void read_clip(Sequence_arguments& arguments, const Scene_root& scene_root, Animation_clip& clip)
{
    arguments.read_animation(scene_root, clip.animation);
    arguments.read("name",         clip.name);
    arguments.read("track",        clip.track);
    arguments.read("start",        clip.start);
    arguments.read("source_in",    clip.source_in);
    arguments.read("source_out",   clip.source_out);
    arguments.read("speed",        clip.speed);
    arguments.read("repeat_count", clip.repeat_count);
    arguments.read("muted",        clip.muted);
    arguments.read_choice("direction", Clip_direction::forward, Clip_direction::reverse, clip.direction);
    arguments.read_choice("before",    Clip_hold::hold,         Clip_hold::release,      clip.before);
    arguments.read_choice("after",     Clip_hold::hold,         Clip_hold::release,      clip.after);
}

// The values of an edit_track.
[[nodiscard]] auto read_track(Sequence_arguments& arguments) -> Track_values
{
    Track_values values;
    if (arguments.has("name")) {
        arguments.read("name", values.name.emplace());
    }
    if (arguments.has("muted")) {
        arguments.read("muted", values.muted.emplace());
    }
    return values;
}

// One action of sequence_edit on the arrangement; returns why it is refused.
[[nodiscard]] auto edit_sequence(const std::string& action, const json& args, const Scene_root& scene_root, Sequence_edit& edit) -> std::string
{
    Sequence_arguments arguments{args};
    if (action == "add_track") {
        const Track_values values = read_track(arguments);
        return arguments.get_error().empty() ? add_track(edit, values.name) : arguments.get_error();
    }
    if (action == "place_clip") {
        std::weak_ptr<Animation> animation;
        arguments.require("animation");
        arguments.read_animation(scene_root, animation);
        Animation_clip clip{animation.lock(), 0, 0.0f};
        read_clip(arguments, scene_root, clip);
        return arguments.get_error().empty()
            ? place_clip(edit, clip, arguments.has("track") ? Clip_track::of_clip : Clip_track::first)
            : arguments.get_error();
    }
    const char* const index_name = ((action == "edit_track") || (action == "remove_track")) ? "track" : "clip";
    std::size_t       index      = 0;
    arguments.require(index_name);
    arguments.read(index_name, index);
    if (!arguments.get_error().empty()) {
        return arguments.get_error();
    }
    if (action == "edit_track") {
        const Track_values values = read_track(arguments);
        return arguments.get_error().empty() ? edit_track(edit, index, values) : arguments.get_error();
    }
    if (action == "remove_track") {
        return remove_track(edit, index);
    }
    if (action == "remove_clip") {
        return remove_clip(edit, index);
    }
    const std::string clip_refusal = get_clip_refusal(edit, index);
    if (!clip_refusal.empty()) {
        return clip_refusal;
    }
    if (action == "edit_clip") {
        read_clip(arguments, scene_root, edit.arrangement.clips[index]);
        return arguments.get_error();
    }
    float time = 0.0f;
    arguments.require("time");
    arguments.read("time", time);
    return arguments.get_error().empty() ? split_clip(edit, index, time) : arguments.get_error();
}

// The arguments each action takes beside scene_name, sequence and action.
[[nodiscard]] auto find_unknown_argument(const std::string& action, const json& args) -> std::optional<std::string>
{
    json rest = args;
    for (const char* const name : {"scene_name", "sequence", "action"}) {
        rest.erase(name);
    }
    if ((action == "add_track") || (action == "create_sequence")) {
        return find_unknown_key(rest, {"name"});
    }
    if (action == "remove_track") {
        return find_unknown_key(rest, {"track"});
    }
    if (action == "edit_track") {
        return find_unknown_key(rest, {"track", "name", "muted"});
    }
    if (action == "remove_clip") {
        return find_unknown_key(rest, {"clip"});
    }
    if (action == "split_clip") {
        return find_unknown_key(rest, {"clip", "time"});
    }
    if (action == "edit_clip") {
        rest.erase("clip");
    }
    return find_unknown_key(
        rest,
        {"animation", "name", "track", "start", "source_in", "source_out", "speed", "repeat_count", "muted", "direction", "before", "after"}
    );
}

} // anonymous namespace

auto Mcp_server::query_scene_sequence(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    json sequences = json::array();
    for (const std::shared_ptr<Animation_sequence>& sequence : get_sequences(*scene_root)) {
        sequences.push_back({{"name", sequence->get_name()}, {"id", sequence->get_id()}});
    }
    const std::shared_ptr<Animation_sequence>& played = scene_root->get_scene_animation().get_sequence();
    json result{
        {"scene",          scene_root->get_name()},
        {"scene_sequence", played ? json(played->get_name()) : json(nullptr)},
        {"sequences",      sequences},
        {"sequence",       nullptr},
        {"lanes",          json::array()},
        {"timeline",       nullptr},
        {"playback",       playback_json(scene_root->get_scene_animation())}
    };
    std::string                               error;
    const std::shared_ptr<Animation_sequence> sequence = find_sequence(*scene_root, args, error);
    if (!sequence && args.contains("sequence")) {
        return make_error_content("get_scene_sequence: " + error);
    }
    if (sequence) {
        result["sequence"] = sequence_json(*sequence);
        result["lanes"]    = lanes_json(*sequence);
        result["timeline"] = timeline_json(m_context.timeline_window, *sequence);
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_sequence_edit(const json& args) -> std::string
{
    if (m_context.operation_stack == nullptr) {
        return make_error_content("Operation stack not available");
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const auto refuse = [](const std::string& reason) -> std::string {
        return make_error_content("sequence_edit: " + reason + "; nothing was changed");
    };
    const std::string action = args.value("action", "");
    const bool        known  = [&action]() -> bool {
        for (const char* const name : {"create_sequence", "add_track", "edit_track", "remove_track", "place_clip", "edit_clip", "remove_clip", "split_clip"}) {
            if (action == name) {
                return true;
            }
        }
        return false;
    }();
    if (!known) {
        return refuse("unknown action '" + action + "' (create_sequence, add_track, edit_track, remove_track, place_clip, edit_clip, remove_clip or split_clip)");
    }
    const std::optional<std::string> unknown = find_unknown_argument(action, args);
    if (unknown.has_value()) {
        return refuse(fmt::format("{} takes no argument '{}'", action, unknown.value()));
    }

    // The first track or clip of a scene without a sequence makes one, in the same entry.
    Scene_animation&                    playback = scene_root->get_scene_animation();
    const bool                          creates  = (action == "create_sequence") || (!args.contains("sequence") && !playback.get_sequence() && ((action == "add_track") || (action == "place_clip")));
    std::string                         error;
    std::shared_ptr<Animation_sequence> sequence;
    std::string                         new_sequence_name{"Sequence"};
    if (creates) {
        if (!scene_root->get_content_library()) {
            return refuse(fmt::format("the scene '{}' cannot hold a sequence", scene_root->get_name()));
        }
        if ((action == "create_sequence") && args.contains("name") && args["name"].is_string()) {
            new_sequence_name = args["name"].get<std::string>();
        }
    } else {
        sequence = find_sequence(*scene_root, args, error);
        if (!sequence) {
            return refuse(error);
        }
        const std::string edit_refusal = get_item_edit_refusal(*sequence);
        if (!edit_refusal.empty()) {
            return refuse(edit_refusal);
        }
    }
    Sequence_edit_function edit;
    if (action != "create_sequence") {
        // Holds the scene: a save in progress lets the entry run later.
        edit = [action, args, scene = scene_root->shared_from_this()](Sequence_edit& to_edit) -> std::string { return edit_sequence(action, args, *scene, to_edit); };
    }
    const std::shared_ptr<Operation> entry = make_sequence_entry(m_context, *scene_root, sequence, new_sequence_name, action, std::move(edit));
    const std::string hold = m_context.operation_stack->get_execute_now_refusal();
    if (!hold.empty()) {
        return refuse(hold);
    }
    const Operation_outcome outcome = m_context.operation_stack->execute_now(entry);
    if (outcome == Operation_outcome::refused) {
        return refuse(entry->get_error());
    }
    playback.update(0); // the pose of a paused scene shows now

    json result{{"action", action}, {"scene", scene_root->get_name()}, {"created_sequence", creates}, {"sequence", sequence_json(*sequence)}};
    result["queued"] = (outcome == Operation_outcome::deferred);
    if ((outcome == Operation_outcome::executed) && ((action == "place_clip") || (action == "split_clip"))) {
        result["clip"] = sequence->get_arrangement().clips.size() - 1; // the new one
    }
    return make_json_content(result).dump();
}

}
