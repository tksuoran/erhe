#include "game_fixture.hpp"

#include "attack_valuation.hpp"
#include "bot.hpp"
#include "enemy_memory.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"

#include <optional>
#include <span>
#include <vector>

namespace power_deluxe::test {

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

    // Plays the turn of player 0 and returns its attacks as they were sent
    [[nodiscard]] auto play_turn(Bot& bot) -> std::vector<Move_command>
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
        ADD_FAILURE() << "the turn does not end";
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
        Bot         bot{get_tiles(), 1, 0, make_settings_without_scouts()}; // a scout is a demand of its own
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
    EXPECT_TRUE(play_turn(bot).empty());

    state = start;
    Bot old_bot{get_tiles(), 1, 0, make_nearest_attack_settings()};
    const std::vector<Move_command> attacks = play_turn(old_bot);
    ASSERT_FALSE(attacks.empty());
    EXPECT_EQ(attacks.front().unit, unit);
}

TEST_F(Bot_decision, takes_a_winning_attack)
{
    const unit_id_t       unit   = add(0, mech_inf, field);
    const Tile_coordinate target = state.map.neighbor(field, direction_south);
    static_cast<void>(add(1, infantry_unit_type, target));

    Bot                             bot{get_tiles(), 1, 0};
    const std::vector<Move_command> attacks = play_turn(bot);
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
        const std::vector<Move_command> attacks = play_turn(bot);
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

// Rule R6: a change costs progress, so a city with progress stays with a type that is nearly as good as the best. The bot that
// keeps its products changes only for a type that scores 1.25 times as much, and never where the change loses progress.
TEST_F(Bot_decision, the_type_in_production_matters_only_with_progress)
{
    coordinate_t y = 2;
    for (const unit_t type : {panzer, infantry_unit_type, mech_inf}) {
        static_cast<void>(add(1, type, Tile_coordinate{2, y++}));
    }
    for (const int progress : {0, 4}) {
        std::vector<unit_t> wanted;
        std::vector<unit_t> kept;
        for (const unit_t running : {Unit_none, infantry_unit_type, anti_tank, mech_inf, panzer}) {
            Unit& city = *state.find_unit(cities[0]);
            city.production          = running;
            city.production_progress = progress;
            Bot         bot{get_tiles(), 1, 0, Bot_settings{.product_change = Product_change_policy::any_better, .scouts = Scout_policy::never}};
            Player_view view;
            make_player_view(get_tiles(), state, 0, {}, view);
            bot.on_view(view);
            const Game_command                  command    = bot.next_command(view);
            const Set_production_command* const production = std::get_if<Set_production_command>(&command);
            wanted.push_back((production != nullptr) ? production->type : running);
            Bot keeping_bot{get_tiles(), 1, 0, make_settings_without_scouts()};
            keeping_bot.on_view(view);
            const Game_command                  kept_command = keeping_bot.next_command(view);
            const Set_production_command* const kept_production = std::get_if<Set_production_command>(&kept_command);
            kept.push_back((kept_production != nullptr) ? kept_production->type : running);
        }
        const unit_t best = wanted.front();
        if (progress == 0) {
            EXPECT_EQ(wanted, std::vector<unit_t>(wanted.size(), best));
            EXPECT_EQ(kept, (std::vector<unit_t>{best, best, anti_tank, best, best}));
        } else {
            EXPECT_EQ(wanted, (std::vector<unit_t>{best, best, anti_tank, best, best}));
            EXPECT_EQ(kept, (std::vector<unit_t>{best, infantry_unit_type, anti_tank, mech_inf, panzer}));
        }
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
    EXPECT_TRUE(play_turn(bot).empty());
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
    memory.update(get_tiles(), view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 24);
    memory.add_damage(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 15);
    memory.repair(get_tiles(), view); // not in a city
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 15);

    view.enemy_units.clear(); // gone from where it was, which is in sight
    memory.update(get_tiles(), view);
    EXPECT_TRUE(memory.get_notes().empty());
}

// Rules R5 and R23
TEST_F(Bot_decision, takes_an_enemy_in_a_city_as_repaired_unless_own_units_besiege_it)
{
    set_terrain(field, find_city_terrain(4));
    const unit_id_t enemy = add(1, panzer, field); // repair 10
    const unit_id_t own   = add(0, infantry_unit_type, state.map.neighbor(state.map.neighbor(field, direction_south), direction_south));
    Player_view view;
    make_player_view(get_tiles(), state, 0, {}, view);
    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = enemy, .unit_type = panzer, .amount = 15});

    Enemy_memory memory;
    memory.update(get_tiles(), view);
    memory.add_damage(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 9);
    memory.repair(get_tiles(), view); // two hexes away is no siege
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 19);

    state.find_unit(own)->location = state.map.neighbor(field, direction_south);
    make_player_view(get_tiles(), state, 0, {}, view);
    memory.repair(get_tiles(), view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 19);
}

