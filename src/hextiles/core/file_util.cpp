#include "file_util.hpp"

#include "core_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace hextiles {

auto read_file(const char* const path) -> std::vector<unsigned char>
{
    if (path == nullptr) {
        log_file->error("read_file(): path = nullptr");
        return {};
    }

    FILE* const file = std::fopen(path, "rb");
    if (file == nullptr) {
        log_file->error("Failed to open '{}'", path);
        return {};
    }

    std::fseek(file, 0L, SEEK_END);
    const long file_length = std::ftell(file);
    std::rewind(file);
    std::vector<unsigned char> data(file_length);
    const auto read_count = std::fread(data.data(), 1, file_length, file);
    if (read_count != file_length) {
        log_file->warn("Failed to read all {} bytes of '{}', only read {} bytes", file_length, path, read_count);
    }
    std::fclose(file);
    return data;
}

auto read_file_string(const std::filesystem::path& path) -> std::string
{
    std::optional<std::string> text = erhe::file::read("hextiles", path);
    if (!text.has_value()) {
        log_file->error("Failed to read '{}'", erhe::file::to_string(path));
        return {};
    }
    return std::move(text.value());
}

auto write_file(
    const char* const    path,
    const unsigned char* buffer,
    const size_t         length
) -> bool
{
    if (path == nullptr) {
        log_file->error("write_file(): path = nullptr");
        return false;
    }

    FILE* const file = std::fopen(path, "wb");
    if (file == nullptr) {
        log_file->error("Failed to open '{}' for writing", path);
        return false;
    }
    const size_t res = std::fwrite(buffer, 1, length, file);
    std::fclose(file);
    if (res != length) {
        log_file->error("Failed to write '{}'", path);
        return false;
    }
    return true;
}

auto write_file(
    const char* const  path,
    const std::string& text
) -> bool
{
    if (path == nullptr) {
        log_file->error("write_file(): path = nullptr");
        return false;
    }

    FILE* const file = std::fopen(path, "wb");
    if (file == nullptr) {
        log_file->error("Failed to open '{}' for writing", path);
        return false;
    }
    const size_t res = std::fwrite(text.data(), 1, text.size(), file);
    std::fclose(file);
    if (res != text.size()) {
        log_file->error("Failed to write '{}'", path);
        return false;
    }
    return true;
}

auto get_string(
    const std::vector<unsigned char>& data,
    const size_t                      offset,
    const size_t                      length
) -> std::string
{
    std::string result(length, 0);
    for (size_t pos = 0U; pos < length; pos++) {
        result[pos] = static_cast<char>(data[offset + pos]);
    }
    return result;
}

auto make_file_url(const std::filesystem::path& path) -> std::string
{
    const std::u8string text = path.generic_u8string(); // "/a/b", "C:/a/b" or "//server/a"
    std::string         url  = text.starts_with(u8"//") ? "file:" : (text.starts_with(u8'/') ? "file://" : "file:///");
    for (const char8_t c : text) {
        const bool is_plain =
            ((c >= u8'a') && (c <= u8'z')) || ((c >= u8'A') && (c <= u8'Z')) || ((c >= u8'0') && (c <= u8'9')) ||
            (std::u8string_view{u8"/:-_.~"}.find(c) != std::u8string_view::npos);
        if (is_plain) {
            url.push_back(static_cast<char>(c));
        } else {
            fmt::format_to(std::back_inserter(url), "%{:02X}", static_cast<unsigned int>(c));
        }
    }
    return url;
}

}
