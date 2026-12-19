#include "game_fixture.hpp"

#include "attack_valuation.hpp"
#include "bot.hpp"
#include "enemy_memory.hpp"
#include "player_view.hpp"

#include <optional>
#include <span>
#include <vector>

namespace hextiles::test {

namespace {

constexpr unit_t anti_tank   = 4;
constexpr unit_t mech_inf    = 6;
constexpr unit_t panzer      = 7;
constexpr unit_t heavy_panzer = 8;
constexpr unit_t buggy       = 9;
constexpr unit_t at_bomber   = 13;
constexpr unit_t artillery   = 25;
constexpr unit_t heavy_gun   = 26;

}

class Bot_decision : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
        // The rest of the map is known, so that nothing is left to explore
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    // Plays the round of player 0 and returns its attacks as they were sent
    [[nodiscard]] auto play_round(Bot& bot) -> std::vector<Move_command>
    {
        std::vector<Move_command> attacks;
        Player_view               view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command command = bot.next_command(view);
            if (std::holds_alternative<End_round_command>(command)) {
                return attacks;
            }
            const Move_command*  move    = std::get_if<Move_command>(&command);
            const bool           attacks_now = (move != nullptr) && has_enemy_at(move->target);
            if (attacks_now) {
                attacks.push_back(*move);
            }
            const Command_result result = execute(get_tiles(), state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
        }
        ADD_FAILURE() << "the round does not end";
        return attacks;
    }

    [[nodiscard]] auto has_enemy_at(const Tile_coordinate position) const -> bool
    {
        return std::any_of(
            state.units.begin(), state.units.end(), [position](const Unit& unit) -> bool { return (unit.player != 0) && (unit.location == position); }
        );
    }

    // What the city builds when player 0 sees the enemies
    [[nodiscard]] auto get_production(const std::vector<unit_t>& enemy_types) -> unit_t
    {
        coordinate_t y = 2;
        for (const unit_t type : enemy_types) {
            static_cast<void>(add(1, type, Tile_coordinate{2, y++}));
        }
        Bot         bot{get_tiles(), 1, 0};
        Player_view view;
        make_player_view(get_tiles(), state, 0, {}, view);
        EXPECT_GE(view.enemy_units.size(), enemy_types.size());
        bot.on_view(view);
        const Game_command            command    = bot.next_command(view);
        const Set_production_command* production = std::get_if<Set_production_command>(&command);
        EXPECT_NE(production, nullptr);
        return (production != nullptr) ? production->type : Unit_none;
    }

    const Tile_coordinate field{10, 12};
};

TEST_F(Bot_decision, refuses_a_losing_attack_that_the_old_bot_makes)
{
    const unit_id_t unit = add(0, infantry_unit_type, field);
    static_cast<void>(add(1, heavy_panzer, state.map.neighbor(field, direction_south)));
    const Game_state start = state;

    Bot bot{get_tiles(), 1, 0};
    EXPECT_TRUE(play_round(bot).empty());

    state = start;
    Bot old_bot{get_tiles(), 1, 0, make_nearest_attack_settings()};
    const std::vector<Move_command> attacks = play_round(old_bot);
    ASSERT_FALSE(attacks.empty());
    EXPECT_EQ(attacks.front().unit, unit);
}

TEST_F(Bot_decision, takes_a_winning_attack)
{
    const unit_id_t       unit   = add(0, mech_inf, field);
    const Tile_coordinate target = state.map.neighbor(field, direction_south);
    static_cast<void>(add(1, infantry_unit_type, target));

    Bot                             bot{get_tiles(), 1, 0};
    const std::vector<Move_command> attacks = play_round(bot);
    ASSERT_FALSE(attacks.empty());
    EXPECT_EQ(attacks.front(), (Move_command{.unit = unit, .target = target}));
}

TEST_F(Bot_decision, picks_the_better_of_two_targets)
{
    const unit_id_t unit = add(0, mech_inf, field);
    for (const direction_t good_direction : {direction_north, direction_south}) {
        const direction_t     bad_direction = (good_direction == direction_north) ? direction_south : direction_north;
        const Game_state      start         = state;
        const Tile_coordinate target        = state.map.neighbor(field, good_direction);
        static_cast<void>(add(1, heavy_panzer, state.map.neighbor(field, bad_direction)));
        static_cast<void>(add(1, anti_tank, target));

        Bot                             bot{get_tiles(), 1, 0};
        const std::vector<Move_command> attacks = play_round(bot);
        ASSERT_FALSE(attacks.empty());
        EXPECT_EQ(attacks.front(), (Move_command{.unit = unit, .target = target}));
        state = start;
    }
}

