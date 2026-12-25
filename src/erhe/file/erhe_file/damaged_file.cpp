#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/file_log.hpp"
#include "erhe_file/program_directories.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <optional>
#include <system_error>

namespace erhe::file {

namespace {

class Notices
{
public:
    std::mutex              mutex;
    std::deque<std::string> texts;
};

[[nodiscard]] auto get_notices() -> Notices&
{
    static Notices s_notices;
    return s_notices;
}

// "<name>.damaged", with a number when that holds another content; empty when no copy could be made
[[nodiscard]] auto copy_damaged_file(const std::filesystem::path& path) -> std::filesystem::path
{
    const std::optional<std::string> content = read("damaged file", path);
    if (!content.has_value()) {
        return {};
    }
    for (int i = 1; ; ++i) {
        std::filesystem::path copy_path = path;
        copy_path += (i == 1) ? std::string{".damaged"} : fmt::format(".damaged.{}", i);
        std::error_code error_code;
        if (std::filesystem::exists(copy_path, error_code)) {
            if (read("damaged file", copy_path) == content) {
                return copy_path; // of an earlier start
            }
            continue;
        }
        if (error_code || !write_file_via_temp(copy_path, content.value())) {
            return {};
        }
        const std::filesystem::file_status status = std::filesystem::status(path, error_code);
        if (!error_code) {
            std::filesystem::permissions(copy_path, status.permissions(), error_code);
        }
        return copy_path;
    }
}

} // anonymous namespace

auto report_damaged_file(const std::filesystem::path& path, const std::string_view problem, const Damaged_file_copy copy) -> bool
{
    const std::filesystem::path read_path = get_configuration_path(path);
    std::string                 text      = fmt::format("{} is damaged: {}", to_string(read_path), problem);
    std::error_code             equivalent_error;
    bool                        is_kept   = false;
    if ((copy == Damaged_file_copy::make) && std::filesystem::equivalent(path, read_path, equivalent_error)) {
        std::error_code             error_code;
        const bool                  is_empty  = (std::filesystem::file_size(path, error_code) == 0) && !error_code;
        const std::filesystem::path copy_path = is_empty ? std::filesystem::path{} : copy_damaged_file(path);
        is_kept = is_empty || !copy_path.empty();
        if (!copy_path.empty()) {
            text += fmt::format(". Its content is kept in {}", to_string(copy_path));
        } else if (!is_empty) {
            text += ". A copy of it could not be made";
        }
    }
    if (log_file) log_file->error("{}", text);
    add_file_notice(text);
    return is_kept;
}

void report_newer_file(const std::filesystem::path& path)
{
    const std::string text = fmt::format(
        "{} is of a newer version of this program: what this one does not know has its defaults, and the file is not changed", to_string(get_configuration_path(path))
    );
    if (log_file) log_file->warn("{}", text);
    add_file_notice(text);
}

void add_file_notice(const std::string_view text)
{
    Notices& notices = get_notices();
    const std::lock_guard<std::mutex> lock{notices.mutex};
    if (std::find(notices.texts.begin(), notices.texts.end(), text) == notices.texts.end()) {
        notices.texts.emplace_back(text);
    }
}

auto get_file_notice(std::string& out_text) -> bool
{
    Notices& notices = get_notices();
    const std::lock_guard<std::mutex> lock{notices.mutex};
    if (notices.texts.empty()) {
        return false;
    }
    out_text = notices.texts.front();
    return true;
}

void dismiss_file_notice()
{
    Notices& notices = get_notices();
    const std::lock_guard<std::mutex> lock{notices.mutex};
    if (!notices.texts.empty()) {
        notices.texts.pop_front();
    }
}

} // namespace erhe::file
