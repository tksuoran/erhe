#pragma once

#include "erhe_graphics/block_compressor.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics {

class Bind_group_layout;
class Block_kernel;
class Buffer;
class Compute_pipeline;
class Sampler;
class Shader_stages;
enum class Submit_status : unsigned int;

// Block_compressor over erhe::graphics compute (doc/erhe/graphics.md "Compute block encoder").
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
    static constexpr std::size_t s_kernel_count = 1;

    // A kernel compiled at its first encode; a failed compile is kept in error, not retried.
    class Program
    {
    public:
        Program();
        ~Program() noexcept;
        std::unique_ptr<Shader_stages>    shader_stages;
        std::unique_ptr<Compute_pipeline> pipeline;
        std::string                       error;
    };

    // A dispatch over one image; upload is the texels to copy into texture first, empty when it holds them.
    class Dispatch
    {
    public:
        const Block_kernel&           kernel;
        const Compute_pipeline&       pipeline;
        const Texture&                texture;
        std::span<const std::uint8_t> upload;
        int                           width {0};
        int                           height{0};
        std::vector<std::uint8_t>&    out_blocks; // appended to
    };

    [[nodiscard]] auto get_program     (std::size_t kernel_index) -> const Program&;
    [[nodiscard]] auto compile         (const Block_kernel& kernel, Program& program) -> bool;
    [[nodiscard]] auto compress_texture(const Block_compression_request& request, const Block_kernel& kernel, const Compute_pipeline& pipeline) -> Block_compression_result;
    [[nodiscard]] auto compress_pixels (const Block_compression_request& request, const Block_kernel& kernel, const Compute_pipeline& pipeline) -> Block_compression_result;
    void create_bindings      ();
    void reserve_pixel_texture(int width, int height);
    [[nodiscard]] auto run(const Dispatch& dispatch) -> Submit_status; // out_blocks is unchanged on failed

    Device&                             m_device;
    std::mutex                          m_mutex; // guards every member below; held for a whole compress()
    std::unique_ptr<Sampler>            m_sampler;
    std::unique_ptr<Bind_group_layout>  m_bind_group_layout;
    std::array<Program, s_kernel_count> m_programs;

    // Scratch, reused by every encode and only grown.
    std::unique_ptr<Buffer>             m_parameter_buffer;
    std::unique_ptr<Buffer>             m_upload_buffer;
    std::unique_ptr<Buffer>             m_block_buffer;
    std::unique_ptr<Texture>            m_pixel_texture;
};

} // namespace erhe::graphics
