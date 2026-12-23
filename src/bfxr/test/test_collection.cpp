#include "collection.hpp"
#include "recording_output.hpp"
#include "render_gate.hpp"

#include "erhe_bfxr/synth_registry.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace bfxr::test {

namespace {

using Samples = std::shared_ptr<const std::vector<float>>;

class Collection_test : public testing::Test
{
protected:
    [[nodiscard]] auto get_tab(const std::string_view name) const -> Sound_tab& { return *model.find_tab(name); }

    void finish() { ASSERT_TRUE(model.finish_renders(time_limit)); }

    [[nodiscard]] auto count_rendered() const -> std::ptrdiff_t
    {
        return std::ranges::count_if(
            model.get_tabs(),
            [](const std::unique_ptr<Sound_tab>& tab) { return tab->get_samples() != nullptr; }
        );
    }

    Recording_output output;
    Collection_model model{1, output};
};

} // anonymous namespace

// tests/startup-lazy-tabs.test.js

TEST_F(Collection_test, starts_silently_with_one_sound_per_synth_and_one_rendered_tab)
{
    finish();
    ASSERT_EQ(model.get_tabs().size(), erhe::bfxr::get_synth_names().size());
    for (std::size_t i = 0; i < model.get_tabs().size(); ++i) {
        const Sound_tab& tab = *model.get_tabs()[i];
        EXPECT_EQ(tab.get_synth().get_name(), erhe::bfxr::get_synth_names()[i]);
        EXPECT_EQ(tab.get_sounds().size(), 1u);
        EXPECT_EQ(tab.get_selected_index(), 0);
    }
    EXPECT_EQ(model.get_active_tab().get_synth().get_name(), "Bfxr");
    EXPECT_EQ(count_rendered(), 1);
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Collection_test, the_same_seed_gives_the_same_sounds)
{
    Recording_output other_output;
    Collection_model same {1, other_output};
    Collection_model other{2, other_output};
    EXPECT_EQ(same.save_collection(), model.save_collection());
    EXPECT_NE(other.save_collection(), model.save_collection());
    finish();
    ASSERT_TRUE(same.finish_renders(time_limit));
    EXPECT_EQ(*same.get_active_tab().get_samples(), *model.get_active_tab().get_samples());
}

TEST_F(Collection_test, a_click_on_a_tab_plays_even_with_play_on_change_off)
{
    Sound_tab& bfxr   = get_tab("Bfxr");
    Sound_tab& clonkr = get_tab("Clonkr");
    clonkr.toggle_play_on_change();
    bfxr.play();
    finish();
    output.reset();

    model.click_tab(clonkr);
    finish();
    EXPECT_EQ(&model.get_active_tab(), &clonkr);
    EXPECT_EQ(output.stop_count, 1);
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playback, Playback::once);
    EXPECT_EQ(output.playing, clonkr.get_samples());
    EXPECT_EQ(clonkr.get_sounds().size(), 1u);
}

TEST_F(Collection_test, a_click_on_the_active_tab_does_not_play_and_a_return_uses_the_same_samples)
{
    Sound_tab& bfxr    = get_tab("Bfxr");
    finish();
    const Samples first = bfxr.get_samples();
    model.click_tab(bfxr);
    finish();
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(bfxr.get_samples(), first);

    model.click_tab(get_tab("Clonkr"));
    finish();
    model.click_tab(bfxr);
    finish();
    EXPECT_EQ(output.play_count, 2);
    EXPECT_EQ(output.playing, first);
}

TEST_F(Collection_test, a_tab_is_rendered_again_when_its_parameters_differ)
{
    Sound_tab& bfxr    = get_tab("Bfxr");
    finish();
    const Samples first = bfxr.get_samples();
    bfxr.preview_param("masterVolume", 0.125);
    EXPECT_FALSE(bfxr.is_sound_current());
    model.click_tab(bfxr);
    finish();
    EXPECT_NE(bfxr.get_samples(), first);
    EXPECT_TRUE(bfxr.is_sound_current());
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Collection_test, a_click_on_an_empty_tab_plays_nothing)
{
    Sound_tab& clonkr = get_tab("Clonkr");
    clonkr.play();
    finish();
    clonkr.clear();
    output.reset();
    model.click_tab(clonkr);
    finish();
    EXPECT_EQ(&model.get_active_tab(), &clonkr);
    EXPECT_EQ(output.play_count, 0);
}

