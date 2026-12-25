#include "erhe_primitive/buffer_writer.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/primitive_builder.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <span>

namespace erhe::primitive {

namespace {

inline void write_low(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const std::size_t value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_scalar_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ERHE_VERIFY(value <= 0xffU);
            ptr[0] = value & 0xffU;
            break;
        }

        case erhe::dataformat::Format::format_16_scalar_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value <= 0xffffU);
            ptr[0] = value & 0xffffU;
            break;
        }

        case erhe::dataformat::Format::format_32_scalar_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value & 0xffffffffu;
            break;
        }

        default: {
            ERHE_FATAL("bad index type");
        }
    }
}

inline void write_low(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const unsigned int value)
{
    write_low(destination, format, static_cast<std::size_t>(value));
}

inline void write_low2(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const float* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_32_vec2_float: {
            auto* const ptr = reinterpret_cast<float*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            break;
        }
        case erhe::dataformat::Format::format_8_vec2_unorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm8(value[1]);
            break;
        }
        case erhe::dataformat::Format::format_8_vec2_snorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm8(value[1]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec2_unorm: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm16(value[1]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec2_snorm: {
            auto* const ptr = reinterpret_cast<int16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm16(value[1]);
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low3(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const float* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_32_vec3_float: {
            auto* const ptr = reinterpret_cast<float*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            break;
        }
        case erhe::dataformat::Format::format_8_vec3_unorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm8(value[1]);
            ptr[2] = erhe::dataformat::float_to_unorm8(value[2]);
            break;
        }
        case erhe::dataformat::Format::format_8_vec3_snorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm8(value[1]);
            ptr[2] = erhe::dataformat::float_to_snorm8(value[2]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec3_unorm: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm16(value[1]);
            ptr[2] = erhe::dataformat::float_to_unorm16(value[2]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec3_snorm: {
            auto* const ptr = reinterpret_cast<int16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm16(value[1]);
            ptr[2] = erhe::dataformat::float_to_snorm16(value[2]);
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low2(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const uint32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = static_cast<uint8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<uint8_t>(value[1] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<uint16_t>::max());
            ptr[0] = static_cast<uint16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<uint16_t>(value[1] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low3(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const uint32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec3_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ERHE_VERIFY(value[0] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<uint8_t>::max());
            ptr[0] = static_cast<uint8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<uint8_t>(value[1] & 0xffu);
            ptr[2] = static_cast<uint8_t>(value[2] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec3_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<uint16_t>::max());
            ptr[0] = static_cast<uint16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<uint16_t>(value[1] & 0xffffu);
            ptr[2] = static_cast<uint16_t>(value[2] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec3_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low4(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const uint32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ERHE_VERIFY(value[0] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value[3] <= std::numeric_limits<uint8_t>::max());
            ptr[0] = static_cast<uint8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<uint8_t>(value[1] & 0xffu);
            ptr[2] = static_cast<uint8_t>(value[2] & 0xffu);
            ptr[3] = static_cast<uint8_t>(value[3] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value[0] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value[3] <= std::numeric_limits<uint16_t>::max());
            ptr[0] = static_cast<uint16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<uint16_t>(value[1] & 0xffffu);
            ptr[2] = static_cast<uint16_t>(value[2] & 0xffffu);
            ptr[3] = static_cast<uint16_t>(value[3] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            ptr[3] = value[3];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low2(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const int32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec2_sint: {
            auto* const ptr = reinterpret_cast<int8_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int8_t>::max());
            ptr[0] = static_cast<int8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<int8_t>(value[1] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec2_sint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int16_t>::max());
            ptr[0] = static_cast<int16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<int16_t>(value[1] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec2_sint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low3(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const int32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec3_sint: {
            auto* const ptr = reinterpret_cast<int8_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(value[2] >= std::numeric_limits<int8_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<int8_t>::max());
            ptr[0] = static_cast<int8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<int8_t>(value[1] & 0xffu);
            ptr[2] = static_cast<int8_t>(value[2] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec3_sint: {
            auto* const ptr = reinterpret_cast<int16_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[2] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<int16_t>::max());
            ptr[0] = static_cast<int16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<int16_t>(value[1] & 0xffffu);
            ptr[2] = static_cast<int16_t>(value[2] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec3_sint: {
            auto* const ptr = reinterpret_cast<int32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low4(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const int32_t* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec4_sint: {
            auto* const ptr = reinterpret_cast<int8_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[2] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[3] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<int8_t>::max());
            ERHE_VERIFY(value[3] <= std::numeric_limits<int8_t>::max());
            ptr[0] = static_cast<int8_t>(value[0] & 0xffu);
            ptr[1] = static_cast<int8_t>(value[1] & 0xffu);
            ptr[2] = static_cast<int8_t>(value[2] & 0xffu);
            ptr[3] = static_cast<int8_t>(value[3] & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec4_sint: {
            auto* const ptr = reinterpret_cast<int16_t*>(destination.data());
            ERHE_VERIFY(value[0] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[1] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[2] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[3] >= std::numeric_limits<int16_t>::lowest());
            ERHE_VERIFY(value[0] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[1] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[2] <= std::numeric_limits<int16_t>::max());
            ERHE_VERIFY(value[3] <= std::numeric_limits<int16_t>::max());
            ptr[0] = static_cast<int16_t>(value[0] & 0xffffu);
            ptr[1] = static_cast<int16_t>(value[1] & 0xffffu);
            ptr[2] = static_cast<int16_t>(value[2] & 0xffffu);
            ptr[3] = static_cast<int16_t>(value[3] & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec4_sint: {
            auto* const ptr = reinterpret_cast<int32_t*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            ptr[3] = value[3];
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low4(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const float* value)
{
    switch (format) {
        case erhe::dataformat::Format::format_32_vec4_float: {
            auto* const ptr = reinterpret_cast<float*>(destination.data());
            ptr[0] = value[0];
            ptr[1] = value[1];
            ptr[2] = value[2];
            ptr[3] = value[3];
            break;
        }
        case erhe::dataformat::Format::format_8_vec4_unorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm8(value[1]);
            ptr[2] = erhe::dataformat::float_to_unorm8(value[2]);
            ptr[3] = erhe::dataformat::float_to_unorm8(value[3]);
            break;
        }
        case erhe::dataformat::Format::format_8_vec4_snorm: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm8(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm8(value[1]);
            ptr[2] = erhe::dataformat::float_to_snorm8(value[2]);
            ptr[3] = erhe::dataformat::float_to_snorm8(value[3]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec4_unorm: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_unorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_unorm16(value[1]);
            ptr[2] = erhe::dataformat::float_to_unorm16(value[2]);
            ptr[3] = erhe::dataformat::float_to_unorm16(value[3]);
            break;
        }
        case erhe::dataformat::Format::format_16_vec4_snorm: {
            auto* const ptr = reinterpret_cast<int16_t*>(destination.data());
            ptr[0] = erhe::dataformat::float_to_snorm16(value[0]);
            ptr[1] = erhe::dataformat::float_to_snorm16(value[1]);
            ptr[2] = erhe::dataformat::float_to_snorm16(value[2]);
            ptr[3] = erhe::dataformat::float_to_snorm16(value[3]);
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const glm::uvec2 value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ERHE_VERIFY(value.x <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value.y <= std::numeric_limits<uint8_t>::max());
            ptr[0] = static_cast<uint8_t>(value.x & 0xffu);
            ptr[1] = static_cast<uint8_t>(value.y & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value.x <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value.y <= std::numeric_limits<uint16_t>::max());
            ptr[0] = static_cast<uint16_t>(value.x & 0xffffu);
            ptr[1] = static_cast<uint16_t>(value.y & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec2_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value.x;
            ptr[1] = value.y;
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

inline void write_low(const std::span<std::uint8_t> destination, const erhe::dataformat::Format format, const glm::uvec4 value)
{
    switch (format) {
        case erhe::dataformat::Format::format_8_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint8_t*>(destination.data());
            ERHE_VERIFY(value.x <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value.y <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value.z <= std::numeric_limits<uint8_t>::max());
            ERHE_VERIFY(value.w <= std::numeric_limits<uint8_t>::max());
            ptr[0] = static_cast<uint8_t>(value.x & 0xffu);
            ptr[1] = static_cast<uint8_t>(value.y & 0xffu);
            ptr[2] = static_cast<uint8_t>(value.z & 0xffu);
            ptr[3] = static_cast<uint8_t>(value.w & 0xffu);
            break;
        }
        case erhe::dataformat::Format::format_16_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint16_t*>(destination.data());
            ERHE_VERIFY(value.x <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value.y <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value.z <= std::numeric_limits<uint16_t>::max());
            ERHE_VERIFY(value.w <= std::numeric_limits<uint16_t>::max());
            ptr[0] = static_cast<uint16_t>(value.x & 0xffffu);
            ptr[1] = static_cast<uint16_t>(value.y & 0xffffu);
            ptr[2] = static_cast<uint16_t>(value.z & 0xffffu);
            ptr[3] = static_cast<uint16_t>(value.w & 0xffffu);
            break;
        }
        case erhe::dataformat::Format::format_32_vec4_uint: {
            auto* const ptr = reinterpret_cast<uint32_t*>(destination.data());
            ptr[0] = value.x;
            ptr[1] = value.y;
            ptr[2] = value.z;
            ptr[3] = value.w;
            break;
        }
        default: {
            ERHE_FATAL("unsupported attribute type");
            break;
        }
    }
}

} // namespace

Vertex_buffer_writer::Vertex_buffer_writer(
    Build_context&      build_context,
    Vertex_buffer_sink& buffer_sink,
    const std::size_t   stream,
    const std::size_t   stride,
    const std::size_t   vertex_count
)
    : build_context{build_context}
    , buffer_sink  {buffer_sink}
    , stream       {stream}
    , stride       {stride}
{
    // Sized from the mesh counts: the GPU allocation this will be flushed into
    // does not exist yet (Build_context_root::allocate_buffers() runs after the
    // build). set_buffer_range() supplies the destination later.
    vertex_data.resize(vertex_count * stride);
    vertex_data_span = vertex_data;
}

void Vertex_buffer_writer::set_buffer_range(const Buffer_range& range)
{
    ERHE_VERIFY(!m_has_buffer_range);
    ERHE_VERIFY(range.element_size == stride);
    // The allocation must cover exactly what was staged. A mismatch means the
    // build wrote a different vertex count than the allocation was sized for,
    // which would silently corrupt neighbouring meshes in the shared pool.
    ERHE_VERIFY(range.count * range.element_size == vertex_data.size());
    buffer_range       = range;
    m_has_buffer_range = true;
}

Vertex_buffer_writer::~Vertex_buffer_writer() noexcept
{
    // No destination: the build failed, or its allocation did. Drop the staged
    // bytes rather than flushing them at a default (pool 0, offset 0) range,
    // which would overwrite another mesh's vertices.
    if (!m_has_buffer_range) {
        return;
    }
    buffer_sink.vertex_writer_ready(*this);
}

auto Vertex_buffer_writer::start_offset() -> std::size_t
{
    return buffer_range.byte_offset;
}

Index_buffer_writer::Index_buffer_writer(Build_context& build_context, Index_buffer_sink& buffer_sink)
    : build_context  {build_context}
    , buffer_sink    {buffer_sink}
    , index_type     {build_context.root.build_info.buffer_info.index_type}
    // From the format rather than from an allocated range: the index buffer is
    // allocated after the build (Build_context_root::allocate_buffers()).
    , index_type_size{erhe::dataformat::get_format_size_bytes(build_context.root.build_info.buffer_info.index_type)}
{
    const auto& buffer_mesh = build_context.root.buffer_mesh;
    const auto& mesh_info   = build_context.root.mesh_info;
    // The per-type sub-ranges below are pure CPU bookkeeping filled by
    // Build_context_root::allocate_index_range() during get_mesh_info(), so
    // they are known without any GPU allocation.
    index_data.resize(build_context.root.total_index_count * index_type_size);
    index_data_span = index_data;

    const auto& primitive_types = build_context.root.build_info.primitive_types;

    if (primitive_types.corner_points) {
        corner_point_index_data_span = index_data_span.subspan(
            buffer_mesh.corner_point_indices.first_index * index_type_size,
            mesh_info.index_count_corner_points * index_type_size
        );
    }
    if (primitive_types.fill_triangles) {
        triangle_fill_index_data_span = index_data_span.subspan(
            buffer_mesh.triangle_fill_indices.first_index * index_type_size,
            mesh_info.index_count_fill_triangles * index_type_size
        );
    }
    if (primitive_types.fill_triangles_expanded && (buffer_mesh.expanded_triangle_fill_indices.index_count > 0)) {
        expanded_triangle_fill_index_data_span = index_data_span.subspan(
            buffer_mesh.expanded_triangle_fill_indices.first_index * index_type_size,
            buffer_mesh.expanded_triangle_fill_indices.index_count * index_type_size
        );
    }
    if (primitive_types.edge_lines) {
        edge_line_index_data_span = index_data_span.subspan(
            buffer_mesh.edge_line_indices.first_index * index_type_size,
            mesh_info.index_count_edge_lines * index_type_size
        );
    }
    if (primitive_types.centroid_points) {
        polygon_centroid_index_data_span = index_data_span.subspan(
            buffer_mesh.polygon_centroid_indices.first_index * index_type_size,
            mesh_info.facet_count * index_type_size
        );
    }
}

void Index_buffer_writer::set_buffer_range(const Buffer_range& range)
{
    ERHE_VERIFY(!m_has_buffer_range);
    ERHE_VERIFY(range.element_size == index_type_size);
    ERHE_VERIFY(range.count * range.element_size == index_data.size());
    buffer_range       = range;
    m_has_buffer_range = true;
}

Index_buffer_writer::~Index_buffer_writer() noexcept
{
    // See Vertex_buffer_writer::~Vertex_buffer_writer().
    if (!m_has_buffer_range) {
        return;
    }
    buffer_sink.index_writer_ready(*this);
}

auto Index_buffer_writer::start_offset() -> std::size_t
{
    return buffer_range.byte_offset;
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec3 value)
{
    glm::vec3 float_vec3{static_cast<float>(value.x), static_cast<float>(value.y), static_cast<float>(value.z)};
    write(attribute, float_vec3);
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec2f value)
{
    write_low2(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec3f value)
{
    write_low3(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write_snorm16x3(const Vertex_attribute_info& attribute, const int16_t x, const int16_t y, const int16_t z)
{
    ERHE_VERIFY(attribute.format == erhe::dataformat::Format::format_16_vec3_snorm);
    const std::span<std::uint8_t> destination = vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size);
    int16_t* const ptr = reinterpret_cast<int16_t*>(destination.data());
    ptr[0] = x;
    ptr[1] = y;
    ptr[2] = z;
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec4f value)
{
    write_low4(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec2u value)
{
    write_low2(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec3u value)
{
    write_low3(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec4u value)
{
    write_low4(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec2i value)
{
    write_low2(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec3i value)
{
    write_low3(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const GEO::vec4i value)
{
    write_low4(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value.data()
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const glm::vec2 value)
{
    write_low2(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        &value.x
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const glm::vec3 value)
{
    write_low3(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        &value.x
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const glm::vec4 value)
{
    write_low4(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        &value.x
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const uint32_t value)
{
    write_low(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const glm::uvec2 value)
{
    write_low(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value
    );
}

void Vertex_buffer_writer::write(const Vertex_attribute_info& attribute, const glm::uvec4 value)
{
    write_low(
        vertex_data_span.subspan(vertex_write_offset + attribute.offset, attribute.size),
        attribute.format,
        value
    );
}

void Vertex_buffer_writer::move(const std::size_t relative_offset)
{
    vertex_write_offset += relative_offset;
}

void Vertex_buffer_writer::next_vertex()
{
    move(stride);
}

void Index_buffer_writer::write_corner(const uint32_t v0)
{
    write_low(corner_point_index_data_span.subspan(corner_point_indices_written * index_type_size, index_type_size), index_type, v0);
    ++corner_point_indices_written;
}

void Index_buffer_writer::write_triangle(const uint32_t v0, const uint32_t v1, const uint32_t v2)
{
    write_low(triangle_fill_index_data_span.subspan((triangle_indices_written + 0) * index_type_size, index_type_size), index_type, v0);
    write_low(triangle_fill_index_data_span.subspan((triangle_indices_written + 1) * index_type_size, index_type_size), index_type, v1);
    write_low(triangle_fill_index_data_span.subspan((triangle_indices_written + 2) * index_type_size, index_type_size), index_type, v2);
    triangle_indices_written += 3;
}

void Index_buffer_writer::write_expanded_triangle(const uint32_t v0, const uint32_t v1, const uint32_t v2)
{
    write_low(expanded_triangle_fill_index_data_span.subspan((expanded_triangle_indices_written + 0) * index_type_size, index_type_size), index_type, v0);
    write_low(expanded_triangle_fill_index_data_span.subspan((expanded_triangle_indices_written + 1) * index_type_size, index_type_size), index_type, v1);
    write_low(expanded_triangle_fill_index_data_span.subspan((expanded_triangle_indices_written + 2) * index_type_size, index_type_size), index_type, v2);
    expanded_triangle_indices_written += 3;
}

void Index_buffer_writer::write_edge(const uint32_t v0, const uint32_t v1)
{
    write_low(edge_line_index_data_span.subspan((edge_line_indices_written + 0) * index_type_size, index_type_size), index_type, v0);
    write_low(edge_line_index_data_span.subspan((edge_line_indices_written + 1) * index_type_size, index_type_size), index_type, v1);
    edge_line_indices_written += 2;
}

void Index_buffer_writer::write_centroid(const uint32_t v0)
{
    write_low(polygon_centroid_index_data_span.subspan(polygon_centroid_indices_written * index_type_size, index_type_size), index_type, v0);
    ++polygon_centroid_indices_written;
}

}