// Rule R9: damage below 0 does nothing more to a city while it has defenders
TEST_F(Bot_decision, remembers_a_city_below_0_hit_points)
{
    set_terrain(field, find_city_terrain(4));
    const unit_t    city_type = get_tiles().get_city_unit_type(4);
    const unit_id_t city      = add(1, city_type, field);
    static_cast<void>(add(1, mech_inf, field));
    static_cast<void>(add(0, infantry_unit_type, state.map.neighbor(field, direction_south)));
    Player_view view;
    make_player_view(get_tiles(), state, 0, {}, view);
    const int amount = get_tiles().get_unit_type(city_type).hit_points + 5;
    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = city, .unit_type = city_type, .amount = amount});

    Enemy_memory memory;
    memory.update(get_tiles(), view);
    memory.add_damage(view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), city, city_type), -5);

    // An attack in every turn without an end
    view.events.back().amount = -lowest_hit_points / 2;
    for (int i = 0; i < 10; ++i) {
        memory.add_damage(view);
    }
    EXPECT_EQ(memory.get_hit_points(get_tiles(), city, city_type), lowest_hit_points + get_tiles().get_unit_type(city_type).hit_points);
}

// Rule R22
TEST_F(Bot_decision, knows_the_hit_points_that_the_game_shows)
{
    const unit_id_t enemy = add(1, panzer, field);
    static_cast<void>(add(0, infantry_unit_type, state.map.neighbor(field, direction_south)));
    state.find_unit(enemy)->hit_points = 7;
    state.parameters.enemy_health      = Enemy_health::shown;
    Player_view view;
    make_player_view(get_tiles(), state, 0, {}, view);
    Enemy_memory memory;
    memory.update(get_tiles(), view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 7);
    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = enemy, .unit_type = panzer, .amount = 3});
    view.enemy_units.at(0).hit_points = 4;
    memory.add_damage(view);
    memory.update(get_tiles(), view);
    EXPECT_EQ(memory.get_hit_points(get_tiles(), enemy, panzer), 4); // the damage of the event counts once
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
    const std::vector<Move_command> attacks = play_turn(bot); // refused without the damage, see above
    ASSERT_FALSE(attacks.empty());
    EXPECT_EQ(attacks.front(), (Move_command{.unit = unit, .target = target}));
}

// The damage of one attack is repaired in the city, and that of several in one turn adds up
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

    // The commands of one turn of player 0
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
    static_cast<void>(place(heavy_panzer)); // a close attack loses as much as it takes; a shot takes 5 % of it
    const unit_id_t gun = add(0, heavy_panzer, Tile_coordinate{10, 14}); // range 4
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 2);
    EXPECT_EQ(state.map.distance(state.find_unit(gun)->location, target), 4);
}

