#include "golden.hpp"
#include "parity.hpp"

#include "erhe_bfxr/preset_synth.hpp"

#include <gtest/gtest.h>

namespace erhe::bfxr::test {

namespace {

// The base classes alone, on the definition of a real synth
template <typename Base>
class Plain_synth : public Base
{
public:
    using Base::Base;

    auto render(Random& math_random) const -> std::vector<float> override
    {
        return {static_cast<float>(math_random())};
    }
};

} // anonymous namespace

TEST(Synth, set_param_keeps_values_valid)
{
    Plain_synth<Synth> synth{"Transfxr"};
    synth.set_param("duration", 99.0, Locks::ignore);
    EXPECT_EQ(synth.get_number("duration"), 4.0);
    synth.set_param("duration", "long", Locks::ignore);
    EXPECT_EQ(synth.get_number("duration"), synth.param_default("duration").as_number());
    synth.set_param("waveType", 99, Locks::ignore);
    EXPECT_EQ(synth.get_number("waveType"), 0.0);
    synth.set_param("pitch", Transition{.start = 2.0, .end = js::nan, .curve = "None"}, Locks::ignore);
    const Parameter_value defaults = synth.param_default("pitch");
    EXPECT_EQ(
        *synth.get_params().find_transition("pitch"),
        (Transition{.start = 1.0, .end = defaults.find_transition()->end, .curve = defaults.find_transition()->curve})
    );

    Plain_synth<Preset_synth> mix{"Mixr"};
    mix.set_param("sources", std::string(60001, 'x'), Locks::ignore);
    EXPECT_EQ(mix.get_params().get_text("sources").size(), 60000u);
    mix.set_param("sources", 1.0, Locks::ignore);
    EXPECT_EQ(mix.get_params().get_text("sources"), "[]");
}

TEST(Synth, locks)
{
    Plain_synth<Preset_synth> synth{"Birdr"};
    synth.set_locked_param("masterVolume", false);
    EXPECT_TRUE(synth.locked_param("masterVolume"));
    synth.set_locked_param("pitch", true);
    const double pitch = synth.get_number("pitch");
    synth.set_param("pitch", 0.0, Locks::respect);
    EXPECT_EQ(synth.get_number("pitch"), pitch);
    synth.set_param("pitch", 0.0, Locks::ignore);
    EXPECT_EQ(synth.get_number("pitch"), 0.0);
}

TEST(Synth, only_the_first_base_class_keeps_unknown_parameters)
{
    Params params;
    params.set("unknown", 1);
    params.set("masterVolume", 7);

    Plain_synth<Synth> synth{"Bfxr"};
    synth.apply_params(params, Locks::ignore);
    EXPECT_TRUE(synth.get_params().contains("unknown"));
    EXPECT_EQ(synth.get_number("masterVolume"), 7.0);
    synth.sanitize_params(params);
    EXPECT_FALSE(synth.get_params().contains("unknown"));
    EXPECT_EQ(synth.get_number("masterVolume"), 1.0);

    Plain_synth<Preset_synth> preset{"Birdr"};
    preset.apply_params(params, Locks::ignore);
    EXPECT_FALSE(preset.get_params().contains("unknown"));
    EXPECT_EQ(preset.get_number("masterVolume"), 1.0);
}

TEST(Synth, lerp_moves_ranges_only)
{
    Plain_synth<Preset_synth> synth{"Birdr"};
    Params params;
    params.set("pitch", 1.0);
    params.set("voice", 3);
    params.set("masterVolume", 1.0);
    synth.set_param("pitch", 0.5, Locks::ignore);
    synth.lerp_params(params, 0.5);
    EXPECT_EQ(synth.get_number("pitch"), 0.75);
    EXPECT_EQ(synth.get_number("voice"), 0.0);
    EXPECT_EQ(synth.get_number("masterVolume"), 0.5);
}

TEST(Synth, a_set_parameter_outdates_the_sound)
{
    Plain_synth<Preset_synth> synth{"Birdr"};
    Random                    math_random{1};
    EXPECT_FALSE(synth.is_sound_current());
    synth.generate_sound(math_random);
    EXPECT_TRUE(synth.is_sound_current());
    synth.set_param("pitch", synth.get_number("pitch"), Locks::ignore);
    EXPECT_FALSE(synth.is_sound_current());
    synth.generate_sound(math_random);
    EXPECT_TRUE(synth.is_sound_current());
    EXPECT_EQ(synth.get_sound()->size(), 1u);
}

TEST(Synth, the_sound_is_compared_as_json_text)
{
    Plain_synth<Synth> synth{"Bfxr"};
    Random             math_random{1};
    Params             params = synth.get_params();
    params.set("frequency_start", js::nan);
    synth.set_params(params);
    synth.generate_sound(math_random);
    EXPECT_TRUE(synth.is_sound_current());
    params.set("frequency_start", 0.5);
    synth.set_params(params);
    EXPECT_FALSE(synth.is_sound_current());
}

// The Pickup/Coin preset of Bfxr comes from a .bcol file and runs without a line of Bfxr's own
TEST(Synth, bcol_template_matches_javascript)
{
    const Synth_definition& definition = get_definitions().get_synth("Bfxr");
    int                     count      = 0;
    for (const Golden_case& golden : load_golden_cases(definition)) {
        if (golden.id.starts_with("preset/generate_pickup_coin/")) {
            const std::optional<std::string> difference = compare_generated(definition, golden, run_steps(definition, golden));
            EXPECT_FALSE(difference.has_value()) << golden.id << ": " << difference.value_or("");
            ++count;
        }
    }
    EXPECT_EQ(count, 8);
}

} // namespace erhe::bfxr::test
