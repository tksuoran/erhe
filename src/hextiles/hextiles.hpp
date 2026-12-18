#pragma once

#include "game/sound_player.hpp"

#include "erhe_window/window_configuration.hpp"

#include <string>

namespace hextiles {

class Run_options
{
public:
    erhe::window::Window_mode window_mode{erhe::window::Window_mode::windowed};
    int                       frame_count{0};    // exit after this many frames; 0 runs until closed
    std::string               screenshot_path{}; // headless only: PNG of the last frame
    std::string               script_path    {}; // JSON steps to play (doc/hextiles.md "Script")
    Sound_device              sound_device{Sound_device::standard};
};

// Returns the exit code of the program
[[nodiscard]] auto run_hextiles(const Run_options& options) -> int;

}
