#include "erhe_graphics/build_statistics.hpp"

namespace erhe::graphics {

auto Build_counter::get_ms() const -> double
{
    return std::chrono::duration<double, std::milli>{time}.count();
}

void Build_statistics_accumulator::add(const Build_kind kind, const std::uint64_t count, const std::chrono::nanoseconds time)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    Build_counter* counter{nullptr};
    switch (kind) {
        case Build_kind::spirv_compile:   counter = &m_statistics.spirv_compile;   break;
        case Build_kind::spirv_cache_hit: counter = &m_statistics.spirv_cache_hit; break;
        case Build_kind::shader_object:   counter = &m_statistics.shader_object;   break;
        case Build_kind::render_pipeline:  counter = &m_statistics.render_pipeline;  break;
        case Build_kind::compute_pipeline: counter = &m_statistics.compute_pipeline; break;
        default: return;
    }
    counter->count += count;
    counter->time  += time;
}

auto Build_statistics_accumulator::get() const -> Build_statistics
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_statistics;
}

Scoped_build_time::Scoped_build_time(Build_statistics_accumulator& accumulator, const Build_kind kind)
    : m_accumulator{accumulator}
    , m_kind       {kind}
    , m_begin      {std::chrono::steady_clock::now()}
{
}

Scoped_build_time::~Scoped_build_time() noexcept
{
    m_accumulator.add(m_kind, 0, std::chrono::steady_clock::now() - m_begin);
}

} // namespace erhe::graphics
