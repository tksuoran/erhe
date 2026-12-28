#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace erhe::graphics {
    class Device;
}

namespace hextiles {

// Of this process, as the system counts it; 0 where the system does not tell
class Process_memory
{
public:
    uint64_t resident_bytes{0};
    uint64_t swapped_bytes {0};
    uint64_t peak_bytes    {0}; // of the resident ones

    [[nodiscard]] auto get_total() const -> uint64_t { return resident_bytes + swapped_bytes; }
};

[[nodiscard]] auto get_process_memory() -> Process_memory;

// Lines in the log about the memory of the program (doc/hextiles.md "Memory")
class Memory_log
{
public:
    explicit Memory_log(const erhe::graphics::Device& graphics_device);

    void write      (std::string_view reason);
    void write_later(std::string_view reason); // some seconds from now, when what has begun has its memory; reason is a literal
    void update     (std::chrono::steady_clock::time_point now); // looks for growth every 10 s

private:
    const erhe::graphics::Device&                        m_graphics_device;
    uint64_t                                             m_highest_process {0}; // of the lines so far
    uint64_t                                             m_highest_graphics{0};
    std::chrono::steady_clock::time_point                m_next_look;
    std::optional<std::chrono::steady_clock::time_point> m_later;
    std::string_view                                     m_later_reason;
};

}