TEST_F(Bot_fire, leaves_out_a_shot_that_takes_less_than_the_least_share)
{
    static_cast<void>(place(buggy)); // a shot of a heavy panzer takes 4 % of it
    const unit_id_t gun = add(0, heavy_panzer, Tile_coordinate{10, 14});
    const Game_state start = state;
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shots(get_commands(bot), gun), 0);

    state = start;
    Bot any_shot_bot{get_tiles(), 1, 0, Bot_settings{.least_shot_share = 0.01}};
    EXPECT_EQ(count_shots(get_commands(any_shot_bot), gun), 2);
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
    memory.update(get_tiles(), view);
    while (state.find_unit(enemy)->hit_points == 24) {
        state.find_unit(gun)->shots_fired = 0;
        ASSERT_EQ(execute(get_tiles(), state, 0, Ranged_attack_command{.unit = gun, .target = target}, events), Command_result::ok);
        ASSERT_NE(state.find_unit(enemy), nullptr);
    }
    make_player_view(get_tiles(), state, 0, events, view);
    memory.add_damage(view);
    memory.update(get_tiles(), view);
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

    [[nodiscard]] auto find_first_step(const unit_id_t unit, const Bot_settings& settings = make_settings_without_scouts()) -> std::optional<Tile_coordinate>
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
    for (const coordinate_t x : std::initializer_list<coordinate_t>{7, 8, 9, 10, 11, 12, 13}) {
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
    Bot_settings distance_settings = make_distance_settings();
    distance_settings.scouts        = Scout_policy::never;
    EXPECT_EQ(find_first_step(aircraft, distance_settings).value_or(Tile_coordinate{0, 7}), (Tile_coordinate{0, 7}));
}

// Hiding, disbanding and shelling. Only the units that a test adds and the cities are there.
class Bot_feature : public Bot_way
{
protected:
    [[nodiscard]] auto add_resting(const unit_t type, const Tile_coordinate position) -> unit_id_t
    {
        const unit_id_t unit = add(0, type, position);
        state.find_unit(unit)->move_points = 0;
        return unit;
    }

    // The turn of player 0, and then that of player 1 without commands
    [[nodiscard]] auto play_turn_of(Bot& bot) -> std::vector<Game_command>
    {
        std::vector<Game_command> commands;
        Player_view               view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command   command = bot.next_command(view);
            const Command_result result  = execute(get_tiles(), state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            if (std::holds_alternative<End_round_command>(command)) {
                break;
            }
            commands.push_back(command);
        }
        EXPECT_EQ(execute(get_tiles(), state, 1, End_round_command{}, events), Command_result::ok);
        return commands;
    }

    [[nodiscard]] auto play_turn_of() -> std::vector<Game_command>
    {
        Bot bot{get_tiles(), 1, 0};
        return play_turn_of(bot);
    }

    template <typename T>
    [[nodiscard]] static auto find_commands(const std::vector<Game_command>& commands) -> std::vector<T>
    {
        std::vector<T> found;
        for (const Game_command& command : commands) {
            if (const T* const of_type = std::get_if<T>(&command)) {
                found.push_back(*of_type);
            }
        }
        return found;
    }

    [[nodiscard]] static auto is_hiding(const std::vector<Game_command>& commands, const unit_id_t unit) -> bool
    {
        const std::vector<Set_mode_command> changes = find_commands<Set_mode_command>(commands);
        return std::find(changes.begin(), changes.end(), Set_mode_command{.unit = unit, .mode = Unit_mode::low}) != changes.end();
    }

    static constexpr terrain_t forest     = 41;
    static constexpr terrain_t river      = 5;
    static constexpr unit_t    heavy_aa   = 24; // sees 4 hexes
    static constexpr unit_t    submarine  = 22;
    static constexpr unit_t    destroyer  = 17;
    static constexpr unit_t    battleship = 20;
    static constexpr unit_t    transport  = 21;
    static constexpr unit_t    settler    = 1;

    const Tile_coordinate two_south  {10, 14};
    const Tile_coordinate three_south{10, 15};
};

