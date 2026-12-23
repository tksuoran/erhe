#pragma once

#include <string>

namespace bfxr {

class Sound_tab;

// The sounds of the tab, with Apply, Revert, Duplicate and Clear All (I17)
class Sound_list
{
public:
    void draw(Sound_tab& tab);

private:
    void draw_rows                  (Sound_tab& tab, float row_height);
    void draw_name                  (Sound_tab& tab, int index, float width);
    void draw_name_editor           (Sound_tab& tab, float width);
    void draw_buttons               (Sound_tab& tab);
    void draw_clear_all_confirmation(Sound_tab& tab);
    void start_rename               (const Sound_tab& tab);

    // The rename in progress: of the selected sound of this tab, or of none
    const Sound_tab* m_rename_tab{nullptr};
    int              m_rename_index{-1};
    int              m_rename_frame{0};     // the last one that has drawn the editor
    bool             m_is_focus_wanted{false};
    std::string      m_rename_original;
    std::string      m_rename_text;

    bool             m_is_scroll_wanted{false};
    std::string      m_item_label; // of a recorded frame
};

} // namespace bfxr
