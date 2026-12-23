#pragma once

#include "erhe_bfxr/file_formats.hpp"
#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_interfaces.hpp"

#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bfxr {

class Sound_preview;

// A line of the sound list
class Sound_entry
{
public:
    erhe::bfxr::Sound_file file;
    bool                   is_modified{false}; // file.current differs from file.saved
};

// The state of one tab and the actions on it: js/Tab.js without its page.
// Main thread. An action renders and plays when the page does; the getters only read.
class Sound_tab
{
public:
    // Starts with one generated sound, which is not rendered
    Sound_tab(std::string_view synth_name, erhe::bfxr::Random& math_random, Sound_preview& preview);

    Sound_tab     (const Sound_tab&) = delete;
    Sound_tab     (Sound_tab&&)      = delete;
    void operator=(const Sound_tab&) = delete;
    void operator=(Sound_tab&&)      = delete;

    // The bars of the waveform to draw, the height of the canvas of the page; a silhouette can have one more
    static constexpr int waveform_bar_count = 200;

    // For drawing. References stay valid; those to list entries and parameters until the next action.
    [[nodiscard]] auto get_synth         () const -> const erhe::bfxr::Synth&;
    [[nodiscard]] auto get_sounds        () const -> const std::vector<Sound_entry>&;
    [[nodiscard]] auto get_selected_index() const -> int; // -1 for none
    [[nodiscard]] auto get_selected_sound() const -> const Sound_entry*;
    [[nodiscard]] auto is_create_new_sound() const -> bool;
    [[nodiscard]] auto is_play_on_change () const -> bool;
    [[nodiscard]] auto get_silhouette    () const -> const std::vector<double>&; // maximum and minimum of each bar; empty before the first render
    [[nodiscard]] auto get_mix_sources   () const -> const std::vector<std::optional<erhe::bfxr::Mix_source>>&; // for Mixr
    // True once after an action for which the page scrolls the list to the selected sound
    [[nodiscard]] auto take_scroll_to_selected() -> bool;

    // Parameters. A drag calls preview_param() as it moves, which makes no sound, and commit_params() at its release.
    void change_param (std::string_view name, const erhe::bfxr::Parameter_value& value);
    void preview_param(std::string_view name, const erhe::bfxr::Parameter_value& value);
    void commit_params();
    // One change made by calls to the synth, with the locks named here off during it
    void edit_synth(std::initializer_list<std::string_view> unlocked, const std::function<void(erhe::bfxr::Synth&, erhe::bfxr::Random&)>& edit);
    // A preset or template button, by its Template_definition::generator. False when the synth has no such button.
    auto click_template(std::string_view generator) -> bool;

    // Locks and flags
    void toggle_lock            (std::string_view name);
    void toggle_all_locks       ();
    void toggle_create_new_sound();
    void toggle_play_on_change  ();

    // The sound list. apply() and revert() do nothing without a selected sound.
    void select   (int index);
    auto rename   (int index, std::string_view desired_name) -> const std::string&; // gives the name it got
    void remove   (int index);
    void clear    ();
    void duplicate();
    void apply    ();
    void revert   ();

    void play(); // renders, as the Play button does
    void stop(); // nothing when the sound of another tab plays

    // For Collection_model
    void insert_sound (std::string_view desired_name, const erhe::bfxr::Params& params); // selects it, without a sound
    void add_sound    (std::string_view desired_name, const erhe::bfxr::Params& params);
    void replace      (const erhe::bfxr::Synth_collection& record); // without a sound
    void show         (); // renders when the selected sound has no current samples
    void play_rendered();
    [[nodiscard]] auto to_record() const -> erhe::bfxr::Synth_collection;

private:
    [[nodiscard]] auto find_unique_name(std::string_view desired_name, int ignore_index) const -> std::string;
    [[nodiscard]] auto get_entry       (int index) -> Sound_entry&;
    void apply_params  (const erhe::bfxr::Params& params);
    void params_changed();
    void store_params  ();
    void render        ();
    void finish_change ();

    erhe::bfxr::Random&                                m_math_random;
    Sound_preview&                                     m_preview;
    std::unique_ptr<erhe::bfxr::Synth>                 m_synth;
    std::vector<Sound_entry>                           m_sounds;
    std::vector<double>                                m_silhouette;
    std::vector<std::optional<erhe::bfxr::Mix_source>> m_mix_sources;
    int                                                m_selected_index    {-1};
    bool                                               m_create_new_sound  {true};
    bool                                               m_play_on_change    {true};
    bool                                               m_scroll_to_selected{false};
};

} // namespace bfxr
