#include "agent_log.hpp"
#include "agent_server.hpp"
#include "agent_settings.hpp"
#include "bot_process.hpp"
#include "core_log.hpp"
#include "line_reader.hpp"
#include "session_log.hpp"
#include "tiles.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_log/log.hpp"
#include "erhe_version/version.hpp"

#include <spdlog/spdlog.h>

#include <cxxopts.hpp>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#   include <fcntl.h>
#   include <io.h>
#else
#   include <fcntl.h>
#   include <unistd.h>
#endif

namespace {

// Standard output is the protocol and nothing else: the descriptor is kept for it, and what the process or a library prints to
// standard output goes to the null device
class Protocol_output
{
public:
    Protocol_output()
    {
#if defined(_WIN32)
        m_descriptor = _dup(1);
        const int null_descriptor = _open("NUL", _O_WRONLY | _O_BINARY);
        if (null_descriptor >= 0) {
            _dup2(null_descriptor, 1);
            _close(null_descriptor);
        }
#else
        std::signal(SIGPIPE, SIG_IGN); // a client that has gone is an error of write()
        m_descriptor = dup(1);
        const int null_descriptor = open("/dev/null", O_WRONLY);
        if (null_descriptor >= 0) {
            dup2(null_descriptor, 1);
            close(null_descriptor);
        }
#endif
    }

    [[nodiscard]] auto write_line(const std::string& line) const -> bool
    {
        std::string text = line;
        text += '\n';
        std::size_t done = 0;
        while (done < text.size()) {
#if defined(_WIN32)
            const int count = _write(m_descriptor, text.data() + done, static_cast<unsigned int>(text.size() - done));
#else
            const long long count = write(m_descriptor, text.data() + done, text.size() - done);
#endif
            if (count < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return false;
            }
            done += static_cast<std::size_t>(count);
        }
        return true;
    }

    [[nodiscard]] auto is_valid() const -> bool { return m_descriptor >= 0; }

private:
    int m_descriptor{-1};
};

void set_environment(const char* const name, const std::string& value)
{
#if defined(_WIN32)
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 0); // a log file that the user named stays
#endif
}

void initialize_logging(const std::string& name, const erhe::file::Enter_result directories)
{
    const std::filesystem::path log_path = hextiles::make_log_path(name);
    std::error_code             error;
    std::filesystem::create_directories(log_path.parent_path(), error);
    set_environment("ERHE_LOG_FILE", log_path.string());
    erhe::log::initialize_log_sinks();
    const std::optional<std::string> config = erhe::file::read("logging config", erhe::file::get_configuration_path("config/hextiles/logging.json"));
    if (config.has_value()) {
        erhe::log::load_log_configuration(config.value());
    }
    erhe::file::initialize_logging();
    if (directories == erhe::file::Enter_result::entered) {
        erhe::file::log_program_directories(erhe::version::get_version_line("hextiles_agent"));
    }
    hextiles::initialize_core_logging();
    hextiles::initialize_agent_logging();
}

} // namespace

