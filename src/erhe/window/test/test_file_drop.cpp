// File drop (doc/erhe/window.md "File drop"): SDL drop events pushed the way SDL sends them for a
// drop, dispatched from a headless window to an event handler.
#include "erhe_window/window.hpp"

#include <SDL3/SDL.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <initializer_list>
#include <memory>
#include <vector>

namespace {

using erhe::window::Context_window;
using erhe::window::Device_input;
using erhe::window::File_drop_event;
using erhe::window::Input_event;
using erhe::window::Input_event_type;
using Paths = std::vector<std::filesystem::path>;

class Drop_recorder : public erhe::window::Input_event_handler
{
public:
    void poll(Context_window& window)
    {
        window.poll_events();
        for (Input_event& event : window.get_input_events()) {
            static_cast<void>(dispatch_input_event(event));
        }
    }

    auto on_file_drop_event(const Input_event& event) -> bool override
    {
        drops.push_back(event.file_drop_event->paths);
        return true;
    }

    std::vector<Paths> drops;
};

[[nodiscard]] auto make_configuration(const Device_input device_input) -> erhe::window::Window_configuration
{
    erhe::window::Window_configuration configuration{};
    configuration.mode         = erhe::window::Window_mode::headless;
    configuration.device_input = device_input;
    return configuration;
}

void push(const SDL_EventType type, const char* const data = nullptr)
{
    SDL_Event event{};
    event.type      = type;
    event.drop.data = data;
    ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
}

void push_drop(const std::initializer_list<const char*> utf8_paths)
{
    push(SDL_EVENT_DROP_BEGIN);
    push(SDL_EVENT_DROP_POSITION);
    for (const char* const utf8_path : utf8_paths) {
        push(SDL_EVENT_DROP_FILE, utf8_path);
    }
    push(SDL_EVENT_DROP_COMPLETE);
}

TEST(File_drop, one_event_for_each_drop)
{
    Context_window window{make_configuration(Device_input::accept)};
    Drop_recorder  recorder;
    push_drop({"/a/Pickup.bfxr", "/a/J\xc3\xa4nis hyppy.bfxr"});
    push_drop({"/b/all.bcol"});
    recorder.poll(window);
    ASSERT_EQ(recorder.drops.size(), 2u);
    EXPECT_EQ(recorder.drops[0], (Paths{"/a/Pickup.bfxr", std::filesystem::path{u8"/a/J\u00e4nis hyppy.bfxr"}}));
    EXPECT_EQ(recorder.drops[1], Paths{"/b/all.bcol"});
}

TEST(File_drop, drop_that_spans_polls)
{
    Context_window window{make_configuration(Device_input::accept)};
    Drop_recorder  recorder;
    push(SDL_EVENT_DROP_BEGIN);
    push(SDL_EVENT_DROP_FILE, "/a/1.bfxr");
    recorder.poll(window);
    EXPECT_TRUE(recorder.drops.empty());
    push(SDL_EVENT_DROP_FILE, "/a/2.bfxr");
    push(SDL_EVENT_DROP_COMPLETE);
    recorder.poll(window);
    ASSERT_EQ(recorder.drops.size(), 1u);
    EXPECT_EQ(recorder.drops[0], (Paths{"/a/1.bfxr", "/a/2.bfxr"}));
}

TEST(File_drop, no_event_without_files)
{
    Context_window window{make_configuration(Device_input::accept)};
    Drop_recorder  recorder;
    push_drop({});
    push(SDL_EVENT_DROP_BEGIN);
    push(SDL_EVENT_DROP_TEXT, "text");
    push(SDL_EVENT_DROP_COMPLETE);
    recorder.poll(window);
    EXPECT_TRUE(recorder.drops.empty());
}

TEST(File_drop, ignored_from_the_user_and_passed_when_injected)
{
    Context_window window{make_configuration(Device_input::ignore)};
    Drop_recorder  recorder;
    push_drop({"/a/1.bfxr"});
    Input_event injected{};
    injected.type            = Input_event_type::file_drop_event;
    injected.file_drop_event = std::make_shared<const File_drop_event>(File_drop_event{.paths = {"/a/2.bfxr"}});
    window.inject_input_event(injected);
    recorder.poll(window);
    ASSERT_EQ(recorder.drops.size(), 1u);
    EXPECT_EQ(recorder.drops[0], Paths{"/a/2.bfxr"});
}

}