TEST_F(Bot_feature, a_resting_unit_hides_from_a_stronger_enemy)
{
    set_known_terrain(field, forest);
    const unit_id_t unit = add_resting(infantry_unit_type, field);
    static_cast<void>(add(1, mech_inf, two_south));
    const Game_state start = state;
    EXPECT_TRUE(is_hiding(play_turn_of(), unit));

    state = start;
    Bot plain_bot{get_tiles(), 1, 0, make_plain_settings()};
    EXPECT_TRUE(find_commands<Set_mode_command>(play_turn_of(plain_bot)).empty());

    state = start;
    state.turn = state.parameters.protection_turn_count - 1; // nobody attacks before the next turn of the unit
    EXPECT_FALSE(is_hiding(play_turn_of(), unit));
}

TEST_F(Bot_feature, a_unit_stays_up_without_a_stronger_enemy_in_reach)
{
    set_known_terrain(field, forest);
    const unit_id_t  unit  = add_resting(infantry_unit_type, field);
    const Game_state start = state;
    EXPECT_FALSE(is_hiding(play_turn_of(), unit));

    static_cast<void>(add(1, settler, two_south)); // loses against it
    EXPECT_FALSE(is_hiding(play_turn_of(), unit));

    state = start;
    static_cast<void>(add_resting(heavy_aa, {11, 12}));
    static_cast<void>(add(1, mech_inf, {10, 0}));  // 4 hexes away over the edge of the map
    EXPECT_FALSE(is_hiding(play_turn_of(), unit));
}

TEST_F(Bot_feature, the_eyes_of_a_gun_stay_up)
{
    set_known_terrain(field, forest);
    const unit_id_t eyes = add_resting(infantry_unit_type, field);
    static_cast<void>(add(1, mech_inf, two_south));
    const Game_state start = state;
    static_cast<void>(add_resting(artillery, {10, 9})); // 5 hexes from the enemy, sees 2
    EXPECT_FALSE(is_hiding(play_turn_of(), eyes));

    state = start;
    static_cast<void>(add_resting(artillery, {0, 6})); // out of range
    EXPECT_TRUE(is_hiding(play_turn_of(), eyes));
}

// An enemy that stays, or comes and goes. The unit looks whether the enemy is still there, each time after twice as many turns.
TEST_F(Bot_feature, a_unit_does_not_go_up_and_down)
{
    state.map.hex_circle(field, 0, 1, [this](const Tile_coordinate position) -> void { set_known_terrain(position, forest); }); // no way out while hidden
    for (const int period : {100, 1, 3, 5}) {
        const Game_state start = state;
        const unit_id_t  unit  = add(0, infantry_unit_type, field);
        const unit_id_t  enemy = add(1, mech_inf, two_south);
        Bot              bot{get_tiles(), 1, 0};
        int              change_count = 0;
        for (int turn = 0; turn < 60; ++turn) {
            for (const Unit& other : std::vector<Unit>{state.units}) { // what the city has built
                if ((other.player == 0) && (other.id != unit) && !is_city(get_tiles(), other)) {
                    state.remove_unit(other.id);
                }
            }
            state.find_unit(unit)->move_points = 0;
            state.find_unit(enemy)->location   = ((turn / period) % 2 == 0) ? two_south : Tile_coordinate{10, 2};
            change_count += static_cast<int>(find_commands<Set_mode_command>(play_turn_of(bot)).size());
            EXPECT_TRUE((period != 100) || (state.find_unit(unit)->mode == Unit_mode::low)) << turn; // whenever the enemy can come
        }
        EXPECT_GE(change_count, 1) << period;
        EXPECT_LE(change_count, 9) << period;
        GTEST_LOG_(INFO) << "period " << period << ": " << change_count << " changes in 60 turns";
        state = start;
    }
}

