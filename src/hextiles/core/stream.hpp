#pragma once

#include "erhe_verify/verify.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace hextiles {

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

class File_read_stream
{
public:
    explicit File_read_stream(const std::filesystem::path& path);
    explicit File_read_stream(const char* path);
    ~File_read_stream() noexcept;

    void op(uint8_t&  v) const;
    void op(uint16_t& v) const;
    void op(uint32_t& v) const;
    void op(int8_t&   v) const;
    void op(int16_t&  v) const;
    void op(int32_t&  v) const;

    template<typename T>
    void op(const std::vector<T>& v)
    {
        uint32_t size_u32;
        op(size_u32);
        v.resize(size_u32);
        v.shrink_to_fit();
        for (auto& element : v) {
            op(v);
        }
    }

private:
    FILE* m_file{nullptr}; // owning pointer
};

} // namespace hextiles
