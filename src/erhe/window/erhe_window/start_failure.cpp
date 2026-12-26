#include "erhe_window/start_failure.hpp"
#include "erhe_window/window_configuration.hpp"
#include "erhe_window/window_log.hpp"

#include <fmt/format.h>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL.h>
#endif

#include <filesystem>
#include <system_error>

namespace erhe::window {

void show_start_failure(const std::string& title, const std::string& reason)
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    const std::string text = fmt::format("The program cannot start.\n\n{}", reason);
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), text.c_str(), nullptr) && log_window) { // no log yet at the start
        log_window->error("SDL_ShowSimpleMessageBox() failed: {}", SDL_GetError());
    }
#else
    static_cast<void>(title);
    static_cast<void>(reason);
#endif
}

void show_start_failure(const Window_configuration& configuration, const std::string& reason, const Start_failure_advice advice)
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    // Nobody would close the box of a headless or scripted run.
    if ((configuration.mode == Window_mode::headless) || (configuration.device_input == Device_input::ignore)) {
        return;
    }
#   if defined(ERHE_OS_ANDROID)
    const char* const need = (advice == Start_failure_advice::graphics_driver)
        ? "It needs a device with Vulkan 1.1 or newer. A newer version of Android on the device can help.\n\n"
        : "";
    show_start_failure(configuration.title, fmt::format("{}Reason:\n{}", need, reason)); // the user can not reach the log
#   else
#   if defined(ERHE_GRAPHICS_API_VULKAN)
    const char* const need = (advice == Start_failure_advice::graphics_driver)
        ? "It needs a graphics card and a driver with Vulkan 1.1 or newer. A new driver from the maker of the graphics card often helps.\n\n"
        : "";
#   else
    static_cast<void>(advice);
    const char* const need = "";
#   endif
    std::error_code     error;
    const std::u8string path = std::filesystem::absolute("logs/log.txt", error).u8string();
    const std::string   log{path.begin(), path.end()};
    show_start_failure(configuration.title, fmt::format("{}Reason:\n{}\n\nMore is in the log:\n{}", need, reason, log));
#   endif
#else
    static_cast<void>(configuration);
    static_cast<void>(reason);
    static_cast<void>(advice);
#endif
}

} // namespace erhe::window
