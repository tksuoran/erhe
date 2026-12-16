#pragma once

#include "erhe_scene/animation_sequence.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace erhe::scene {

// Interactive edits of clips: each stops at the nearest place the sequence accepts (doc/erhe/scene.md "Clip edits").

// The time around a clip in which no other clip may not be overlapped, and the clips that end it.
class Free_time_range
{
public:
    float                        begin{0.0f};
    float                        end  {0.0f}; // infinite without a clip behind
    std::optional<Clip_conflict> before;
    std::optional<Clip_conflict> after;
};
[[nodiscard]] auto get_free_time_range(const Animation_arrangement& arrangement, std::size_t clip_index) -> Free_time_range;

class Clip_move
{
public:
    double                       time_delta {0.0}; // what the clips moved by
    std::ptrdiff_t               track_delta{0};
    std::optional<Clip_conflict> conflict;         // what keeps them from the place asked for
    std::string                  refusal;          // the same as a text
};

// Moves the clips together, by tracks and by the time nearest to `time_delta` at which none overlaps a clip it may not.
// They keep their distances; none leaves the tracks or starts before zero.
auto move_clips(Animation_arrangement& arrangement, std::span<const std::size_t> clips, double time_delta, std::ptrdiff_t track_delta) -> Clip_move;

enum class Clip_edge : unsigned int {
    start = 0,
    end
};

class Clip_edge_edit
{
public:
    Animation_clip               clip;                    // the new values
    std::optional<Clip_conflict> conflict;                // what keeps the edge from the time asked for
    std::string                  refusal;                 // the same as a text, or why the clip has no such edit
    bool                         is_at_source_end{false}; // the edge stopped where the animation has no more keys
};

// The clip with one edge moved towards `time` and the rest of it playing what it played. The end of a repeated clip changes
// how often it repeats; its start moves by whole repeats, and freely in the last one.
[[nodiscard]] auto trim_clip(const Animation_arrangement& arrangement, std::size_t clip_index, Clip_edge edge, float time, float min_length) -> Clip_edge_edit;

// The clip with one edge moved towards `time` by its speed: it plays the same, faster or slower.
[[nodiscard]] auto retime_clip(const Animation_arrangement& arrangement, std::size_t clip_index, Clip_edge edge, float time, float min_length) -> Clip_edge_edit;

} // namespace erhe::scene
