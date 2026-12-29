#pragma once

#include "net/protocol.hpp"
#include "play/player_control.hpp"
#include "game/sound_player.hpp"
#include "frame_demand.hpp"

#include "erhe_window/window_configuration.hpp"

#include <optional>
#include <string>

namespace power_deluxe {

enum class Turn_dialog : unsigned int {
    off,
    on // "Your turn" is confirmed before the recap and the reports
};

class Run_options
{
public:
    erhe::window::Window_mode window_mode{erhe::window::Window_mode::windowed};
#if defined(ERHE_OS_ANDROID)
    erhe::window::Touch_input touch_input{erhe::window::Touch_input::fingers};
    Messaging                 messaging  {Messaging::off};
    Turn_dialog               turn_dialog{Turn_dialog::on};
    Player_naming             player_naming{Player_naming::by_color};
#else
    erhe::window::Touch_input touch_input{erhe::window::Touch_input::mouse};
    Messaging                 messaging  {Messaging::on};
    Turn_dialog               turn_dialog{Turn_dialog::off};
    Player_naming             player_naming{Player_naming::chosen};
#endif
    std::optional<erhe::window::Emulated_screen> tablet{}; // whose size and scale the window has
    int                       frame_count{0};    // exit after this many frames; 0 runs until closed
    std::string               screenshot_path{}; // headless only: PNG of the last frame. The paths are as given on the command line, in UTF-8
    std::string               continue_path  {}; // a recording of a game that goes on
    int                       port           {0}; // of that game; 0 is the one of the last hosted game
    std::string               script_path    {}; // JSON steps to play (doc/power_deluxe.md "Script")
    Sound_device              sound_device{Sound_device::standard};
    Drawing                   drawing{Drawing::always};
};

// Returns the exit code of the program
[[nodiscard]] auto run_power_deluxe(const Run_options& options) -> int;

}
