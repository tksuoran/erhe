#include "game_fixture.hpp"

#include "vision.hpp"

#include <algorithm>
#include <array>
#include <string>

namespace hextiles::test {

namespace {

constexpr terrain_t coast_terrain = 6;
constexpr terrain_t swamp_terrain = 8; // threat 25

enum class Start : unsigned int {
    with_city = 0,
    without_city // nobody captures one and all units can meet, so the game ends
};

class Coverage
{
public:
    int                commands{0}; // accepted
    int                refusals{0};
    int                loads   {0};
    int                unloads {0};
    int                nested  {0};
    int                fallen_cities{0}; // times one was seen standing
    std::array<int, 7> events  {};       // for each Event_type
    std::array<int, 6> causes  {};       // for each Event_cause
};

// Stripes of plain and coast, with some swamp
auto make_random_game_state(const uint64_t seed, const int player_count, const Start start) -> Game_state
{
    Map map = make_map(20, 20, Terrain_default);
    map.for_each_tile(
        [&map, start](const Tile_coordinate position) -> void {
            if ((start == Start::with_city) && ((position.x % 10) >= 5)) {
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(coast_terrain));
            } else if (((position.x + (3 * position.y)) % 7) == 0) {
                map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(swamp_terrain));
            }
        }
    );
    Game_parameters parameters;
    parameters.seed                  = seed;
    parameters.coastal_city_count    = (start == Start::with_city) ? 6 : 0;
    parameters.land_city_count       = 4;
    parameters.minimum_city_distance = 4;
    parameters.protection_turn_count = 2;
    parameters.starting_technology   = 60;
    parameters.production_factor     = 10;
    std::vector<std::string> names;
    for (int player = 0; player < player_count; ++player) {
        names.push_back("Player " + std::to_string(player + 1));
    }
    Game_state state;
    EXPECT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    for (int player = 0; player < player_count; ++player) {
        const Unit* city = std::find_if(
            state.units.data(),
            state.units.data() + state.units.size(),
            [player](const Unit& unit) -> bool { return unit.player == player; }
        );
        const unit_id_t       city_id  = city->id;
        const Tile_coordinate location = city->location;
        std::vector<Tile_coordinate> hexes;
        state.map.hex_circle(location, 0, 2, [&hexes](const Tile_coordinate position) -> void { hexes.push_back(position); });
        std::size_t used_hex_count = 0;
        for (const unit_t type : {7, 7, 11, 11, 14, 15, 19, 21, 23, 23}) { // panzers, bombers, carriers and light cargo
            if ((start == Start::without_city) && ((type == 19) || (type == 21))) {
                continue; // ships can not move on a map without water
            }
            const std::size_t index = (start == Start::with_city) ? 0 : ++used_hex_count; // the settler is in the first hex
            state.add_unit(get_tiles(), player, type, hexes[index]);
        }
        if (start == Start::without_city) {
            state.remove_unit(city_id);
        }
    }
    return state;
}

auto find_near_unit(const Game_state& state, const Unit& unit, Random& random) -> unit_id_t
{
    std::vector<unit_id_t> units;
    for (const Unit& other : state.units) {
        if ((other.player == unit.player) && (state.map.distance(other.location, unit.location) <= 1)) {
            units.push_back(other.id);
        }
    }
    return units[random.uniform(static_cast<int>(units.size()))];
}

auto find_neighbor_toward_enemy(const Game_state& state, const Unit& unit) -> Tile_coordinate
{
    Tile_coordinate enemy_location = unit.location;
    int             enemy_distance = 1000;
    for (const Unit& other : state.units) {
        const int distance = state.map.distance(other.location, unit.location);
        if ((other.player != unit.player) && (distance < enemy_distance)) {
            enemy_location = other.location;
            enemy_distance = distance;
        }
    }
    Tile_coordinate best = unit.location;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(unit.location, direction);
        if (state.map.distance(neighbor, enemy_location) < state.map.distance(best, enemy_location)) {
            best = neighbor;
        }
    }
    return best;
}

auto make_random_command(const Game_state& state, const Start start, Random& random) -> Game_command
{
    std::vector<const Unit*> own_units;
    for (const Unit& unit : state.units) {
        if (unit.player == state.current_player) {
            own_units.push_back(&unit);
        }
    }
    const int   own_count = static_cast<int>(own_units.size());
    const Unit& unit      = *own_units[random.uniform(own_count)];
    if (random.uniform(4 + (3 * own_count)) == 0) {
        return End_round_command{};
    }
    const Tile_coordinate neighbor = state.map.neighbor(unit.location, random.uniform(direction_count));
    if (is_city(get_tiles(), unit)) {
        return Set_production_command{.city = unit.id, .type = 1 + random.uniform(28)};
    }
    if ((unit.carrier != no_unit_id) && (random.uniform(4) == 0)) {
        return Unload_command{.unit = unit.id, .target = neighbor};
    }
    if ((get_tiles().get_unit_type(unit.type).cargo_space > 0) && (random.uniform(4) != 0)) {
        return Load_command{.carrier = unit.id, .unit = find_near_unit(state, unit, random)};
    }
    if ((start == Start::with_city) && (random.uniform(6) == 0)) {
        return Capture_command{.unit = unit.id, .name = "City"};
    }
    return Move_command{.unit = unit.id, .target = (random.uniform(3) == 0) ? neighbor : find_neighbor_toward_enemy(state, unit)};
}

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
        ASSERT_LE(unit.hit_points, unit_type.hit_points);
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
        ASSERT_TRUE(is_known_to(event, event.player));
        if (event.type == Event_type::unit_destroyed) {
            ASSERT_EQ(state.find_unit(event.unit), nullptr);
            ASSERT_NE(event.cause, Event_cause::none);
        }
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
        const Game_command command = make_random_command(state, start, random);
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
            const uint64_t seed = uint64_t{10} + static_cast<uint64_t>(player_count);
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
    for (const int count : coverage.events) {
        EXPECT_GT(count, 0);
    }
    for (const int count : coverage.causes) {
        EXPECT_GT(count, 0);
    }
}

} // namespace hextiles::test
