#pragma once

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_graphics/zstd_codec.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace editor {

// Reads the zstd frame that is the payload of an item into 'out', which becomes the 'byte_count' bytes that the meta of
// the item states. A block of a frame has at least 4 bytes and gives at most 128 KiB: more is refused before it is allocated.
[[nodiscard]] inline auto read_zstd_payload(
    const erhe::asset_store::Asset_store& store,
    const erhe::asset_store::Item_info&   info,
    const std::uint64_t                   byte_count,
    std::vector<std::uint8_t>&            out
) -> bool
{
    constexpr std::uint64_t c_max_expansion = 32768;
    if ((byte_count / c_max_expansion) > info.payload_size) {
        return false;
    }
    std::vector<std::uint8_t> payload(static_cast<std::size_t>(info.payload_size));
    if (!store.read_payload(info.key, 0, std::as_writable_bytes(std::span<std::uint8_t>{payload}))) {
        return false;
    }
    out.resize(static_cast<std::size_t>(byte_count));
    return erhe::graphics::zstd_decompress(payload, out);
}

} // namespace editor
