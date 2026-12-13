#include "erhe_graphics/block_compressor.hpp"

#if defined(ERHE_GRAPHICS_API_VULKAN)
# include "erhe_graphics/vulkan/vulkan_block_compressor.hpp"
#elif defined(ERHE_GRAPHICS_API_METAL) // Metal 4 too
# include "erhe_graphics/compute_block_compressor.hpp"
#endif

namespace erhe::graphics {

auto c_str(const Block_compression_status status) -> const char*
{
    switch (status) {
        case Block_compression_status::ready:              return "ready";
        case Block_compression_status::unavailable:        return "unavailable";
        case Block_compression_status::unsupported_format: return "unsupported_format";
        case Block_compression_status::invalid_source:     return "invalid_source";
        case Block_compression_status::failed:             return "failed";
        default:                                           return "?";
    }
}

#if !defined(ERHE_GRAPHICS_API_VULKAN) && !defined(ERHE_GRAPHICS_API_METAL)
// OpenGL and none have no GPU block encoder.
class Block_compressor_impl
{
public:
    explicit Block_compressor_impl(const Block_compressor_create_info&) {}

    [[nodiscard]] auto is_available() const -> bool
    {
        return false;
    }
    [[nodiscard]] auto can_encode(erhe::dataformat::Format) const -> bool
    {
        return false;
    }
    [[nodiscard]] auto compress(const Block_compression_request& request) -> Block_compression_result
    {
        return Block_compression_result{
            .status = Block_compression_status::unavailable,
            .format = request.format,
            .width  = request.width,
            .height = request.height,
            .blocks = {},
            .error  = "no GPU block encoder on this graphics backend"
        };
    }
};
#endif

Block_compressor::Block_compressor(const Block_compressor_create_info& create_info)
    : m_impl{std::make_unique<Block_compressor_impl>(create_info)}
{
}

Block_compressor::~Block_compressor() noexcept = default;

auto Block_compressor::is_available() const -> bool
{
    return m_impl->is_available();
}

auto Block_compressor::can_encode(const erhe::dataformat::Format format) const -> bool
{
    return m_impl->can_encode(format);
}

auto Block_compressor::compress(const Block_compression_request& request) -> Block_compression_result
{
    return m_impl->compress(request);
}

} // namespace erhe::graphics
