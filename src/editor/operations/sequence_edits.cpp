#include "operations/sequence_edits.hpp"

#include "app_context.hpp"
#include "operations/compound_operation.hpp"
#include "scene/scene_root.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <utility>

namespace editor {

using erhe::scene::Animation_clip;
using erhe::scene::Animation_sequence;
using erhe::scene::Animation_track;

namespace {

[[nodiscard]] auto get_track_refusal(const Sequence_edit& edit, const std::size_t track) -> std::string
{
    return (track < edit.arrangement.tracks.size()) ? std::string{} : fmt::format("the sequence has no track {}", track);
}

} // anonymous namespace

auto get_clip_refusal(const Sequence_edit& edit, const std::size_t clip) -> std::string
{
    return (clip < edit.arrangement.clips.size()) ? std::string{} : fmt::format("the sequence has no clip {}", clip);
}

auto add_track(Sequence_edit& edit, const std::optional<std::string>& name) -> std::string
{
    std::vector<Animation_track>& tracks = edit.arrangement.tracks;
    tracks.push_back(Animation_track{.name = name.has_value() ? name.value() : fmt::format("Track {}", tracks.size() + 1)});
    return {};
}

auto edit_track(Sequence_edit& edit, const std::size_t track, const Track_values& values) -> std::string
{
    std::string refusal = get_track_refusal(edit, track);
    if (!refusal.empty()) {
        return refusal;
    }
    Animation_track& edited = edit.arrangement.tracks[track];
    if (values.name.has_value()) {
        edited.name = values.name.value();
    }
    if (values.muted.has_value()) {
        edited.muted = values.muted.value();
    }
    return {};
}

auto remove_track(Sequence_edit& edit, const std::size_t track) -> std::string
{
    std::string refusal = get_track_refusal(edit, track);
    if (!refusal.empty()) {
        return refusal;
    }
    for (std::size_t i = edit.arrangement.clips.size(); i > 0; --i) {
        if (edit.arrangement.clips[i - 1].track == track) {
            edit.remove_clip(i - 1);
        }
    }
    edit.arrangement.tracks.erase(edit.arrangement.tracks.begin() + static_cast<std::ptrdiff_t>(track));
    for (Animation_clip& clip : edit.arrangement.clips) {
        if (clip.track > track) {
            --clip.track;
        }
    }
    return {};
}

auto place_clip(Sequence_edit& edit, const Animation_clip& clip, const Clip_track track) -> std::string
{
    edit.arrangement.clips.push_back(clip);
    if (track == Clip_track::first) {
        edit.arrangement.clips.back().track = 0;
        if (edit.arrangement.tracks.empty()) {
            return add_track(edit, {});
        }
    }
    return {};
}

auto remove_clip(Sequence_edit& edit, const std::size_t clip) -> std::string
{
    std::string refusal = get_clip_refusal(edit, clip);
    if (refusal.empty()) {
        edit.remove_clip(clip);
    }
    return refusal;
}

auto split_clip(Sequence_edit& edit, const std::size_t clip, const float time) -> std::string
{
    std::string refusal = get_clip_refusal(edit, clip);
    if (!refusal.empty()) {
        return refusal;
    }
    Animation_clip first;
    Animation_clip second;
    refusal = erhe::scene::split_clip(edit.arrangement.clips[clip], time, first, second);
    if (refusal.empty()) {
        edit.arrangement.clips[clip] = first;
        edit.arrangement.clips.push_back(second);
    }
    return refusal;
}

auto make_sequence_entry(
    App_context&                         context,
    Scene_root&                          scene_root,
    std::shared_ptr<Animation_sequence>& sequence,
    const std::string_view               new_sequence_name,
    const std::string_view               label,
    Sequence_edit_function               edit
) -> std::shared_ptr<Operation>
{
    Compound_operation::Parameters compound;
    if (!sequence) {
        sequence = std::make_shared<Animation_sequence>(new_sequence_name);
        compound.operations.push_back(make_sequence_insert_operation(context, scene_root, sequence, {}));
    }
    if (edit) {
        compound.operations.push_back(std::make_shared<Sequence_edit_operation>(label, sequence, std::move(edit)));
    }
    ERHE_VERIFY(!compound.operations.empty());
    return (compound.operations.size() == 1) ? compound.operations.front() : std::make_shared<Compound_operation>(std::move(compound));
}

auto find_clip_after_edit(const std::size_t clip, const std::span<const std::size_t> removed, const std::span<const std::size_t> added) -> std::optional<std::size_t>
{
    if (std::find(removed.begin(), removed.end(), clip) != removed.end()) {
        return {};
    }
    std::size_t index = clip - static_cast<std::size_t>(std::count_if(removed.begin(), removed.end(), [clip](const std::size_t i) -> bool { return i < clip; }));
    for (const std::size_t i : added) {
        if (i <= index) {
            ++index;
        }
    }
    return index;
}

} // namespace editor
