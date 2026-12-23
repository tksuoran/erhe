#include "collection.hpp"
#include "recording_output.hpp"
#include "render_gate.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <thread>

namespace bfxr::test {

namespace {

using Samples = std::shared_ptr<const std::vector<float>>;

// The actions of the model while its worker is in a render of the active tab, Clonkr
class Render_thread_test : public testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_TRUE(model->finish_renders(time_limit));
        model->click_tab(clonkr);
        ASSERT_TRUE(model->finish_renders(time_limit));
        clonkr.stop();
        output.reset();
        start_count = gate.get_starts().size();
        gate.close();
    }

    // The destructor of the model waits for the render that runs
    void TearDown() override { gate.open(); }

    // An edit whose render has started and does not end
    void edit(const double seed)
    {
        clonkr.change_param("seed", seed);
        ++start_count;
        ASSERT_TRUE(gate.wait_for_starts(start_count));
    }

    void finish()
    {
        gate.open();
        ASSERT_TRUE(model->finish_renders(time_limit));
        EXPECT_FALSE(model->is_rendering());
    }

    [[nodiscard]] auto count_new_starts() -> std::size_t { return gate.get_starts().size() - start_count; }

    [[nodiscard]] static auto render(const Sound_tab& tab) -> std::vector<float> // for a synth that draws no random numbers
    {
        return render_samples(Render_request{.synth_name = tab.get_synth().get_name(), .params = tab.get_synth().get_params()});
    }

    Render_gate                       gate;
    Recording_output                  output;
    std::unique_ptr<Collection_model> model{std::make_unique<Collection_model>(1, output, gate.make_function())};
    Sound_tab&                        clonkr{*model->find_tab("Clonkr")};
    Sound_tab&                        birdr {*model->find_tab("Birdr")};
    std::size_t                       start_count{0};
};

} // anonymous namespace

TEST_F(Render_thread_test, edits_during_a_render_play_the_last_one_only)
{
    clonkr.play();
    ++start_count;
    gate.open();
    ASSERT_TRUE(model->finish_renders(time_limit));
    const Samples before = clonkr.get_samples();
    ASSERT_EQ(output.playing, before);
    gate.close();

    edit(0.4);
    EXPECT_EQ(output.playing, nullptr); // it ends at the edit
    EXPECT_TRUE(clonkr.is_rendering());
    EXPECT_TRUE(model->is_rendering());
    EXPECT_FALSE(birdr.is_rendering());
    clonkr.change_param("seed", 0.5);
    clonkr.change_param("seed", 0.6);
    model->take_finished_renders();
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(clonkr.get_samples(), before); // the waveform stays until there is a new one

    finish();
    EXPECT_EQ(count_new_starts(), 1u);
    EXPECT_EQ(output.play_count, 2);
    EXPECT_EQ(output.playing, clonkr.get_samples());
    EXPECT_EQ(*clonkr.get_samples(), render(clonkr));
}

TEST_F(Render_thread_test, a_drag_during_a_render_does_not_change_what_plays)
{
    edit(0.4);
    const std::vector<float> expected = render(clonkr);
    clonkr.preview_param("seed", 0.5);
    finish();
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(*clonkr.get_samples(), expected);
    EXPECT_FALSE(clonkr.is_sound_current());
}

TEST_F(Render_thread_test, no_sound_follows_a_stop)
{
    edit(0.4);
    clonkr.stop();
    finish();
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(*clonkr.get_samples(), render(clonkr));

    // A silent edit ends the wish to play of the one before
    gate.close();
    edit(0.5);
    clonkr.toggle_play_on_change();
    clonkr.change_param("seed", 0.6);
    finish();
    EXPECT_EQ(output.play_count, 0);
    EXPECT_EQ(*clonkr.get_samples(), render(clonkr));
}

TEST_F(Render_thread_test, a_tab_that_was_left_keeps_its_result_and_is_silent)
{
    edit(0.4);
    model->click_tab(birdr);
    EXPECT_TRUE(clonkr.is_rendering());
    finish();
    EXPECT_EQ(count_new_starts(), 1u);
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playing, birdr.get_samples());

    model->click_tab(clonkr);
    finish();
    EXPECT_EQ(count_new_starts(), 1u);
    EXPECT_EQ(output.play_count, 2);
    EXPECT_EQ(output.playing, clonkr.get_samples());
    EXPECT_EQ(*clonkr.get_samples(), render(clonkr));
}

