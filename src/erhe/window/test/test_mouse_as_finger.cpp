// The mouse as a finger (doc/erhe/window.md "Mouse as a finger"): SDL events of a mouse and a keyboard, read back from a headless window.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <chrono>
#include <vector>

namespace {

using erhe::window::Context_window;
using erhe::window::Finger_event;
using erhe::window::Finger_phase;
using erhe::window::Input_event;
using erhe::window::Input_event_type;

[[nodiscard]] auto make_configuration() -> erhe::window::Window_configuration
{
    erhe::window::Window_configuration configuration{};
    configuration.mode        = erhe::window::Window_mode::headless;
    configuration.touch_input = erhe::window::Touch_input::mouse_as_finger;
    return configuration;
}

void push(SDL_Event event)
{
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

void push_button(const SDL_EventType type, const Uint8 button, const float x, const float y)
{
    SDL_Event event{};
    event.type          = type;
    event.button.button = button;
    event.button.down   = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.x      = x;
    event.button.y      = y;
    push(event);
}

void push_motion(const float x, const float y)
{
    SDL_Event event{};
    event.type     = SDL_EVENT_MOUSE_MOTION;
    event.motion.x = x;
    event.motion.y = y;
    push(event);
}

// Later than any time that a test reaches: the wheel does not come to rest
constexpr Uint64 c_not_at_rest = Uint64{1} << 62u;

void push_wheel(const float steps, const float x, const float y, const Uint64 timestamp = c_not_at_rest)
{
    SDL_Event event{};
    event.type            = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.timestamp = timestamp;
    event.wheel.y         = steps;
    event.wheel.mouse_x   = x;
    event.wheel.mouse_y   = y;
    push(event);
}

void push_key(const SDL_EventType type, const SDL_Keycode key)
{
    SDL_Event event{};
    event.type     = type;
    event.key.key  = key;
    event.key.down = type == SDL_EVENT_KEY_DOWN;
    push(event);
}

// The events of one poll, all of which have to be fingers
[[nodiscard]] auto poll_fingers(Context_window& window) -> std::vector<Finger_event>
{
    std::vector<Finger_event> fingers;
    window.poll_events();
    for (const Input_event& event : window.get_input_events()) {
        EXPECT_EQ(event.type, Input_event_type::finger_event);
        fingers.push_back(event.u.finger_event);
    }
    return fingers;
}

TEST(Mouse_as_finger, left_button_is_a_finger)
{
    Context_window window{make_configuration()};
    push_motion(5.0f, 5.0f); // no finger is down
    push_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, 10.0f, 20.0f);
    push_motion(30.0f, 25.0f);
    push_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_LEFT, 30.0f, 25.0f);
    const std::vector<Finger_event> fingers = poll_fingers(window);
    ASSERT_EQ(fingers.size(), 3u);
    EXPECT_EQ(fingers[0].phase, Finger_phase::down);
    EXPECT_FLOAT_EQ(fingers[0].x, 10.0f);
    EXPECT_FLOAT_EQ(fingers[0].y, 20.0f);
    EXPECT_EQ(fingers[1].phase, Finger_phase::move);
    EXPECT_FLOAT_EQ(fingers[1].dx, 20.0f);
    EXPECT_EQ(fingers[2].phase, Finger_phase::up);
    EXPECT_EQ(fingers[0].id, fingers[2].id);
}

TEST(Mouse_as_finger, other_buttons_keys_and_hover_do_nothing)
{
    Context_window window{make_configuration()};
    push_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_RIGHT, 1.0f, 1.0f);
    push_button(SDL_EVENT_MOUSE_BUTTON_UP, SDL_BUTTON_RIGHT, 1.0f, 1.0f);
    push_key(SDL_EVENT_KEY_DOWN, SDLK_ESCAPE);
    push_key(SDL_EVENT_KEY_UP, SDLK_ESCAPE);
    SDL_Event enter{};
    enter.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    push(enter);
    EXPECT_TRUE(poll_fingers(window).empty());
}

TEST(Mouse_as_finger, keys_work_while_text_is_entered)
{
    Context_window window{make_configuration()};
    push_key(SDL_EVENT_KEY_DOWN, SDLK_A);
    EXPECT_TRUE(poll_fingers(window).empty());

    window.start_text_input();
    push_key(SDL_EVENT_KEY_UP, SDLK_A); // went down before
    push_key(SDL_EVENT_KEY_DOWN, SDLK_RETURN);
    window.poll_events();
    ASSERT_EQ(window.get_input_events().size(), 1u);
    EXPECT_TRUE(window.get_input_events()[0].u.key_event.pressed);

    window.stop_text_input();
    push_key(SDL_EVENT_KEY_UP, SDLK_RETURN); // so that no key stays down
    push_key(SDL_EVENT_KEY_DOWN, SDLK_RETURN);
    window.poll_events();
    ASSERT_EQ(window.get_input_events().size(), 1u);
    EXPECT_FALSE(window.get_input_events()[0].u.key_event.pressed);
}

