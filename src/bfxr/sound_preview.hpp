#pragma once

namespace erhe::bfxr { class Synth; }

namespace bfxr {

class ISound_output;

// Knows whose sound was the last to start, so that a tab stops only its own
class Sound_preview
{
public:
    explicit Sound_preview(ISound_output& output);

    void play(const erhe::bfxr::Synth& synth);
    void stop(const erhe::bfxr::Synth& synth);

private:
    ISound_output&           m_output;
    const erhe::bfxr::Synth* m_synth{nullptr};
};

} // namespace bfxr
