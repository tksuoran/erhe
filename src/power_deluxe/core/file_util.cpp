#include "file_util.hpp"

#include "core_log.hpp"

#include "erhe_file/file.hpp"

#include <optional>
#include <utility>

namespace power_deluxe {

auto read_file_string(const std::filesystem::path& path) -> std::string
{
    std::optional<std::string> text = erhe::file::read("power_deluxe", path);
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

}
