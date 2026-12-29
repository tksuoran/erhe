#include "host_key_store.hpp"

#include "invitation.hpp"
#include "session_log.hpp"

#include "erhe_file/file.hpp"

#include <algorithm>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace power_deluxe {

namespace {

constexpr const char* c_extension = ".key";

}

Host_key_store::Host_key_store(const std::filesystem::path& directory)
    : m_directory{directory}
{
}

void Host_key_store::save(const std::filesystem::path& recording_path, const erhe::net::Shared_key& key)
{
    // Closed to others before the first key is in it; does not restrict access on Windows (doc/power_deluxe.md)
    std::error_code error;
    std::filesystem::create_directories(m_directory, error);
    if (!error) {
        std::filesystem::permissions(m_directory, std::filesystem::perms::owner_all, error);
    }
    if (error || !erhe::file::write_private_file(get_path(recording_path), make_key_text(key))) {
        log_session->warn("The key of the game could not be stored, so its invitations are not good when it goes on");
        return;
    }
    remove_old_ones();
}

auto Host_key_store::find(const std::filesystem::path& recording_path) const -> std::optional<erhe::net::Shared_key>
{
    const std::filesystem::path path = get_path(recording_path);
    std::error_code             error;
    if (!std::filesystem::exists(path, error)) {
        return std::nullopt;
    }
    const std::optional<std::string> text = erhe::file::read("key of a game", path);
    return text.has_value() ? parse_key_text(text.value()) : std::nullopt;
}

auto Host_key_store::get_path(const std::filesystem::path& recording_path) const -> std::filesystem::path
{
    std::filesystem::path name = recording_path.filename();
    name += c_extension;
    return m_directory / name;
}

void Host_key_store::remove_old_ones() const
{
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> files;
    std::error_code                     error;
    std::filesystem::directory_iterator entry{m_directory, error};
    for (; !error && (entry != std::filesystem::directory_iterator{}); entry.increment(error)) {
        std::error_code                       time_error;
        const std::filesystem::file_time_type time = entry->last_write_time(time_error);
        if (!time_error && (entry->path().extension() == c_extension)) {
            files.emplace_back(time, entry->path());
        }
    }
    std::sort(files.begin(), files.end(), [](const auto& lhs, const auto& rhs) -> bool { return lhs.first > rhs.first; });
    for (std::size_t i = max_key_count; i < files.size(); ++i) {
        std::filesystem::remove(files[i].second, error);
    }
}

} // namespace power_deluxe
