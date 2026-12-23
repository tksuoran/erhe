#pragma once

#include "sound_preview.hpp"
#include "sound_tab.hpp"

#include "erhe_bfxr/file_formats.hpp"
#include "erhe_bfxr/random.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bfxr {

class ISound_output;

// The tabs of the editor and the actions that concern more than one (js/SaveLoad.js, js/Tab.js). Main thread.
class Collection_model
{
public:
    // The same seed and actions give the same sounds. The first tab is active and rendered, and nothing plays.
    Collection_model(std::uint32_t random_seed, ISound_output& output);

    [[nodiscard]] auto get_tabs      () const -> const std::vector<std::unique_ptr<Sound_tab>>&; // in tab order, never changes
    [[nodiscard]] auto get_active_tab() const -> Sound_tab&;
    [[nodiscard]] auto find_tab      (std::string_view synth_name) const -> Sound_tab*;

    // A click on a tab: plays its selected sound unless the tab is active already
    void click_tab(Sound_tab& tab);

    // "Mix this sound": copies the sound of the active tab into Mixr and goes there. Nothing when Mixr is active.
    void mix_sound();

    // The text of a .bfxr file, also for Copy. No value without a selected sound.
    [[nodiscard]] auto save_sound     () const -> std::optional<std::string>;
    [[nodiscard]] auto save_collection() const -> std::string; // the text of a .bcol file

    // False leaves everything as it was and gives a message for the status line
    [[nodiscard]] auto open_sound     (std::string_view text, std::string& out_error) -> bool; // .bfxr, also for Paste
    [[nodiscard]] auto open_collection(std::string_view text, std::string& out_error) -> bool; // .bcol
    [[nodiscard]] auto open_data      (std::string_view file_name, std::string_view text, std::string& out_error) -> bool; // either

private:
    void activate(Sound_tab& tab);

    erhe::bfxr::Random                      m_math_random;
    Sound_preview                           m_preview;
    std::vector<std::unique_ptr<Sound_tab>> m_tabs;
    Sound_tab*                              m_active_tab{nullptr};
    erhe::bfxr::Collection                  m_loaded; // retired and key_order of the files opened, for the next save
};

} // namespace bfxr
