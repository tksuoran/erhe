#include "icon_cache.hpp"

#include "core_log.hpp"
#include "icon_levels.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <system_error>
#include <utility>

namespace power_deluxe {

namespace {

// Bump it with any change of the file, of the order of the layers or of how the icons are drawn
constexpr uint64_t                        c_format_version = 1;
constexpr std::string_view                c_pixel_format   = "srgb rgba8, alpha premultiplied in linear light, zstd";
constexpr const char*                     c_extension      = ".hexicons";
constexpr std::array<uint8_t, 8>          c_magic{'H', 'E', 'X', 'I', 'C', 'O', 'N', '1'};
constexpr std::size_t                     c_hash_size      = erhe::hash::Content_hash::byte_count;
constexpr std::size_t                     c_header_size    = c_magic.size() + (2 * c_hash_size); // the magic, the key, the hash of the content

using Header = std::array<uint8_t, c_header_size>;

[[nodiscard]] auto make_header(const erhe::hash::Content_hash& key, const std::span<const uint8_t> content) -> Header
{
    const erhe::hash::Content_hash content_hash = erhe::hash::Xxh3_128_hasher::hash(std::as_bytes(content));
    Header                         header{};
    Header::iterator               end = std::copy(c_magic.begin(), c_magic.end(), header.begin());
    end = std::copy(key.bytes.begin(), key.bytes.end(), end);
    std::copy(content_hash.bytes.begin(), content_hash.bytes.end(), end);
    return header;
}

}

auto make_icon_cache_key(const std::span<const erhe::hash::Content_hash> source_hashes, const std::string_view renderer_version) -> erhe::hash::Content_hash
{
    erhe::hash::Xxh3_128_hasher hasher;
    hasher.update_u64_le(c_format_version);
    for (const std::string_view text : {c_pixel_format, renderer_version}) {
        hasher.update_u64_le(text.size());
        hasher.update(std::as_bytes(std::span<const char>{text}));
    }
    hasher.update_u64_le(static_cast<uint64_t>(icon_level_count));
    for (int level = 0; level < icon_level_count; ++level) {
        hasher.update_u64_le(static_cast<uint64_t>(get_icon_level_size(level).x));
        hasher.update_u64_le(static_cast<uint64_t>(get_icon_level_size(level).y));
    }
    hasher.update_u64_le(source_hashes.size());
    for (const erhe::hash::Content_hash& hash : source_hashes) {
        hasher.update(std::as_bytes(std::span<const uint8_t>{hash.bytes}));
    }
    return hasher.finish();
}

Icon_cache::Icon_cache(std::filesystem::path directory)
    : m_directory{std::move(directory)}
{
}

auto Icon_cache::get_path(const erhe::hash::Content_hash& key) const -> std::filesystem::path
{
    return m_directory / (key.to_hex() + c_extension);
}

auto Icon_cache::load(const erhe::hash::Content_hash& key) const -> std::optional<std::vector<uint8_t>>
{
    const std::filesystem::path path = get_path(key);
    std::error_code             error;
    if (!std::filesystem::is_regular_file(path, error)) {
        return std::nullopt;
    }
    const std::uintmax_t file_size = std::filesystem::file_size(path, error);
    std::ifstream        file{path, std::ios::binary};
    Header               header{};
    if (error || !file.is_open() || (file_size < c_header_size) || !file.read(reinterpret_cast<char*>(header.data()), c_header_size)) {
        log_file->info("The icons in {} are not whole and are drawn again", erhe::file::to_string(path));
        return std::nullopt;
    }
    std::vector<uint8_t> content(static_cast<std::size_t>(file_size) - c_header_size);
    if (!file.read(reinterpret_cast<char*>(content.data()), static_cast<std::streamsize>(content.size())) || (header != make_header(key, content))) {
        log_file->info("The icons in {} are damaged and are drawn again", erhe::file::to_string(path));
        return std::nullopt;
    }
    return content;
}

void Icon_cache::store(const erhe::hash::Content_hash& key, const std::span<const uint8_t> content) const
{
    std::error_code error;
    std::filesystem::create_directories(m_directory, error);
    if (error) {
        log_file->warn("The icons are not kept, {} cannot be made: {}", erhe::file::to_string(m_directory), error.message());
        return;
    }
    const std::filesystem::path path   = get_path(key);
    const Header                header = make_header(key, content);
    const bool                  is_written = erhe::file::write_file_via_temp(
        path,
        [&header, content](std::FILE* const file) -> bool {
            return
                (std::fwrite(header .data(), 1, header .size(), file) == header .size()) &&
                (std::fwrite(content.data(), 1, content.size(), file) == content.size());
        }
    );
    if (!is_written) {
        return; // the reason is logged
    }
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(m_directory, error)) {
        if ((entry.path().extension() == c_extension) && (entry.path().filename() != path.filename())) {
            std::filesystem::remove(entry.path(), error); // another process may have done it
        }
    }
}

} // namespace power_deluxe
