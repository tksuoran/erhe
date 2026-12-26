#pragma once

#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::window {

enum class Gesture_type : unsigned int {
    tap = 0,
    long_press,
    drag,
    pinch
};

enum class Gesture_phase : unsigned int {
    begin = 0,
    change,
    end,
    cancel // the system took the touch away: the gesture ends without acting
};

[[nodiscard]] extern auto c_str(Gesture_type type) -> const char*;
[[nodiscard]] extern auto c_str(Gesture_phase phase) -> const char*;

// One step of a gesture, in the pixels of the finger events (doc/erhe/window.md "Gestures").
class Gesture
{
public:
    Gesture_type  type;
    Gesture_phase phase;             // a tap has the end only
    glm::vec2     position;          // of a drag the finger, of a pinch the middle of the two, else where the finger went down
    glm::vec2     delta{0.0f, 0.0f}; // of a drag and a pinch, since the last step
    glm::vec2     total{0.0f, 0.0f}; // the sum of the deltas
    float         scale{1.0f};       // of a pinch, the factor since the last step
    int           tap_count{0};      // of a tap: 1, or 2 for the second one of a double tap

    [[nodiscard]] auto describe() const -> std::string;
};

class Gesture_settings
{
public:
    float   pixels_per_dp         {1.0f};
    float   drag_threshold_dp     {8.0f};
    float   double_tap_distance_dp{24.0f};       // between the two places
    int64_t double_tap_time_ns    {300'000'000}; // from the first lift to the second touch
    int64_t long_press_time_ns    {500'000'000};
};

// Makes gestures of the fingers that nobody has handled.
class Gesture_recognizer
{
public:
    explicit Gesture_recognizer(const Gesture_settings& settings);

    void set_pixels_per_dp(float pixels_per_dp);

    // Once per frame, also without events: a long press comes from the time alone. The result is valid until the next call.
    [[nodiscard]] auto update(std::span<const Input_event> input_events, int64_t time_ns) -> std::span<const Gesture>;

    [[nodiscard]] auto has_finger() const -> bool; // one is down, so update() has to be called again

    void forget_tap(); // the next tap is no double tap, however soon it comes

private:
    enum class State : unsigned int {
        idle = 0,   // no finger is down
        pressed,    // one finger, a tap so far
        long_press,
        drag,
        pinch,      // of the first two fingers
        canceled    // until every finger is gone
    };

    class Finger
    {
    public:
        Finger_id id;
        glm::vec2 position;
    };

    class Tap
    {
    public:
        glm::vec2 position;
        int64_t   time_ns;
    };

    void on_down        (const Finger_event& event, int64_t time_ns);
    void on_move        (const Finger_event& event);
    void on_up          (const Finger_event& event, int64_t time_ns);
    void on_cancel      (const Finger_event& event);
    void add_tap        (int64_t time_ns);
    void begin_drag     (glm::vec2 from);
    void begin_pinch    ();
    void add            (Gesture_type type, Gesture_phase phase, glm::vec2 position);
    void finish         (Gesture_phase phase); // the gesture in progress, if any

    [[nodiscard]] auto find_finger       (Finger_id id) -> std::vector<Finger>::iterator;
    [[nodiscard]] auto get_pinch_center  () const -> glm::vec2;
    [[nodiscard]] auto get_pinch_distance() const -> float;

    Gesture_settings     m_settings;
    State                m_state{State::idle};
    std::vector<Finger>  m_fingers; // that are down, in the order of their down events
    std::vector<Gesture> m_gestures;
    std::optional<Tap>   m_last_tap; // that a second one can make a double tap
    glm::vec2            m_down_position{0.0f, 0.0f}; // of the finger of a tap, a long press or a drag
    int64_t              m_down_time_ns {0};
    glm::vec2            m_position     {0.0f, 0.0f}; // of the last step of a drag or a pinch
    glm::vec2            m_total        {0.0f, 0.0f};
    float                m_distance     {1.0f};       // of the last step of a pinch
};

} // namespace erhe::window