TEST_F(Bot_feature, a_hidden_unit_in_danger_stays_but_for_a_free_city)
{
    set_known_terrain(field, forest);
    const unit_id_t unit = add(0, infantry_unit_type, field);
    state.find_unit(unit)->mode        = Unit_mode::low;
    state.find_unit(unit)->move_points = 20;
    static_cast<void>(add(1, mech_inf, two_south));
    static_cast<void>(add_resting(fighter, {12, 13})); // sees the enemy
    state.remove_unit(cities[1]); // out of sight it looks like a free one
    set_known_terrain(get_city_location(1), Terrain_default);
    const Game_state start = state;
    static_cast<void>(play_turn_of());
    EXPECT_EQ(state.find_unit(unit)->location, field);

    state = start;
    set_known_terrain({10, 11}, find_city_terrain(2));
    static_cast<void>(play_turn_of());
    EXPECT_NE(state.find_unit(unit), nullptr);
    EXPECT_TRUE(has_own_city(get_tiles(), state, 0, {10, 11}) || (state.find_unit(unit)->location == Tile_coordinate{10, 11}));
}

TEST_F(Bot_feature, a_hidden_unit_comes_up_when_the_enemy_is_gone)
{
    set_known_terrain(field, forest);
    const unit_id_t unit  = add_resting(infantry_unit_type, field);
    const unit_id_t enemy = add(1, mech_inf, two_south);
    Bot             bot{get_tiles(), 1, 0};
    EXPECT_TRUE(is_hiding(play_turn_of(bot), unit));
    state.remove_unit(enemy);
    for (int turn = 0; turn < 6; ++turn) {
        static_cast<void>(play_turn_of(bot));
    }
    EXPECT_EQ(state.find_unit(unit)->mode, Unit_mode::normal);
}

class Bot_submarine : public Bot_feature
{
protected:
    void SetUp() override
    {
        Bot_feature::SetUp();
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                if ((position.y >= 7) && (position.y <= 15)) {
                    set_known_terrain(position, water);
                }
            }
        );
    }
};

// Carriers as air bases, on the water of Bot_submarine
class Bot_carrier : public Bot_submarine
{
protected:
    [[nodiscard]] static auto make_air_base_settings() -> Bot_settings
    {
        Bot_settings settings;
        settings.carriers = Carrier_policy::air_base;
        return settings;
    }

    static constexpr unit_t at_fighter = 12;
    static constexpr unit_t carrier    = 19;
};

TEST_F(Bot_carrier, an_aircraft_next_to_a_carrier_goes_aboard_after_its_moves)
{
    const unit_id_t ship     = add_resting(carrier, {10, 10});
    const unit_id_t aircraft = add_resting(at_fighter, {10, 9});
    state.find_unit(aircraft)->fuel = 10;
    const Game_state start = state;
    Bot              bot{get_tiles(), 1, 0, make_air_base_settings()};
    const std::vector<Load_command> loads = find_commands<Load_command>(play_turn_of(bot));
    ASSERT_EQ(loads.size(), 1u);
    EXPECT_EQ(loads.front(), (Load_command{.carrier = ship, .unit = aircraft}));
    EXPECT_EQ(state.find_unit(aircraft)->carrier, ship);

    state = start;
    EXPECT_TRUE(find_commands<Load_command>(play_turn_of()).empty()); // without the setting
}

TEST_F(Bot_carrier, a_repaired_aircraft_aboard_takes_off_towards_an_enemy_in_reach)
{
    const unit_id_t ship     = add_resting(carrier, {10, 10});
    const unit_id_t aircraft = add(0, at_fighter, {10, 10});
    state.find_unit(aircraft)->carrier = ship;
    state.find_unit(ship)->cargo_used  = get_tiles().get_unit_type(at_fighter).hit_points / 4;
    static_cast<void>(add(1, destroyer, {10, 14}));
    static_cast<void>(add_resting(destroyer, {7, 14})); // sees it, which the aircraft aboard does not (rule R12)
    Bot bot{get_tiles(), 1, 0, make_air_base_settings()};
    const std::vector<Unload_command> take_offs = find_commands<Unload_command>(play_turn_of(bot));
    ASSERT_GE(take_offs.size(), 1u);
    EXPECT_EQ(take_offs.front().unit, aircraft);
    EXPECT_EQ(state.map.distance(take_offs.front().target, {10, 14}), 3);
}

