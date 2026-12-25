#include "file_util.hpp"

#include "core_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace hextiles {

auto read_file_string(const std::filesystem::path& path) -> std::string
{
    std::optional<std::string> text = erhe::file::read("hextiles", path);
    if (!text.has_value()) {
        log_file->error("Failed to read '{}'", erhe::file::to_string(path));
        return {};
    }
    return std::move(text.value());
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