auto main(int argc, char** argv) -> int
{
    const Protocol_output output;
    cxxopts::Options      options{"hextiles_agent", "One seat of a Hextiles network game for an AI agent, as an MCP server on standard input and output (doc/hextiles.md \"Agent program\")"};
    options.add_options()
        ("address",     "Address of the host", cxxopts::value<std::string>()->default_value("127.0.0.1"))
        ("port",        "Port of the host", cxxopts::value<int>())
        ("name",        "Player name", cxxopts::value<std::string>())
        ("state",       "Directory of the rejoin ticket (default state/hextiles/agents/<name>/)", cxxopts::value<std::string>())
        ("give-up-after", "Seconds without any answer of the host after which no more tries are made", cxxopts::value<int>()->default_value("600"))
        ("bot",         "Play as a bot with this seed, without MCP", cxxopts::value<uint64_t>())
        ("definitions", "Directory of the unit and terrain types (default: those of hextiles)", cxxopts::value<std::string>())
        ("h,help",      "Print usage");
    hextiles::Agent_settings settings;
    std::string                          definitions_text; // paths, as given
    std::string                          state_text;
    std::optional<uint64_t>              bot_seed;
    try {
        const cxxopts::ParseResult arguments = options.parse(argc, argv);
        if (arguments.count("help") != 0) {
            std::cerr << options.help() << '\n';
            return EXIT_SUCCESS;
        }
        if ((arguments.count("port") == 0) || (arguments.count("name") == 0)) {
            std::cerr << "--port and --name are needed\n" << options.help() << '\n';
            return EXIT_FAILURE;
        }
        settings.address = arguments["address"].as<std::string>();
        settings.port    = arguments["port"].as<int>();
        settings.name    = arguments["name"].as<std::string>();
        if (arguments.count("state") != 0) {
            state_text = arguments["state"].as<std::string>();
        }
        settings.host_silence_limit = std::chrono::seconds{arguments["give-up-after"].as<int>()};
        if (arguments.count("bot") != 0) {
            bot_seed = arguments["bot"].as<uint64_t>();
        }
        if (arguments.count("definitions") != 0) {
            definitions_text = arguments["definitions"].as<std::string>();
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n' << options.help() << '\n';
        return EXIT_FAILURE;
    }
    if (!output.is_valid()) {
        std::cerr << "There is no standard output\n";
        return EXIT_FAILURE;
    }
    if ((settings.port < 1) || (settings.port > 65535)) {
        std::cerr << "The port is 1 to 65535\n";
        return EXIT_FAILURE;
    }
    if (settings.host_silence_limit < std::chrono::seconds{1}) {
        std::cerr << "--give-up-after is at least 1\n";
        return EXIT_FAILURE;
    }

    // Without a resource root the agent plays with --definitions and writes below its working directory
    const erhe::file::Enter_result directories = erhe::file::enter_program_directories("hextiles");
    const bool is_playable = (directories == erhe::file::Enter_result::no_resource_root) && !definitions_text.empty();
    if ((directories != erhe::file::Enter_result::entered) && !is_playable) {
        return EXIT_FAILURE;
    }
    using erhe::file::Command_line_path_use;
    settings.state_directory = state_text.empty()
        ? hextiles::make_default_state_directory(settings.name)
        : erhe::file::get_command_line_path(state_text, Command_line_path_use::output);
    std::optional<std::filesystem::path> definitions;
    if (!definitions_text.empty()) {
        definitions = erhe::file::get_command_line_path(definitions_text, Command_line_path_use::input);
    }
    initialize_logging(settings.name, directories);
    if (!hextiles::initialize_sessions()) {
        hextiles::log_agent->error("The network can not be used");
        return EXIT_FAILURE;
    }
    hextiles::log_agent->set_level(spdlog::level::info);
    const std::filesystem::path definitions_directory = erhe::file::get_configuration_path(definitions.value_or("res/hextiles"));
    if (!std::filesystem::is_directory(definitions_directory)) {
        const std::string text = "There is no directory " + erhe::file::to_string(definitions_directory) + "; use --definitions";
        hextiles::log_agent->error("{}", text);
        std::cerr << text << '\n';
        return EXIT_FAILURE;
    }

    try {
        const std::shared_ptr<const hextiles::Tiles> tiles = std::make_shared<const hextiles::Tiles>(definitions.value_or("res/hextiles")); // for the hosts that have the same
        if (bot_seed.has_value()) {
            hextiles::Bot_process bot{tiles, settings, bot_seed.value()};
            bot.start();
            while (!bot.is_finished()) {
                bot.poll(10);
            }
            bot.close();
            return bot.get_error().empty() ? EXIT_SUCCESS : EXIT_FAILURE;
        }

        hextiles::Agent_server server{tiles, settings, [&output](const std::string& line) -> bool { return output.write_line(line); }};
        hextiles::Line_reader  reader{0};
        server.start();
        reader.start();
        std::vector<hextiles::Input_line> lines;
        while (!server.is_output_broken() && !reader.is_at_end()) {
            lines.clear();
            reader.take_lines(lines, std::chrono::milliseconds{10});
            for (const hextiles::Input_line& line : lines) {
                if (line.is_too_long) {
                    server.on_too_long_line();
                } else {
                    server.on_line(line.text);
                }
            }
            server.update();
        }
        server.close();
        hextiles::log_agent->info("The input has ended");
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        hextiles::log_agent->error("{}", e.what());
        return EXIT_FAILURE;
    }
}
