// An application in the background (doc/erhe/window.md "Background"): the events of Android, pushed
// the way SDL sends them, to a headless window.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

namespace {

using erhe::window::Application_place;
using erhe::window::Context_window;
using erhe::window::Finger_phase;
using erhe::window::Input_event;
using erhe::window::Input_event_type;

[[nodiscard]] auto make_configuration() -> erhe::window::Window_configuration
{
    erhe::window::Window_configuration configuration{};
    configuration.mode        = erhe::window::Window_mode::headless;
    configuration.touch_input = erhe::window::Touch_input::fingers;
    configuration.size        = glm::ivec2{1000, 500};
    return configuration;
}

void push_finger(const SDL_EventType type)
{
    SDL_Event event{};
    event.type             = type;
    event.tfinger.touchID  = 7;
    event.tfinger.fingerID = 1;
    event.tfinger.x        = 0.5f;
    event.tfinger.y        = 0.5f;
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

[[nodiscard]] auto get_phases(Context_window& window) -> std::vector<Finger_phase>
{
    std::vector<Finger_phase> phases;
    window.poll_events();
    for (const Input_event& event : window.get_input_events()) {
        if (event.type == Input_event_type::finger_event) {
            phases.push_back(event.u.finger_event.phase);
        }
    }
    return phases;
}

TEST(Background, pause_is_known_before_the_events_are_polled)
{
    Context_window window{make_configuration()};
    EXPECT_FALSE(window.is_paused());
    window.inject_application_place(Application_place::background);
    EXPECT_TRUE (window.is_paused());
    EXPECT_FALSE(window.consume_swapchain_dirty());
    window.poll_events();
    EXPECT_TRUE(window.is_paused());
}

TEST(Background, return_needs_a_new_surface_once)
{
    Context_window window{make_configuration()};
    window.inject_application_place(Application_place::background);
    window.inject_application_place(Application_place::foreground);
    window.poll_events();
    EXPECT_FALSE(window.is_paused());
    EXPECT_TRUE (window.consume_swapchain_dirty());
    EXPECT_FALSE(window.consume_swapchain_dirty());
}

TEST(Background, fingers_that_are_down_are_canceled)
{
    Context_window window{make_configuration()};
    push_finger(SDL_EVENT_FINGER_DOWN);
    EXPECT_EQ(get_phases(window), std::vector{Finger_phase::down});
    window.inject_application_place(Application_place::background);
    EXPECT_EQ(get_phases(window), std::vector{Finger_phase::cancel});
    window.inject_application_place(Application_place::foreground);
    push_finger(SDL_EVENT_FINGER_MOTION); // of the finger that is gone
    push_finger(SDL_EVENT_FINGER_UP);
    push_finger(SDL_EVENT_FINGER_DOWN);
    EXPECT_EQ(get_phases(window), std::vector{Finger_phase::down});
}

TEST(Background, loss_of_the_focus_cancels_fingers)
{
    Context_window window{make_configuration()};
    push_finger(SDL_EVENT_FINGER_DOWN);
    EXPECT_EQ(get_phases(window), std::vector{Finger_phase::down});
    SDL_Event event{};
    event.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
    EXPECT_EQ(get_phases(window), std::vector{Finger_phase::cancel});
}

TEST(Background, second_down_of_a_finger_cancels_the_first)
{
    Context_window window{make_configuration()};
    push_finger(SDL_EVENT_FINGER_DOWN);
    push_finger(SDL_EVENT_FINGER_DOWN);
    push_finger(SDL_EVENT_FINGER_UP);
    EXPECT_EQ(get_phases(window), (std::vector{Finger_phase::down, Finger_phase::cancel, Finger_phase::down, Finger_phase::up}));
}

TEST(Background, a_window_that_is_gone_gets_no_event)
{
    {
        Context_window window{make_configuration()};
    }
    Context_window window{make_configuration()};
    window.inject_application_place(Application_place::background);
    EXPECT_TRUE(window.is_paused());
}

}
