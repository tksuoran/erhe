#pragma once

#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_setup.hpp"
#include "game_state.hpp"
#include "tiles.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace power_deluxe::test {

constexpr unit_t Unit_settler       = 1; // the start unit of the unit types of the tests
constexpr unit_t infantry_unit_type = 2;

[[nodiscard]] auto get_tiles        () -> const Tiles&; // res/power_deluxe with the unit types of the tests (doc/power_deluxe.md "Unit types of the tests")
[[nodiscard]] auto get_shared_tiles () -> const std::shared_ptr<const Tiles>&; // the same ones
[[nodiscard]] auto make_other_tiles () -> std::shared_ptr<const Tiles>; // with other values of some units and of the plain
[[nodiscard]] auto make_map         (int width, int height, terrain_t terrain) -> Map;
[[nodiscard]] auto find_city_terrain(int city_size) -> terrain_t;

// Plain 20 x 16 map, two players, turn 1. Each player has one city and one infantry in it.
class Game_fixture : public testing::Test
{
protected:
    void SetUp() override;

    void make_game(int player_count);

    // Sends the command and expects that a refusal changes nothing
    [[nodiscard]] auto send(int player, const Game_command& command) -> Command_result;

    [[nodiscard]] auto get_city_location(int player) const -> Tile_coordinate;

    auto add        (int player, unit_t type, Tile_coordinate position) -> unit_id_t;
    void set_terrain(Tile_coordinate position, terrain_t terrain);
    void load       (unit_id_t carrier, unit_id_t unit); // without the checks and costs of the command

    [[nodiscard]] auto count_events(Event_type type) const -> int;
    [[nodiscard]] auto find_event  (Event_type type, unit_id_t unit) const -> Game_event; // fails the test when there is none

    Game_state              state;
    std::vector<Game_event> events;   // of the last command
    std::vector<unit_id_t>  cities;   // for each player
    std::vector<unit_id_t>  infantry; // for each player
};

} // namespace power_deluxe::test
