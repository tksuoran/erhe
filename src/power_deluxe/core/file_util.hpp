#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace power_deluxe {

auto read_file_string(const std::filesystem::path& path) -> std::string;
auto get_string      (const std::vector<unsigned char>& data, std::size_t offset, std::size_t length) -> std::string;

}
