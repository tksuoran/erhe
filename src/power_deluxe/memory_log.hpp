#pragma once

#include "program_clock.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace erhe::graphics {
    class Device;
}

namespace power_deluxe {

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

// Lines in the log about the memory of the program (doc/power_deluxe.md "Memory")
class Memory_log
{
public:
    Memory_log(const erhe::graphics::Device& graphics_device, const Program_clock& clock);

    void write      (std::string_view reason);
    void write_later(std::string_view reason); // some seconds from now, when what has begun has its memory; reason is a literal
    void update     (); // looks for growth every 10 s

private:
    const erhe::graphics::Device&            m_graphics_device;
    const Program_clock&                     m_clock;
    uint64_t                                 m_highest_process {0}; // of the lines so far
    uint64_t                                 m_highest_graphics{0};
    Program_clock::Time_point                m_next_look;
    std::optional<Program_clock::Time_point> m_later;
    std::string_view                         m_later_reason;
};

}
