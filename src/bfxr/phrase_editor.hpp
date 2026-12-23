#pragma once

#include <array>

namespace bfxr {

class Sound_tab;

// The melody and the instruments of Jinglr (doc/bfxr.md "Jinglr's phrase editor")
class Phrase_editor
{
public:
    void draw(Sound_tab& tab);

private:
    // Ten digits and the end of the text
    using Code = std::array<char, 11>;

    void draw_seed_field (Sound_tab& tab);
    void draw_reseed     (Sound_tab& tab);
    void draw_instruments(Sound_tab& tab);
    void commit_code     (Sound_tab& tab);

    Code m_text      {};
    Code m_start_text{}; // m_text when the edit started
    int  m_edit_frame{0};
    bool m_is_editing{false};
};

} // namespace bfxr
