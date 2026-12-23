#include "file_commands.hpp"
#include "bfxr_log.hpp"
#include "collection.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <filesystem>
#include <optional>
#include <utility>

namespace bfxr {

namespace {

[[nodiscard]] auto get_file_name(const std::string& path) -> std::string
{
    return erhe::file::to_string(erhe::file::from_string(path).filename());
}

}

File_commands::File_commands(Collection_model& model)
    : m_model{model}
{
}

auto File_commands::open_path(const std::string& path) -> bool
{
    const std::optional<std::string> text = erhe::file::read("bfxr data", erhe::file::from_string(path));
    if (!text.has_value()) {
        return refuse(path, "The file is empty or can not be read");
    }
    std::string error;
    if (!m_model.open_data(get_file_name(path), text.value(), error)) {
        return refuse(path, error);
    }
    m_status = fmt::format("Opened {}", get_file_name(path));
    log_files->info("Opened {}", path);
    return true;
}

auto File_commands::save_path(const std::string& path) -> bool
{
    std::optional<std::string> text;
    if (path.ends_with(".bfxr")) {
        text = m_model.save_sound();
        if (!text.has_value()) {
            return refuse(path, "No sound is selected");
        }
    } else if (path.ends_with(".bcol")) {
        text = m_model.save_collection();
    } else {
        return refuse(path, "Only .bfxr and .bcol files are supported");
    }
    if (!erhe::file::write_file_via_temp(erhe::file::from_string(path), text.value())) {
        return refuse(path, "The file can not be written");
    }
    m_status = fmt::format("Saved {}", get_file_name(path));
    log_files->info("Saved {}", path);
    return true;
}

auto File_commands::get_status() const -> const std::string&
{
    return m_status;
}

void File_commands::set_status(std::string status)
{
    m_status = std::move(status);
}

auto File_commands::refuse(const std::string& path, const std::string& reason) -> bool
{
    m_status = fmt::format("{}: {}", get_file_name(path), reason);
    log_files->warn("{}: {}", path, reason);
    return false;
}

} // namespace bfxr