// Every synth gives back the parameters it was given, so a sound is the same after another was selected
TEST_F(Collection_test, sounds_keep_their_parameters_across_selection)
{
    for (const std::unique_ptr<Sound_tab>& tab : model.get_tabs()) {
        SCOPED_TRACE(tab->get_synth().get_name());
        tab->toggle_play_on_change();
        ASSERT_TRUE(tab->click_template("randomize_params"));
        const erhe::bfxr::Params first  = tab->get_sounds()[0].file.current;
        const erhe::bfxr::Params second = tab->get_sounds()[1].file.current;
        tab->select(0);
        EXPECT_TRUE(tab->get_synth().get_params() == first);
        tab->select(1);
        EXPECT_TRUE(tab->get_synth().get_params() == second);
    }
}

// Reading them parses text, which a drag of another slider does not need
TEST_F(Collection_test, the_sources_of_a_mix_are_read_when_they_can_have_changed)
{
    using Mix_sources = std::vector<std::optional<erhe::bfxr::Mix_source>>;
    Sound_tab& mixr = get_tab("Mixr");
    ASSERT_TRUE(mixr.click_template("randomize_params"));
    const erhe::bfxr::Params first = mixr.get_synth().get_params();
    ASSERT_TRUE(mixr.click_template("randomize_params"));
    const Mix_sources& sources = mixr.get_mix_sources();
    const auto expect_current = [&mixr, &sources]() {
        const Mix_sources wanted = mixr.get_mix_synth()->get_sources();
        ASSERT_EQ(sources.size(), wanted.size());
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            ASSERT_EQ(sources[i].has_value(), wanted[i].has_value());
            if (wanted[i].has_value()) {
                EXPECT_EQ(sources[i]->synth, wanted[i]->synth);
                EXPECT_TRUE(sources[i]->params == wanted[i]->params);
            }
        }
    };
    expect_current();

    // Sources that are read again have another place in memory
    ASSERT_FALSE(sources.empty());
    const std::optional<erhe::bfxr::Mix_source>* const place = sources.data();
    mixr.preview_param("masterVolume", 0.125);
    EXPECT_FALSE(mixr.is_sound_current());
    mixr.commit_params();
    EXPECT_EQ(sources.data(), place);

    mixr.change_param("sources", std::string{first.get_text("sources")});
    EXPECT_NE(sources.data(), place);
    expect_current();
    mixr.select(0);
    expect_current();
    mixr.edit_synth({}, [](erhe::bfxr::Synth& synth, erhe::bfxr::Random&) { synth.get_mix_synth()->set_source(0, nullptr, {}); });
    EXPECT_FALSE(sources.at(0).has_value());
    expect_current();
}

TEST_F(Collection_test, mix_this_sound_fills_both_slots_and_then_starts_a_new_mix)
{
    Sound_tab& mixr = get_tab("Mixr");
    Sound_tab& clonkr = get_tab("Clonkr");
    mixr.edit_synth({}, [](erhe::bfxr::Synth& synth, erhe::bfxr::Random&) {
        synth.get_mix_synth()->set_source(0, nullptr, {});
        synth.get_mix_synth()->set_source(1, nullptr, {});
    });
    mixr.change_param("masterVolume", 0.25);
    const std::string name = clonkr.get_selected_sound()->file.name;
    const auto mix = [this, &clonkr]() {
        model.click_tab(clonkr);
        finish();
        output.reset();
        model.mix_sound();
        finish();
        EXPECT_EQ(output.play_count, 1);
    };

    mix();
    EXPECT_EQ(&model.get_active_tab(), &mixr);
    ASSERT_EQ(mixr.get_sounds().size(), 1u);
    ASSERT_TRUE(mixr.get_mix_sources().at(0).has_value());
    EXPECT_EQ(mixr.get_mix_sources()[0]->synth, "Clonkr");
    EXPECT_EQ(mixr.get_mix_sources()[0]->name, name);
    EXPECT_TRUE(mixr.get_mix_sources()[0]->params == clonkr.get_synth().get_params());

    mix();
    ASSERT_EQ(mixr.get_sounds().size(), 1u);
    ASSERT_TRUE(mixr.get_mix_sources().at(1).has_value());

    mix();
    ASSERT_EQ(mixr.get_sounds().size(), 2u);
    EXPECT_EQ(mixr.get_selected_index(), 1);
    EXPECT_EQ(mixr.get_selected_sound()->file.name, "Mix");
    EXPECT_TRUE(mixr.get_selected_sound()->is_modified);
    EXPECT_EQ(mixr.get_synth().get_number("masterVolume"), 0.25);
    EXPECT_TRUE(mixr.get_mix_sources().at(0).has_value());
    EXPECT_TRUE((mixr.get_mix_sources().size() < 2) || !mixr.get_mix_sources()[1].has_value());

    output.reset();
    model.mix_sound(); // Mixr itself is active
    finish();
    EXPECT_EQ(mixr.get_sounds().size(), 2u);
    EXPECT_EQ(output.play_count, 0);
}

} // namespace bfxr::test
