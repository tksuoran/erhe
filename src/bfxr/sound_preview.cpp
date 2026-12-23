#include "sound_preview.hpp"
#include "sound_output.hpp"

#include "erhe_bfxr/synth.hpp"

namespace bfxr {

Sound_preview::Sound_preview(ISound_output& output)
    : m_output{output}
{
}

void Sound_preview::play(const erhe::bfxr::Synth& synth, const std::shared_ptr<const std::vector<float>>& samples)
{
    m_synth = &synth;
    m_output.play(samples, synth.get_definition().loop_preview ? Playback::loop : Playback::once);
}

void Sound_preview::stop(const erhe::bfxr::Synth& synth)
{
    if (m_synth == &synth) {
        m_synth = nullptr;
        m_output.stop();
    }
}

} // namespace bfxr
