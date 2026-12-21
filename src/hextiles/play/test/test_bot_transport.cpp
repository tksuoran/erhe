#include "game_fixture.hpp"
#include "random_game.hpp"

#include "bot.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "stream.hpp"
#include "transport_fixture.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

// Land that a unit on foot can walk over, for the judgement of a game
class Islands
{
public:
    explicit Islands(const Map& map)
        : m_map{map}
    {
        std::vector<Tile_coordinate> open;
        map.for_each_tile(
            [this, &open](const Tile_coordinate start) -> void {
                if (!is_land(start) || m_labels.contains(start)) {
                    return;
                }
                const int label = m_count++;
                open.assign(1, start);
                m_labels[start] = label;
                while (!open.empty()) {
                    const Tile_coordinate position = open.back();
                    open.pop_back();
                    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                        const Tile_coordinate neighbor = m_map.neighbor(position, direction);
                        if (is_land(neighbor) && m_labels.emplace(neighbor, label).second) {
                            open.push_back(neighbor);
                        }
                    }
                }
            }
        );
    }

    [[nodiscard]] auto find(const Tile_coordinate position) const -> int
    {
        const std::map<Tile_coordinate, int>::const_iterator i = m_labels.find(position);
        return (i != m_labels.end()) ? i->second : -1;
    }

private:
    [[nodiscard]] auto is_land(const Tile_coordinate position) const -> bool
    {
        return (get_terrain_type_at(get_tiles(), m_map, position).move_type_allow_mask & (1u << Movement_type::bit_light_ground)) != 0u;
    }

    const Map&                     m_map;
    std::map<Tile_coordinate, int> m_labels;
    int                            m_count{0};
};

// Of one player, or added up over games
class Crossing_counts
{
public:
    void add(const Crossing_counts& other)
    {
        for (std::size_t i = 0; i < landed.size(); ++i) {
            landed[i] += other.landed[i];
        }
        loaded         += other.loaded;
        returned       += other.returned;
        carriers_built += other.carriers_built;
        carriers_lost  += other.carriers_lost;
        cargo_lost     += other.cargo_lost;
        cities_taken   += other.cities_taken;
        first_turn     += other.first_turn;
        command_count  += other.command_count;
        time           += other.time;
        longest        = std::max(longest, other.longest);
        slow_count     += other.slow_count;
    }

    [[nodiscard]] auto describe() const -> std::string
    {
        return
            "landed " + std::to_string(landed[0]) + " by ship, " + std::to_string(landed[1]) + " by air, " + std::to_string(landed[2]) + " by parachute of " + std::to_string(loaded) +
            " loaded, " + std::to_string(returned) + " of them where they came from, lost " + std::to_string(cargo_lost) + " on the way, carriers built " + std::to_string(carriers_built) + " lost " + std::to_string(carriers_lost) +
            ", cities taken by landed units " + std::to_string(cities_taken) + ", ms per command " + std::to_string((command_count > 0) ? (time / command_count) : 0.0) + " longest " + std::to_string(longest) +
            ", above 50 ms " + std::to_string(slow_count) + " of " + std::to_string(command_count);
    }

    std::array<int, transport_way_count> landed{};
    int    loaded        {0};
    int    returned      {0}; // landed near to where they were loaded
    int    carriers_built{0};
    int    carriers_lost {0};
    int    cargo_lost    {0};
    int    cities_taken  {0};
    int    first_turn    {0}; // of a city over water
    int    command_count {0};
    double time          {0.0}; // milliseconds
    double longest       {0.0};
    int    slow_count    {0};
};

constexpr int returned_distance = 3;

class Crossing_game
{
public:
    int                            winner       {no_player};
    int                            turn         {0};
    int                            refused_count{0};
    std::array<Crossing_counts, 2> counts;
    Game_state                     final_state;
};

