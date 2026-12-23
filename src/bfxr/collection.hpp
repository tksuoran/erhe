#pragma once

#include "sound_preview.hpp"
#include "sound_renderer.hpp"
#include "sound_tab.hpp"

#include "erhe_bfxr/file_formats.hpp"
#include "erhe_bfxr/random.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bfxr {

class ISound_output;

// Of a file name or path; upper and lower case are the same
[[nodiscard]] auto has_extension(std::string_view path, std::string_view extension) -> bool;

// The tabs of the editor and the actions that concern more than one (js/SaveLoad.js, js/Tab.js). Main thread.
class Collection_model
{
public:
    // The same seed and actions give the same sounds. The first tab is active and is rendered, and nothing plays.
    Collection_model(std::uint32_t random_seed, ISound_output& output, Render_function render_function = render_samples);

    // Once per frame: brings the finished renders to their tabs, which updates the waveforms and plays
    void take_finished_renders();
    // Waits for all renders and takes them; false when the time runs out. For a test, not for a frame.
    [[nodiscard]] auto finish_renders(std::chrono::milliseconds timeout) -> bool;
    [[nodiscard]] auto is_rendering  () const -> bool; // any tab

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

    // A synth this build leaves out that an opened collection has sounds of; they are written back. Else empty.
    [[nodiscard]] auto get_left_out_synth() const -> std::string;

private:
    void activate(Sound_tab& tab);

    erhe::bfxr::Random                      m_math_random;
    Sound_preview                           m_preview;
    Sound_renderer                          m_renderer;
    std::vector<Render_result>              m_finished_renders; // empty between calls, keeps its capacity
    std::vector<std::unique_ptr<Sound_tab>> m_tabs;
    Sound_tab*                              m_active_tab{nullptr};
    erhe::bfxr::Collection                  m_loaded; // retired and key_order of the files opened, for the next save
};

} // namespace bfxr
