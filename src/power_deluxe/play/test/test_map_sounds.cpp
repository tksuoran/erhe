#include "game_fixture.hpp"

#include "coordinate.hpp"
#include "game_state.hpp"
#include "map_animation.hpp"
#include "map_sounds.hpp"
#include "tiles.hpp"
#include "view_step.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe::test {

namespace {

[[nodiscard]] auto get_type(const std::string_view name) -> unit_t
{
    const Tiles& tiles = get_tiles();
    for (unit_t type = 0; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        if (tiles.get_unit_type(type).name == name) {
            return type;
        }
    }
    ADD_FAILURE() << "no unit type " << name;
    return 0;
}

[[nodiscard]] auto get_name(const Sound& sound) -> std::string
{
    return std::string{sound_effects[sound.effect].name};
}

}

// What a device would get
class Sound_log : public ISound_output
{
public:
    void start_loop(const Sound& sound) override
    {
        loop = sound;
        ++loop_count;
    }

    void stop_loop() override
    {
        loop.reset();
    }

    void start_explosion(const std::size_t slot, const Sound& sound) override
    {
        EXPECT_EQ(get_name(sound), "xpl4");
        slots.push_back(slot);
    }

    void set_volume(const float new_volume) override
    {
        volume = new_volume;
    }

    std::optional<Sound>     loop;
    int                      loop_count{0};
    std::vector<std::size_t> slots;
    float                    volume{-1.0f};
};

class Map_sounds_test : public testing::Test
{
protected:
    void SetUp() override
    {
        step.terrain        = &map;
        step.is_all_visible = true;
        sounds.set_settings(settings);
        update(0.0);
    }

    // A frame, with the step when it has events or its units have moved
    void update(const double seconds)
    {
        now += seconds;
        animation.set_time(now);
        sounds   .set_time(now);
        if (has_step) {
            animation.add_step(step, step_kind);
            step.events.clear();
            step_kind = Step_kind::next;
            has_step  = false;
        }
        sounds.update(animation);
        animation.clear_moments();
    }

    void add(const unit_id_t id, const Tile_coordinate location, const unit_t type)
    {
        step.units.push_back(Unit_place{.id = id, .player = 0, .type = type, .location = location});
        step_kind = Step_kind::jump;
        has_step  = true;
    }

    void move(const std::size_t index)
    {
        step.units[index].location = map.neighbor(step.units[index].location, direction_south);
        has_step = true;
    }

    void damage(const std::size_t index)
    {
        const Unit_place& unit = step.units[index];
        step.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = unit.player, .unit = unit.id, .unit_type = unit.type, .location = unit.location});
        has_step = true;
    }

    [[nodiscard]] auto get_loop() const -> std::string
    {
        EXPECT_EQ(output.loop.has_value(), sounds.get_loop().has_value());
        return output.loop.has_value() ? get_name(output.loop.value()) : std::string{};
    }

    Map           map{make_map(20, 16, 3)};
    double        now{10.0};
    View_step     step;
    Step_kind     step_kind{Step_kind::jump};
    bool          has_step{false};
    View_settings settings;
    Sound_log     output;
    Map_animation animation{get_shared_tiles()};
    Map_sounds    sounds{get_shared_tiles(), output};
    Unit          infantry{.id = 1, .type = get_type("Infantry")};
    Unit          settler {.id = 2, .type = get_type("Settler")};
    Unit          bomber  {.id = 3, .type = get_type("Bomber")};
};

