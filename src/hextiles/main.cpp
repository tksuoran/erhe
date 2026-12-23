#include "hextiles.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_version/version.hpp"

#include <cxxopts.hpp>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace {

[[nodiscard]] auto get_sound_device(const std::string& name, const erhe::window::Window_mode window_mode) -> hextiles::Sound_device
{
    using hextiles::Sound_device;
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

// The program can change its working directory at the start
[[nodiscard]] auto make_absolute(const std::string& path) -> std::string
{
    return path.empty() ? path : std::filesystem::absolute(path).string();
}

}

auto main(int argc, char** argv) -> int
{
    hextiles::Run_options run_options;
    try {
        cxxopts::Options options{"hextiles", "erhe HexTiles"};
        options.add_options()
            ("headless",   "Run without a window and without a display; no configuration file is written")
            ("frames",     "Exit after this many frames (0: run until closed)", cxxopts::value<int>()->default_value("0"))
            ("screenshot", "With --headless and --frames: write the last frame to this PNG file", cxxopts::value<std::string>()->default_value(""))
            ("continue",   "Open the lobby of a recorded game without a winner, in which it goes on; with --headless it starts when all players are there (doc/hextiles.md)", cxxopts::value<std::string>()->default_value(""))
            ("port",       "With --continue: the port of the lobby (0: the one of the last hosted game)", cxxopts::value<int>()->default_value("0"))
            ("script",     "Play the steps of this JSON file and exit; the exit code is 0 when all succeed (doc/hextiles.md)", cxxopts::value<std::string>()->default_value(""))
            ("sound",      "Sound: standard, none, silent (mixed and not played) or missing (as on a computer without a sound device); standard is none with --headless", cxxopts::value<std::string>()->default_value("standard"))
            ("version",    "Print the version")
            ("h,help",     "Print usage");
        const cxxopts::ParseResult result = options.parse(argc, argv);
        if (result.count("help") != 0) {
            std::printf("%s\n", options.help().c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("version") != 0) {
            std::printf("%s\n", erhe::version::get_version_line("hextiles").c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("headless") != 0) {
            run_options.window_mode = erhe::window::Window_mode::headless;
            erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
        }
        run_options.frame_count     = result["frames"].as<int>();
        run_options.screenshot_path = make_absolute(result["screenshot"].as<std::string>());
        run_options.continue_path   = make_absolute(result["continue"].as<std::string>());
        run_options.port            = result["port"].as<int>();
        if ((run_options.port < 0) || (run_options.port > 65535)) {
            throw std::runtime_error{"--port is 1 to 65535, or 0"};
        }
        run_options.script_path     = make_absolute(result["script"].as<std::string>());
        run_options.sound_device    = get_sound_device(result["sound"].as<std::string>(), run_options.window_mode);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return EXIT_FAILURE;
    }

    return hextiles::run_hextiles(run_options);
}
