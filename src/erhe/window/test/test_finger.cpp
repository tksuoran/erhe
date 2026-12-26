// Fingers (doc/erhe/window.md "Fingers"): SDL touch events pushed the way a touch screen produces
// them, dispatched from a headless window to an event handler.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <vector>

namespace {

using erhe::window::Context_window;
using erhe::window::Device_input;
using erhe::window::Finger_event;
using erhe::window::Finger_id;
using erhe::window::Finger_phase;
using erhe::window::Input_event;
using erhe::window::Touch_input;

constexpr SDL_TouchID touch_screen = 7;

class Finger_recorder : public erhe::window::Input_event_handler
{
public:
    void poll(Context_window& window)
    {
        fingers.clear();
        window.poll_events();
        for (Input_event& event : window.get_input_events()) {
            static_cast<void>(dispatch_input_event(event));
        }
    }

    auto on_finger_event(const Input_event& event) -> bool override
    {
        fingers.push_back(event.u.finger_event);
        return true;
    }

    std::vector<Finger_event> fingers;
};

[[nodiscard]] auto make_configuration(const Touch_input touch_input) -> erhe::window::Window_configuration
{
    erhe::window::Window_configuration configuration{};
    configuration.mode        = erhe::window::Window_mode::headless;
    configuration.touch_input = touch_input;
    configuration.size        = glm::ivec2{1000, 500};
    return configuration;
}

void push(const SDL_EventType type, const SDL_FingerID finger, const float x, const float y, const SDL_TouchID device = touch_screen)
{
    SDL_Event event{};
    event.type             = type;
    event.tfinger.touchID  = device;
    event.tfinger.fingerID = finger;
    event.tfinger.x        = x;
    event.tfinger.y        = y;
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

void expect_finger(const Finger_event& event, const Finger_id id, const Finger_phase phase, const glm::vec2 position, const glm::vec2 delta)
{
    EXPECT_EQ(event.id, id);
    EXPECT_EQ(event.phase, phase);
    EXPECT_FLOAT_EQ(event.x, position.x);
    EXPECT_FLOAT_EQ(event.y, position.y);
    EXPECT_FLOAT_EQ(event.dx, delta.x);
    EXPECT_FLOAT_EQ(event.dy, delta.y);
}

TEST(Finger, two_fingers_keep_their_ids_and_positions)
{
    Context_window  window{make_configuration(Touch_input::fingers)};
    Finger_recorder recorder;
    push(SDL_EVENT_FINGER_DOWN,   1, 0.5f,  0.5f);
    push(SDL_EVENT_FINGER_DOWN,   2, 0.25f, 0.5f);
    push(SDL_EVENT_FINGER_MOTION, 1, 0.75f, 0.25f);
    push(SDL_EVENT_FINGER_UP,     1, 0.75f, 0.25f);
    push(SDL_EVENT_FINGER_UP,     2, 0.25f, 0.5f);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 5u);
    const Finger_id first {.device = touch_screen, .finger = 1};
    const Finger_id second{.device = touch_screen, .finger = 2};
    expect_finger(recorder.fingers[0], first,  Finger_phase::down, {500.0f, 250.0f}, {0.0f, 0.0f});
    expect_finger(recorder.fingers[1], second, Finger_phase::down, {250.0f, 250.0f}, {0.0f, 0.0f});
    expect_finger(recorder.fingers[2], first,  Finger_phase::move, {750.0f, 125.0f}, {250.0f, -125.0f});
    expect_finger(recorder.fingers[3], first,  Finger_phase::up,   {750.0f, 125.0f}, {0.0f, 0.0f});
    expect_finger(recorder.fingers[4], second, Finger_phase::up,   {250.0f, 250.0f}, {0.0f, 0.0f});
}

TEST(Finger, same_finger_number_on_two_devices)
{
    Context_window  window{make_configuration(Touch_input::fingers)};
    Finger_recorder recorder;
    push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f, 7);
    push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f, 8);
    push(SDL_EVENT_FINGER_UP,   1, 0.5f, 0.5f, 7);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 3u);
    EXPECT_NE(recorder.fingers[0].id, recorder.fingers[1].id);
    EXPECT_EQ(recorder.fingers[0].id, recorder.fingers[2].id);
}

