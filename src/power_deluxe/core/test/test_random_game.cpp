#include "game_fixture.hpp"
#include "random_game.hpp"

#include "building.hpp"
#include "rule_helpers.hpp"
#include "vision.hpp"

#include <algorithm>
#include <array>
#include <string>

namespace power_deluxe::test {

namespace {

class Coverage
{
public:
    int                commands{0}; // accepted
    int                refusals{0};
    int                loads   {0};
    int                unloads {0};
    int                nested  {0};
    int                low_units    {0}; // times one was seen
    int                fallen_cities{0}; // times one was seen standing
    std::array<int, event_type_count> events  {};       // for each Event_type
    std::array<int, event_cause_count> causes  {};       // for each Event_cause
};

void check_units(const Game_state& state, Coverage& coverage)
{
    const Tiles& tiles   = get_tiles();
    unit_id_t    last_id = no_unit_id;
    for (const Unit& unit : state.units) {
        const Unit_type& unit_type = tiles.get_unit_type(unit.type);
        ASSERT_GT(unit.id, last_id);
        ASSERT_LT(unit.id, state.next_unit_id);
        last_id = unit.id;
        ASSERT_TRUE(state.map.contains(unit.location));
        ASSERT_GE(unit.move_points, 0);
        ASSERT_GE(unit.fuel, 0);
        ASSERT_GE(unit.ammunition, 0);
        ASSERT_LE(unit.ammunition,  unit_type.ranged_attack_ammo);
        ASSERT_LE(unit.shots_fired, unit_type.ranged_attack_count_per_turn);
        ASSERT_LE(unit.hit_points, unit_type.hit_points);
        ASSERT_LE(unit.move_points, get_mode_values(unit_type, unit.mode).move_points);
        if (unit.mode == Unit_mode::low) {
            ASSERT_TRUE(can_be_low(unit_type, get_terrain_type_at(tiles, state.map, unit.location)));
            ASSERT_EQ(unit.carrier, no_unit_id);
            ++coverage.low_units;
        }
        ASSERT_EQ(unit.building != Building::none, unit.build_turns_left > 0);
        ASSERT_TRUE((unit.building == Building::none) || ((unit.carrier == no_unit_id) && can_build(unit_type, unit.building)));
        ASSERT_LE(unit.experience, 15);
        ASSERT_FALSE(state.players[unit.player].eliminated);

        int cargo_used = 0;
        for (const Unit& other : state.units) {
            if (other.carrier == unit.id) {
                cargo_used += tiles.get_unit_type(other.type).hit_points / 4;
            }
        }
        ASSERT_EQ(unit.cargo_used, cargo_used);
        ASSERT_LE(unit.cargo_used, unit_type.cargo_space);

        if (unit.carrier != no_unit_id) {
            const Unit* carrier = state.find_unit(unit.carrier);
            ASSERT_NE(carrier, nullptr);
            ASSERT_EQ(carrier->player, unit.player);
            ASSERT_TRUE(carrier->location == unit.location);
            ASSERT_FALSE(is_city(tiles, unit));
            ASSERT_FALSE(is_city(tiles, *carrier));
            ASSERT_GT(unit.hit_points, 0);
            coverage.nested += (carrier->carrier != no_unit_id) ? 1 : 0;
            continue;
        }

        // The hex of the unit
        int  unit_count         = 0;
        int  same_battle_type   = 0;
        bool has_city           = false;
        for (const Unit& other : state.units) {
            if ((other.location != unit.location) || (other.carrier != no_unit_id)) {
                continue;
            }
            ASSERT_EQ(other.player, unit.player);
            ++unit_count;
            has_city          = has_city || is_city(tiles, other);
            same_battle_type += (tiles.get_unit_type(other.type).battle_type == unit_type.battle_type) ? 1 : 0;
        }
        ASSERT_LE(unit_count, 14);
        ASSERT_TRUE(has_city || (same_battle_type == 1));
        if (unit.hit_points <= 0) {
            ASSERT_TRUE(is_city(tiles, unit));
            ASSERT_GT(unit_count, 1);
            ++coverage.fallen_cities;
        }
    }
}

void check_players(const Game_state& state)
{
    int players_left = 0;
    for (int player = 0; player < state.get_player_count(); ++player) {
        const int unit_count = state.get_unit_count(player);
        ASSERT_LE(unit_count, max_unit_count);
        ASSERT_EQ(unit_count == 0, state.players[player].eliminated);
        players_left += (unit_count > 0) ? 1 : 0;
    }
    ASSERT_GE(players_left, 1);
    ASSERT_EQ(players_left == 1, state.winner != no_player);
    if (state.winner == no_player) {
        ASSERT_FALSE(state.players[state.current_player].eliminated);
    }
}

void check_witnesses(const Game_state& state, Player_vision& vision)
{
    for (int player = 0; player < state.get_player_count(); ++player) {
        compute_vision(get_tiles(), state, player, vision);
        for (const Unit& unit : state.units) {
            const bool sees = (get_witness_mask(get_tiles(), state, unit) & (1u << static_cast<uint32_t>(player))) != 0u;
            ASSERT_EQ(sees, (unit.player == player) || vision.is_enemy_visible(unit.id));
        }
    }
}

void check_events(const Game_state& state, const std::vector<Game_event>& events, Coverage& coverage)
{
    for (const Game_event& event : events) {
        ++coverage.events[static_cast<std::size_t>(event.type)];
        ++coverage.causes[static_cast<std::size_t>(event.cause)];
        ASSERT_NE(event.player, no_player);
        ASSERT_TRUE(is_known_to(event, event.player) || (event.type == Event_type::terrain_damaged));
        if (event.type == Event_type::terrain_damaged) {
            ASSERT_EQ(count_hex_units(state, event.location), 0);
            ASSERT_EQ(get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(event.location)), event.amount);
        }
        if (event.type == Event_type::unit_destroyed) {
            ASSERT_EQ(state.find_unit(event.unit), nullptr);
            ASSERT_NE(event.cause, Event_cause::none);
        }
        ASSERT_EQ(is_battle(event.type), !event.participants.empty());
        if (event.type == Event_type::unit_damaged) {
            ASSERT_GT(event.amount, 0);
        }
    }
}

constexpr int attempt_count = 40000;

void play(const uint64_t seed, const int player_count, const Start start, Game_state& state, Coverage& coverage)
{
    state = make_random_game_state(seed, player_count, start);
    Random                  random{seed + 1000};
    std::vector<Game_event> events;
    Player_vision           vision;
    for (int attempt = 0; (attempt < attempt_count) && (state.winner == no_player); ++attempt) {
        const Game_command command = make_random_command_of_any_kind(state, start, random);
        const bool         compare = (attempt % 50) == 0;
        const Game_state   before  = compare ? state : Game_state{};
        if (execute(get_tiles(), state, state.current_player, command, events) != Command_result::ok) {
            ++coverage.refusals;
            ASSERT_TRUE(events.empty());
            ASSERT_TRUE(!compare || (state == before));
            continue;
        }
        ++coverage.commands;
        coverage.loads   += std::holds_alternative<Load_command  >(command) ? 1 : 0;
        coverage.unloads += std::holds_alternative<Unload_command>(command) ? 1 : 0;
        ASSERT_NO_FATAL_FAILURE(check_events (state, events, coverage)) << "attempt " << attempt;
        ASSERT_NO_FATAL_FAILURE(check_units  (state, coverage))         << "attempt " << attempt;
        ASSERT_NO_FATAL_FAILURE(check_players(state))                   << "attempt " << attempt;
        if (compare) {
            ASSERT_NO_FATAL_FAILURE(check_witnesses(state, vision))     << "attempt " << attempt;
        }
    }
}

}

