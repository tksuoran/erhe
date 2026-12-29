#include "game_fixture.hpp"

#include "file_util.hpp"

#include <algorithm>
#include <cstdlib>
#include <span>
#include <stdexcept>

namespace power_deluxe::test {

auto get_tiles() -> const Tiles&
{
    return *get_shared_tiles();
}

namespace {

// The rules are tested against fixed unit values, not against the balance of the shipped ones
[[nodiscard]] auto make_test_tiles() -> std::shared_ptr<const Tiles>
{
    const char* const unit_types = std::getenv("POWER_DELUXE_TEST_UNIT_TYPES"); // "shipped", or the path of a unit types file
    const Tiles       shipped{POWER_DELUXE_TEST_RESOURCE_DIR};
    if ((unit_types != nullptr) && (std::string{unit_types} == "shipped")) {
        return std::make_shared<const Tiles>(shipped);
    }
    std::vector<Definition_text> texts = shipped.get_definition_texts();
    const std::string            path  = (unit_types != nullptr) ? std::string{unit_types} : std::string{POWER_DELUXE_TEST_UNIT_TYPES};
    for (Definition_text& text : texts) {
        if (text.name == "unit_types_v2.json") {
            text.text = read_file_string(path.c_str());
        }
    }
    std::string                        error;
    const std::shared_ptr<const Tiles> tiles = make_tiles(std::span<const Definition_text>{texts}, error);
    if (!tiles) {
        throw std::runtime_error{"The unit types of the tests in " + path + " are refused: " + error};
    }
    return tiles;
}

}

auto get_shared_tiles() -> const std::shared_ptr<const Tiles>&
{
    static const std::shared_ptr<const Tiles> tiles = make_test_tiles();
    return tiles;
}

auto make_other_tiles() -> std::shared_ptr<const Tiles>
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(infantry_unit_type).hit_points      += 7;
    tiles.get_unit_type(infantry_unit_type).production_time += 2;
    tiles.get_unit_type(7).attack[1]                        += 4; // Panzer
    tiles.get_unit_type(7).move_points[0]                   += 15;
    tiles.get_terrain_type(Terrain_default).move_cost        = 9;
    std::string                        error;
    const std::shared_ptr<const Tiles> other = copy_for_game(tiles, error);
    EXPECT_NE(other, nullptr) << error;
    return other;
}

auto make_map(const int width, const int height, const terrain_t terrain) -> Map
{
    Map map;
    map.reset(width, height);
    map.for_each_tile(
        [&map, terrain](const Tile_coordinate position) -> void {
            map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(terrain));
        }
    );
    return map;
}

auto find_city_terrain(const int city_size) -> terrain_t
{
    const Tiles& tiles = get_tiles();
    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(tiles.get_terrain_type_count()); ++terrain) {
        if (tiles.get_terrain_type(terrain).city_size == city_size) {
            return terrain;
        }
    }
    ADD_FAILURE() << "no terrain has city size " << city_size;
    return 0;
}

void Game_fixture::SetUp()
{
    make_game(2);
}

void Game_fixture::make_game(const int player_count)
{
    const Tiles& tiles = get_tiles();
    state     = Game_state{};
    state.map = make_map(20, 16, Terrain_default);
    cities  .clear();
    infantry.clear();
    for (int player = 0; player < player_count; ++player) {
        state.players.push_back(
            Player{
                .name       = "Player " + std::to_string(player + 1),
                .technology = state.parameters.starting_technology
            }
        );
        const Tile_coordinate location = get_city_location(player);
        state.map.set_terrain_tile(location, tiles.get_terrain_tile_from_terrain(find_city_terrain(4)));
        cities  .push_back(state.add_unit(tiles, player, tiles.get_city_unit_type(4), location));
        infantry.push_back(state.add_unit(tiles, player, infantry_unit_type, location));
    }
}

auto Game_fixture::send(const int player, const Game_command& command) -> Command_result
{
    const Game_state     before = state;
    const Command_result result = execute(get_tiles(), state, player, command, events);
    if (result != Command_result::ok) {
        EXPECT_TRUE(state == before) << c_str(result);
        EXPECT_TRUE(events.empty())  << c_str(result);
    }
    return result;
}

auto Game_fixture::add(const int player, const unit_t type, const Tile_coordinate position) -> unit_id_t
{
    return state.add_unit(get_tiles(), player, type, position);
}

void Game_fixture::set_terrain(const Tile_coordinate position, const terrain_t terrain)
{
    state.map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(terrain));
}

void Game_fixture::load(const unit_id_t carrier, const unit_id_t unit)
{
    state.find_unit(unit)->carrier        = carrier;
    state.find_unit(unit)->location       = state.find_unit(carrier)->location;
    state.find_unit(carrier)->cargo_used += get_tiles().get_unit_type(state.find_unit(unit)->type).hit_points / 4;
}

auto Game_fixture::count_events(const Event_type type) const -> int
{
    return static_cast<int>(std::count_if(events.begin(), events.end(), [type](const Game_event& event) -> bool { return event.type == type; }));
}

auto Game_fixture::find_event(const Event_type type, const unit_id_t unit) const -> Game_event
{
    for (const Game_event& event : events) {
        if ((event.type == type) && (event.unit == unit)) {
            return event;
        }
    }
    ADD_FAILURE() << "no such event of unit " << unit;
    return Game_event{};
}

auto Game_fixture::get_city_location(const int player) const -> Tile_coordinate
{
    return Tile_coordinate{static_cast<coordinate_t>(5 * player), 4};
}

} // namespace power_deluxe::test