TEST_F(Bot_carrier, a_warship_escorts_an_air_base)
{
    static_cast<void>(add_resting(carrier, {10, 10}));
    const unit_id_t escort = add(0, destroyer, {10, 14});
    Bot_settings    settings = make_air_base_settings();
    settings.escorts = Escort_policy::warships;
    Bot bot{get_tiles(), 1, 0, settings};
    static_cast<void>(play_turn_of(bot));
    EXPECT_EQ(state.map.distance(state.find_unit(escort)->location, {10, 10}), 1);
}

TEST_F(Bot_submarine, dives_before_it_fires_and_hits_what_it_does_not_see_any_more)
{
    const unit_id_t boat = add_resting(submarine, {10, 9});
    static_cast<void>(add(1, battleship, {10, 12}));
    const Game_state                start    = state;
    const std::vector<Game_command> commands = play_turn_of();
    ASSERT_GE(commands.size(), 1u);
    EXPECT_TRUE(is_hiding(commands, boat));
    const std::vector<Ranged_attack_command> shots = find_commands<Ranged_attack_command>(commands);
    ASSERT_EQ(shots.size(), 2u);
    EXPECT_EQ(shots.front(), (Ranged_attack_command{.unit = boat, .target = {10, 12}}));
    EXPECT_EQ(state.find_unit(boat)->mode, Unit_mode::low);

    state = start;
    Bot plain_bot{get_tiles(), 1, 0, make_plain_settings()};
    EXPECT_FALSE(is_hiding(play_turn_of(plain_bot), boat));
}

TEST_F(Bot_submarine, stays_up_where_only_that_reaches_the_enemy)
{
    const unit_id_t boat = add_resting(submarine, {10, 8});
    static_cast<void>(add_resting(destroyer, {0, 8}));
    static_cast<void>(add(1, transport, {10, 12})); // 4 hexes away, and nobody who could come
    state.units.back().mode = Unit_mode::normal;
    static_cast<void>(add_resting(destroyer, {11, 9})); // sees it
    const std::vector<Game_command> commands = play_turn_of();
    const std::vector<Ranged_attack_command> shots = find_commands<Ranged_attack_command>(commands);
    EXPECT_TRUE(std::any_of(shots.begin(), shots.end(), [boat](const Ranged_attack_command& shot) -> bool { return shot.unit == boat; }));
}

TEST_F(Bot_submarine, dives_before_it_comes_into_the_reach_of_an_enemy)
{
    const unit_id_t boat = add(0, submarine, {10, 8});
    static_cast<void>(add_resting(destroyer, {12, 9})); // sees 4 hexes
    static_cast<void>(add(1, destroyer, {10, 12}));
    const std::vector<Game_command> commands = play_turn_of();
    bool is_low = false;
    for (const Game_command& command : commands) {
        const Set_mode_command* const mode = std::get_if<Set_mode_command>(&command);
        const Move_command* const     move = std::get_if<Move_command>(&command);
        is_low = is_low || ((mode != nullptr) && (mode->unit == boat));
        EXPECT_FALSE((move != nullptr) && (move->unit == boat) && !is_low);
    }
    EXPECT_TRUE(is_low);
}

TEST_F(Bot_submarine, stays_up_without_an_enemy)
{
    const unit_id_t boat = add(0, submarine, {10, 9});
    EXPECT_FALSE(is_hiding(play_turn_of(), boat));
}

class Bot_limit : public Bot_feature
{
protected:
    void SetUp() override
    {
        Bot_feature::SetUp();
        state.players[0].technology = 60;
        Unit& city = *state.find_unit(cities[0]);
        city.production          = heavy_panzer;
        city.production_progress = 100;
        static_cast<void>(add(1, heavy_panzer, {10, 12}));
        static_cast<void>(add(1, heavy_panzer, {12, 12}));
        eyes = add_resting(heavy_panzer, {11, 10});
    }

    // With the type that the city prefers at the limit
    void fill_with_best()
    {
        const Game_state start = state;
        fill(infantry_unit_type);
        static_cast<void>(play_turn_of());
        const unit_t best = state.find_unit(cities[0])->production;
        state = start;
        state.find_unit(eyes)->type            = best;
        state.find_unit(cities[0])->production = best; // so that the city is still ready
        fill(best);
    }