TEST_F(Bot_decision, builds_the_counter_to_what_it_has_seen)
{
    const Game_state start = state;
    EXPECT_EQ(get_production({panzer, panzer, panzer}), anti_tank);
    state = start;
    const unit_t against_anti_tank = get_production({anti_tank, anti_tank, anti_tank});
    EXPECT_TRUE((against_anti_tank == infantry_unit_type) || (against_anti_tank == mech_inf)) << get_tiles().get_unit_type(against_anti_tank).name;
}

// The progress of a city counts for every type (rule R5), so what it builds now makes no difference to what is best
TEST_F(Bot_decision, the_type_in_production_does_not_change_what_is_best_to_build)
{
    coordinate_t y = 2;
    for (const unit_t type : {panzer, infantry_unit_type, mech_inf}) {
        static_cast<void>(add(1, type, Tile_coordinate{2, y++}));
    }
    for (const int progress : {0, 1, 2, 4, 8}) {
        std::vector<unit_t> wanted;
        for (const unit_t running : {Unit_none, infantry_unit_type, anti_tank, mech_inf, panzer}) {
            Unit& city = *state.find_unit(cities[0]);
            city.production          = running;
            city.production_progress = progress;
            Bot         bot{get_tiles(), 1, 0};
            Player_view view;
            make_player_view(get_tiles(), state, 0, {}, view);
            bot.on_view(view);
            const Game_command                  command    = bot.next_command(view);
            const Set_production_command* const production = std::get_if<Set_production_command>(&command);
            wanted.push_back((production != nullptr) ? production->type : running);
        }
        EXPECT_EQ(wanted, std::vector<unit_t>(wanted.size(), wanted.front())) << "progress " << progress;
    }
}

TEST_F(Bot_decision, a_badly_damaged_unit_goes_home_and_stays_until_it_is_repaired)
{
    const Tile_coordinate city     = get_city_location(0);
    const Tile_coordinate location = state.map.neighbor(city, direction_south);
    const unit_id_t       unit     = add(0, mech_inf, location);
    state.find_unit(unit)->hit_points = 4;
    static_cast<void>(add(1, mech_inf, state.map.neighbor(state.map.neighbor(location, direction_south), direction_south)));

    Bot bot{get_tiles(), 1, 0};
    EXPECT_TRUE(play_round(bot).empty());
    EXPECT_EQ(state.find_unit(unit)->location, city);
}

TEST_F(Bot_decision, remembers_the_damage_of_an_enemy)
{
    const Tile_coordinate in_the_open = field;
    const unit_id_t       enemy       = add(1, panzer, in_the_open);
    static_cast<void>(add(0, infantry_unit_type, state.map.neighbor(field, direction_south)));
    Player_view view;
    make_player_view(get_tiles(), state, 0, {}, view);
    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = enemy, .unit_type = panzer, .amount = 9});

    Enemy_memory memory;
    memory.update(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 24);
    memory.add_damage(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 15);
    memory.repair(get_tiles(), view); // not in a city
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 15);

    view.enemy_units.clear(); // gone from where it was, which is in sight
    memory.update(view);
    EXPECT_TRUE(memory.get_notes().empty());
}

TEST_F(Bot_decision, uses_the_damage_it_did_in_the_turn_of_the_enemy)
{
    const Tile_coordinate target = state.map.neighbor(field, direction_south);
    const unit_id_t       unit   = add(0, infantry_unit_type, field);
    const unit_id_t       enemy  = add(1, heavy_panzer, target);
    Bot                   bot{get_tiles(), 1, 0};
    Player_view           view;
    state.current_player = 1;
    make_player_view(get_tiles(), state, 0, {}, view);
    bot.on_view(view);
    const int amount = get_tiles().get_unit_type(heavy_panzer).hit_points - 1;
    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = enemy, .unit_type = heavy_panzer, .amount = amount});
    bot.on_view(view);
    state.find_unit(enemy)->hit_points = 1;
    state.current_player               = 0;
    const std::vector<Move_command> attacks = play_round(bot); // refused without the damage, see above
    ASSERT_FALSE(attacks.empty());
    EXPECT_EQ(attacks.front(), (Move_command{.unit = unit, .target = target}));
}

