#pragma once

#include "erhe_window/window_configuration.hpp"

#include <string>

namespace hextiles {

class Run_options
{
public:
    erhe::window::Window_mode window_mode{erhe::window::Window_mode::windowed};
    int                       frame_count{0};    // exit after this many frames; 0 runs until closed
    std::string               screenshot_path{}; // headless only: PNG of the last frame
};

void run_hextiles(const Run_options& options);

}