[[nodiscard]] auto describe_places(const Game_state& state, const Islands& islands) -> std::string
{
    std::string text;
    for (int player = 0; player < 2; ++player) {
        std::map<int, std::array<int, 2>> places;
        std::map<unit_t, int>             types;
        for (const Unit& unit : state.units) {
            if (unit.player != player) {
                continue;
            }
            const bool city = is_city(get_tiles(), unit);
            ++places[islands.find(unit.location)][city ? 0 : 1];
            if (!city) {
                ++types[unit.type];
            }
        }
        text += "\n    " + std::to_string(player) + " tech " + std::to_string(state.players[static_cast<std::size_t>(player)].technology) + ":";
        for (const std::pair<const int, std::array<int, 2>>& place : places) {
            text += " [" + std::to_string(place.first) + "] " + std::to_string(place.second[0]) + " c " + std::to_string(place.second[1]) + " u;";
        }
        std::map<int, int> known;
        state.map.for_each_tile(
            [&state, &known, &islands, player](const Tile_coordinate position) -> void {
                if (is_city_terrain(get_tiles(), state.map, position) && state.known_terrain[static_cast<std::size_t>(player)].is_known(position)) {
                    ++known[islands.find(position)];
                }
            }
        );
        text += " knows";
        for (const std::pair<const int, int>& place : known) {
            text += " " + std::to_string(place.second);
        }
        for (const std::pair<const unit_t, int>& type : types) {
            text += " " + get_tiles().get_unit_type(type.first).name + " " + std::to_string(type.second);
        }
    }
    return text;
}

void play_crossing(const Map& map, const Game_parameters& parameters, const uint64_t bot_seed, const int turn_limit, const std::array<Bot_settings, 2>& settings, Crossing_game& out_game)
{
    out_game = Crossing_game{};
    const std::vector<std::string> names{"Bot 0", "Bot 1"};
    Game_state                     state;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    const Islands            islands{state.map};
    const char* const        trace = std::getenv("HEXTILES_TRACE");
    std::array<Bot, 2>       bots{Bot{get_tiles(), bot_seed, 0, settings[0]}, Bot{get_tiles(), bot_seed, 1, settings[1]}};
    std::vector<Game_event>  events;
    Player_view              view;
    Command_result           last_result = Command_result::ok;
    std::set<unit_id_t>      landed_units;
    int                      traced_turn = 0;
    std::map<unit_id_t, Tile_coordinate> load_hexes;
    while ((state.winner == no_player) && (state.turn <= turn_limit)) {
        if ((trace != nullptr) && (state.turn >= (traced_turn + std::atoi(trace)))) {
            traced_turn = state.turn;
            GTEST_LOG_(INFO) << "turn " << state.turn << describe_places(state, islands);
        }
        const std::size_t seat   = static_cast<std::size_t>(state.current_player);
        const int         player = state.current_player;
        Crossing_counts&  counts = out_game.counts[seat];
        make_player_view(get_tiles(), state, player, events, view);
        const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        if (last_result == Command_result::ok) {
            bots[seat].on_view(view);
        }
        const Game_command command = bots[seat].next_command(view);
        const double       time    = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        counts.time    += time;
        counts.longest  = std::max(counts.longest, time);
        ++counts.command_count;
        counts.slow_count += (time > 50.0) ? 1 : 0;
        const Unload_command* const unload  = std::get_if<Unload_command>(&command);
        Transport_way               way     = Transport_way::by_ship;
        if (unload != nullptr) {
            const Unit& carrier = *state.find_unit(state.find_unit(unload->unit)->carrier);
            way =
                !is_aircraft(get_tiles().get_unit_type(carrier.type))     ? Transport_way::by_ship :
                is_city_terrain(get_tiles(), state.map, carrier.location) ? Transport_way::by_air  :
                                                                            Transport_way::by_parachute;
        }
        const Command_result result = execute(get_tiles(), state, player, command, events);
        bots[seat].on_result(result);
        last_result = result;
        if (result != Command_result::ok) {
            ++out_game.refused_count;
            GTEST_LOG_(INFO) << "refused: " << c_str(result) << ", command " << command.index() << ", turn " << state.turn;
            ASSERT_LT(out_game.refused_count, 1000) << "the bots keep sending refused commands";
            continue;
        }
        if (unload != nullptr) {
            ++counts.landed[static_cast<std::size_t>(way)];
            landed_units.insert(unload->unit);
            counts.returned += (state.map.distance(load_hexes[unload->unit], unload->target) <= returned_distance) ? 1 : 0;
        }
        if (const Load_command* const load = std::get_if<Load_command>(&command)) {
            ++counts.loaded;
            load_hexes[load->unit] = state.find_unit(load->carrier)->location;
        }
        for (const Game_event& event : events) {
            Crossing_counts& owner      = out_game.counts[static_cast<std::size_t>(std::max(0, event.player))];
            const bool       is_carrier = get_tiles().get_unit_type(event.unit_type).cargo_space > 0;
            if (event.type == Event_type::production_finished) {
                owner.carriers_built += is_carrier ? 1 : 0;
            } else if (event.type == Event_type::unit_destroyed) {
                owner.carriers_lost += (is_carrier && (event.cause != Event_cause::disbanded)) ? 1 : 0;
                owner.cargo_lost    += (event.cause == Event_cause::carrier_destroyed) ? 1 : 0;
            } else if ((event.type == Event_type::city_captured) && landed_units.contains(event.unit)) {
                owner.first_turn = (owner.cities_taken == 0) ? state.turn : owner.first_turn;
                ++owner.cities_taken;
            }
        }
    }
    out_game.winner      = state.winner;
    out_game.turn        = state.turn;
    out_game.final_state = state;
    if (trace != nullptr) {
        GTEST_LOG_(INFO) << "end " << describe_places(state, islands);
    }
}

