// Device input (doc/erhe/window.md "Device input"): SDL events pushed the way a mouse or keyboard
// produces them, read back from a headless window.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace {

using erhe::window::Context_window;
using erhe::window::Device_input;
using erhe::window::Input_event;
using erhe::window::Input_event_type;

[[nodiscard]] auto make_configuration(const Device_input device_input) -> erhe::window::Window_configuration
{
    erhe::window::Window_configuration configuration{};
    configuration.mode         = erhe::window::Window_mode::headless;
    configuration.device_input = device_input;
    return configuration;
}

void push_device_events()
{
    for (const uint32_t type : {
        SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_WHEEL,
        SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP, SDL_EVENT_WINDOW_MOUSE_ENTER, SDL_EVENT_WINDOW_FOCUS_GAINED
    }) {
        SDL_Event event{};
        event.type = type;
        ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
    }
}

[[nodiscard]] auto count(const std::vector<Input_event>& events, const Input_event_type type) -> std::ptrdiff_t
{
    return std::count_if(events.begin(), events.end(), [type](const Input_event& event) { return event.type == type; });
}

TEST(Device_input, accepted_by_default)
{
    Context_window window{make_configuration(Device_input::accept)};
    push_device_events();
    window.poll_events();
    const std::vector<Input_event>& events = window.get_input_events();
    EXPECT_EQ(count(events, Input_event_type::mouse_move_event),   1);
    EXPECT_EQ(count(events, Input_event_type::mouse_button_event), 2);
    EXPECT_EQ(count(events, Input_event_type::mouse_wheel_event),  1);
    EXPECT_EQ(count(events, Input_event_type::key_event),          2);
    EXPECT_EQ(count(events, Input_event_type::cursor_enter_event), 1);
    EXPECT_EQ(count(events, Input_event_type::window_focus_event), 1);
}

TEST(Device_input, ignored_from_the_start)
{
    Context_window window{make_configuration(Device_input::ignore)};
    push_device_events();
    window.poll_events();
    EXPECT_TRUE(window.get_input_events().empty());
}

TEST(Device_input, injected_and_close_events_pass_while_ignored)
{
    Context_window window{make_configuration(Device_input::ignore)};
    Input_event injected{};
    injected.type = Input_event_type::mouse_move_event;
    window.inject_input_event(injected);
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    ASSERT_TRUE(SDL_PushEvent(&close)) << SDL_GetError();
    window.poll_events();
    const std::vector<Input_event>& events = window.get_input_events();
    EXPECT_EQ(count(events, Input_event_type::mouse_move_event),   1);
    EXPECT_EQ(count(events, Input_event_type::window_close_event), 1);
}

TEST(Close_event, says_whether_the_window_or_the_program_is_to_end)
{
    Context_window window{make_configuration(Device_input::accept)};
    for (const auto& [sdl_type, source] : {
        std::pair{SDL_EVENT_WINDOW_CLOSE_REQUESTED, erhe::window::Close_source::window},
        std::pair{SDL_EVENT_QUIT,                   erhe::window::Close_source::quit}
    }) {
        SDL_Event close{};
        close.type = sdl_type;
        ASSERT_TRUE(SDL_PushEvent(&close)) << SDL_GetError();
        window.poll_events();
        const std::vector<Input_event>& events = window.get_input_events();
        ASSERT_EQ(count(events, Input_event_type::window_close_event), 1);
        for (const Input_event& event : events) {
            if (event.type == Input_event_type::window_close_event) {
                EXPECT_EQ(event.u.window_close_event.source, source);
            }
        }
    }
}

TEST(Device_input, switch_leaves_no_hover_behind_and_accepts_again)
{
    Context_window window{make_configuration(Device_input::accept)};
    push_device_events();
    window.poll_events();

    window.set_device_input(Device_input::ignore);
    push_device_events();
    window.poll_events();
    const std::vector<Input_event>& ignored = window.get_input_events();
    ASSERT_EQ(ignored.size(), 2u);
    EXPECT_EQ(ignored[0].type, Input_event_type::cursor_enter_event);
    EXPECT_FALSE(ignored[0].u.cursor_enter_event.entered);
    EXPECT_EQ(ignored[1].type, Input_event_type::window_focus_event);
    EXPECT_FALSE(ignored[1].u.window_focus_event.focused);

    window.set_device_input(Device_input::accept);
    push_device_events();
    window.poll_events();
    EXPECT_EQ(count(window.get_input_events(), Input_event_type::mouse_move_event), 1);
}

}
