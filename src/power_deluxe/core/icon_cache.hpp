#pragma once

#include "erhe_hash/content_hash.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace power_deluxe {

// Everything that the drawn icons depend on: the files in their order, a zero hash where there is none, and the program that draws
[[nodiscard]] auto make_icon_cache_key(std::span<const erhe::hash::Content_hash> source_hashes, std::string_view renderer_version) -> erhe::hash::Content_hash;

// One file with the drawn icons, <key>.hexicons (doc/power_deluxe.md "Icons of the map")
class Icon_cache
{
public:
    explicit Icon_cache(std::filesystem::path directory);

    [[nodiscard]] auto get_path(const erhe::hash::Content_hash& key) const -> std::filesystem::path;

    // Empty without a whole file of this key
    [[nodiscard]] auto load(const erhe::hash::Content_hash& key) const -> std::optional<std::vector<uint8_t>>;

    // Removes the files of other keys; a failure is logged and nothing else
    void store(const erhe::hash::Content_hash& key, std::span<const uint8_t> content) const;

private:
    std::filesystem::path m_directory;
};

} // namespace power_deluxe
