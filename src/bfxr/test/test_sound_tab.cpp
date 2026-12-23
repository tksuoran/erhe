#include "recording_output.hpp"
#include "render_gate.hpp"
#include "sound_preview.hpp"
#include "sound_tab.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace bfxr::test {

using erhe::bfxr::Params;
using erhe::bfxr::Random;
using erhe::bfxr::Synth;

namespace {

using Samples = std::shared_ptr<const std::vector<float>>;

class Tab_test : public testing::Test
{
protected:
    [[nodiscard]] auto get_seed() const -> double { return tab.get_synth().get_number("seed"); }
    [[nodiscard]] auto get_name(const std::size_t index) const -> const std::string& { return tab.get_sounds().at(index).file.name; }

    [[nodiscard]] auto make_params(const double seed) const -> Params
    {
        Params params = tab.get_synth().default_params();
        params.set("seed", seed);
        return params;
    }

    // Brings the render that an action asked for to its tab, as the next frames do
    void finish(Sound_tab& rendered_tab)
    {
        ASSERT_TRUE(renderer.wait_until_idle(time_limit));
        std::vector<Render_result> results;
        renderer.take_finished(results);
        for (Render_result& result : results) {
            ASSERT_EQ(result.synth_name, rendered_tab.get_synth().get_name());
            rendered_tab.finish_render(std::move(result));
        }
        EXPECT_FALSE(rendered_tab.is_rendering());
    }
    void finish() { finish(tab); }

    // Sounds A, B and C with the seeds 0.1, 0.2 and 0.3
    void set_up_three(const int selected)
    {
        tab.clear();
        tab.add_sound("A", make_params(0.1));
        tab.add_sound("B", make_params(0.2));
        tab.add_sound("C", make_params(0.3));
        tab.select(selected);
        finish();
        output.reset();
        static_cast<void>(tab.take_scroll_to_selected());
        before = tab.get_samples();
    }

    [[nodiscard]] auto is_rendered() const -> bool { return tab.get_samples() != before; }

    void expect_selected(const int index, const std::string& name, const double seed) const
    {
        ASSERT_EQ(tab.get_selected_index(), index);
        EXPECT_EQ(tab.get_selected_sound()->file.name, name);
        EXPECT_EQ(get_seed(), seed);
        EXPECT_TRUE(tab.get_selected_sound()->file.current == tab.get_synth().get_params());
    }

    Random           math_random{1};
    Recording_output output;
    Sound_preview    preview{output};
    Sound_renderer   renderer;
    Sound_tab        tab{"Clonkr", math_random, renderer, preview};
    Samples          before;
};

} // anonymous namespace

TEST_F(Tab_test, starts_with_one_sound_that_is_not_rendered)
{
    ASSERT_EQ(tab.get_sounds().size(), 1u);
    EXPECT_EQ(tab.get_selected_index(), 0);
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_TRUE(tab.get_selected_sound()->file.current == tab.get_synth().get_params());
    EXPECT_TRUE(tab.is_create_new_sound());
    EXPECT_TRUE(tab.is_play_on_change());
    EXPECT_EQ(tab.get_samples(), nullptr);
    EXPECT_EQ(output.play_count, 0);
}

// tests/sound-deletion.test.js

TEST_F(Tab_test, deleting_another_sound_does_not_replay_or_reload_the_selection)
{
    set_up_three(1);
    tab.remove(0);
    finish();
    expect_selected(0, "B", 0.2);
    EXPECT_FALSE(is_rendered());

    set_up_three(1);
    tab.remove(2);
    finish();
    expect_selected(1, "B", 0.2);
    EXPECT_FALSE(is_rendered());
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(output.stop_count, 0);
}

