#include "hextiles.hpp"

#include "erhe_codegen/config_persistence.hpp"

#include <cxxopts.hpp>

#include <cstdio>
#include <cstdlib>
#include <exception>

auto main(int argc, char** argv) -> int
{
    hextiles::Run_options run_options;
    try {
        cxxopts::Options options{"hextiles", "erhe HexTiles"};
        options.add_options()
            ("headless",   "Run without a window and without a display; no configuration file is written")
            ("frames",     "Exit after this many frames (0: run until closed)", cxxopts::value<int>()->default_value("0"))
            ("screenshot", "With --headless and --frames: write the last frame to this PNG file", cxxopts::value<std::string>()->default_value(""))
            ("script",     "Play the steps of this JSON file and exit; the exit code is 0 when all succeed (doc/hextiles.md)", cxxopts::value<std::string>()->default_value(""))
            ("h,help",     "Print usage");
        const cxxopts::ParseResult result = options.parse(argc, argv);
        if (result.count("help") != 0) {
            std::printf("%s\n", options.help().c_str());
            return EXIT_SUCCESS;
        }
        if (result.count("headless") != 0) {
            run_options.window_mode = erhe::window::Window_mode::headless;
            erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
        }
        run_options.frame_count     = result["frames"].as<int>();
        run_options.screenshot_path = result["screenshot"].as<std::string>();
        run_options.script_path     = result["script"].as<std::string>();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return EXIT_FAILURE;
    }

    return hextiles::run_hextiles(run_options);
}
