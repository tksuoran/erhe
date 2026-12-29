#include "core_log.hpp"
#include "matchup_summary.hpp"
#include "matchups.hpp"
#include "tiles.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_log/log.hpp"

#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <cxxopts.hpp>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>

auto main(int argc, char** argv) -> int
{
    // make_logger() reads its configuration through erhe::file, which logs
    erhe::log::initialize_log_sinks();
    erhe::file::log_file = spdlog::stdout_color_mt("erhe.file.bootstrap");
    power_deluxe::initialize_core_logging();
    const std::shared_ptr<spdlog::logger> log_sim = erhe::log::make_logger("power_deluxe.sim");
    log_sim->set_level(spdlog::level::info); // its output is the purpose of the program

    try {
        cxxopts::Options options{"power_deluxe_sim", "Runs the rules of Power Deluxe without a window (doc/power_deluxe.md)"};
        options.add_options()
            ("matchups",    "Fight every unit type against every unit type and write the matrix and a summary")
            ("fights",      "Fights of each matchup", cxxopts::value<int>()->default_value("2000"))
            ("seed",        "Seed of the fights", cxxopts::value<uint64_t>()->default_value("1"))
            ("definitions", "Directory of the unit and terrain types", cxxopts::value<std::string>()->default_value("res/power_deluxe"))
            ("output",      "Directory for the results", cxxopts::value<std::string>()->default_value("logs/power_deluxe_balance"))
            ("h,help",      "Print usage");
        const cxxopts::ParseResult arguments = options.parse(argc, argv);
        if ((arguments.count("help") != 0) || (arguments.count("matchups") == 0)) {
            log_sim->info("{}", options.help());
            return (arguments.count("help") != 0) ? EXIT_SUCCESS : EXIT_FAILURE;
        }
        const int fight_count = arguments["fights"].as<int>();
        if (fight_count < 1) {
            log_sim->error("--fights must be at least 1");
            return EXIT_FAILURE;
        }
        const std::filesystem::path definitions = arguments["definitions"].as<std::string>();
        if (!std::filesystem::is_directory(definitions)) {
            log_sim->error("There is no directory {}", definitions.string());
            return EXIT_FAILURE;
        }
        const std::filesystem::path output = arguments["output"].as<std::string>();
        std::filesystem::create_directories(output);

        const power_deluxe::Tiles    tiles{definitions};
        const power_deluxe::Matchups matchups      = power_deluxe::run_matchups(tiles, fight_count, arguments["seed"].as<uint64_t>());
        const std::string        json_path     = (output / "matchups.json").string();
        const std::string        summary_path  = (output / "matchups.txt").string();
        const bool               is_json_ok    = erhe::file::write_file_via_temp(json_path, power_deluxe::make_matchups_json(tiles, matchups));
        const bool               is_summary_ok = erhe::file::write_file_via_temp(summary_path, power_deluxe::make_matchup_summary(tiles, matchups));
        if (!is_json_ok || !is_summary_ok) {
            log_sim->error("Cannot write the results to {}", output.string());
            return EXIT_FAILURE;
        }
        log_sim->info("{} matchups and {} of ranged attacks, {} fights each: {}, {}", matchups.matchups.size(), matchups.ranged_matchups.size(), fight_count, json_path, summary_path);
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        log_sim->error("{}", e.what());
        return EXIT_FAILURE;
    }
}