TEST(Random_game, the_state_stays_consistent)
{
    Coverage coverage;
    for (const Start start : {Start::with_city, Start::without_city}) {
        for (int player_count = 2; player_count <= 4; ++player_count) {
            const uint64_t seed = uint64_t{30} + static_cast<uint64_t>(player_count);
            Game_state     state;
            play(seed, player_count, start, state, coverage);
            if (HasFatalFailure()) {
                return;
            }
            // The same seed and commands give the same game
            Coverage   replay_coverage;
            Game_state replayed_state;
            play(seed, player_count, start, replayed_state, replay_coverage);
            EXPECT_TRUE(replayed_state == state) << player_count << " players";
        }
    }
    RecordProperty("commands",      coverage.commands);
    RecordProperty("loads",         coverage.loads);
    RecordProperty("unloads",       coverage.unloads);
    RecordProperty("nested",        coverage.nested);
    RecordProperty("fallen_cities", coverage.fallen_cities);
    RecordProperty("low_units",     coverage.low_units);
    for (std::size_t i = 0; i < coverage.events.size(); ++i) {
        RecordProperty("event_" + std::to_string(i), coverage.events[i]);
    }
    for (std::size_t i = 0; i < coverage.causes.size(); ++i) {
        RecordProperty("cause_" + std::to_string(i), coverage.causes[i]);
    }
    // The games reach every kind of event
    EXPECT_GT(coverage.commands,      5000);
    EXPECT_GT(coverage.loads,         0);
    EXPECT_GT(coverage.unloads,       0);
    EXPECT_GT(coverage.nested,        0);
    EXPECT_GT(coverage.fallen_cities, 0);
    EXPECT_GT(coverage.low_units,     0);
    for (const int count : coverage.events) {
        EXPECT_GT(count, 0);
    }
    for (std::size_t i = 0; i < coverage.causes.size(); ++i) {
        const Event_cause cause = static_cast<Event_cause>(i);
        // The first is no random command, the second needs the parameter (test_turn_limit.cpp), the others need bridges (test_building.cpp)
        if ((cause != Event_cause::resigned) && (cause != Event_cause::turn_limit) && (cause != Event_cause::no_bridge_end) && (cause != Event_cause::unit_could_not_stay)) {
            EXPECT_GT(coverage.causes[i], 0) << i;
        }
    }
}

} // namespace power_deluxe::test
