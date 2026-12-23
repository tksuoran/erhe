#include "sound_renderer.hpp"

#include "erhe_bfxr/random.hpp"
#include "erhe_bfxr/silhouette.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_registry.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <utility>

namespace bfxr {

namespace {

// There is at most one of a synth
template <typename T>
[[nodiscard]] auto take_entry(std::vector<T>& entries, const std::string_view synth_name) -> std::optional<T>
{
    const auto i = std::ranges::find(entries, synth_name, &T::synth_name);
    if (i == entries.end()) {
        return {};
    }
    std::optional<T> entry{std::move(*i)};
    entries.erase(i);
    return entry;
}

}

auto render_samples(const Render_request& request) -> std::vector<float>
{
    const std::unique_ptr<erhe::bfxr::Synth> synth = erhe::bfxr::make_synth(request.synth_name);
    ERHE_VERIFY(synth);
    synth->set_params(request.params);
    erhe::bfxr::Random math_random{request.random_seed};
    return synth->render(math_random);
}

Sound_renderer::Sound_renderer(Render_function render_function)
    : m_render_function{std::move(render_function)}
    , m_thread         {[this]() { run(); }}
{
}

Sound_renderer::~Sound_renderer() noexcept
{
    close();
    m_thread.join();
}

void Sound_renderer::submit(Render_request request)
{
    // What is overtaken is released at the end, without the mutex
    std::optional<Render_request> overtaken_request;
    std::optional<Render_result>  overtaken_result;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        overtaken_request = take_entry(m_waiting,  request.synth_name);
        overtaken_result  = take_entry(m_finished, request.synth_name);
        if (m_running_synth_name == request.synth_name) {
            m_is_running_overtaken = true;
        }
        m_waiting.push_back(std::move(request));
    }
    m_wake.notify_one();
}

void Sound_renderer::move_to_front(const std::string_view synth_name)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const auto i = std::ranges::find(m_waiting, synth_name, &Render_request::synth_name);
    if (i != m_waiting.end()) {
        std::rotate(i, i + 1, m_waiting.end());
    }
}

void Sound_renderer::take_finished(std::vector<Render_result>& out_results)
{
    out_results.clear();
    const std::lock_guard<std::mutex> lock{m_mutex};
    std::swap(m_finished, out_results);
}

void Sound_renderer::close()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_closed = true;
        m_waiting.clear();
    }
    m_wake.notify_one();
}

auto Sound_renderer::wait_until_idle(const std::chrono::milliseconds timeout) -> bool
{
    std::unique_lock<std::mutex> lock{m_mutex};
    return m_idle.wait_for(lock, timeout, [this]() { return m_waiting.empty() && m_running_synth_name.empty(); });
}

void Sound_renderer::run()
{
    for (;;) {
        const std::optional<Render_request> request = wait_for_request();
        if (!request.has_value()) {
            return;
        }
        Render_result result;
        result.synth_name = request->synth_name;
        result.samples    = std::make_shared<const std::vector<float>>(m_render_function(request.value()));
        erhe::bfxr::generate_silhouette(*result.samples, waveform_bar_count, result.silhouette);
        finish(std::move(result));
    }
}

auto Sound_renderer::wait_for_request() -> std::optional<Render_request>
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_wake.wait(lock, [this]() { return m_is_closed || !m_waiting.empty(); });
    if (m_is_closed) {
        return {};
    }
    std::optional<Render_request> request{std::move(m_waiting.back())};
    m_waiting.pop_back();
    m_running_synth_name   = request->synth_name;
    m_is_running_overtaken = false;
    return request;
}

// An overtaken result is released with the argument, without the mutex
void Sound_renderer::finish(Render_result result)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_is_running_overtaken) {
            m_finished.push_back(std::move(result));
        }
        m_running_synth_name.clear();
    }
    m_idle.notify_all();
}

} // namespace bfxr