TEST_F(Map_sounds_test, pitch_of_each_unit_type_is_that_of_the_amiga)
{
    class Expected
    {
    public:
        const char* unit;
        const char* effect;
        int         period; // 125 + Frequ * 20 of unit_types_v2.json
    };
    // Names of LoadSound in 8037.txt, periods computed by hand
    const std::vector<Expected> expected{
        {"Settler",       "march",   1725}, {"Infantry",   "march",   1325}, {"Parachute",  "march",   1685}, {"AntiTank",      "march",   1645},
        {"Engineers",     "march",   1605}, {"Mech Inf",   "mechinf",  685}, {"Panzer",     "gnd",     2125}, {"H. Panzer",     "gnd",     2665},
        {"Buggy",         "air",     2665}, {"Fighter",    "air",      565}, {"Bomber",     "air",      825}, {"AtFighter",     "mechinf",  385},
        {"AtBomber",      "motor0",   725}, {"Air Transport", "air",   925}, {"HeliChop",   "chop1",   1665}, {"T.Boat",        "mechinf", 1025},
        {"Destroyer",     "sea",     1125}, {"Cruiser",    "sea",     1525}, {"Carrier",    "sea",     1825}, {"BattleShip",    "sea",     2665},
        {"Transport",     "sea",     1325}, {"Submarine",  "uwd",      925}, {"Light AA",   "mechinf",  725}, {"Heavy AA",      "mechinf",  805},
        {"Artillery",     "gnd",     2325}, {"Heavy Gun",  "gnd",     2525}, {"Coast Gun",  "mechinf", 2665}, {"City 1",        "deep",     525},
        {"City 2",        "deep",     565}, {"City 3",     "deep",     605}, {"City 4",     "deep",     685}, {"Oil Rig",       "motor0",  2665}
    };
    for (const Expected& entry : expected) {
        const std::optional<Sound> sound = get_unit_sound(get_tiles().get_unit_type(get_type(entry.unit)));
        ASSERT_TRUE(sound.has_value()) << entry.unit;
        EXPECT_EQ(get_name(sound.value()), entry.effect) << entry.unit;
        EXPECT_DOUBLE_EQ(sound.value().sample_rate, 3546895.0 / entry.period) << entry.unit;
    }
    EXPECT_EQ(get_name(get_explosion_sound()), "xpl4");
    EXPECT_DOUBLE_EQ(get_explosion_sound().sample_rate, 3546.895);
}

TEST_F(Map_sounds_test, numbers_of_the_effects)
{
    Unit_type type;
    for (const Sound_effect& effect : sound_effects) {
        EXPECT_TRUE(std::filesystem::exists(std::filesystem::path{POWER_DELUXE_TEST_RESOURCE_DIR} / "sounds" / (std::string{effect.name} + ".wav"))) << effect.name;
        type.audio_loop = effect.number;
        ASSERT_TRUE(get_unit_sound(type).has_value());
        EXPECT_EQ(get_name(get_unit_sound(type).value()), effect.name);
    }
    type.audio_loop = 4;
    EXPECT_FALSE(get_unit_sound(type).has_value());
    type.audio_loop      = 1;
    type.audio_frequency = -100;
    EXPECT_DOUBLE_EQ(get_unit_sound(type).value().sample_rate, 3546895.0 / 124.0);
}

TEST_F(Map_sounds_test, the_selected_unit_loops_until_the_player_can_not_command_it)
{
    EXPECT_EQ(get_loop(), "");
    sounds.select(&infantry);
    EXPECT_EQ(get_loop(), "march");
    EXPECT_EQ(output.loop_count, 1);
    sounds.select(&infantry); // another view with the same selection
    for (int i = 0; i < 100; ++i) {
        update(0.02);
    }
    EXPECT_EQ(output.loop_count, 1);

    const Unit other{.id = 9, .type = infantry.type};
    sounds.select(&other);
    EXPECT_EQ(output.loop_count, 2); // the same pitch, and a new start
    const double rate = output.loop.value().sample_rate;
    sounds.select(&settler);
    EXPECT_EQ(output.loop_count, 3);
    EXPECT_EQ(get_loop(), "march");
    EXPECT_LT(output.loop.value().sample_rate, rate);

    sounds.select(nullptr);
    EXPECT_EQ(get_loop(), "");
    EXPECT_EQ(sounds.get_played_count(), 3u);
    EXPECT_EQ(sounds.get_played(2).use, Sound_use::loop);

    sounds.select(&bomber);
    EXPECT_EQ(get_loop(), "air");
    sounds.start(Listener::player); // the game ends
    EXPECT_EQ(get_loop(), "");
}

TEST_F(Map_sounds_test, a_battle_interrupts_the_loop)
{
    add(infantry.id, Tile_coordinate{5, 5}, infantry.type);
    add(settler.id,  Tile_coordinate{5, 6}, settler.type);
    update(0.1);
    sounds.select(&infantry);
    EXPECT_EQ(get_loop(), "march");
    move(0);
    for (int i = 0; i < 20; ++i) { // a move does not
        update(0.01);
        EXPECT_EQ(get_loop(), "march");
    }
    EXPECT_EQ(output.loop_count, 1);

    update(1.0);
    damage(0);
    damage(1);
    update(0.01);
    EXPECT_EQ(get_loop(), "");
    EXPECT_EQ(output.slots.size(), 1u);
    while (animation.is_running()) {
        EXPECT_EQ(get_loop(), "");
        update(0.01);
    }
    EXPECT_EQ(output.slots.size(), 2u); // one for each unit
    EXPECT_EQ(get_loop(), "march");
    EXPECT_EQ(output.loop_count, 2);

    // A click that ends the animation ends the silence
    update(1.0);
    damage(0);
    update(0.01);
    EXPECT_EQ(get_loop(), "");
    animation.finish();
    update(0.01);
    EXPECT_EQ(get_loop(), "march");
}

