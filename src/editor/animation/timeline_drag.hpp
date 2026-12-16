#pragma once

#include "operations/sequence_live_edit.hpp"

#include "erhe_scene/animation_sequence.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace editor {

class App_context;

// What a press on a clip is on.
enum class Clip_part : unsigned int {
    start_edge = 0,
    body,
    end_edge
};

enum class Clip_gesture : unsigned int {
    move = 0,
    duplicate,
    trim,
    retime
};

[[nodiscard]] auto c_str(Clip_gesture gesture) -> const char*;

enum class Snapping : unsigned int {
    off = 0,
    on
};

// What a time may snap to, and from how far.
class Snap_settings
{
public:
    Snapping             snapping      {Snapping::on};
    float                time_per_pixel{0.0f};
    std::optional<float> playhead      {}; // empty: none to snap to
};

class Drag_press
{
public:
    std::shared_ptr<erhe::scene::Animation_sequence> sequence;
    std::vector<std::size_t>                         clips;       // what a move or a duplicate takes along, the grabbed one included
    std::size_t                                      grabbed{0};
    Clip_part                                        part   {Clip_part::body};
    Clip_gesture                                     gesture{Clip_gesture::move};
    float                                            time   {0.0f}; // under the pointer
    std::ptrdiff_t                                   track  {0};
};

class Drag_pointer
{
public:
    float          time {0.0f};
    std::ptrdiff_t track{0};
    Snap_settings  snap;
};

// Where a dropped animation lands.
class Clip_drop
{
public:
    erhe::scene::Animation_clip clip;              // its track is the track count for one the drop makes
    std::optional<float>        snap_time;         // what one of its ends snapped to
    std::optional<std::size_t>  blocking_clip;     // what keeps it from the time under the pointer
    std::string                 refusal;
};
[[nodiscard]] auto find_drop_place(
    const erhe::scene::Animation_sequence&         sequence,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    std::size_t                                    track,
    float                                          time,
    const Snap_settings&                           snap
) -> Clip_drop;

// A drag of clips of a sequence from the press to the release (doc/editor/editor.md "Timeline window"). Each step computes
// the arrangement from the one at the press, so going back with the pointer goes back in the sequence.
class Timeline_drag
{
public:
    explicit Timeline_drag(App_context& context);

    void press(Drag_press press);
    // The pointer left the press: opens the live edit. False, with the reason in the status bar, when it may not; the drag
    // then does nothing until its release.
    auto begin() -> bool;
    void step(const Drag_pointer& pointer);
    void release(); // one undo entry, none without a change or without a begin()
    void cancel (); // gives the sequence back; the rest of the drag does nothing
    void forget (); // a press that did not begin: its clip indices are no longer right

    [[nodiscard]] auto is_held   () const -> bool; // from the press to the release
    [[nodiscard]] auto is_pressed() const -> bool; // and not begun
    [[nodiscard]] auto is_open   () const -> bool; // edits the sequence
    [[nodiscard]] auto get_press () const -> const Drag_press&;

    // While it is open. The clips are the copies of a duplicate.
    [[nodiscard]] auto get_clips         () const -> std::span<const std::size_t>;
    [[nodiscard]] auto get_grabbed       () const -> std::optional<std::size_t>; // empty: a duplicate that has not left its place
    [[nodiscard]] auto get_snap_time     () const -> std::optional<float>;
    [[nodiscard]] auto get_blocking_clip () const -> std::optional<std::size_t>;
    [[nodiscard]] auto is_at_source_end  () const -> bool;

private:
    enum class State : unsigned int {
        idle = 0,
        pressed,
        open,
        ended // held by the pointer alone: refused or cancelled
    };

    void step_clips(erhe::scene::Animation_arrangement& arrangement, const Drag_pointer& pointer);
    void step_edge (erhe::scene::Animation_arrangement& arrangement, const Drag_pointer& pointer);
    void set_notice(const std::string& refusal);

    App_context&               m_context;
    Sequence_live_edit         m_edit;
    State                      m_state{State::idle};
    Drag_press                 m_press;
    std::vector<std::size_t>   m_clips;
    std::optional<std::size_t> m_grabbed;
    std::optional<float>       m_snap_time;
    std::optional<std::size_t> m_blocking_clip;
    std::string                m_notice; // the refusal this drag shows in the status bar
    bool                       m_is_at_source_end{false};
};

} // namespace editor
