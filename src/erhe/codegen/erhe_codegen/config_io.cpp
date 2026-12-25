#include "erhe_codegen/config_io.hpp"

#include "erhe_file/damaged_file.hpp"

#include <filesystem>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <system_error>

namespace erhe::codegen {

namespace {

class Newer_files
{
public:
    std::mutex                         mutex;
    std::set<std::string, std::less<>> paths;
};

[[nodiscard]] auto get_newer_files() -> Newer_files&
{
    static Newer_files newer_files;
    return newer_files;
}

[[nodiscard]] auto is_newer_file(const std::string_view file_path) -> bool
{
    Newer_files&                      newer_files = get_newer_files();
    const std::lock_guard<std::mutex> lock{newer_files.mutex};
    return newer_files.paths.contains(file_path);
}

} // anonymous namespace

void set_config_file_version(const std::string_view file_path, const Config_file_version version)
{
    if (version == Config_file_version::newer) {
        erhe::file::report_newer_file(file_path);
    }
    Newer_files&                      newer_files = get_newer_files();
    const std::lock_guard<std::mutex> lock{newer_files.mutex};
    if (version == Config_file_version::newer) {
        newer_files.paths.emplace(file_path);
    } else if (const auto i = newer_files.paths.find(file_path); i != newer_files.paths.end()) {
        newer_files.paths.erase(i);
    }
}

auto read_config_text(const std::string_view file_path, bool& out_needs_save) -> std::optional<std::string>
{
    const std::filesystem::path path = erhe::file::get_configuration_path(file_path);
    std::optional<std::string>  text = erhe::file::read("load_config", path);
    std::error_code             error_code;
    if (!text.has_value() && std::filesystem::exists(path, error_code)) {
        const bool is_empty = (std::filesystem::file_size(path, error_code) == 0) && !error_code;
        out_needs_save = report_damaged_config(file_path, is_empty ? "it is empty, the defaults are used" : "it cannot be read, the defaults are used");
    }
    return text;
}

auto report_damaged_config(const std::string_view file_path, const std::string_view problem) -> bool
{
    const bool is_written = (get_config_persistence() == Config_persistence::read_write);
    return erhe::file::report_damaged_file(file_path, problem, is_written ? erhe::file::Damaged_file_copy::make : erhe::file::Damaged_file_copy::none);
}

auto save_config_text(const std::string_view file_path, const std::string_view text) -> bool
{
    if ((get_config_persistence() == Config_persistence::read_only) || is_newer_file(file_path)) {
        return false;
    }
    std::string error;
    if (!erhe::file::write_file_via_temp(file_path, text, &error)) {
        erhe::file::add_file_notice(error);
        return false;
    }
    return true;
}

} // namespace erhe::codegen
