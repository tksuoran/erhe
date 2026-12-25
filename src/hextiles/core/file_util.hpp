#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace hextiles {

auto read_file_string(const std::filesystem::path& path) -> std::string;
auto get_string      (const std::vector<unsigned char>& data, std::size_t offset, std::size_t length) -> std::string;

// An absolute path as a file: address for a browser
[[nodiscard]] auto make_file_url(const std::filesystem::path& path) -> std::string;

}