TEST_F(Render_thread_test, a_return_to_the_tab_during_its_render_plays_the_result)
{
    edit(0.4);
    model->click_tab(birdr);
    model->click_tab(clonkr);
    model->click_tab(clonkr);
    finish();
    EXPECT_EQ(count_new_starts(), 1u); // of Birdr
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playing, clonkr.get_samples());
}

TEST_F(Render_thread_test, a_file_that_leaves_the_tab_silences_it)
{
    std::string       error;
    const std::string sound = model->save_sound().value();
    model->click_tab(birdr);
    birdr.toggle_play_on_change();
    const std::string collection = model->save_collection();
    model->click_tab(clonkr);
    ASSERT_TRUE(gate.wait_for_starts(++start_count)); // Birdr
    gate.open();
    ASSERT_TRUE(model->finish_renders(time_limit));
    output.reset();
    gate.close();

    edit(0.4);
    ASSERT_TRUE(model->open_collection(collection, error)) << error;
    EXPECT_EQ(&model->get_active_tab(), &birdr);
    finish();
    EXPECT_EQ(output.play_count, 0);
    EXPECT_FALSE(clonkr.is_sound_current());

    model->click_tab(birdr);
    ASSERT_TRUE(model->open_sound(sound, error)) << error;
    EXPECT_EQ(&model->get_active_tab(), &clonkr);
    finish();
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(output.playing, clonkr.get_samples());
}

TEST_F(Render_thread_test, a_deleted_sound_does_not_play)
{
    clonkr.add_sound("Second", clonkr.get_synth().default_params());
    ++start_count;
    ASSERT_TRUE(gate.wait_for_starts(start_count));
    clonkr.remove(1); // selects the first
    finish();
    EXPECT_EQ(output.play_count, 1);
    EXPECT_EQ(*clonkr.get_samples(), render(clonkr));
    ++start_count;

    output.reset();
    gate.close();
    edit(0.4);
    clonkr.remove(0);
    finish();
    EXPECT_EQ(clonkr.get_selected_index(), -1);
    EXPECT_EQ(output.play_count, 0);

    gate.close();
    edit(0.5);
    clonkr.clear();
    finish();
    EXPECT_EQ(output.play_count, 0);
}

TEST_F(Render_thread_test, the_sounds_do_not_depend_on_the_time_the_renders_take)
{
    const auto act = [](Collection_model& acted, const auto& next_frame) {
        for (const std::string_view name : {"Footsteppr", "Bfxr", "Footsteppr"}) { // both draw random numbers in a render
            Sound_tab& tab = *acted.find_tab(name);
            acted.click_tab(tab);
            next_frame();
            tab.click_template("randomize_params");
            next_frame();
            tab.play();
            next_frame();
        }
        acted.click_tab(*acted.find_tab("Bfxr"));
        next_frame();
    };
    Recording_output slow_output;
    Collection_model slow{7, slow_output, gate.make_function()};
    act(slow, [&slow]() { slow.take_finished_renders(); }); // no render ends before the last action

    Recording_output quick_output;
    Collection_model quick{7, quick_output};
    act(quick, [&quick]() { ASSERT_TRUE(quick.finish_renders(time_limit)); });

    gate.open();
    ASSERT_TRUE(slow.finish_renders(time_limit));
    EXPECT_EQ(slow.save_collection(), quick.save_collection());
    for (const std::string_view name : {"Footsteppr", "Bfxr"}) {
        EXPECT_EQ(*slow.find_tab(name)->get_samples(), *quick.find_tab(name)->get_samples()) << name;
    }
    EXPECT_EQ(*slow_output.playing, *quick_output.playing);
    EXPECT_GT(quick_output.play_count, slow_output.play_count);
}

TEST_F(Render_thread_test, the_model_ends_with_requests_waiting)
{
    edit(0.4);
    clonkr.change_param("seed", 0.5);
    model->click_tab(birdr);
    std::thread opener{[this]() { gate.open(); }};
    model.reset();
    opener.join();
    EXPECT_EQ(output.play_count, 0);
}

} // namespace bfxr::test
