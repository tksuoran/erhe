#include "erhe_graphics/zstd_codec.hpp"
#include "erhe_graphics/graphics_log.hpp"

#include <zstd/zstd.h>

#include <cstddef>
#include <memory>

namespace erhe::graphics {

auto zstd_compress(const std::span<const std::uint8_t> data, const int level) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> frame(ZSTD_compressBound(data.size()));
    const std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> context{ZSTD_createCCtx(), &ZSTD_freeCCtx};
    if (!context) {
        log_texture->warn("zstd: no compression context");
        return {};
    }
    static_cast<void>(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, level));
    static_cast<void>(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_checksumFlag, 1));
    const std::size_t result = ZSTD_compress2(context.get(), frame.data(), frame.size(), data.data(), data.size());
    if (ZSTD_isError(result)) {
        log_texture->warn("zstd: compressing {} bytes failed: {}", data.size(), ZSTD_getErrorName(result));
        return {};
    }
    frame.resize(result);
    return frame;
}

auto zstd_decompress(const std::span<const std::uint8_t> frame, const std::span<std::uint8_t> out) -> bool
{
    const std::size_t result = ZSTD_decompress(out.data(), out.size(), frame.data(), frame.size());
    if (ZSTD_isError(result) || (result != out.size())) {
        log_texture->warn("zstd: inflating {} bytes to {} failed: {}", frame.size(), out.size(), ZSTD_isError(result) ? ZSTD_getErrorName(result) : "size mismatch");
        return false;
    }
    return true;
}

} // namespace erhe::graphics
