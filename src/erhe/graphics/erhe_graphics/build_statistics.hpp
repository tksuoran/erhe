#pragma once

#include <chrono>
#include <cstdint>
#include <mutex>

namespace erhe::graphics {

enum class Build_kind : unsigned int {
    spirv_compile = 0, // per stage
    spirv_cache_hit,   // per stage
    shader_object,
    render_pipeline,
    compute_pipeline
};

class Build_counter
{
public:
    [[nodiscard]] auto get_ms() const -> double;

    std::uint64_t            count{0};
    std::chrono::nanoseconds time {0}; // summed over all threads
};

// Shader and pipeline build work since device creation (doc/erhe/graphics.md "Build statistics").
class Build_statistics
{
public:
    Build_counter spirv_compile;
    Build_counter spirv_cache_hit;
    Build_counter shader_object;
    Build_counter render_pipeline;
    Build_counter compute_pipeline;
};

// Thread safe.
class Build_statistics_accumulator
{
public:
    void add(Build_kind kind, std::uint64_t count, std::chrono::nanoseconds time);

    [[nodiscard]] auto get() const -> Build_statistics;

private:
    mutable std::mutex m_mutex;
    Build_statistics   m_statistics;
};

// Adds the lifetime of the object to a kind, for work with several ways out.
class Scoped_build_time
{
public:
    Scoped_build_time(Build_statistics_accumulator& accumulator, Build_kind kind);
    ~Scoped_build_time() noexcept;
    Scoped_build_time(const Scoped_build_time&) = delete;
    void operator=   (const Scoped_build_time&) = delete;

private:
    Build_statistics_accumulator&         m_accumulator;
    Build_kind                            m_kind;
    std::chrono::steady_clock::time_point m_begin;
};

} // namespace erhe::graphics
