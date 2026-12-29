#include "stream.hpp"
#include "core_log.hpp"

#include "erhe_file/file.hpp"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>
#include <system_error>

namespace power_deluxe
{

void Write_stream::op(const uint8_t&  v) { append(&v, sizeof(v)); }
void Write_stream::op(const uint16_t& v) { append(&v, sizeof(v)); }
void Write_stream::op(const uint32_t& v) { append(&v, sizeof(v)); }
void Write_stream::op(const int8_t&   v) { append(&v, sizeof(v)); }
void Write_stream::op(const int16_t&  v) { append(&v, sizeof(v)); }
void Write_stream::op(const int32_t&  v) { append(&v, sizeof(v)); }

auto Write_stream::get_bytes() const -> const std::string&
{
    return m_bytes;
}

void Write_stream::append(const void* const data, const std::size_t size)
{
    m_bytes.append(static_cast<const char*>(data), size);
}

File_read_stream::File_read_stream(const std::filesystem::path& path)
    : m_path{path}
{
#if defined(_WIN32)
    m_file = _wfopen(path.c_str(), L"rb");
#else
    m_file = std::fopen(path.c_str(), "rb");
#endif
    if (m_file == nullptr) {
        m_error = fmt::format("{} cannot be opened: {}", erhe::file::to_string(path), std::generic_category().message(errno));
        log_stream->error("{}", m_error);
    }
}

File_read_stream::~File_read_stream() noexcept
{
    if (m_file != nullptr) {
        std::fclose(m_file);
    }
}

void File_read_stream::read(void* const data, const std::size_t size)
{
    if (m_error.empty() && (std::fread(data, 1, size, m_file) != size)) {
        m_error = fmt::format("{} {}", erhe::file::to_string(m_path), (std::ferror(m_file) != 0) ? "cannot be read" : "is too short");
        log_stream->error("{}", m_error);
    }
    if (!m_error.empty()) {
        std::memset(data, 0, size);
    }
}

void File_read_stream::op(uint8_t&  v) { read(&v, sizeof(v)); }
void File_read_stream::op(uint16_t& v) { read(&v, sizeof(v)); }
void File_read_stream::op(uint32_t& v) { read(&v, sizeof(v)); }
void File_read_stream::op(int8_t&   v) { read(&v, sizeof(v)); }
void File_read_stream::op(int16_t&  v) { read(&v, sizeof(v)); }
void File_read_stream::op(int32_t&  v) { read(&v, sizeof(v)); }

auto File_read_stream::is_at_end() -> bool
{
    return m_error.empty() && (std::fgetc(m_file) == EOF);
}

auto File_read_stream::get_error() const -> const std::string&
{
    return m_error;
}

} // namespace power_deluxe
