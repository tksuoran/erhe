#include "reference_tool.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace erhe::bfxr::test {

auto has_clone() -> bool
{
    const char* const clone = std::getenv("ERHE_BFXR2_CLONE");
    return (clone != nullptr) && (*clone != '\0');
}

auto run_reference_tool(const std::string& arguments) -> std::vector<char>
{
    std::string command = "\"" ERHE_BFXR_TEST_PYTHON "\" \"" ERHE_BFXR_TEST_REFERENCE_TOOL "\" " + arguments;
#if defined(_WIN32)
    // cmd.exe removes the outer quotes
    command = "\"" + command + "\"";
    std::FILE* const pipe = _popen(command.c_str(), "rb");
#else
    std::FILE* const pipe = popen(command.c_str(), "r");
#endif
    if (pipe == nullptr) {
        throw std::runtime_error{"cannot start " + command};
    }
    std::vector<char>       output;
    std::array<char, 65536> block;
    for (;;) {
        const std::size_t count = std::fread(block.data(), 1, block.size(), pipe);
        if (count == 0) {
            break;
        }
        output.insert(output.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(count));
    }
#if defined(_WIN32)
    const int status = _pclose(pipe);
#else
    const int status = pclose(pipe);
#endif
    if (status != 0) {
        throw std::runtime_error{"the reference tool failed, its message is above: " + command};
    }
    return output;
}

auto get_reference_buffers(const std::string& synth_name) -> std::vector<Reference_buffer>
{
    const std::vector<char> data   = run_reference_tool("buffer " + synth_name);
    std::size_t             offset = 0;
    const auto take = [&data, &offset](void* const destination, const std::size_t byte_count) {
        if ((data.size() - offset) < byte_count) {
            throw std::runtime_error{"the buffer records are cut off"};
        }
        if (byte_count > 0) {
            std::memcpy(destination, data.data() + offset, byte_count);
        }
        offset += byte_count;
    };

    std::vector<Reference_buffer> buffers;
    while (offset < data.size()) {
        Reference_buffer& buffer = buffers.emplace_back();
        std::uint32_t     count  = 0;
        take(&count, sizeof(count));
        if (count > 1000) {
            throw std::runtime_error{"the buffer records are malformed"};
        }
        buffer.name.resize(count);
        take(buffer.name.data(), count);
        take(&count, sizeof(count));
        if (count > ((data.size() - offset) / sizeof(float))) {
            throw std::runtime_error{"the buffer records are cut off"};
        }
        buffer.samples.resize(count);
        take(buffer.samples.data(), count * sizeof(float));
    }
    return buffers;
}

} // namespace erhe::bfxr::test
