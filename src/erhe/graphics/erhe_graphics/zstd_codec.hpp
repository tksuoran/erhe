#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace erhe::graphics {

// One Zstandard frame (doc/erhe/graphics.md "Zstandard"). Any thread.

// Empty on failure (logged). level: 1 (fast) to 19 (small).
[[nodiscard]] auto zstd_compress(std::span<const std::uint8_t> data, int level) -> std::vector<std::uint8_t>;

// False (logged) unless the frame inflates to exactly out.size() bytes.
[[nodiscard]] auto zstd_decompress(std::span<const std::uint8_t> frame, std::span<std::uint8_t> out) -> bool;

} // namespace erhe::graphics