// The damage of one attack is repaired in the city, and that of several in one round adds up
TEST_F(Bot_decision, several_attackers_make_an_attack_on_a_city_pay)
{
    const auto make_valued = [](const unit_t type, const double worth) -> Valued_unit {
        return Valued_unit{.unit = make_new_battle_unit(get_tiles(), type), .worth = worth};
    };
    Force target;
    target.units   = {make_valued(panzer, 16.0)};
    target.terrain = find_city_terrain(4);
    target.repair  = Repair::in_own_city;

    Attack_valuation      valuation{get_tiles(), Bot_settings{}, Random{1}};
    std::vector<Force>    forces;
    std::vector<Attacker> attackers;
    std::vector<double>   values;
    for (std::size_t count = 1; count <= 4; ++count) {
        forces.push_back(Force{.units = {make_valued(anti_tank, 7.0)}, .terrain = Terrain_default});
        attackers.push_back(Attacker{.force = count - 1});
        values.push_back(valuation.evaluate(forces, attackers, target).value);
        GTEST_LOG_(INFO) << count << " attackers: " << values.back();
    }
    EXPECT_EQ(values.front(), 0.0);
    EXPECT_GT(values.back(), 0.5);
}

class Bot_fire : public Bot_decision
{
protected:
    // An enemy in the middle of the map, and an own unit 5 hexes away that does nothing but see it
    [[nodiscard]] auto place(const unit_t enemy_type) -> unit_id_t
    {
        state.units.resize(4);
        static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(target.x + 1), target.y}));
        state.units.back().move_points = 0;
        return add(1, enemy_type, target);
    }

    // The commands of one round of player 0
    [[nodiscard]] auto get_commands(Bot& bot) -> std::vector<Game_command>
    {
        std::vector<Game_command> commands;
        Player_view               view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command command = bot.next_command(view);
            if (std::holds_alternative<End_round_command>(command)) {
                break;
            }
            const Command_result result = execute(get_tiles(), state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            commands.push_back(command);
        }
        return commands;
    }

    [[nodiscard]] static auto count_shots(const std::vector<Game_command>& commands, const unit_id_t unit) -> int
    {
        return static_cast<int>(
            std::count_if(
                commands.begin(),
                commands.end(),
                [unit](const Game_command& command) -> bool {
                    const Ranged_attack_command* const shot = std::get_if<Ranged_attack_command>(&command);
                    return (shot != nullptr) && (shot->unit == unit);
                }
            )
        );
    }

    const Tile_coordinate target{10, 8};
};

TEST_F(Bot_fire, fires_all_its_shots_and_stays_where_it_is)
{
    const unit_id_t enemy = place(panzer);
    const unit_id_t gun   = add(0, artillery, Tile_coordinate{10, 13});
    Bot             bot{get_tiles(), 1, 0};
    const std::vector<Game_command> commands = get_commands(bot);
    ASSERT_NE(state.find_unit(enemy), nullptr);
    EXPECT_EQ(count_shots(commands, gun), 3);
    EXPECT_EQ(state.find_unit(gun)->location, (Tile_coordinate{10, 13}));
}

TEST_F(Bot_fire, without_firing_it_is_the_bot_from_before)
{
    static_cast<void>(place(panzer));
    const unit_id_t gun = add(0, artillery, Tile_coordinate{10, 13});
    Bot             bot{get_tiles(), 1, 0, Bot_settings{.fire = Fire_policy::never}};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 0);
}

TEST_F(Bot_fire, goes_to_a_hex_in_range_and_not_next_to_the_enemy)
{
    static_cast<void>(place(buggy)); // wins a close attack
    const unit_id_t gun = add(0, heavy_panzer, Tile_coordinate{10, 14}); // range 4
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 2);
    EXPECT_EQ(state.map.distance(state.find_unit(gun)->location, target), 4);
}

TEST_F(Bot_fire, goes_home_without_ammunition)
{
    static_cast<void>(place(panzer));
    const unit_id_t gun = add(0, artillery, Tile_coordinate{10, 13});
    state.find_unit(gun)->ammunition = 0;
    const int before = state.map.distance(state.find_unit(gun)->location, get_city_location(0));
    ASSERT_GT(before, 1);
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 0);
    EXPECT_LT(state.map.distance(state.find_unit(gun)->location, get_city_location(0)), before);
}

TEST_F(Bot_fire, keeps_its_ammunition_for_what_it_can_hurt)
{
    static_cast<void>(place(at_bomber)); // an artillery has attack 1 against air
    const unit_id_t gun = add(0, artillery, Tile_coordinate{10, 13});
    Bot             bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 0);
}

