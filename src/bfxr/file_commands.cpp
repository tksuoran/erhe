#include "file_commands.hpp"
#include "bfxr_log.hpp"
#include "collection.hpp"

#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_file/file.hpp"

#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <system_error>
#include <utility>

namespace bfxr {

namespace {

constexpr const char* c_wrong_extension = "Only .bfxr and .bcol files are supported";

[[nodiscard]] auto get_file_name(const std::string& path) -> std::string
{
    return erhe::file::to_string(erhe::file::from_string(path).filename());
}

[[nodiscard]] auto exists(const std::string& path) -> bool
{
    std::error_code error;
    return std::filesystem::exists(erhe::file::from_string(path), error);
}

}

File_commands::File_commands(Collection_model& model)
    : m_model{model}
{
}

auto File_commands::open_path(const std::string& path) -> bool
{
    const std::string file_name     = get_file_name(path);
    const bool        is_collection = has_extension(file_name, ".bcol");
    if (!is_collection && !has_extension(file_name, ".bfxr")) {
        return refuse(path, c_wrong_extension);
    }
    if (!exists(path)) {
        return refuse(path, "There is no such file");
    }
    const std::optional<std::string> text = erhe::file::read("bfxr data", erhe::file::from_string(path));
    if (!text.has_value()) {
        return refuse(path, "The file is empty or can not be read");
    }
    std::string error;
    if (!m_model.open_data(file_name, text.value(), error)) {
        return refuse(path, fmt::format("The file does not hold a {} ({})", is_collection ? "collection" : "sound", error));
    }
    const std::string left_out = is_collection ? m_model.get_left_out_synth() : std::string{};
    m_status = left_out.empty()
        ? fmt::format("Opened {}", file_name)
        : fmt::format("Opened {}. Its {} sounds are not shown: {}. Save Collection keeps them", file_name, left_out, erhe::bfxr::make_left_out_message(left_out));
    log_files->info("{}", m_status);
    return true;
}

auto File_commands::save_path(const std::string& path) -> bool
{
    if (has_extension(path, ".bcol")) {
        return write(path, m_model.save_collection());
    }
    if (!has_extension(path, ".bfxr")) {
        return refuse(path, c_wrong_extension);
    }
    const std::optional<std::string> text = m_model.save_sound();
    return text.has_value() ? write(path, text.value()) : refuse(path, "No sound is selected");
}

void File_commands::save_chosen_path(const std::string& path, const std::string_view extension, const std::string_view text)
{
    if (has_extension(path, extension)) {
        static_cast<void>(write(path, text));
        return;
    }
    // The dialog has asked about the path without the extension, not about this one
    const std::string extended_path = fmt::format("{}{}", path, extension);
    if (exists(extended_path)) {
        static_cast<void>(refuse(extended_path, "Not saved, since there is such a file. Choose its full name to replace it"));
        return;
    }
    static_cast<void>(write(extended_path, text));
}

// register_drop_handlers()
void File_commands::open_dropped(const std::vector<std::filesystem::path>& paths)
{
    if (paths.size() == 1) {
        static_cast<void>(open_path(erhe::file::to_string(paths.front())));
        return;
    }
    std::size_t opened_count = 0;
    std::string first_refusal;
    for (const std::filesystem::path& dropped_path : paths) {
        const std::string path      = erhe::file::to_string(dropped_path);
        const bool        is_opened = has_extension(path, ".bcol") ? refuse(path, "Drop a collection alone") : open_path(path);
        if (is_opened) {
            ++opened_count;
        } else if (first_refusal.empty()) {
            first_refusal = m_status;
        }
    }
    m_status = first_refusal.empty()
        ? fmt::format("Opened {} files", opened_count)
        : fmt::format("Opened {} of {} files. {}", opened_count, paths.size(), first_refusal);
}

auto File_commands::get_status() const -> const std::string&
{
    return m_status;
}

void File_commands::set_status(std::string status)
{
    m_status = std::move(status);
}

auto File_commands::write(const std::string& path, const std::string_view text) -> bool
{
    if (!erhe::file::write_file_via_temp(erhe::file::from_string(path), text)) {
        return refuse(path, "The file can not be written");
    }
    m_status = fmt::format("Saved {}", get_file_name(path));
    log_files->info("Saved {}", path);
    return true;
}

auto File_commands::refuse(const std::string& path, const std::string& reason) -> bool
{
    m_status = fmt::format("{}: {}", get_file_name(path), reason);
    log_files->warn("{}: {}", path, reason);
    return false;
}

} // namespace bfxr