[[nodiscard]] auto read_map_file(const std::string& path) -> Map
{
    Map              map;
    File_read_stream file{path};
    map.read(file);
    return map;
}

[[nodiscard]] auto get_shipped_map() -> Map
{
    return read_map_file(std::string{HEXTILES_TEST_RESOURCE_DIR} + "/map_new");
}

// For runs side by side
[[nodiscard]] auto get_number(const char* const name, const int fallback) -> int
{
    const char* const text = std::getenv(name);
    return (text != nullptr) ? std::atoi(text) : fallback;
}

// Islands of random shapes and sizes in water of all depths, the same from each seed
[[nodiscard]] auto make_archipelago(const uint64_t seed, const int width, const int height, const int island_count) -> Map
{
    constexpr terrain_t coast      = 6;
    constexpr terrain_t lands[]    = {24, 24, 24, 24, 41, 52, 45, 8}; // plain, forest, rough, mountain, swamp
    constexpr terrain_t waters[]   = {3, 4, 2, 1};
    Random              random{seed};
    Map                 map = make_map(width, height, calm_water);
    const auto          set = [&map](const Tile_coordinate position, const terrain_t terrain) -> void { map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(terrain)); };
    for (int patch = 0; patch < ((width * height) / 60); ++patch) {
        const Tile_coordinate center {static_cast<coordinate_t>(random.uniform(width)), static_cast<coordinate_t>(random.uniform(height))};
        const terrain_t       terrain = waters[random.uniform(4)];
        map.hex_circle(center, 0, random.uniform(4), [&set, terrain](const Tile_coordinate position) -> void { set(position, terrain); });
    }
    std::vector<Tile_coordinate> land;
    for (int island = 0; island < island_count; ++island) {
        // In a cell of its own, so that islands can touch but seldom do
        const int       column = island % 3;
        const int       row    = island / 3;
        Tile_coordinate center{
            static_cast<coordinate_t>((((2 * column) + 1 + (row % 2)) * width / 6) % width),
            static_cast<coordinate_t>(((2 * row) + 1) * height / (2 * ((island_count + 2) / 3)))
        };
        const int part_count = 4 + random.uniform(4);
        for (int part = 0; part < part_count; ++part) {
            map.hex_circle(center, 0, 1 + random.uniform(3), [&land](const Tile_coordinate position) -> void { land.push_back(position); });
            for (int step = 0; step < 2; ++step) {
                center = map.neighbor(center, static_cast<direction_t>(random.uniform(6)));
            }
        }
    }
    for (const Tile_coordinate position : land) {
        map.hex_circle(position, 0, 1, [&set](const Tile_coordinate beside) -> void { set(beside, coast); });
    }
    for (const Tile_coordinate position : land) {
        set(position, lands[random.uniform(8)]);
    }
    return map;
}

[[nodiscard]] auto make_archipelago_parameters(const uint64_t seed, const int max_turn_count) -> Game_parameters
{
    Game_parameters parameters;
    parameters.seed                  = seed;
    parameters.coastal_city_count    = 12;
    parameters.land_city_count       = 12;
    parameters.minimum_city_distance = 4;
    parameters.starting_city_count   = 2;
    parameters.max_turn_count        = max_turn_count;
    return parameters;
}

}

class Crossing_comparison
{
public:
    int             game_count       {0};
    int             winner_count     {0};
    int             challenger_wins  {0};
    int             refused_count    {0};
    Crossing_counts challenger;
    Crossing_counts opponent;
};