TEST_F(Bot_fire, remembers_the_damage_of_its_shots)
{
    const unit_id_t enemy = place(panzer);
    const unit_id_t gun   = add(0, heavy_gun, Tile_coordinate{10, 13});
    Player_view     view;
    Enemy_memory    memory;
    make_player_view(get_tiles(), state, 0, {}, view);
    memory.update(view);
    while (state.find_unit(enemy)->hit_points == 24) {
        state.find_unit(gun)->shots_fired = 0;
        ASSERT_EQ(execute(get_tiles(), state, 0, Ranged_attack_command{.unit = gun, .target = target}, events), Command_result::ok);
        ASSERT_NE(state.find_unit(enemy), nullptr);
    }
    make_player_view(get_tiles(), state, 0, events, view);
    memory.add_damage(view);
    memory.update(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), state.find_unit(enemy)->hit_points);
}

// Where the first move of the unit goes
class Bot_way : public Bot_decision
{
protected:
    void SetUp() override
    {
        Bot_decision::SetUp();
        for (const Unit& unit : std::vector<Unit>{state.units}) { // the cities stay
            if (!is_city(get_tiles(), unit)) {
                state.remove_unit(unit.id);
            }
        }
    }

    void set_known_terrain(const Tile_coordinate position, const terrain_t terrain)
    {
        set_terrain(position, terrain);
        state.known_terrain[0].learn(position, state.map.get_terrain_tile(position));
    }

    [[nodiscard]] auto find_first_step(const unit_id_t unit, const Bot_settings& settings = Bot_settings{}) -> std::optional<Tile_coordinate>
    {
        Bot         bot{get_tiles(), 1, 0, settings};
        Player_view view;
        make_player_view(get_tiles(), state, 0, {}, view);
        bot.on_view(view);
        for (int i = 0; i < 20; ++i) {
            const Game_command  command = bot.next_command(view);
            const Move_command* move    = std::get_if<Move_command>(&command);
            if ((move != nullptr) && (move->unit == unit)) {
                return move->target;
            }
            if (std::holds_alternative<End_round_command>(command)) {
                return std::nullopt;
            }
            bot.on_result(Command_result::not_enough_move_points); // whatever the others want to do
        }
        return std::nullopt;
    }

    static constexpr terrain_t water   = 1;
    static constexpr terrain_t swamp   = 8;
    static constexpr unit_t    fighter = 10;
};

TEST_F(Bot_way, takes_the_free_city_that_is_nearer_by_the_way)
{
    const Tile_coordinate behind_water{10, 9};
    const Tile_coordinate in_the_open {10, 15};
    const unit_id_t       unit = add(0, infantry_unit_type, field); // 10,12
    set_known_terrain(behind_water, find_city_terrain(2));
    set_known_terrain(in_the_open,  find_city_terrain(2));
    for (const coordinate_t x : {7, 8, 9, 10, 11, 12, 13}) {
        set_known_terrain({x, 10}, water);
        set_known_terrain({x, 11}, water);
    }
    state.find_unit(unit)->location = {10, 12};
    EXPECT_EQ(find_first_step(unit), (Tile_coordinate{10, 13}));
}

TEST_F(Bot_way, goes_around_a_swamp_and_not_through_it)
{
    const unit_id_t unit = add(0, infantry_unit_type, field);
    set_known_terrain({10, 9}, find_city_terrain(2));
    set_known_terrain({10, 11}, swamp); // 0 to 10 of its 5 hit points
    const std::optional<Tile_coordinate> step = find_first_step(unit);
    ASSERT_TRUE(step.has_value());
    EXPECT_NE(step.value(), (Tile_coordinate{10, 11}));

    // Where only such a step leads on it stays
    state.map.hex_circle(field, 1, 1, [this](const Tile_coordinate position) -> void { set_known_terrain(position, swamp); });
    EXPECT_FALSE(find_first_step(unit).has_value());
    EXPECT_TRUE(find_first_step(unit, make_distance_settings()).has_value());
}

// The nearest city is full, so that the way home leads to another one
TEST_F(Bot_way, an_aircraft_turns_back_by_the_way_to_a_city_with_room)
{
    const Tile_coordinate full_city = get_city_location(0);             // 0,4
    const Tile_coordinate other_city{0, 14};
    set_known_terrain(other_city, find_city_terrain(4));
    static_cast<void>(add(0, get_tiles().get_city_unit_type(4), other_city));
    for (int i = 0; i < 13; ++i) {
        static_cast<void>(add(0, infantry_unit_type, full_city));
    }
    const unit_id_t aircraft = add(0, fighter, {0, 8});
    state.find_unit(aircraft)->fuel = 8; // 4 to the full city, 6 to the other one and 2 to spare
    EXPECT_EQ(find_first_step(aircraft), (Tile_coordinate{0, 9}));
    EXPECT_EQ(find_first_step(aircraft, make_distance_settings()).value_or(Tile_coordinate{0, 7}), (Tile_coordinate{0, 7}));
}

} // namespace hextiles::test