TEST_F(Tab_test, deleting_the_selected_sound_previews_its_replacement_when_enabled)
{
    set_up_three(1);
    tab.remove(1);
    finish();
    expect_selected(0, "A", 0.1);
    EXPECT_TRUE(is_rendered());
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playing, tab.get_samples());

    set_up_three(0);
    tab.remove(0);
    finish();
    expect_selected(0, "B", 0.2);
    EXPECT_EQ(output.play_count, 1);

    set_up_three(2);
    tab.remove(2);
    finish();
    expect_selected(1, "B", 0.2);
    EXPECT_EQ(output.play_count, 1);

    set_up_three(1);
    tab.toggle_play_on_change();
    tab.remove(1);
    finish();
    expect_selected(0, "A", 0.1);
    EXPECT_TRUE(is_rendered());
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Tab_test, deleting_the_final_sound_has_nothing_to_preview)
{
    tab.remove(0);
    finish();
    EXPECT_EQ(tab.get_selected_index(), -1);
    EXPECT_TRUE(tab.get_sounds().empty());
    EXPECT_EQ(tab.get_selected_sound(), nullptr);
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(tab.get_samples(), nullptr);
}

TEST_F(Tab_test, select_loads_and_plays_another_sound_only)
{
    set_up_three(0);
    tab.select(0);
    finish();
    EXPECT_FALSE(is_rendered());
    EXPECT_EQ(output.play_count, 0);

    tab.select(2);
    finish();
    expect_selected(2, "C", 0.3);
    EXPECT_EQ(output.play_count, 1);
    EXPECT_FALSE(tab.take_scroll_to_selected()); // the click was on a visible line

    tab.toggle_play_on_change();
    const Samples played = tab.get_samples();
    tab.select(1);
    finish();
    expect_selected(1, "B", 0.2);
    EXPECT_NE(tab.get_samples(), played);
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playing, nullptr); // the sound it replaced no longer plays
}

TEST_F(Tab_test, change_param_marks_the_sound_and_plays)
{
    set_up_three(1);
    tab.change_param("seed", 0.7);
    finish();
    expect_selected(1, "B", 0.7);
    EXPECT_TRUE(tab.get_selected_sound()->is_modified);
    EXPECT_FALSE(tab.get_sounds()[0].is_modified);
    EXPECT_EQ(tab.get_selected_sound()->file.saved.get_number("seed"), 0.2);
    EXPECT_EQ(output.play_count, 1);

    tab.change_param("seed", 0.2); // back by hand
    finish();
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);

    tab.toggle_play_on_change();
    output.play_count = 0;
    before = tab.get_samples();
    tab.change_param("masterVolume", 0.25); // a permanent lock is for generation only
    finish();
    EXPECT_TRUE(is_rendered());
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(tab.get_selected_sound()->file.current.get_number("masterVolume"), 0.25);
    EXPECT_GE(tab.get_silhouette().size(), 2u * Sound_renderer::waveform_bar_count);
}

TEST_F(Tab_test, a_drag_makes_its_sound_at_the_release)
{
    set_up_three(1);
    tab.preview_param("seed", 0.5);
    tab.preview_param("seed", 0.6);
    EXPECT_EQ(get_seed(), 0.6);
    EXPECT_FALSE(is_rendered());
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_EQ(tab.get_selected_sound()->file.current.get_number("seed"), 0.2);

    tab.commit_params();
    finish();
    expect_selected(1, "B", 0.6);
    EXPECT_TRUE(tab.get_selected_sound()->is_modified);
    EXPECT_EQ(output.play_count, 1);
}

TEST_F(Tab_test, a_change_without_a_sound_makes_one)
{
    tab.toggle_create_new_sound(); // off does not matter without a selection
    tab.clear();
    EXPECT_EQ(tab.get_selected_index(), -1);
    EXPECT_EQ(output.play_count, 0);

    tab.change_param("seed", 0.4);
    finish();
    ASSERT_EQ(tab.get_sounds().size(), 1u);
    expect_selected(0, "Sfx", 0.4);
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_EQ(output.play_count, 1);
}

