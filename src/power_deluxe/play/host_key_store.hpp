#pragma once

#include "erhe_net/shared_key.hpp"

#include <filesystem>
#include <optional>

namespace power_deluxe {

// Keeps the key of each invited game that this user hosts, so that its invitations are good again when the game goes on.
// One file for each recording, by its name; the oldest ones are removed.
class Host_key_store
{
public:
    static constexpr std::size_t max_key_count = 16;

    explicit Host_key_store(const std::filesystem::path& directory);

    void save(const std::filesystem::path& recording_path, const erhe::net::Shared_key& key);

    [[nodiscard]] auto find(const std::filesystem::path& recording_path) const -> std::optional<erhe::net::Shared_key>;

private:
    [[nodiscard]] auto get_path(const std::filesystem::path& recording_path) const -> std::filesystem::path;
    void remove_old_ones() const;

    std::filesystem::path m_directory;
};

} // namespace power_deluxe
