#pragma once

#include <string>

namespace erhe::window {

class Window_configuration;

// Before the program ends: shows the reason in a message box when a person started it (doc/erhe/window.md "Start failures"). Main thread.
void show_start_failure(const Window_configuration& configuration, const std::string& reason);

// The same without a window configuration, for a failure before the window and the log: the caller knows that a person started the program.
void show_start_failure(const std::string& title, const std::string& reason);

} // namespace erhe::window
