#pragma once

#include <string>

namespace erhe::window {

class Window_configuration;

// What the box says besides the reason
enum class Start_failure_advice : unsigned int {
    none            = 0,
    graphics_driver = 1 // what the build needs, and that a new driver often helps
};

// Before the program ends: shows the reason in a message box when a person started it (doc/erhe/window.md "Start failures"). The thread of main(), on Android too.
void show_start_failure(const Window_configuration& configuration, const std::string& reason, Start_failure_advice advice);

// The same without a window configuration, for a failure before the window and the log: the caller knows that a person started the program.
void show_start_failure(const std::string& title, const std::string& reason);

} // namespace erhe::window
