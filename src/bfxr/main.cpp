#include "bfxr.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_file/file.hpp"
#include "erhe_version/version.hpp"

#include <cxxopts.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

[[nodiscard]] auto get_sound_device(const std::string& name, const erhe::window::Window_mode window_mode) -> bfxr::Sound_device
{
    using bfxr::Sound_device;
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
[[nodiscard]] auto make_absolute(const std::string& path) -> std::filesystem::path
{
    return path.empty() ? std::filesystem::path{} : std::filesystem::absolute(path);
}

}

auto main(int argc, char** argv) -> int
{
    bfxr::Run_options run_options;
    try {
        cxxopts::Options options{"bfxr", "Bfxr: make sound effects for your games"};
        options.add_options()
            ("headless",   "Run without a window and without a display; no configuration file is written")
            ("frames",     "Exit after this many frames (0: run until closed)", cxxopts::value<int>()->default_value("0"))
            ("screenshot", "With --headless and --frames: write the last frame to this PNG file", cxxopts::value<std::string>()->default_value(""))
            ("script",     "Play the steps of this JSON file and exit; the exit code is 0 when all succeed (doc/bfxr.md)", cxxopts::value<std::string>()->default_value(""))
            ("sound",      "Sound: standard, none, silent (played in real time and not heard) or missing (as on a computer without a sound device); standard is none with --headless", cxxopts::value<std::string>()->default_value("standard"))
            ("seed",       "The same seed and actions give the same sounds (default: another seed at each start)", cxxopts::value<std::uint32_t>())
            ("open",       "Open this .bfxr or .bcol file; can be given more than once", cxxopts::value<std::string>())
            ("scale",      "Scale of the user interface (0: that of the display)", cxxopts::value<float>()->default_value("0"))
            ("version",    "Print the version")
            ("h,help",     "Print usage");
        const cxxopts::ParseResult result = options.parse(argc, argv);
        if (result.count("help") != 0) {
            std::printf("%s\n", options.help().c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("version") != 0) {
            std::printf("%s\n", erhe::version::get_version_line("bfxr").c_str());
            return EXIT_SUCCESS;
        }
        if (!result.unmatched().empty()) {
            throw std::runtime_error{"there is no use for " + result.unmatched().front()};
        }
        if (result.count("headless") != 0) {
            run_options.window_mode = erhe::window::Window_mode::headless;
            erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
        }
        run_options.frame_count     = result["frames"].as<int>();
        run_options.screenshot_path = erhe::file::to_string(make_absolute(result["screenshot"].as<std::string>()));
        run_options.script_path     = make_absolute(result["script"].as<std::string>()).string();
        run_options.sound_device    = get_sound_device(result["sound"].as<std::string>(), run_options.window_mode);
        run_options.scale           = result["scale"].as<float>();
        if ((run_options.scale != 0.0f) && !((run_options.scale >= 0.5f) && (run_options.scale <= 4.0f))) {
            throw std::runtime_error{"--scale is 0.5 to 4, or 0"};
        }
        if (result.count("seed") != 0) {
            run_options.random_seed = result["seed"].as<std::uint32_t>();
        }
        for (const cxxopts::KeyValue& argument : result.arguments()) { // not a vector value, which cxxopts splits at commas
            if (argument.key() == "open") {
                run_options.open_paths.push_back(erhe::file::to_string(make_absolute(argument.value())));
            }
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return EXIT_FAILURE;
    }

    return bfxr::run_bfxr(run_options);
}
