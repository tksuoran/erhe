#pragma once

#include <span>
#include <string_view>

namespace erhe::bfxr {

class Embedded_file
{
public:
    std::string_view name; // relative to src/erhe/bfxr/data, as in "definitions/Bfxr.json" and "../LICENSE"
    std::string_view data;
};

// In the order of their names. src/erhe/bfxr/generate_embedded_data.py writes the implementation at build time.
[[nodiscard]] auto get_embedded_files() -> std::span<const Embedded_file>;

} // namespace erhe::bfxr