TEST_F(Tab_test, a_template_makes_a_new_sound_or_changes_the_selected_one)
{
    set_up_three(0);
    ASSERT_TRUE(tab.click_template("randomize_params"));
    finish();
    ASSERT_EQ(tab.get_sounds().size(), 4u);
    EXPECT_EQ(tab.get_selected_index(), 3);
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_TRUE(tab.take_scroll_to_selected());
    EXPECT_FALSE(tab.take_scroll_to_selected());
    EXPECT_EQ(output.play_count, 1);

    tab.toggle_create_new_sound();
    tab.select(0);
    finish();
    output.reset();
    ASSERT_TRUE(tab.click_template("randomize_params"));
    finish();
    ASSERT_EQ(tab.get_sounds().size(), 4u);
    EXPECT_EQ(tab.get_selected_index(), 0);
    EXPECT_EQ(get_name(0), "A");
    EXPECT_TRUE(tab.get_selected_sound()->is_modified);
    EXPECT_TRUE(tab.get_selected_sound()->file.current == tab.get_synth().get_params());
    EXPECT_EQ(output.play_count, 1);

    EXPECT_FALSE(tab.click_template("no_such_button"));
    EXPECT_EQ(output.play_count, 1);
}

TEST_F(Tab_test, mutate_names_the_new_sound_after_the_selected_one)
{
    set_up_three(1);
    ASSERT_TRUE(tab.click_template("mutate_params"));
    finish();
    EXPECT_EQ(tab.get_selected_sound()->file.name, "B1");
    ASSERT_TRUE(tab.click_template("mutate_params"));
    finish();
    EXPECT_EQ(tab.get_selected_sound()->file.name, "B2");

    tab.clear();
    ASSERT_TRUE(tab.click_template("mutate_params"));
    finish();
    EXPECT_EQ(tab.get_selected_sound()->file.name, "Mutant");
}

TEST_F(Tab_test, apply_and_revert)
{
    set_up_three(1);
    tab.change_param("seed", 0.7);
    finish();
    tab.apply();
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_EQ(tab.get_selected_sound()->file.saved.get_number("seed"), 0.7);

    output.reset();
    tab.revert(); // nothing to revert
    finish();
    EXPECT_EQ(output.play_count, 0);

    tab.change_param("seed", 0.9);
    finish();
    output.reset();
    tab.revert();
    finish();
    expect_selected(1, "B", 0.7);
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_EQ(output.play_count, 1);

    // Without "Play on change" the page keeps the old samples until they are needed
    tab.toggle_play_on_change();
    tab.change_param("seed", 0.9);
    finish();
    before = tab.get_samples();
    tab.revert();
    finish();
    expect_selected(1, "B", 0.7);
    EXPECT_FALSE(is_rendered());
    tab.show();
    finish();
    EXPECT_TRUE(is_rendered());

    tab.clear();
    tab.apply();
    tab.revert();
    finish();
    EXPECT_TRUE(tab.get_sounds().empty());
}

TEST_F(Tab_test, duplicate_follows_the_selected_sound_silently)
{
    set_up_three(1);
    tab.change_param("seed", 0.7);
    finish();
    output.reset();
    before = tab.get_samples();
    tab.duplicate();
    finish();
    ASSERT_EQ(tab.get_sounds().size(), 4u);
    expect_selected(2, "B1", 0.7);
    EXPECT_FALSE(tab.get_selected_sound()->is_modified);
    EXPECT_TRUE(tab.get_sounds()[1].is_modified);
    EXPECT_EQ(get_name(3), "C");
    EXPECT_FALSE(is_rendered());
    EXPECT_EQ(output.play_count, 0);

    tab.clear();
    tab.duplicate();
    expect_selected(0, "Sfx", 0.7);
}

