#include "render_gate.hpp"

#include "erhe_bfxr/synth.hpp"
#include "erhe_bfxr/synth_registry.hpp"

#include <gtest/gtest.h>

namespace bfxr::test {

namespace {

[[nodiscard]] auto make_request(const std::string& synth_name, const std::uint32_t random_seed) -> Render_request
{
    return Render_request{
        .synth_name  = synth_name,
        .params      = erhe::bfxr::make_synth(synth_name)->default_params(),
        .random_seed = random_seed
    };
}

class Renderer_test : public testing::Test
{
protected:
    // The destructor of the renderer waits for the render that runs
    void TearDown() override { gate.open(); }

    void submit(const std::string& synth_name, const std::uint32_t random_seed)
    {
        renderer.submit(make_request(synth_name, random_seed));
    }

    // Holds the worker in a render of Birdr with the seed 1
    void hold()
    {
        gate.close();
        submit("Birdr", 1);
        ASSERT_TRUE(gate.wait_for_starts(1));
    }

    void finish()
    {
        gate.open();
        ASSERT_TRUE(renderer.wait_until_idle(time_limit));
        renderer.take_finished(results);
    }

    using Starts = std::vector<Render_gate::Start>;

    Render_gate                gate;
    Sound_renderer             renderer{gate.make_function()};
    std::vector<Render_result> results;
};

} // anonymous namespace

TEST_F(Renderer_test, the_seed_decides_the_random_numbers_of_a_render)
{
    const std::vector<float> samples = render_samples(make_request("Footsteppr", 1));
    EXPECT_EQ(render_samples(make_request("Footsteppr", 1)), samples);
    EXPECT_NE(render_samples(make_request("Footsteppr", 2)), samples);

    submit("Footsteppr", 1);
    finish();
    ASSERT_EQ(results.size(), 1u);
    EXPECT_EQ(results[0].synth_name, "Footsteppr");
    EXPECT_EQ(*results[0].samples, samples);
    EXPECT_GE(results[0].silhouette.size(), 2u * Sound_renderer::waveform_bar_count);

    renderer.take_finished(results);
    EXPECT_TRUE(results.empty());
}

TEST_F(Renderer_test, a_newer_request_replaces_a_waiting_one_and_overtakes_a_running_one)
{
    hold();
    submit("Birdr", 2);
    submit("Birdr", 3);
    EXPECT_FALSE(renderer.wait_until_idle(std::chrono::milliseconds{0}));
    finish();
    EXPECT_EQ(gate.get_starts(), (Starts{{"Birdr", 1}, {"Birdr", 3}}));
    EXPECT_EQ(results.size(), 1u);
}

TEST_F(Renderer_test, a_newer_request_replaces_a_finished_one)
{
    submit("Birdr", 1);
    ASSERT_TRUE(renderer.wait_until_idle(time_limit));
    submit("Birdr", 2);
    finish();
    EXPECT_EQ(gate.get_starts().size(), 2u);
    EXPECT_EQ(results.size(), 1u);
}

TEST_F(Renderer_test, the_newest_request_goes_first)
{
    hold();
    submit("Clonkr", 1);
    submit("Pluckr", 1);
    submit("Fractr", 1);
    renderer.move_to_front("Clonkr");
    renderer.move_to_front("Birdr"); // it runs
    finish();
    EXPECT_EQ(gate.get_starts(), (Starts{{"Birdr", 1}, {"Clonkr", 1}, {"Fractr", 1}, {"Pluckr", 1}}));
    EXPECT_EQ(results.size(), 4u);
}

TEST_F(Renderer_test, nothing_that_waits_starts_after_close)
{
    hold();
    submit("Birdr", 2);
    submit("Clonkr", 1);
    renderer.close();
    finish();
    EXPECT_EQ(gate.get_starts().size(), 1u);
}

} // namespace bfxr::test