// HEXTILES_FIRST_SEED, HEXTILES_SEED_COUNT and HEXTILES_TURN_LIMIT choose the games
void compare_crossing(
    const std::string&                                name,
    const std::function<Map(uint64_t)>&               make_map_of,
    const std::function<Game_parameters(uint64_t)>&   make_parameters,
    const Bot_settings&                               opponent,
    const int                                         turn_limit,
    Crossing_comparison&                              out
)
{
    const int first_seed = get_number("HEXTILES_FIRST_SEED", 3001);
    for (int i = 0; i < get_number("HEXTILES_SEED_COUNT", 1); ++i) {
        const uint64_t seed = static_cast<uint64_t>(first_seed + i);
        const Map      map  = make_map_of(seed);
        for (int challenger_seat = 0; challenger_seat < ((opponent.crossing == Crossing_policy::never) ? 2 : 1); ++challenger_seat) {
            std::array<Bot_settings, 2> settings{opponent, opponent};
            settings[static_cast<std::size_t>(challenger_seat)] = Bot_settings{};
            Crossing_game game;
            play_crossing(map, make_parameters(seed), seed, get_number("HEXTILES_TURN_LIMIT", turn_limit), settings, game);
            ASSERT_FALSE(testing::Test::HasFatalFailure());
            ++out.game_count;
            out.winner_count    += (game.winner != no_player)       ? 1 : 0;
            out.challenger_wins += (game.winner == challenger_seat) ? 1 : 0;
            out.refused_count   += game.refused_count;
            out.challenger.add(game.counts[static_cast<std::size_t>(challenger_seat)]);
            out.opponent  .add(game.counts[static_cast<std::size_t>(1 - challenger_seat)]);
            GTEST_LOG_(INFO) << name << ", seed " << seed << ", new bot in seat " << challenger_seat << ": winner " << game.winner << " in turn " << game.turn << ", " << game.refused_count << " refused"
                             << describe_places(game.final_state, Islands{game.final_state.map});
        }
    }
    GTEST_LOG_(INFO) << name << ": " << out.winner_count << " winners in " << out.game_count << " games, the new bot " << out.challenger_wins << ", " << out.refused_count << " refused";
    GTEST_LOG_(INFO) << name << ", new bot: " << out.challenger.describe();
    GTEST_LOG_(INFO) << name << ", opponent: " << out.opponent.describe();
}

// With a turn limit the cities decide (rule R19)
[[nodiscard]] auto make_island_parameters(const uint64_t seed, const int max_turn_count) -> Game_parameters
{
    Game_parameters parameters;
    parameters.seed           = seed;
    parameters.max_turn_count = max_turn_count;
    return parameters;
}

// Long: run them by name with --gtest_also_run_disabled_tests
TEST(Bot_crossing_comparison, DISABLED_island_map_against_itself)
{
    const Map           map = get_shipped_map();
    Crossing_comparison result;
    compare_crossing(
        "Island map", [&map](const uint64_t) -> Map { return map; }, [](const uint64_t seed) -> Game_parameters { return make_island_parameters(seed, 0); }, Bot_settings{}, 300, result
    );
    EXPECT_EQ(result.refused_count, 0);
}

TEST(Bot_crossing_comparison, DISABLED_island_map_against_the_bot_before)
{
    const Map           map = get_shipped_map();
    Crossing_comparison result;
    compare_crossing(
        "Island map", [&map](const uint64_t) -> Map { return map; }, [](const uint64_t seed) -> Game_parameters { return make_island_parameters(seed, 120); },
        make_settings_without_crossing(), 200, result
    );
    EXPECT_EQ(result.refused_count, 0);
}

TEST(Bot_crossing_comparison, DISABLED_archipelago_against_itself)
{
    Crossing_comparison result;
    compare_crossing(
        "Archipelago", [](const uint64_t seed) -> Map { return make_archipelago(seed, 64, 48, 6); }, [](const uint64_t seed) -> Game_parameters { return make_archipelago_parameters(seed, 0); },
        Bot_settings{}, 300, result
    );
    EXPECT_EQ(result.refused_count, 0);
}

TEST(Bot_crossing_comparison, DISABLED_archipelago_against_the_bot_before)
{
    Crossing_comparison result;
    compare_crossing(
        "Archipelago", [](const uint64_t seed) -> Map { return make_archipelago(seed, 64, 48, 6); }, [](const uint64_t seed) -> Game_parameters { return make_archipelago_parameters(seed, 120); },
        make_settings_without_crossing(), 200, result
    );
    EXPECT_EQ(result.refused_count, 0);
}