TEST(Finger, cancel_is_a_phase_of_its_own)
{
    Context_window  window{make_configuration(Touch_input::fingers)};
    Finger_recorder recorder;
    push(SDL_EVENT_FINGER_DOWN,     1, 0.5f, 0.5f);
    push(SDL_EVENT_FINGER_CANCELED, 1, 0.5f, 0.5f);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 2u);
    EXPECT_EQ(recorder.fingers[1].phase, Finger_phase::cancel);
}

TEST(Finger, position_is_in_the_pixels_of_the_mouse_and_inside_the_window)
{
    using erhe::window::get_finger_pixel_position;
    EXPECT_EQ(get_finger_pixel_position({0.5f,  0.25f}, {800, 600}, 2.0f), (glm::vec2{800.0f, 300.0f}));
    EXPECT_EQ(get_finger_pixel_position({1.0f,  1.0f},  {800, 600}, 1.5f), (glm::vec2{799.0f * 1.5f, 599.0f * 1.5f}));
    EXPECT_EQ(get_finger_pixel_position({-0.1f, 0.0f},  {800, 600}, 1.0f), (glm::vec2{0.0f, 0.0f}));
}

TEST(Finger, mouse_pen_and_mouse_mode_send_none)
{
    Finger_recorder recorder;
    {
        Context_window window{make_configuration(Touch_input::fingers)};
        push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f, SDL_MOUSE_TOUCHID);
        push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f, SDL_PEN_TOUCHID);
        recorder.poll(window);
        EXPECT_TRUE(recorder.fingers.empty());
    }
    Context_window window{make_configuration(Touch_input::mouse)};
    push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f);
    recorder.poll(window);
    EXPECT_TRUE(recorder.fingers.empty());
}

TEST(Finger, touch_makes_no_mouse_events_in_finger_mode)
{
    SDL_ResetHint(SDL_HINT_TOUCH_MOUSE_EVENTS);
    {
        Context_window window{make_configuration(Touch_input::mouse)};
        EXPECT_TRUE(SDL_GetHintBoolean(SDL_HINT_TOUCH_MOUSE_EVENTS, true));
    }
    Context_window window{make_configuration(Touch_input::fingers)};
    EXPECT_FALSE(SDL_GetHintBoolean(SDL_HINT_TOUCH_MOUSE_EVENTS, true));
}

TEST(Finger, ignored_input_cancels_the_fingers_that_are_down)
{
    Context_window  window{make_configuration(Touch_input::fingers)};
    Finger_recorder recorder;
    push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f);
    recorder.poll(window);

    window.set_device_input(Device_input::ignore);
    push(SDL_EVENT_FINGER_MOTION, 1, 0.6f, 0.5f);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 1u);
    EXPECT_EQ(recorder.fingers[0].phase, Finger_phase::cancel);

    window.set_device_input(Device_input::accept);
    push(SDL_EVENT_FINGER_UP,   1, 0.6f, 0.5f); // of the canceled finger
    push(SDL_EVENT_FINGER_DOWN, 1, 0.5f, 0.5f);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 1u);
    EXPECT_EQ(recorder.fingers[0].phase, Finger_phase::down);
}

TEST(Finger, injected_passes_in_every_mode)
{
    erhe::window::Window_configuration configuration = make_configuration(Touch_input::mouse);
    configuration.device_input = Device_input::ignore;
    Context_window  window{configuration};
    Finger_recorder recorder;
    Input_event injected{};
    injected.type           = erhe::window::Input_event_type::finger_event;
    injected.u.finger_event = Finger_event{.id = {.device = 1, .finger = 1}, .phase = Finger_phase::down, .x = 3.0f, .y = 4.0f, .dx = 0.0f, .dy = 0.0f};
    window.inject_input_event(injected);
    recorder.poll(window);
    ASSERT_EQ(recorder.fingers.size(), 1u);
    EXPECT_FLOAT_EQ(recorder.fingers[0].x, 3.0f);
}

}
