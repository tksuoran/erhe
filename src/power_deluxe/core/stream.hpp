#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>

namespace power_deluxe {

// Collects the bytes of a file, for erhe::file::write_file_via_temp()
class Write_stream
{
public:
    void op(const uint8_t&  v);
    void op(const uint16_t& v);
    void op(const uint32_t& v);
    void op(const int8_t&   v);
    void op(const int16_t&  v);
    void op(const int32_t&  v);

    [[nodiscard]] auto get_bytes() const -> const std::string&;

private:
    void append(const void* data, std::size_t size);

    std::string m_bytes;
};

// After the first failure everything reads as 0
class File_read_stream
{
public:
    explicit File_read_stream(const std::filesystem::path& path);
    ~File_read_stream() noexcept;
    File_read_stream(const File_read_stream&) = delete;
    auto operator=(const File_read_stream&) -> File_read_stream& = delete;

    void op(uint8_t&  v);
    void op(uint16_t& v);
    void op(uint32_t& v);
    void op(int8_t&   v);
    void op(int16_t&  v);
    void op(int32_t&  v);

    [[nodiscard]] auto is_at_end() -> bool; // nothing is left to read

    // Of the first failure, with the path; empty when all could be read
    [[nodiscard]] auto get_error() const -> const std::string&;

private:
    void read(void* data, std::size_t size);

    std::filesystem::path m_path;
    std::FILE*            m_file{nullptr}; // owning pointer
    std::string           m_error;
};

} // namespace power_deluxe
