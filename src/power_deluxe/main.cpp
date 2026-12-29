#include "power_deluxe.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_log/log.hpp"
#include "erhe_utility/env.hpp"
#include "erhe_version/version.hpp"

#include <cxxopts.hpp>
#include <glm/glm.hpp>

#if defined(ERHE_OS_ANDROID)
#   include <SDL3/SDL_main.h> // main() becomes SDL_main(), which the Java part of SDL calls
#endif

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <stdexcept>
#include <string>

namespace {

[[nodiscard]] auto get_sound_device(const std::string& name, const erhe::window::Window_mode window_mode) -> power_deluxe::Sound_device
{
    using power_deluxe::Sound_device;
    if (name == "standard") {
        return (window_mode == erhe::window::Window_mode::headless) ? Sound_device::none : Sound_device::standard;
    }
    if (name == "none") {
        return Sound_device::none;
    }
    if (name == "silent") {
        return Sound_device::silent;
    }
    if (name == "missing") {
        return Sound_device::missing;
    }
    throw std::runtime_error{"--sound has no value " + name};
}

// "1280x800@1.5": the size in dp and the pixels for each dp
[[nodiscard]] auto parse_tablet(const std::string& text) -> erhe::window::Emulated_screen
{
    int   width {0};
    int   height{0};
    float scale {0.0f};
    char  rest  {0};
    const bool is_complete = std::sscanf(text.c_str(), "%5dx%5d@%f%c", &width, &height, &scale, &rest) == 3;
    if (!is_complete || (width < 100) || (height < 100) || !(scale >= 0.5f) || !(scale <= 8.0f)) {
        throw std::runtime_error{"--tablet is <width>x<height>@<scale>, for example 1280x800@1.5, with 100 dp or more and a scale of 0.5 to 8"};
    }
    const glm::ivec2 size{glm::round(scale * glm::vec2{width, height})};
    if ((size.x > 16384) || (size.y > 16384)) {
        throw std::runtime_error{"--tablet has more than 16384 pixels in one direction"};
    }
    return erhe::window::Emulated_screen{.size_in_pixels = size, .scale_factor = scale};
}

}

auto main(int argc, char** argv) -> int
{
    power_deluxe::Run_options run_options;
    try {
        cxxopts::Options options{"power_deluxe", "erhe Power Deluxe"};
        options.add_options()
            ("headless",   "Run without a window and without a display; no configuration file is written")
            ("frames",     "Exit after this many frames (0: run until closed)", cxxopts::value<int>()->default_value("0"))
            ("screenshot", "With --headless and --frames: write the last frame to this PNG file", cxxopts::value<std::string>()->default_value(""))
            ("continue",   "Open the lobby of a recorded game without a winner, in which it goes on; with --headless it starts when all players are there (doc/power_deluxe.md)", cxxopts::value<std::string>()->default_value(""))
            ("port",       "With --continue: the port of the lobby (0: the one of the last hosted game)", cxxopts::value<int>()->default_value("0"))
            ("script",     "Play the steps of this JSON file and exit; the exit code is 0 when all succeed (doc/power_deluxe.md)", cxxopts::value<std::string>()->default_value(""))
            ("sound",      "Sound: standard, none, silent (mixed and not played) or missing (as on a computer without a sound device); standard is none with --headless", cxxopts::value<std::string>()->default_value("standard"))
            ("touch",      "Use the touch interface; the mouse is a finger with its left button and two with its wheel, and keys work in text fields only")
            ("tablet",     "Make the window as large as the screen of a tablet, <width>x<height>@<scale>: the size in dp and the pixels for each dp, for example 1280x800@1.5", cxxopts::value<std::string>())
            ("no-messages", "No messages between the players, as on Android")
            ("turn-dialog", "Touch interface: confirm \"Your turn\" before the recap and the reports, as on Android")
            ("player-colors", "Players have the names of their colors and nobody types one, as on Android")
            ("draw-on-demand", "Draw a frame only when something changes, as on Android")
            ("vulkan-disable", "Set the environment variable ERHE_VULKAN_DISABLE to this, where the program gets no environment (Android)", cxxopts::value<std::string>())
            ("version",    "Print the version")
            ("h,help",     "Print usage");
        const cxxopts::ParseResult result = options.parse(argc, argv);
        if (result.count("help") != 0) {
            std::printf("%s\n", options.help().c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("version") != 0) {
            std::printf("%s\n", erhe::version::get_version_line("power_deluxe").c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("headless") != 0) {
            run_options.window_mode = erhe::window::Window_mode::headless;
            erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
        }
        if (result.count("touch") != 0) {
            run_options.touch_input = erhe::window::Touch_input::mouse_as_finger;
        }
        if ((result.count("vulkan-disable") != 0) && !erhe::utility::set_env("ERHE_VULKAN_DISABLE", result["vulkan-disable"].as<std::string>().c_str())) {
            throw std::runtime_error{"--vulkan-disable could not be set"};
        }
        if (result.count("no-messages") != 0) {
            run_options.messaging = power_deluxe::Messaging::off;
        }
        if (result.count("turn-dialog") != 0) {
            run_options.turn_dialog = power_deluxe::Turn_dialog::on;
        }
        if (result.count("player-colors") != 0) {
            run_options.player_naming = power_deluxe::Player_naming::by_color;
        }
        if (result.count("tablet") != 0) {
            run_options.tablet = parse_tablet(result["tablet"].as<std::string>());
        }
        run_options.frame_count     = result["frames"].as<int>();
        run_options.screenshot_path = result["screenshot"].as<std::string>();
        run_options.continue_path   = result["continue"].as<std::string>();
        run_options.port            = result["port"].as<int>();
        if ((run_options.port < 0) || (run_options.port > 65535)) {
            throw std::runtime_error{"--port is 1 to 65535, or 0"};
        }
        run_options.script_path     = result["script"].as<std::string>();
        run_options.sound_device    = get_sound_device(result["sound"].as<std::string>(), run_options.window_mode);
#if defined(ERHE_OS_ANDROID)
        const bool draws_on_demand = run_options.script_path.empty() && (run_options.frame_count == 0);
#else
        const bool draws_on_demand = false;
#endif
        run_options.drawing = (draws_on_demand || (result.count("draw-on-demand") != 0)) ? power_deluxe::Drawing::on_demand : power_deluxe::Drawing::always;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return EXIT_FAILURE;
    }

    if (run_options.window_mode != erhe::window::Window_mode::headless) {
        erhe::log::release_own_console();
    }
    return power_deluxe::run_power_deluxe(run_options);
}
