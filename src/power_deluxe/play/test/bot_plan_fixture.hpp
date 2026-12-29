#pragma once

#include "game_fixture.hpp"

#include "bot.hpp"
#include "player_view.hpp"
#include "production_demands.hpp"
#include "rule_helpers.hpp"

namespace power_deluxe::test {

// Player 0 has its city at 0,4 and knows the hexes within 8 of it; player 1 is far away and unknown
class Bot_plan : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
        state.map  = make_map(40, 32, Terrain_default);
        for (Known_terrain& known : state.known_terrain) {
            known.reset(40, 32);
        }
        set_terrain(home, find_city_terrain(4));
        set_terrain(far_away, find_city_terrain(4));
        state.find_unit(cities[1])  ->location = far_away;
        state.find_unit(infantry[1])->location = far_away;
        learn(home, known_radius);
    }

    void learn(const Tile_coordinate center, const int radius)
    {
        state.map.hex_circle(
            center, 0, radius, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    void add_free_city(const Tile_coordinate position)
    {
        set_terrain(position, find_city_terrain(2));
        state.known_terrain[0].learn(position, state.map.get_terrain_tile(position));
    }

    // Plays the turn of player 0 and then ends the one of player 1
    void play_turn(Bot& bot)
    {
        Player_view view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command   command = bot.next_command(view);
            const Command_result result  = execute(get_tiles(), state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            if (std::holds_alternative<End_round_command>(command)) {
                ASSERT_EQ(execute(get_tiles(), state, 1, End_round_command{}, events), Command_result::ok);
                return;
            }
        }
        ADD_FAILURE() << "the turn does not end";
    }

    // The first command of a turn, which makes the production plan
    [[nodiscard]] auto begin_turn(Bot& bot) -> Game_command
    {
        Player_view view;
        make_player_view(get_tiles(), state, 0, events, view);
        bot.on_view(view);
        return bot.next_command(view);
    }

    [[nodiscard]] auto count_demands(const Bot& bot, const Demand_source source) const -> int
    {
        int count = 0;
        for (const Production_demand& demand : bot.get_production_demands().get_demands()) {
            count += (demand.source == source) ? demand.count : 0;
        }
        return count;
    }

    [[nodiscard]] auto has_own_city_at(const Tile_coordinate position) const -> bool
    {
        return has_own_city(get_tiles(), state, 0, position);
    }

    const Tile_coordinate home        {0, 4};
    const Tile_coordinate far_away    {24, 20};
    const int             known_radius{8};
};

} // namespace power_deluxe::test
