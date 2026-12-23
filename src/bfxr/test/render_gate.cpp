#include "render_gate.hpp"

namespace bfxr::test {

void Render_gate::close()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_is_open = false;
}

void Render_gate::open()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_open = true;
    }
    m_changed.notify_all();
}

auto Render_gate::wait_for_starts(const std::size_t count) -> bool
{
    std::unique_lock<std::mutex> lock{m_mutex};
    return m_changed.wait_for(lock, time_limit, [this, count]() { return m_starts.size() >= count; });
}

auto Render_gate::get_starts() -> std::vector<Start>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_starts;
}

auto Render_gate::make_function() -> Render_function
{
    return [this](const Render_request& request) -> std::vector<float> {
        {
            std::unique_lock<std::mutex> lock{m_mutex};
            m_starts.emplace_back(request.synth_name, request.random_seed);
            m_changed.notify_all();
            m_changed.wait(lock, [this]() { return m_is_open; });
        }
        return render_samples(request);
    };
}

} // namespace bfxr::test
