#pragma once

#include "operations/sequence_edit_operation.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace editor {

class App_context;
class Scene_root;

// The edits of tracks and clips that the Timeline window and MCP sequence_edit make (doc/editor/operations.md "Sequence
// edits"). Each changes the arrangement or returns why it does not.

class Track_values
{
public:
    std::optional<std::string> name;
    std::optional<bool>        muted;
};

[[nodiscard]] auto add_track   (Sequence_edit& edit, const std::optional<std::string>& name) -> std::string; // empty: the next "Track <n>"
[[nodiscard]] auto edit_track  (Sequence_edit& edit, std::size_t track, const Track_values& values) -> std::string;
[[nodiscard]] auto remove_track(Sequence_edit& edit, std::size_t track) -> std::string; // and its clips

// The clip goes to its own track, or to the first one, which is made when there is none.
enum class Clip_track : unsigned int {
    of_clip = 0,
    first
};
[[nodiscard]] auto place_clip(Sequence_edit& edit, const erhe::scene::Animation_clip& clip, Clip_track track) -> std::string;

[[nodiscard]] auto remove_clip     (Sequence_edit& edit, std::size_t clip) -> std::string;
[[nodiscard]] auto split_clip      (Sequence_edit& edit, std::size_t clip, float time) -> std::string; // the second part is the last clip
[[nodiscard]] auto get_clip_refusal(const Sequence_edit& edit, std::size_t clip) -> std::string;       // no such clip

// The undo entry of one edit. A null `sequence` is made by the entry, which puts it into the scene. An empty `edit` changes
// no track and no clip, for an entry that only makes the sequence.
[[nodiscard]] auto make_sequence_entry(
    App_context&                                      context,
    Scene_root&                                       scene_root,
    std::shared_ptr<erhe::scene::Animation_sequence>& sequence,
    std::string_view                                  new_sequence_name,
    std::string_view                                  label,
    Sequence_edit_function                            edit
) -> std::shared_ptr<Operation>;

// Where a clip is after an edit that took clips out and then put clips in, both lists ascending; empty when it was taken out.
[[nodiscard]] auto find_clip_after_edit(std::size_t clip, std::span<const std::size_t> removed, std::span<const std::size_t> added) -> std::optional<std::size_t>;

} // namespace editor
