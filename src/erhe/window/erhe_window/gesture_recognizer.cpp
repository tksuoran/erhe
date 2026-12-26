#include "erhe_window/gesture_recognizer.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>

namespace erhe::window {

auto c_str(const Gesture_type type) -> const char*
{
    switch (type) {
        case Gesture_type::tap:        return "tap";
        case Gesture_type::long_press: return "long press";
        case Gesture_type::drag:       return "drag";
        case Gesture_type::pinch:      return "pinch";
        default:                       return "?";
    }
}

auto c_str(const Gesture_phase phase) -> const char*
{
    switch (phase) {
        case Gesture_phase::begin:  return "begin";
        case Gesture_phase::change: return "change";
        case Gesture_phase::end:    return "end";
        case Gesture_phase::cancel: return "cancel";
        default:                    return "?";
    }
}

auto Gesture::describe() const -> std::string
{
    return fmt::format(
        "{} {} position = {}, {} delta = {}, {} total = {}, {} scale = {} tap count = {}",
        c_str(type), c_str(phase), position.x, position.y, delta.x, delta.y, total.x, total.y, scale, tap_count
    );
}

Gesture_recognizer::Gesture_recognizer(const Gesture_settings& settings)
    : m_settings{settings}
{
}

void Gesture_recognizer::set_pixels_per_dp(const float pixels_per_dp)
{
    m_settings.pixels_per_dp = pixels_per_dp;
}

auto Gesture_recognizer::update(const std::span<const Input_event> input_events, const int64_t time_ns) -> std::span<const Gesture>
{
    m_gestures.clear();
    for (const Input_event& input_event : input_events) {
        if (input_event.handled || (input_event.type != Input_event_type::finger_event)) {
            continue;
        }
        const Finger_event& event = input_event.u.finger_event;
        switch (event.phase) {
            case Finger_phase::down:   on_down  (event, time_ns); break;
            case Finger_phase::move:   on_move  (event);          break;
            case Finger_phase::up:     on_up    (event, time_ns); break;
            case Finger_phase::cancel: on_cancel(event);          break;
        }
    }
    // After the events: a finger that was lifted during a slow frame has tapped
    if ((m_state == State::pressed) && ((time_ns - m_down_time_ns) >= m_settings.long_press_time_ns)) {
        m_state = State::long_press;
        m_last_tap.reset();
        add(Gesture_type::long_press, Gesture_phase::begin, m_down_position);
    }
    return m_gestures;
}

auto Gesture_recognizer::has_finger() const -> bool
{
    return !m_fingers.empty();
}

void Gesture_recognizer::forget_tap()
{
    m_last_tap.reset();
}

auto Gesture_recognizer::find_finger(const Finger_id id) -> std::vector<Finger>::iterator
{
    return std::find_if(m_fingers.begin(), m_fingers.end(), [id](const Finger& finger) { return finger.id == id; });
}

auto Gesture_recognizer::get_pinch_center() const -> glm::vec2
{
    return 0.5f * (m_fingers[0].position + m_fingers[1].position);
}

auto Gesture_recognizer::get_pinch_distance() const -> float
{
    return std::max(m_settings.pixels_per_dp, glm::distance(m_fingers[0].position, m_fingers[1].position)); // over 0, it is a divisor
}

void Gesture_recognizer::add(const Gesture_type type, const Gesture_phase phase, const glm::vec2 position)
{
    m_gestures.push_back(Gesture{.type = type, .phase = phase, .position = position});
}

void Gesture_recognizer::on_down(const Finger_event& event, const int64_t time_ns)
{
    const glm::vec2 position{event.x, event.y};
    ERHE_VERIFY(find_finger(event.id) == m_fingers.end());
    m_fingers.push_back(Finger{.id = event.id, .position = position});
    if (m_state == State::canceled) {
        return;
    }
    if (m_fingers.size() == 1) {
        m_state         = State::pressed;
        m_down_position = position;
        m_down_time_ns  = time_ns;
    } else if (m_fingers.size() == 2) {
        finish(Gesture_phase::end);
        begin_pinch();
    }
}

void Gesture_recognizer::on_move(const Finger_event& event)
{
    const std::vector<Finger>::iterator finger = find_finger(event.id);
    if (finger == m_fingers.end()) {
        return; // it went down before this recognizer was there
    }
    finger->position = glm::vec2{event.x, event.y};
    switch (m_state) {
        case State::pressed: {
            if (glm::distance(finger->position, m_down_position) > (m_settings.drag_threshold_dp * m_settings.pixels_per_dp)) {
                begin_drag(m_down_position);
            }
            break;
        }
        case State::drag: {
            const glm::vec2 delta = finger->position - m_position;
            m_position = finger->position;
            m_total    = m_total + delta;
            m_gestures.push_back(Gesture{.type = Gesture_type::drag, .phase = Gesture_phase::change, .position = m_position, .delta = delta, .total = m_total});
            break;
        }
        case State::pinch: {
            if ((finger - m_fingers.begin()) >= 2) {
                break;
            }
            const glm::vec2 center   = get_pinch_center();
            const float     distance = get_pinch_distance();
            const glm::vec2 delta    = center - m_position;
            const float     scale    = distance / m_distance;
            m_position = center;
            m_distance = distance;
            m_total    = m_total + delta;
            m_gestures.push_back(
                Gesture{.type = Gesture_type::pinch, .phase = Gesture_phase::change, .position = m_position, .delta = delta, .total = m_total, .scale = scale}
            );
            break;
        }
        default: {
            break;
        }
    }
}

void Gesture_recognizer::on_up(const Finger_event& event, const int64_t time_ns)
{
    const std::vector<Finger>::iterator finger = find_finger(event.id);
    if (finger == m_fingers.end()) {
        return;
    }
    const bool is_of_pinch = (m_state == State::pinch) && ((finger - m_fingers.begin()) < 2);
    m_fingers.erase(finger);
    if (is_of_pinch) {
        finish(Gesture_phase::end);
        if (m_fingers.size() >= 2) {
            begin_pinch();
        } else {
            begin_drag(m_fingers.front().position); // the finger that is left goes on from where it is
        }
        return;
    }
    if (m_fingers.empty()) {
        if (m_state == State::pressed) {
            add_tap(time_ns);
        }
        finish(Gesture_phase::end);
        m_state = State::idle;
    }
}

void Gesture_recognizer::on_cancel(const Finger_event& event)
{
    const std::vector<Finger>::iterator finger = find_finger(event.id);
    if (finger == m_fingers.end()) {
        return;
    }
    m_fingers.erase(finger);
    finish(Gesture_phase::cancel);
    m_last_tap.reset();
    m_state = m_fingers.empty() ? State::idle : State::canceled;
}

void Gesture_recognizer::add_tap(const int64_t time_ns)
{
    const bool is_second =
        m_last_tap.has_value() &&
        ((m_down_time_ns - m_last_tap->time_ns) <= m_settings.double_tap_time_ns) &&
        (glm::distance(m_down_position, m_last_tap->position) <= (m_settings.double_tap_distance_dp * m_settings.pixels_per_dp));
    m_gestures.push_back(Gesture{.type = Gesture_type::tap, .phase = Gesture_phase::end, .position = m_down_position, .tap_count = is_second ? 2 : 1});
    if (is_second) {
        m_last_tap.reset(); // a third tap is a first one
    } else {
        m_last_tap = Tap{.position = m_down_position, .time_ns = time_ns};
    }
}

void Gesture_recognizer::begin_drag(const glm::vec2 from)
{
    m_state    = State::drag;
    m_position = m_fingers.front().position;
    m_total    = m_position - from;
    m_last_tap.reset();
    m_gestures.push_back(Gesture{.type = Gesture_type::drag, .phase = Gesture_phase::begin, .position = m_position, .delta = m_total, .total = m_total});
}

void Gesture_recognizer::begin_pinch()
{
    m_state    = State::pinch;
    m_position = get_pinch_center();
    m_distance = get_pinch_distance();
    m_total    = glm::vec2{0.0f, 0.0f};
    m_last_tap.reset();
    add(Gesture_type::pinch, Gesture_phase::begin, m_position);
}

void Gesture_recognizer::finish(const Gesture_phase phase)
{
    switch (m_state) {
        case State::long_press: {
            add(Gesture_type::long_press, phase, m_down_position);
            break;
        }
        case State::drag:
        case State::pinch: {
            const Gesture_type type = (m_state == State::drag) ? Gesture_type::drag : Gesture_type::pinch;
            m_gestures.push_back(Gesture{.type = type, .phase = phase, .position = m_position, .total = m_total});
            break;
        }
        default: {
            break;
        }
    }
}

} // namespace erhe::window
