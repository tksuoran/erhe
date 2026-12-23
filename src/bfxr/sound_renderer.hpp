#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace bfxr {

// Holds nothing of the main thread
class Render_request
{
public:
    std::string        synth_name;
    erhe::bfxr::Params params;
    std::uint32_t      random_seed{0};
};

class Render_result
{
public:
    std::string                               synth_name;
    std::shared_ptr<const std::vector<float>> samples;
    std::vector<double>                       silhouette;
};

// Mono samples at erhe::bfxr::sample_rate. Runs on the worker thread.
using Render_function = std::function<std::vector<float>(const Render_request& request)>;

// The same request gives the same samples
[[nodiscard]] auto render_samples(const Render_request& request) -> std::vector<float>;

// Renders on one worker thread (doc/plans/bfxr.md B8). The functions are for the main thread.
class Sound_renderer
{
public:
    explicit Sound_renderer(Render_function render_function = render_samples);
    ~Sound_renderer() noexcept; // waits for the render that runs, not for those that wait

    Sound_renderer(const Sound_renderer&) = delete;
    Sound_renderer(Sound_renderer&&)      = delete;
    void operator=(const Sound_renderer&) = delete;
    void operator=(Sound_renderer&&)      = delete;

    // The bars of the waveform to draw, the height of the canvas of the page; a silhouette can have one more
    static constexpr int waveform_bar_count = 200;

    // Takes the place of every request of the same synth, whose results never come. The newest request goes first.
    void submit(Render_request request);
    // Goes before the other requests that wait; nothing when it runs or is finished
    void move_to_front(std::string_view synth_name);
    // Clears out_results and fills it
    void take_finished(std::vector<Render_result>& out_results);
    // No render starts any more
    void close();

    // False when the time runs out before every request is finished
    [[nodiscard]] auto wait_until_idle(std::chrono::milliseconds timeout) -> bool;

private:
    // Worker thread
    void run();
    [[nodiscard]] auto wait_for_request() -> std::optional<Render_request>; // no value after close()
    void finish(Render_result result);

    const Render_function       m_render_function;
    std::mutex                  m_mutex;
    std::condition_variable     m_wake; // for the worker thread
    std::condition_variable     m_idle;
    std::vector<Render_request> m_waiting; // the last one is the next to run
    std::vector<Render_result>  m_finished;
    std::string                 m_running_synth_name; // empty when nothing runs
    bool                        m_is_running_overtaken{false};
    bool                        m_is_closed           {false};
    std::thread                 m_thread; // the last member, since it uses the others
};

} // namespace bfxr
