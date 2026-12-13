#pragma once

#include "erhe_dataformat/dataformat.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics {

class Block_compressor_impl;
class Device;
class Texture;

enum class Block_compression_effort : unsigned int {
    fast, // ASTC: single plane 4x4 only
    high  // ASTC: one or two partitions or dual plane, lowest error
};

enum class Block_compression_status : unsigned int {
    ready,
    unavailable,        // no GPU block encoder on this backend
    unsupported_format, // the encoder cannot write the target format
    invalid_source,     // no source, both sources, bad extent or layout
    failed              // the GPU encode failed; see error
};

[[nodiscard]] auto c_str(Block_compression_status status) -> const char*;

class Block_compressor_create_info
{
public:
    Device& device;
};

// Source: texture (one level of layer 0) or host pixels, never both.
class Block_compression_request
{
public:
    // 2D, sampled usage, UNORM / SNORM / float, not sRGB, on Vulkan the level in shader-read layout; extent from the level.
    // Contract (unchecked): compress() runs on the thread that recorded the writes, or one ordered
    // after it, once their command buffer is submitted, and nothing records to the texture meanwhile.
    const Texture*                texture      {nullptr};
    unsigned int                  texture_level{0};

    // RGBA8 codes, tightly packed rows; encoded unchanged, so sRGB data goes to an sRGB target this way.
    std::span<const std::uint8_t> pixels{};
    int                           width {0};
    int                           height{0};

    erhe::dataformat::Format      format{erhe::dataformat::Format::format_undefined};
    Block_compression_effort      effort{Block_compression_effort::high};
};

class Block_compression_result
{
public:
    Block_compression_status  status{Block_compression_status::failed};
    erhe::dataformat::Format  format{erhe::dataformat::Format::format_undefined}; // format the blocks are in
    int                       width {0};
    int                       height{0};
    std::vector<std::uint8_t> blocks; // tightly packed, row-major blocks
    std::string               error;
};

// GPU block compression (doc/erhe/graphics.md "GPU block compressor").
// Destroyed before its Device. compress() blocks; calls are serialized.
class Block_compressor final
{
public:
    explicit Block_compressor(const Block_compressor_create_info& create_info);
    ~Block_compressor() noexcept;

    Block_compressor(const Block_compressor&) = delete;
    auto operator=  (const Block_compressor&) = delete;
    Block_compressor(Block_compressor&&)      = delete;
    auto operator=  (Block_compressor&&)      = delete;

    [[nodiscard]] auto is_available() const -> bool;
    [[nodiscard]] auto can_encode  (erhe::dataformat::Format format) const -> bool;
    [[nodiscard]] auto compress    (const Block_compression_request& request) -> Block_compression_result;

private:
    std::unique_ptr<Block_compressor_impl> m_impl;
};

} // namespace erhe::graphics