class Bot_crossing : public Transport_fixture
{
protected:
    // Turns of player 0 until the condition holds; player 1 does nothing
    void play(Bot& bot, const int turn_limit, const std::function<bool()>& is_done)
    {
        for (int turn = 0; (turn < turn_limit) && !is_done(); ++turn) {
            events.clear();
            for (;;) {
                make_player_view(get_tiles(), state, 0, events, view);
                bot.on_view(view);
                const Game_command command = bot.next_command(view);
                if (std::holds_alternative<End_round_command>(command)) {
                    break;
                }
                if (const Unload_command* const unload = std::get_if<Unload_command>(&command)) {
                    const unit_t carrier = state.find_unit(state.find_unit(unload->unit)->carrier)->type;
                    landings.push_back(Landing{.unit = unload->unit, .carrier = carrier, .turn = turn_number, .hex = unload->target});
                }
                load_count += std::holds_alternative<Load_command>(command) ? 1 : 0;
                const Command_result result = execute(get_tiles(), state, 0, command, events);
                EXPECT_EQ(result, Command_result::ok) << c_str(result);
                bot.on_result(result);
                for (const Game_event& event : events) {
                    if ((event.type == Event_type::city_captured) && (event.player == 0)) {
                        captures.push_back(event.location);
                    }
                }
            }
            ASSERT_NO_FATAL_FAILURE(end_turn());
            ++turn_number;
        }
    }

    [[nodiscard]] auto has_own_city_at(const Tile_coordinate position) const -> bool
    {
        return has_own_city(get_tiles(), state, 0, position);
    }

    void add_free_city(const Tile_coordinate position)
    {
        set_terrain(position, find_city_terrain(4));
        learn_all();
    }

    [[nodiscard]] auto count_units(const unit_t type) const -> int
    {
        return static_cast<int>(std::count_if(state.units.begin(), state.units.end(), [type](const Unit& unit) -> bool { return (unit.player == 0) && (unit.type == type); }));
    }

    class Landing
    {
    public:
        unit_id_t       unit   {no_unit_id};
        unit_t          carrier{0};
        int             turn   {0};
        Tile_coordinate hex;
    };

    const Tile_coordinate        port{6, 8};
    std::vector<Landing>         landings;
    std::vector<Tile_coordinate> captures;
    int                          load_count  {0};
    int                          turn_number{1};
};

TEST_F(Bot_crossing, makes_a_ship_for_a_free_city_on_another_island)
{
    state.players[0].technology = 25; // no aircraft
    static_cast<void>(add_city(0, port));
    add_free_city(target);
    Bot bot{get_tiles(), 1, 0};
    play(bot, 60, [this]() -> bool { return has_own_city_at(target); });
    EXPECT_TRUE(has_own_city_at(target));
    ASSERT_FALSE(landings.empty());
    EXPECT_EQ(landings.front().carrier, ship_type);
}

TEST_F(Bot_crossing, without_the_setting_it_stays_at_home)
{
    add_free_city(target);
    static_cast<void>(add(0, ship_type, {8, 8}));
    static_cast<void>(add(0, infantry_unit_type, home_city));
    Bot_settings settings = make_settings_without_crossing();
    settings.scouts       = Scout_policy::never; // a scout would find and take the enemy city
    Bot bot{get_tiles(), 1, 0, settings};
    play(bot, 30, [this]() -> bool { return has_own_city_at(target); });
    EXPECT_EQ(load_count, 0);
}

TEST_F(Bot_crossing, uses_an_idle_ship)
{
    state.players[0].technology = 30;
    add_free_city(target);
    static_cast<void>(add(0, ship_type, {8, 8}));
    static_cast<void>(add(0, infantry_unit_type, home_city));
    Bot bot{get_tiles(), 1, 0, make_settings_without_scouts()};
    play(bot, 30, [this]() -> bool { return has_own_city_at(target); });
    EXPECT_TRUE(has_own_city_at(target));
    EXPECT_EQ(count_units(ship_type), 1);
    EXPECT_LT(turn_number, 15);
}

TEST_F(Bot_crossing, drops_a_parachute_where_that_is_faster)
{
    add_free_city(target);
    static_cast<void>(add(0, ship_type, {8, 8}));
    static_cast<void>(add(0, aircraft_type, home_city));
    static_cast<void>(add(0, parachute_type, home_city));
    Bot bot{get_tiles(), 1, 0};
    play(bot, 20, [this]() -> bool { return has_own_city_at(target); });
    EXPECT_TRUE(has_own_city_at(target));
    ASSERT_FALSE(landings.empty());
    EXPECT_EQ(landings.front().carrier, aircraft_type);
}