TEST_F(Map_sounds_test, a_burst_of_explosions)
{
    for (unit_id_t id = 1; id <= 30; ++id) {
        add(id, Tile_coordinate{static_cast<coordinate_t>(id % 20), static_cast<coordinate_t>(2 * (id / 20))}, infantry.type);
    }
    update(0.1);
    // 60 battles in a second: the pictures overlap, the sounds do not add up
    std::vector<double> starts;
    for (int i = 0; i < 60; ++i) {
        damage(static_cast<std::size_t>(i % 30));
        damage(static_cast<std::size_t>((i + 1) % 30));
        update(1.0 / 60.0);
        while (starts.size() < output.slots.size()) {
            starts.push_back(now);
        }
    }
    EXPECT_GT(starts.size(), 8u);
    EXPECT_LE(starts.size(), 21u);
    for (std::size_t i = 1; i < starts.size(); ++i) {
        EXPECT_GE(starts[i] - starts[i - 1], Map_sounds::explosion_distance_s - 1.0e-9);
        EXPECT_EQ(output.slots[i], (output.slots[i - 1] + 1) % Map_sounds::explosion_slot_count); // the oldest gives way
    }
    const std::set<std::size_t> used{output.slots.begin(), output.slots.end()};
    EXPECT_EQ(used.size(), Map_sounds::explosion_slot_count);
    EXPECT_GE(sounds.get_played_count(), starts.size());
}

TEST_F(Map_sounds_test, an_observer_hears_the_units_that_move)
{
    sounds.start(Listener::observer);
    add(infantry.id, Tile_coordinate{5, 5}, infantry.type);
    add(bomber.id,   Tile_coordinate{9, 5}, bomber.type);
    update(0.1);
    sounds.select(&infantry); // to look at
    EXPECT_EQ(get_loop(), "");

    move(0);
    update(0.5);
    EXPECT_EQ(get_loop(), "march");
    update(0.25); // its slide has ended, the next one joins
    EXPECT_EQ(get_loop(), "march");
    move(0);
    update(0.05);
    update(0.2);
    EXPECT_EQ(get_loop(), "march");
    EXPECT_EQ(output.loop_count, 1);
    move(1);
    update(0.5);
    EXPECT_EQ(get_loop(), "air"); // the last one that began
    update(0.25);
    EXPECT_EQ(get_loop(), "air");
    update(0.11);
    EXPECT_EQ(get_loop(), "");

    damage(0);
    update(0.5);
    EXPECT_EQ(output.slots.size(), 1u);
}

TEST_F(Map_sounds_test, a_player_does_not_hear_the_moves_of_others)
{
    add(infantry.id, Tile_coordinate{5, 5}, infantry.type);
    update(0.1);
    move(0);
    update(0.5);
    EXPECT_TRUE(animation.is_running());
    EXPECT_EQ(get_loop(), "");
}

TEST_F(Map_sounds_test, mute_volume_and_no_animation)
{
    EXPECT_FLOAT_EQ(output.volume, 0.7f);
    add(infantry.id, Tile_coordinate{5, 5}, infantry.type);
    update(0.1);
    sounds.select(&infantry);
    settings.volume = 20;
    sounds.set_settings(settings);
    EXPECT_FLOAT_EQ(output.volume, 0.2f);
    EXPECT_EQ(output.loop_count, 1);

    const View_settings muted {.sound = Sound_mode::off, .volume = 20};
    const View_settings silent{.volume = 0};
    for (const View_settings& quiet : {muted, silent}) {
        const int loop_count = output.loop_count;
        sounds.set_settings(quiet);
        EXPECT_EQ(output.volume, 0.0f);
        EXPECT_EQ(get_loop(), "");
        damage(0);
        update(1.0);
        EXPECT_TRUE(output.slots.empty());
        EXPECT_EQ(output.loop_count, loop_count);
        animation.finish();
        sounds.set_settings(settings);
        update(1.0);
        EXPECT_EQ(get_loop(), "march");
        EXPECT_EQ(output.loop_count, loop_count + 1);
    }

    // Without the animation the explosion is heard
    settings.animation = Animation_mode::off;
    animation.set_settings(settings);
    sounds   .set_settings(settings);
    damage(0);
    update(1.0);
    EXPECT_EQ(output.slots.size(), 1u);
    EXPECT_EQ(get_loop(), "march");
}

} // namespace power_deluxe::test
