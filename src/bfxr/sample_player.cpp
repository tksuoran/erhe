#include "sample_player.hpp"

#include <algorithm>
#include <utility>

namespace bfxr {

void Sample_player::play(std::shared_ptr<const std::vector<float>> samples, const Playback playback)
{
    // The samples of before leave in the argument and are released without the mutex
    const std::lock_guard<std::mutex> lock{m_mutex};
    std::swap(m_samples, samples);
    m_playback = playback;
    m_state    = Playback_state{.is_playing = !m_samples->empty()};
}

void Sample_player::stop()
{
    std::shared_ptr<const std::vector<float>> stopped; // released without the mutex
    const std::lock_guard<std::mutex> lock{m_mutex};
    std::swap(m_samples, stopped);
    m_state = Playback_state{};
}

auto Sample_player::get_state() const -> Playback_state
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_state;
}

void Sample_player::read(const std::span<float> out_samples)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    std::size_t written = 0;
    while (m_state.is_playing && (written < out_samples.size())) {
        const std::span<const float> rest  = std::span<const float>{*m_samples}.subspan(m_state.frame);
        const std::size_t            count = std::min(rest.size(), out_samples.size() - written);
        std::copy_n(rest.begin(), count, out_samples.begin() + static_cast<std::ptrdiff_t>(written));
        written       += count;
        m_state.frame += count;
        if (m_state.frame == m_samples->size()) {
            m_state = Playback_state{.is_playing = (m_playback == Playback::loop)};
        }
    }
    std::fill(out_samples.begin() + static_cast<std::ptrdiff_t>(written), out_samples.end(), 0.0f);
}

} // namespace bfxr