    unit_id_t eyes{no_unit_id}; // sees the enemies

    void fill(const unit_t type)
    {
        // Two in each hex count for the limit only
        state.map.for_each_tile(
            [this, type](const Tile_coordinate position) -> void {
                for (int i = 0; i < 2; ++i) {
                    const bool is_free = (position.x >= 15) && (position.y >= 2) && (position.y <= 14);
                    if (is_free && (state.get_unit_count(0) < max_unit_count)) {
                        static_cast<void>(add_resting(type, position));
                    }
                }
            }
        );
        for (int i = 0; state.get_unit_count(0) < max_unit_count; ++i) {
            static_cast<void>(add_resting(type, {static_cast<coordinate_t>(i % 5), static_cast<coordinate_t>(8 + ((i / 5) % 7))}));
        }
    }
};

TEST_F(Bot_limit, makes_room_for_a_better_unit)
{
    fill(infantry_unit_type);
    const Game_state start = state;
    const std::vector<Disband_command> disbanded = find_commands<Disband_command>(play_turn_of());
    ASSERT_EQ(disbanded.size(), 1u); // one city waits
    EXPECT_EQ(start.find_unit(disbanded.front().unit)->type, infantry_unit_type);

    state = start;
    Bot plain_bot{get_tiles(), 1, 0, make_plain_settings()};
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of(plain_bot)).empty());
}

TEST_F(Bot_limit, keeps_its_units_while_there_is_room)
{
    fill(infantry_unit_type);
    state.remove_unit(state.units.back().id);
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of()).empty());
}

TEST_F(Bot_limit, keeps_its_units_when_the_city_has_nothing_better)
{
    fill_with_best();
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of()).empty());
}

TEST_F(Bot_limit, keeps_its_last_capturer)
{
    constexpr unit_t at_fighter = 12; // no capturer, so that only the infantry are
    const auto       fill_with_fighters = [this]() -> void {
        state.find_unit(cities[0])->production = at_fighter;
        state.find_unit(eyes)->type            = at_fighter;
        fill(at_fighter);
    };
    const unit_id_t  first = add_resting(infantry_unit_type, {15, 1});
    const Game_state start = state;
    fill_with_fighters();
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of()).empty());

    state = start;
    const unit_id_t second = add_resting(infantry_unit_type, {16, 1});
    fill_with_fighters();
    const std::vector<Disband_command> disbanded = find_commands<Disband_command>(play_turn_of());
    ASSERT_EQ(disbanded.size(), 1u);
    EXPECT_TRUE((disbanded.front().unit == first) || (disbanded.front().unit == second));
}

// Rule R9: the city falls when the last other unit leaves it without hit points
TEST_F(Bot_limit, keeps_the_last_unit_in_a_city_without_hit_points)
{
    constexpr unit_t torpedo_boat = 16; // the least worth, and no defender of a city
    const unit_id_t  boat         = add_resting(torpedo_boat, get_city_location(0));
    fill_with_best();
    const Game_state start = state;
    const std::vector<Disband_command> disbanded = find_commands<Disband_command>(play_turn_of());
    ASSERT_EQ(disbanded.size(), 1u);
    EXPECT_EQ(disbanded.front().unit, boat);

    state = start;
    state.find_unit(cities[0])->hit_points = 0;
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of()).empty());
    EXPECT_NE(state.find_unit(cities[0]), nullptr);
}

TEST_F(Bot_limit, keeps_the_guard_of_a_city_and_who_is_next_to_an_enemy)
{
    static_cast<void>(add_resting(infantry_unit_type, get_city_location(0)));
    static_cast<void>(add_resting(infantry_unit_type, {10, 11}));
    fill_with_best();
    EXPECT_TRUE(find_commands<Disband_command>(play_turn_of()).empty());
}

