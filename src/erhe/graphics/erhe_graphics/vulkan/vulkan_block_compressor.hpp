#pragma once

#include "erhe_graphics/block_compressor.hpp"

#include <memory>
#include <mutex>

namespace mango::vulkan {
class Allocator;
class TextureCompressor;
}

namespace erhe::graphics {

class Device_impl;

class Block_compressor_impl final
{
public:
    explicit Block_compressor_impl(const Block_compressor_create_info& create_info);
    ~Block_compressor_impl() noexcept;

    Block_compressor_impl(const Block_compressor_impl&) = delete;
    auto operator=       (const Block_compressor_impl&) = delete;
    Block_compressor_impl(Block_compressor_impl&&)      = delete;
    auto operator=       (Block_compressor_impl&&)      = delete;

    [[nodiscard]] auto is_available() const -> bool;
    [[nodiscard]] auto can_encode  (erhe::dataformat::Format format) const -> bool;
    [[nodiscard]] auto compress    (const Block_compression_request& request) -> Block_compression_result;

private:
    [[nodiscard]] auto compress_texture(const Block_compression_request& request) -> Block_compression_result;
    [[nodiscard]] auto compress_pixels (const Block_compression_request& request) -> Block_compression_result;

    Device_impl&                                      m_device_impl;
    // Serializes compress(): mango's blocking compress runs one encode at a time.
    std::mutex                                        m_mutex;
    std::unique_ptr<mango::vulkan::Allocator>         m_allocator;  // adopts the device's VmaAllocator
    std::unique_ptr<mango::vulkan::TextureCompressor> m_compressor; // destroyed before m_allocator
};

} // namespace erhe::graphics
