#pragma once

#include "audio_output.hpp"

#include "erhe_window/window_configuration.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bfxr {

class Run_options
{
public:
    erhe::window::Window_mode    window_mode{erhe::window::Window_mode::windowed};
    int                          frame_count{0}; // exit after this many frames; 0 runs until closed
    std::string                  screenshot_path; // headless only: PNG of the last frame. The paths are as given on the command line, in UTF-8
    std::string                  script_path;     // JSON steps to play (doc/bfxr.md "Script")
    std::vector<std::string>     open_paths;
    std::optional<std::uint32_t> random_seed;     // the clock gives one without it
    Sound_device                 sound_device{Sound_device::standard};
    float                        scale{0.0f}; // of the user interface; 0 is that of the display
};

// Returns the exit code of the program
[[nodiscard]] auto run_bfxr(const Run_options& options) -> int;

} // namespace bfxr
