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
class Shader_stages_create_info;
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
    static constexpr std::size_t s_kernel_count   = 5;
    static constexpr std::size_t s_max_pass_count = 7;

    class Pass
    {
    public:
        Pass();
        ~Pass() noexcept;
        std::unique_ptr<Shader_stages>    shader_stages;
        std::unique_ptr<Compute_pipeline> pipeline; // null for a pass the kernel does not dispatch
    };

    // A kernel compiled at its first encode; a failed compile is kept in error, not retried.
    class Program
    {
    public:
        Program();
        ~Program() noexcept;
        std::unique_ptr<Bind_group_layout> bind_group_layout; // null until the first encode
        std::array<Pass, s_max_pass_count> passes;
        std::string                        error;
    };

    // An encode of one image; upload is the texels to copy into texture first, empty when it holds them.
    class Encode
    {
    public:
        const Block_kernel&           kernel;
        const Program&                program;
        Block_compression_effort      effort;
        const Texture&                texture;
        std::span<const std::uint8_t> upload;
        int                           width {0};
        int                           height{0};
        std::vector<std::uint8_t>&    out_blocks; // appended to
    };

    class Storage_binding
    {
    public:
        const Buffer* buffer;
        std::size_t   offset;
        std::size_t   byte_count;
        std::uint32_t binding;
    };

    class Dispatch
    {
    public:
        const Compute_pipeline*      pipeline;
        std::size_t                  parameter_offset;
        std::array<std::uint32_t, 3> group_counts;
    };

    // What run() records: the buffers of every dispatch, and the dispatches in order.
    class Dispatch_list
    {
    public:
        std::uint32_t                parameter_binding;
        std::vector<Storage_binding> storage_bindings;
        std::vector<Dispatch>        dispatches;
    };

    [[nodiscard]] auto get_program         (std::size_t kernel_index) -> const Program&;
    [[nodiscard]] auto build_one_dispatch  (const Block_kernel& kernel, Program& program) -> bool;
    [[nodiscard]] auto build_astc_high     (Program& program) -> bool;
    [[nodiscard]] auto build_pass          (const Shader_stages_create_info& create_info, Pass& pass) -> bool;
    [[nodiscard]] auto compress_texture    (const Block_compression_request& request, const Block_kernel& kernel, const Program& program) -> Block_compression_result;
    [[nodiscard]] auto compress_pixels     (const Block_compression_request& request, const Block_kernel& kernel, const Program& program) -> Block_compression_result;
    [[nodiscard]] auto prepare_one_dispatch(const Encode& encode, std::size_t block_byte_count) -> Dispatch_list;
    [[nodiscard]] auto prepare_astc_high   (const Encode& encode, std::size_t block_byte_count) -> Dispatch_list;
    [[nodiscard]] auto run                 (const Encode& encode) -> Submit_status; // out_blocks is unchanged on failed
    void create_bind_group_layout(Program& program, std::uint32_t parameter_binding, std::span<const std::uint32_t> storage_bindings);
    void reserve_pixel_texture   (int width, int height);

    Device&                             m_device;
    std::mutex                          m_mutex; // guards every member below; held for a whole compress()
    std::unique_ptr<Sampler>            m_sampler;
    std::array<Program, s_kernel_count> m_programs;
    std::unique_ptr<Buffer>             m_astc_table_buffer; // constant, made with the ASTC High program

    // Scratch, reused by every encode and only grown.
    std::unique_ptr<Buffer>             m_parameter_buffer;
    std::unique_ptr<Buffer>             m_upload_buffer;
    std::unique_ptr<Buffer>             m_block_buffer;
    std::unique_ptr<Buffer>             m_search_buffer; // the passes of ASTC High hand each other results here
    std::unique_ptr<Texture>            m_pixel_texture;
};

} // namespace erhe::graphics
