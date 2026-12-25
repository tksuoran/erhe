#pragma once

#include "erhe_imgui/imgui_window.hpp"

#include <imgui/imgui.h>

#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace erhe::graphics {
    class Gpu_timer;
}
namespace erhe::time {
    class Timer;
}

namespace erhe::imgui {

class Imgui_windows;

class Plot
{
public:
    virtual ~Plot() noexcept;

    void imgui();
    void clear();
    [[nodiscard]] auto last_value() const -> float;

    virtual void sample() = 0;
    [[nodiscard]] virtual auto label () const -> const char* = 0;

protected:
    std::size_t        m_offset         {0};
    std::size_t        m_value_count    {0};
    // Unit suffix for the Max/Now readout; integer_values switches the
    // readout to whole numbers (counts instead of durations).
    const char*        m_unit           {"ms"};
    bool               m_integer_values {false};
    float              m_max_great      {2.5f};
    float              m_max_ok         {5.0f};
    float              m_scale_min      {0.0f};
    float              m_scale_max      {5.0f}; // 2 ms
    float              m_scale_max_limit{1.0f}; // 1 ms
    ImVec2             m_frame_size     {512, 128.0f};
    std::vector<float> m_values;
};

// The plot of one Gpu_timer. sample() reads the timer and copies its label;
// label() and imgui() read only the copies, so the plot draws while the
// timer's owner (the render thread) may be destroying it
// (Performance_window::sample_gpu_timers()).
class Gpu_timer_plot : public Plot
{
public:
    explicit Gpu_timer_plot(erhe::graphics::Gpu_timer* timer, std::size_t width = 256);

    void sample() override;
    auto label() const -> const char* override;
    // Copies the timer's label (sample() does too).
    void refresh_label();

    // Identity for the reconciliation only: never dereferenced outside
    // sample().
    [[nodiscard]] auto gpu_timer() const -> erhe::graphics::Gpu_timer*;

private:
    erhe::graphics::Gpu_timer* m_gpu_timer{nullptr};
    std::string                m_label;
};

class Cpu_timer_plot : public Plot
{
public:
    explicit Cpu_timer_plot(erhe::time::Timer* timer, std::size_t width = 256);

    void sample() override;
    auto label() const -> const char* override;

    [[nodiscard]] auto timer() const -> erhe::time::Timer*;

private:
    erhe::time::Timer* m_timer{nullptr};
};

class Frame_time_plot : public Plot
{
public:
    explicit Frame_time_plot(std::size_t width = 256);

    void sample() override;
    auto label() const -> const char* override;

    [[nodiscard]] auto timer() const -> erhe::time::Timer*;

private:
    std::optional<std::chrono::steady_clock::time_point> m_last_frame_time_point;
};

class Performance_window : public Imgui_window
{
public:
    Performance_window(Imgui_renderer& imgui_renderer, Imgui_windows& imgui_windows);

    // Implements Imgui_window
    void imgui() override;

    // Reconciles the GPU timer plots with the live Gpu_timers and
    // samples them. Call it where no thread creates, destroys or records the
    // timers (the editor: after joining the render phase, before kicking the
    // next one; a single threaded app: once per frame). imgui() never touches
    // a Gpu_timer: it draws the samples taken here.
    void sample_gpu_timers();

    void register_plot(Plot* plot);
    void unregister_plot(Plot* plot);

private:
    Frame_time_plot             m_frame_time_plot;
    std::vector<Gpu_timer_plot> m_gpu_timer_plots;
    std::vector<Cpu_timer_plot> m_cpu_timer_plots;
    std::vector<Plot*>          m_generic_plots;
    std::vector<erhe::graphics::Gpu_timer*> m_gpu_timers; // sample_gpu_timers() scratch
    bool                        m_pause{false};
};

}