TEST_F(Tab_test, names_are_cleaned_and_unique)
{
    set_up_three(0);
    EXPECT_EQ(tab.rename(0, "A"), "A");
    EXPECT_EQ(tab.rename(0, "my sound/../\xc3\xa4#1"), "mysound1");
    EXPECT_EQ(tab.rename(0, "  "), "Sfx");
    EXPECT_EQ(tab.rename(1, "Sfx"), "Sfx1");
    EXPECT_EQ(tab.rename(2, "Sfx1"), "Sfx2");
    EXPECT_EQ(tab.rename(2, "Sfx2"), "Sfx2");
    EXPECT_EQ(tab.rename(0, "Coin7"), "Coin7");
    EXPECT_EQ(tab.rename(1, "coin7"), "coin7"); // case counts for a name as given
    EXPECT_EQ(tab.rename(2, "Coin7"), "Coin");  // the number goes first
    EXPECT_EQ(tab.rename(0, "coin"), "coin");
    EXPECT_EQ(tab.rename(1, "coin"), "coin1");  // and not when a number is looked for
    EXPECT_EQ(tab.rename(0, "123"), "123");
    EXPECT_EQ(tab.rename(1, "123"), "Sfx");     // nothing is left without the digits
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Tab_test, locks_stay_across_sounds)
{
    set_up_three(0);
    tab.toggle_lock("seed");
    EXPECT_TRUE(tab.get_synth().locked_param("seed"));
    ASSERT_TRUE(tab.click_template("randomize_params"));
    finish();
    EXPECT_EQ(get_seed(), 0.1);
    tab.select(2);
    finish();
    EXPECT_TRUE(tab.get_synth().locked_param("seed"));
    EXPECT_EQ(get_seed(), 0.3); // a lock does not hold back a selection
    tab.toggle_lock("seed");
    EXPECT_FALSE(tab.get_synth().locked_param("seed"));
    tab.toggle_lock("masterVolume");
    EXPECT_TRUE(tab.get_synth().locked_param("masterVolume"));
}

TEST_F(Tab_test, toggling_all_locks_follows_the_first_one)
{
    const Synth&                  synth      = tab.get_synth();
    const std::vector<std::string>& permanent = synth.get_definition().permalocked;
    const auto expect_all = [&synth, &permanent](const bool expected) {
        for (const erhe::bfxr::Parameter_definition& info : synth.get_definition().parameters) {
            const bool is_permanent = std::ranges::find(permanent, info.name) != permanent.end();
            EXPECT_EQ(synth.locked_param(info.name), expected || is_permanent) << info.name;
        }
    };
    tab.toggle_all_locks();
    expect_all(true);
    tab.toggle_all_locks();
    expect_all(false);

    const auto is_shown = [&synth](const erhe::bfxr::Parameter_definition& info) {
        const std::vector<std::string>& hidden = synth.get_definition().hide_params;
        return std::ranges::find(hidden, info.name) == hidden.end();
    };
    const std::vector<erhe::bfxr::Parameter_definition>& parameters = synth.get_definition().parameters;
    tab.toggle_lock(std::ranges::find_if(parameters, is_shown)->name);
    tab.toggle_all_locks();
    expect_all(false);
}

TEST_F(Tab_test, play_renders_again_and_stop_ends_only_the_own_sound)
{
    set_up_three(0);
    tab.play();
    finish();
    EXPECT_TRUE(is_rendered());
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playback, Playback::once);

    Sound_tab other{"Birdr", math_random, renderer, preview};
    other.stop();
    EXPECT_NE(output.playing, nullptr);
    tab.stop();
    EXPECT_EQ(output.playing, nullptr);
}

TEST_F(Tab_test, an_edit_of_the_phrase_passes_the_locks)
{
    Sound_tab jinglr{"Jinglr", math_random, renderer, preview};
    jinglr.toggle_lock("phrase");
    jinglr.toggle_lock("seed");
    const std::string phrase{jinglr.get_synth().get_params().get_text("phrase")};
    jinglr.edit_synth(
        {"phrase", "seed"},
        [](Synth& synth, Random& random) { synth.get_phrase_synth()->generate_fresh_phrase(random); }
    );
    finish(jinglr);
    EXPECT_NE(jinglr.get_synth().get_params().get_text("phrase"), phrase);
    EXPECT_TRUE(jinglr.get_synth().locked_param("phrase"));
    EXPECT_TRUE(jinglr.get_synth().locked_param("seed"));
    EXPECT_TRUE(jinglr.get_selected_sound()->is_modified);
    EXPECT_TRUE(jinglr.get_selected_sound()->file.current == jinglr.get_synth().get_params());
    EXPECT_EQ(output.play_count, 1);
}

} // namespace bfxr::test
