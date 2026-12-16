#include "animation/timeline_drag.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "operations/exclusivity_resolution.hpp"
#include "operations/operation_stack.hpp"

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_clip_edit.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace editor {

using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_sequence;
using erhe::scene::Clip_edge;
using erhe::scene::Clip_edge_edit;
using erhe::scene::Clip_move;

namespace {

constexpr float c_snap_distance_px  = 8.0f;
constexpr float c_frame_distance_px = 4.0f; // frames are many: they give way to the pointer sooner

// The smallest shift that puts one of the times on what it may snap to.
class Snap_search
{
public:
    Snap_search(const Snap_settings& settings, const float frame_rate)
        : m_settings  {settings}
        , m_frame_rate{static_cast<double>(frame_rate)}
        , m_best      {static_cast<double>(c_snap_distance_px * settings.time_per_pixel)}
    {
    }

    void add_target(const double time, const double target)
    {
        const double shift = target - time;
        if ((m_settings.snapping == Snapping::on) && (std::abs(shift) <= m_best)) {
            m_best   = std::abs(shift);
            m_shift  = shift;
            m_target = static_cast<float>(target);
        }
    }

    // The edges of the clips `is_target` accepts, the start of the sequence and the playhead.
    template <typename Is_target>
    void add_targets(const double time, const Animation_arrangement& arrangement, Is_target&& is_target)
    {
        add_target(time, 0.0);
        if (m_settings.playhead.has_value()) {
            add_target(time, static_cast<double>(m_settings.playhead.value()));
        }
        for (std::size_t i = 0, end = arrangement.clips.size(); i < end; ++i) {
            if (is_target(i)) {
                add_target(time, static_cast<double>(arrangement.clips[i].start));
                add_target(time, static_cast<double>(arrangement.clips[i].get_end_time()));
            }
        }
    }

    // The shift; without a target near by, the one to the frame beside `frame_time`.
    [[nodiscard]] auto get_shift(const double frame_time) const -> double
    {
        if (m_target.has_value() || (m_settings.snapping == Snapping::off)) {
            return m_shift;
        }
        const double shift = (std::round(frame_time * m_frame_rate) / m_frame_rate) - frame_time;
        return (std::abs(shift) <= static_cast<double>(c_frame_distance_px * m_settings.time_per_pixel)) ? shift : 0.0;
    }

    [[nodiscard]] auto get_target() const -> std::optional<float>
    {
        return m_target;
    }

private:
    const Snap_settings& m_settings;
    double               m_frame_rate;
    double               m_best;
    double               m_shift{0.0};
    std::optional<float> m_target;
};

[[nodiscard]] auto get_frame_rate(const Animation_sequence& sequence) -> float
{
    return sequence.get_value(Animation_sequence::frame_rate_property);
}

// An expression on a value the gesture writes would put it back at once.
[[nodiscard]] auto get_expression_refusal(const Drag_press& press) -> std::string
{
    const erhe::property::Dependency_property* const start        = &Animation_clip::start_property.get();
    const erhe::property::Dependency_property* const source_in    = &Animation_clip::source_in_property.get();
    const erhe::property::Dependency_property* const source_out   = &Animation_clip::source_out_property.get();
    const erhe::property::Dependency_property* const speed        = &Animation_clip::speed_property.get();
    const erhe::property::Dependency_property* const repeat_count = &Animation_clip::repeat_count_property.get();
    const std::array<const erhe::property::Dependency_property*, 4> trimmed{start, source_in, source_out, repeat_count};
    const std::array<const erhe::property::Dependency_property*, 2> retimed{start, speed};
    const std::array<const erhe::property::Dependency_property*, 1> moved  {start};
    const std::span<const erhe::property::Dependency_property* const> written =
        (press.gesture == Clip_gesture::trim)   ? std::span<const erhe::property::Dependency_property* const>{trimmed} :
        (press.gesture == Clip_gesture::retime) ? std::span<const erhe::property::Dependency_property* const>{retimed} :
                                                  std::span<const erhe::property::Dependency_property* const>{moved};
    for (const std::size_t clip : press.clips) {
        for (const erhe::property::Dependency_property* const property : written) {
            if (press.sequence->get_arrangement().clips[clip].get_expression(*property).has_value()) {
                return fmt::format("'{}' of '{}' has an expression; remove the expression to drag it", property->get_name(), press.sequence->get_property_sub_object_label(clip));
            }
        }
    }
    return {};
}

// Whether a snapped time is still where it was put, after the clips in the way had their say.
[[nodiscard]] auto is_shown(const double time, const std::optional<float> target, const Snap_settings& snap) -> bool
{
    return target.has_value() && (std::abs(time - static_cast<double>(target.value())) < static_cast<double>(0.5f * snap.time_per_pixel));
}

} // anonymous namespace

auto c_str(const Clip_gesture gesture) -> const char*
{
    switch (gesture) {
        case Clip_gesture::move:      return "move";
        case Clip_gesture::duplicate: return "duplicate";
        case Clip_gesture::trim:      return "trim";
        case Clip_gesture::retime:    return "retime";
        default:                      return "?";
    }
}

auto find_drop_place(
    const Animation_sequence&                      sequence,
    const std::shared_ptr<erhe::scene::Animation>& animation,
    const std::size_t                              track,
    const float                                    time,
    const Snap_settings&                           snap
) -> Clip_drop
{
    Animation_arrangement arrangement = sequence.get_arrangement();
    Animation_clip        clip{animation, track, 0.0f};
    const double          length = static_cast<double>(clip.get_length());
    const double          asked  = std::max(0.0, static_cast<double>(time));
    Snap_search           search{snap, get_frame_rate(sequence)};
    const auto            any_clip = [](std::size_t) -> bool { return true; };
    search.add_targets(asked,          arrangement, any_clip);
    search.add_targets(asked + length, arrangement, any_clip);
    clip.start = std::max(0.0f, static_cast<float>(asked + search.get_shift(asked)));

    const std::array<std::size_t, 1> placed{arrangement.clips.size()};
    if (track >= arrangement.tracks.size()) {
        arrangement.tracks.emplace_back();
    }
    arrangement.clips.push_back(clip);
    const Clip_move move = erhe::scene::move_clips(arrangement, placed, 0.0, 0);
    Clip_drop       drop{.clip = arrangement.clips.back(), .snap_time = {}, .blocking_clip = {}, .refusal = move.refusal};
    if (is_shown(static_cast<double>(drop.clip.start), search.get_target(), snap) || is_shown(static_cast<double>(drop.clip.get_end_time()), search.get_target(), snap)) {
        drop.snap_time = search.get_target();
    }
    if (move.conflict.has_value()) {
        drop.blocking_clip = move.conflict.value().other_index;
    }
    return drop;
}

Timeline_drag::Timeline_drag(App_context& context)
    : m_context{context}
    , m_edit   {context}
{
}

void Timeline_drag::press(Drag_press press)
{
    ERHE_VERIFY(m_state != State::open);
    m_press = std::move(press);
    m_state = State::pressed;
    m_notice.clear();
}

auto Timeline_drag::begin() -> bool
{
    ERHE_VERIFY(m_state == State::pressed);
    m_state = State::ended; // unless it opens
    Operation_stack& stack = *m_context.operation_stack;
    const char* const action =
        (m_press.gesture == Clip_gesture::move)      ? "Move Clip"         :
        (m_press.gesture == Clip_gesture::duplicate) ? "Duplicate Clip"    :
        (m_press.gesture == Clip_gesture::trim)      ? "Trim Clip"         :
                                                       "Change Clip Speed";
    if (stack.refuse_gesture_during_play(action)) {
        return false;
    }
    std::string refusal = get_item_edit_refusal(*m_press.sequence);
    if (refusal.empty()) {
        refusal = get_expression_refusal(m_press);
    }
    if (refusal.empty() && (m_press.gesture == Clip_gesture::retime)) {
        const Animation_clip& clip = m_press.sequence->get_arrangement().clips[m_press.grabbed];
        if (!(clip.get_length() > 0.0f)) {
            refusal = "a clip without length plays the same at every speed";
        }
    }
    if (refusal.empty()) {
        refusal = m_edit.begin(m_press.sequence, "a clip is dragged in the Timeline window (release it, or give it up with Escape)", [this]() { m_press = {}; m_state = State::idle; });
    }
    if (!refusal.empty()) {
        stack.note_refusal(fmt::format("{}: {}", action, refusal));
        return false;
    }
    m_state = State::open;
    if (m_press.gesture != Clip_gesture::duplicate) {
        m_clips   = m_press.clips;
        m_grabbed = m_press.grabbed;
    } else {
        m_clips.clear();
        m_grabbed.reset();
    }
    m_snap_time.reset();
    m_blocking_clip.reset();
    m_is_at_source_end = false;
    return true;
}

void Timeline_drag::step(const Drag_pointer& pointer)
{
    ERHE_VERIFY(m_state == State::open);
    m_snap_time.reset();
    m_blocking_clip.reset();
    m_is_at_source_end = false;
    if (m_press.gesture == Clip_gesture::duplicate) {
        m_clips.clear();
        m_grabbed.reset();
    }

    Animation_arrangement arrangement = m_edit.get_before();
    const bool            is_edge     = (m_press.part != Clip_part::body);
    const bool            is_at_press = (pointer.time == m_press.time) && (is_edge || (pointer.track == m_press.track));
    if (!is_at_press) { // else as it was, whatever is near by
        if (is_edge) {
            step_edge(arrangement, pointer);
        } else {
            step_clips(arrangement, pointer);
        }
    } else {
        set_notice({});
    }
    const std::string step_refusal = m_edit.step(std::move(arrangement));
    if (!step_refusal.empty()) { // the library places clips only where the sequence takes them
        log_operations->error("Timeline drag: {}", step_refusal);
    }
}

void Timeline_drag::step_clips(Animation_arrangement& arrangement, const Drag_pointer& pointer)
{
    const std::size_t before_count = arrangement.clips.size();
    if (m_press.gesture == Clip_gesture::duplicate) {
        for (const std::size_t clip : m_press.clips) {
            if (clip == m_press.grabbed) {
                m_grabbed = arrangement.clips.size();
            }
            m_clips.push_back(arrangement.clips.size());
            arrangement.clips.push_back(Animation_clip{arrangement.clips[clip]});
        }
    }

    float first_start = arrangement.clips[m_clips.front()].start;
    for (const std::size_t clip : m_clips) {
        first_start = std::min(first_start, arrangement.clips[clip].start);
    }
    const double delta = std::max(static_cast<double>(pointer.time) - static_cast<double>(m_press.time), -static_cast<double>(first_start));
    const auto   stays = [this, before_count](const std::size_t i) -> bool {
        return (i < before_count) && (std::find(m_clips.begin(), m_clips.end(), i) == m_clips.end());
    };
    Snap_search search{pointer.snap, get_frame_rate(*m_press.sequence)};
    for (const std::size_t clip : m_clips) {
        search.add_targets(static_cast<double>(arrangement.clips[clip].start)          + delta, arrangement, stays);
        search.add_targets(static_cast<double>(arrangement.clips[clip].get_end_time()) + delta, arrangement, stays);
    }
    const double    shift = search.get_shift(static_cast<double>(arrangement.clips[m_grabbed.value()].start) + delta);
    const Clip_move move  = erhe::scene::move_clips(arrangement, m_clips, delta + shift, pointer.track - m_press.track);

    for (const std::size_t clip : m_clips) {
        if (
            is_shown(static_cast<double>(arrangement.clips[clip].start),          search.get_target(), pointer.snap) ||
            is_shown(static_cast<double>(arrangement.clips[clip].get_end_time()), search.get_target(), pointer.snap)
        ) {
            m_snap_time = search.get_target();
        }
    }
    if (move.conflict.has_value()) {
        m_blocking_clip = move.conflict.value().other_index;
    }
    set_notice(move.refusal);
}

void Timeline_drag::step_edge(Animation_arrangement& arrangement, const Drag_pointer& pointer)
{
    const std::size_t    index      = m_press.grabbed;
    const Animation_clip from       = arrangement.clips[index];
    const Clip_edge      edge       = (m_press.part == Clip_part::start_edge) ? Clip_edge::start : Clip_edge::end;
    const float          edge_time  = (edge == Clip_edge::start) ? from.start : from.get_end_time();
    const double         asked      = static_cast<double>(edge_time) + static_cast<double>(pointer.time) - static_cast<double>(m_press.time);
    const float          frame_rate = get_frame_rate(*m_press.sequence);
    Snap_search          search{pointer.snap, frame_rate};
    search.add_targets(asked, arrangement, [index](const std::size_t i) -> bool { return i != index; });
    if ((m_press.gesture == Clip_gesture::trim) && (edge == Clip_edge::end) && (from.repeat_count > 1.0f)) { // where a repeat ends
        const double repeat = static_cast<double>(from.get_length()) / static_cast<double>(from.repeat_count);
        if (repeat > 0.0) {
            const double start = static_cast<double>(from.start);
            search.add_target(asked, start + (std::max(1.0, std::round((asked - start) / repeat)) * repeat));
        }
    }
    const float          time = static_cast<float>(asked + search.get_shift(asked));
    const Clip_edge_edit edit = (m_press.gesture == Clip_gesture::retime)
        ? erhe::scene::retime_clip(arrangement, index, edge, time, 1.0f / frame_rate)
        : erhe::scene::trim_clip  (arrangement, index, edge, time, 1.0f / frame_rate);
    arrangement.clips[index] = edit.clip;
    if (is_shown(static_cast<double>((edge == Clip_edge::start) ? edit.clip.start : edit.clip.get_end_time()), search.get_target(), pointer.snap)) {
        m_snap_time = search.get_target();
    }
    if (edit.conflict.has_value()) {
        m_blocking_clip = edit.conflict.value().other_index;
    }
    m_is_at_source_end = edit.is_at_source_end;
    set_notice(edit.refusal);
}

void Timeline_drag::set_notice(const std::string& refusal)
{
    Operation_stack& stack = *m_context.operation_stack;
    if (!refusal.empty()) {
        if (stack.get_refusal_notice() != refusal) { // also after a key press cleared it
            stack.set_notice(refusal);
        }
    } else if (!m_notice.empty() && (stack.get_refusal_notice() == m_notice)) {
        stack.clear_refusal_notice();
    }
    m_notice = refusal;
}

void Timeline_drag::release()
{
    if (m_state == State::open) {
        const bool              is_one = (m_press.clips.size() == 1);
        const std::string_view  label  =
            (m_press.gesture == Clip_gesture::move)      ? (is_one ? "Move Clip"      : "Move Clips")      :
            (m_press.gesture == Clip_gesture::duplicate) ? (is_one ? "Duplicate Clip" : "Duplicate Clips") :
            (m_press.gesture == Clip_gesture::trim)      ? "Trim Clip"                                     :
                                                           "Change Clip Speed";
        m_edit.end(label);
    }
    m_state = State::idle;
    m_press = {};
}

void Timeline_drag::cancel()
{
    if (m_state == State::open) {
        set_notice({});
        m_edit.cancel();
    }
    m_state = State::ended;
}

void Timeline_drag::forget()
{
    ERHE_VERIFY(m_state != State::open);
    m_state = State::idle;
    m_press = {};
}

auto Timeline_drag::is_held() const -> bool
{
    return m_state != State::idle;
}

auto Timeline_drag::is_pressed() const -> bool
{
    return m_state == State::pressed;
}

auto Timeline_drag::is_open() const -> bool
{
    return m_state == State::open;
}

auto Timeline_drag::get_press() const -> const Drag_press&
{
    return m_press;
}

auto Timeline_drag::get_clips() const -> std::span<const std::size_t>
{
    return m_clips;
}

auto Timeline_drag::get_grabbed() const -> std::optional<std::size_t>
{
    return m_grabbed;
}

auto Timeline_drag::get_snap_time() const -> std::optional<float>
{
    return m_snap_time;
}

auto Timeline_drag::get_blocking_clip() const -> std::optional<std::size_t>
{
    return m_blocking_clip;
}

auto Timeline_drag::is_at_source_end() const -> bool
{
    return m_is_at_source_end;
}

} // namespace editor
