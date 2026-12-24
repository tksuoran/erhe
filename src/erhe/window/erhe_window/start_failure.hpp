#pragma once

#include <string>

namespace erhe::window {

class Window_configuration;

// Before the program ends: shows the reason in a message box when a person started it (doc/erhe/window.md "Start failures"). Main thread.
void show_start_failure(const Window_configuration& configuration, const std::string& reason);

} // namespace erhe::window