TEST(Mouse_as_finger, wheel_is_two_fingers_around_the_pointer)
{
    Context_window window{make_configuration()};
    push_wheel(1.0f, 100.0f, 50.0f);
    const std::vector<Finger_event> fingers = poll_fingers(window);
    ASSERT_EQ(fingers.size(), 4u);
    EXPECT_EQ(fingers[0].phase, Finger_phase::down);
    EXPECT_EQ(fingers[1].phase, Finger_phase::down);
    EXPECT_EQ(fingers[2].phase, Finger_phase::move);
    EXPECT_EQ(fingers[3].phase, Finger_phase::move);
    EXPECT_NE(fingers[0].id, fingers[1].id);
    EXPECT_FLOAT_EQ(0.5f * (fingers[0].x + fingers[1].x), 100.0f);
    EXPECT_FLOAT_EQ(0.5f * (fingers[2].x + fingers[3].x), 100.0f);
    EXPECT_FLOAT_EQ((fingers[3].x - fingers[2].x) / (fingers[1].x - fingers[0].x), 1.1f);

    push_wheel(-1.0f, 100.0f, 50.0f); // the same fingers go on
    const std::vector<Finger_event> back = poll_fingers(window);
    ASSERT_GE(back.size(), 2u);
    EXPECT_EQ(back[0].phase, Finger_phase::move);
}

TEST(Mouse_as_finger, motion_and_a_press_lift_the_fingers_of_the_wheel)
{
    Context_window window{make_configuration()};
    push_wheel(1.0f, 100.0f, 50.0f);
    push_motion(101.0f, 50.0f);
    push_wheel(1.0f, 101.0f, 50.0f);
    push_button(SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_BUTTON_LEFT, 101.0f, 50.0f);
    push_wheel(1.0f, 101.0f, 50.0f); // not while the button is down
    const std::vector<Finger_event> fingers = poll_fingers(window);
    ASSERT_EQ(fingers.size(), 13u);
    EXPECT_EQ(fingers[4].phase,  Finger_phase::up);
    EXPECT_EQ(fingers[5].phase,  Finger_phase::up);
    EXPECT_EQ(fingers[10].phase, Finger_phase::up);
    EXPECT_EQ(fingers[11].phase, Finger_phase::up);
    EXPECT_EQ(fingers[12].phase, Finger_phase::down);
}

TEST(Mouse_as_finger, long_turn_puts_the_fingers_down_again)
{
    Context_window window{make_configuration()};
    push_wheel(20.0f, 100.0f, 50.0f);
    push_wheel(20.0f, 100.0f, 50.0f);
    const std::vector<Finger_event> fingers = poll_fingers(window);
    ASSERT_EQ(fingers.size(), 10u);
    EXPECT_EQ(fingers[4].phase, Finger_phase::up);
    EXPECT_EQ(fingers[6].phase, Finger_phase::down);
    EXPECT_FLOAT_EQ(fingers[7].x - fingers[6].x, fingers[1].x - fingers[0].x);
}

TEST(Mouse_as_finger, wheel_at_rest_lifts_its_fingers)
{
    Context_window window{make_configuration()};
    push_wheel(1.0f, 100.0f, 50.0f, SDL_GetTicksNS());
    std::vector<Finger_event> fingers;
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::minutes{5};
    while ((fingers.size() < 6) && (std::chrono::steady_clock::now() < deadline)) {
        const std::vector<Finger_event> more = poll_fingers(window);
        fingers.insert(fingers.end(), more.begin(), more.end());
    }
    ASSERT_EQ(fingers.size(), 6u);
    EXPECT_EQ(fingers[3].phase, Finger_phase::move);
    EXPECT_EQ(fingers[4].phase, Finger_phase::up);
    EXPECT_EQ(fingers[5].phase, Finger_phase::up);
}

TEST(Mouse_as_finger, close_and_touch_screen_work_beside_it)
{
    Context_window window{make_configuration()};
    SDL_Event touch{};
    touch.type             = SDL_EVENT_FINGER_DOWN;
    touch.tfinger.touchID  = 7;
    touch.tfinger.fingerID = 1;
    push(touch);
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    push(close);
    window.poll_events();
    ASSERT_EQ(window.get_input_events().size(), 2u);
    EXPECT_EQ(window.get_input_events()[0].type, Input_event_type::finger_event);
    EXPECT_EQ(window.get_input_events()[1].type, Input_event_type::window_close_event);
}

}
