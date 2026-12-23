#pragma once

#include <span>
#include <string_view>

// Data is generated per program by cmake/third_party_licenses.cmake (doc/cmake_conventions.md).
namespace erhe::licenses {

enum class Entry_kind : unsigned int {
    library = 0,
    asset   = 1
};

// Every string_view but license_text is null terminated
class Entry
{
public:
    Entry_kind       kind;
    std::string_view name;
    std::string_view spdx;
    std::string_view purpose;
    std::string_view url;
    std::string_view copyright_line;
    std::string_view license_text; // UTF-8
};

// Libraries first, then assets, each sorted by name
[[nodiscard]] auto get_entries() -> std::span<const Entry>;

} // namespace erhe::licenses
