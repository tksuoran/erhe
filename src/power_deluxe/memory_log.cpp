#include "memory_log.hpp"

#include "power_deluxe_log.hpp"

#include "erhe_graphics/device.hpp"

#include <algorithm>

#if defined(_WIN32)
#   include <windows.h>
#   include <psapi.h>
#elif defined(__APPLE__)
#   include <mach/mach.h>
#else
#   include <array>
#   include <cinttypes>
#   include <cstdio>
#endif

namespace power_deluxe {

namespace {

constexpr uint64_t             mebibyte      = 1024 * 1024;
constexpr uint64_t             growth        = 32 * mebibyte;
constexpr std::chrono::seconds look_interval {10};
constexpr std::chrono::seconds later_interval{3};

[[nodiscard]] auto to_mebibytes(const uint64_t byte_count) -> uint64_t
{
    return (byte_count + (mebibyte / 2)) / mebibyte;
}

}

auto get_process_memory() -> Process_memory
{
    Process_memory result;
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != FALSE) {
        result.resident_bytes = counters.WorkingSetSize;
        result.peak_bytes     = counters.PeakWorkingSetSize;
    }
#elif defined(__APPLE__)
    task_vm_info_data_t    info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        result.resident_bytes = info.phys_footprint; // what Activity Monitor shows; it has the compressed part too
        result.peak_bytes     = static_cast<uint64_t>(std::max<int64_t>(info.ledger_phys_footprint_peak, 0));
    }
#else
    std::FILE* const file = std::fopen("/proc/self/status", "r");
    if (file == nullptr) {
        return result;
    }
    std::array<char, 256> line;
    while (std::fgets(line.data(), static_cast<int>(line.size()), file) != nullptr) {
        uint64_t kibibytes = 0;
        if (std::sscanf(line.data(), "VmRSS: %" SCNu64, &kibibytes) == 1) {
            result.resident_bytes = kibibytes * 1024;
        } else if (std::sscanf(line.data(), "VmSwap: %" SCNu64, &kibibytes) == 1) {
            result.swapped_bytes = kibibytes * 1024;
        } else if (std::sscanf(line.data(), "VmHWM: %" SCNu64, &kibibytes) == 1) {
            result.peak_bytes = kibibytes * 1024;
        }
    }
    std::fclose(file);
#endif
    return result;
}

Memory_log::Memory_log(const erhe::graphics::Device& graphics_device, const Program_clock& clock)
    : m_graphics_device{graphics_device}
    , m_clock          {clock}
    , m_next_look      {clock.get_time() + look_interval}
{
}

void Memory_log::write(const std::string_view reason)
{
    const Process_memory                process  = get_process_memory();
    const erhe::graphics::Memory_budget graphics = m_graphics_device.get_memory_budget();
    if (graphics.is_known()) {
        log_memory->info(
            "{}: the process has {} MiB, {} MiB more are swapped, at most {} MiB; graphics: {} MiB used, {} MiB reserved, {} MiB as the driver counts",
            reason, to_mebibytes(process.resident_bytes), to_mebibytes(process.swapped_bytes), to_mebibytes(process.peak_bytes),
            to_mebibytes(graphics.device_local_allocation_bytes), to_mebibytes(graphics.device_local_block_bytes), to_mebibytes(graphics.device_local_usage)
        );
    } else {
        log_memory->info(
            "{}: the process has {} MiB, {} MiB more are swapped, at most {} MiB",
            reason, to_mebibytes(process.resident_bytes), to_mebibytes(process.swapped_bytes), to_mebibytes(process.peak_bytes)
        );
    }
    m_highest_process  = std::max(m_highest_process,  process.get_total());
    m_highest_graphics = std::max(m_highest_graphics, graphics.device_local_usage);
}

void Memory_log::write_later(const std::string_view reason)
{
    m_later        = m_clock.get_time() + later_interval;
    m_later_reason = reason;
}

void Memory_log::update()
{
    const Program_clock::Time_point now = m_clock.get_time();
    if (m_later.has_value() && (now >= m_later.value())) {
        m_later.reset();
        write(m_later_reason);
    }
    if (now < m_next_look) {
        return;
    }
    m_next_look = now + look_interval;
    const bool has_grown =
        (get_process_memory().get_total()                         >= (m_highest_process  + growth)) ||
        (m_graphics_device.get_memory_budget().device_local_usage >= (m_highest_graphics + growth));
    if (has_grown) {
        write("Grown");
    }
}

}