class Bot_shelling : public Bot_feature
{
protected:
    // A river around the world between the cities in the north and an enemy in the south, with one bridge
    void SetUp() override
    {
        Bot_feature::SetUp();
        for (coordinate_t x = 0; x < 20; ++x) {
            set_known_terrain({x, 8},  river);
            set_known_terrain({x, 15}, river);
        }
        set_known_terrain(bridge, Terrain_bridges[direction_north]);
        gun = add(0, heavy_gun, get_city_location(0));     // 4 hexes from the bridge
        static_cast<void>(add_resting(heavy_aa, {2, 6})); // sees the bridge, but not the enemies
        for (coordinate_t x = 0; x < 4; ++x) {
            static_cast<void>(add(1, heavy_panzer, {x, 13}));
        }
        state.remove_unit(cities[1]); // nothing in the north for the own units to go to
        state.parameters.protection_turn_count = 0;
    }

    // The bot has seen the enemies, and does not see them any more
    void show_enemies(Bot& bot)
    {
        const unit_id_t eyes = add(0, fighter, {2, 11});
        Player_view     view;
        make_player_view(get_tiles(), state, 0, {}, view);
        EXPECT_GE(view.enemy_units.size(), 4u);
        bot.on_view(view);
        state.remove_unit(eyes);
    }

    // Until the bridge is broken, but not for longer than the bot remembers the enemies
    [[nodiscard]] auto count_shells(Bot& bot, const int round_count) -> int
    {
        int count = 0;
        show_enemies(bot);
        for (int turn = 0; turn < round_count; ++turn) {
            for (const Ranged_attack_command& shot : find_commands<Ranged_attack_command>(play_turn_of(bot))) {
                count += (shot.target == bridge) ? 1 : 0;
            }
            show_enemies(bot);
        }
        return count;
    }

    [[nodiscard]] auto is_bridge_broken() const -> bool
    {
        return get_terrain_type_at(get_tiles(), state.map, bridge).strength == 0;
    }

    const Tile_coordinate bridge{0, 8};
    unit_id_t             gun{no_unit_id};
};

TEST_F(Bot_shelling, breaks_the_bridge_that_stronger_enemies_need_and_stops)
{
    const Game_state start = state;
    Bot              bot{get_tiles(), 1, 0};
    EXPECT_GT(count_shells(bot, 4), 0);
    EXPECT_TRUE(is_bridge_broken());
    EXPECT_EQ(count_shells(bot, 2), 0);

    state = start;
    Bot plain_bot{get_tiles(), 1, 0, make_plain_settings()};
    EXPECT_EQ(count_shells(plain_bot, 4), 0);
}

TEST_F(Bot_shelling, keeps_the_bridge_that_own_units_need)
{
    for (coordinate_t x = 4; x < 10; ++x) {
        static_cast<void>(add_resting(heavy_panzer, {x, 5}));
    }
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shells(bot, 2), 0);
}

TEST_F(Bot_shelling, keeps_its_ammunition_away_from_a_city)
{
    Unit& unit = *state.find_unit(gun);
    unit.location    = {0, 5};
    unit.move_points = 0;
    unit.ammunition  = get_tiles().get_unit_type(heavy_gun).ranged_attack_ammo / 2;
    Bot bot{get_tiles(), 1, 0};
    EXPECT_EQ(count_shells(bot, 1), 0);
}

// Terrain with a unit on it is not damaged, and the bot is not told why
TEST_F(Bot_shelling, gives_up_when_nothing_happens)
{
    const unit_id_t hidden = add(1, infantry_unit_type, bridge);
    Bot             bot{get_tiles(), 1, 0};
    state.find_unit(hidden)->mode = Unit_mode::low;
    int count = 0;
    for (int turn = 0; turn < 12; ++turn) {
        state.find_unit(hidden)->hit_points = 1000;
        for (Unit& unit : state.units) {
            unit.move_points = 0; // nobody goes next to it and sees it
        }
        count += count_shells(bot, 1);
    }
    EXPECT_EQ(count, Bot_settings{}.shell_limit);
}

} // namespace power_deluxe::test