TEST_F(Bot_crossing, takes_the_city_of_its_own_island_first)
{
    const Tile_coordinate home_target{3, 12};
    add_free_city(home_target);
    add_free_city(target);
    static_cast<void>(add(0, ship_type, {8, 8}));
    static_cast<void>(add(0, infantry_unit_type, home_city));
    Bot bot{get_tiles(), 1, 0};
    play(bot, 60, [this]() -> bool { return has_own_city_at(target); });
    ASSERT_EQ(captures.size(), 2u);
    EXPECT_EQ(captures[0], home_target);
    EXPECT_EQ(captures[1], target);
}

TEST_F(Bot_crossing, takes_another_target_when_the_old_one_falls)
{
    state.players[0].technology = 30;
    const Tile_coordinate other{13, 13};
    add_free_city(target);
    add_free_city(other);
    const unit_id_t ship = add(0, ship_type, {8, 8});
    static_cast<void>(add(0, infantry_unit_type, home_city));
    Bot bot{get_tiles(), 1, 0};
    play(bot, 20, [this, ship]() -> bool { return state.find_unit(ship)->cargo_used > 0; });
    ASSERT_GT(state.find_unit(ship)->cargo_used, 0);
    // Which of the two it goes to is its own choice
    const Tile_coordinate lost = target;
    static_cast<void>(add_city(1, lost));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(1, panzer_type, lost));
    }
    play(bot, 60, [this, other]() -> bool { return has_own_city_at(other); });
    EXPECT_TRUE(has_own_city_at(other));
}

TEST_F(Bot_crossing, invades_with_a_group)
{
    constexpr unit_t heavy_panzer_type = 8;
    static_cast<void>(add_city(1, target));
    static_cast<void>(add(1, infantry_unit_type, target));
    static_cast<void>(add(1, infantry_unit_type, {13, 9}));
    static_cast<void>(add(0, ship_type, {10, 8}));
    for (int i = 0; i < 10; ++i) {
        static_cast<void>(add(0, heavy_panzer_type, home_city));
    }
    Bot bot{get_tiles(), 1, 0};
    play(bot, 60, [this]() -> bool { return has_own_city_at(target); });
    EXPECT_TRUE(has_own_city_at(target));
    ASSERT_GE(landings.size(), 8u);
    EXPECT_LE(landings[7].turn, landings[0].turn + 1);
}

TEST_F(Bot_crossing, does_not_invade_with_a_few_units)
{
    static_cast<void>(add_city(1, target));
    for (int i = 0; i < 6; ++i) {
        static_cast<void>(add(1, panzer_type, target));
    }
    static_cast<void>(add(0, ship_type, {10, 8}));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(0, infantry_unit_type, home_city));
    }
    state.find_unit(state.units[1].id)->production = Unit_none;
    Bot bot{get_tiles(), 1, 0};
    play(bot, 4, []() -> bool { return false; });
    EXPECT_TRUE(landings.empty());
    EXPECT_EQ(load_count, 0);
}

TEST(Bot_crossing_game, two_bots_on_two_islands_play_to_a_winner)
{
    for (const uint64_t seed : {1, 2}) {
        Map map = make_map(24, 20, calm_water);
        map.for_each_tile(
            [&map](const Tile_coordinate position) -> void {
                if ((position.x % 12) < 7) {
                    map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(open_land));
                }
            }
        );
        Game_parameters parameters;
        parameters.seed                  = seed;
        parameters.coastal_city_count    = 4;
        parameters.land_city_count       = 4;
        parameters.minimum_city_distance = 4;
        parameters.starting_city_count   = 1;
        Crossing_game game;
        play_crossing(map, parameters, seed, 250, {Bot_settings{}, Bot_settings{}}, game);
        ASSERT_FALSE(HasFatalFailure());
        GTEST_LOG_(INFO) << "seed " << seed << ": winner " << game.winner << " in turn " << game.turn << "; 0 " << game.counts[0].describe() << "; 1 " << game.counts[1].describe();
        EXPECT_NE(game.winner, no_player) << "seed " << seed;
        EXPECT_EQ(game.refused_count, 0);
    }
}

} // namespace hextiles::test
