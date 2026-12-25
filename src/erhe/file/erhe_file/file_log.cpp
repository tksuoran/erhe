#include "erhe_file/file_log.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_log/log.hpp"

#include <optional>
#include <string>

namespace erhe::file {

std::shared_ptr<spdlog::logger> log_file;

void initialize_logging()
{
    using namespace erhe::log;
    log_file = make_logger("erhe.file");
}

void initialize_logging(const std::string_view configuration_path, const Damaged_file_copy damaged_file_copy)
{
    const std::optional<std::string> contents = read("logging config", get_configuration_path(configuration_path));
    const bool is_ok = !contents.has_value() || erhe::log::load_log_configuration(contents.value());
    if (!contents.has_value() || !is_ok) {
        erhe::log::set_default_log_level(spdlog::level::info); // else the loggers it does not name would hide their warnings
    }
    initialize_logging();
    if (!is_ok) {
        report_damaged_file(configuration_path, "log levels in it cannot be read", damaged_file_copy);
    }
}

}
