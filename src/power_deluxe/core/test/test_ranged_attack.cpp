#include "game_fixture.hpp"

#include "combat.hpp"
#include "player_view.hpp"
#include "view_update.hpp"

#include <algorithm>
#include <numeric>
#include <optional>

namespace power_deluxe::test {

namespace {

constexpr unit_t panzer_type    = 7;  // range 3, ranged modifier 10, 20 turns, 1 shot
constexpr unit_t helichop_type  = 15; // range 3, no city defense, carries 5
constexpr unit_t transport_type = 21;
constexpr unit_t submarine_type = 22; // visible from 2
constexpr unit_t artillery_type = 25; // range 8, ranged modifier 30, 18 turns, 3 shots, vision 2

}

class Ranged_attack : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        start_fighting();
    }

    void start_fighting()
    {
        state.turn   = 5; // after the protection
        state.random = Random{11};
    }

    // An artillery at home, an enemy 4 hexes away that does not see it, and a unit that sees the enemy
    void place()
    {
        artillery = add(0, artillery_type,     home);
        spotter   = add(0, infantry_unit_type, beside_target);
        enemy     = add(1, infantry_unit_type, target);
    }

    [[nodiscard]] auto fire(const unit_id_t unit, const Tile_coordinate position) -> Command_result
    {
        return send(0, Ranged_attack_command{.unit = unit, .target = position});
    }

    [[nodiscard]] auto reduce_all(const int player) const -> std::vector<Known_event>
    {
        std::vector<Known_event> known_events;
        for (const Game_event& event : events) {
            const std::optional<Known_event> known = reduce_event(event, player);
            if (known.has_value()) {
                known_events.push_back(known.value());
            }
        }
        return known_events;
    }

    // Each try begins with the same units and another seed, until the shot has the wanted result
    template <typename F>
    void fire_until(const F& is_reached)
    {
        const Game_state before = state;
        for (uint64_t seed = 1; seed < 1000; ++seed) {
            state        = before;
            state.random = Random{seed};
            ASSERT_EQ(fire(artillery, target), Command_result::ok);
            if (is_reached()) {
                return;
            }
        }
        FAIL() << "no seed gives the result";
    }

    const Tile_coordinate home         {10, 13};
    const Tile_coordinate target       {10,  9};
    const Tile_coordinate beside_target{ 9,  9};
    unit_id_t             artillery{no_unit_id};
    unit_id_t             spotter  {no_unit_id};
    unit_id_t             enemy    {no_unit_id};
};

TEST_F(Ranged_attack, refusals_about_the_unit)
{
    place();
    EXPECT_EQ(fire(12345,     target), Command_result::no_such_unit);
    EXPECT_EQ(fire(enemy,     target), Command_result::not_own_unit);
    EXPECT_EQ(fire(spotter,   target), Command_result::no_ranged_attack);
    EXPECT_EQ(fire(cities[0], target), Command_result::no_ranged_attack);
    EXPECT_EQ(send(1, Ranged_attack_command{.unit = enemy, .target = home}), Command_result::not_current_player);

    const unit_id_t transport = add(0, transport_type, home);
    load(transport, artillery);
    EXPECT_EQ(fire(artillery, target), Command_result::unit_is_carried);
    state.find_unit(artillery)->carrier = no_unit_id;

    state.turn = 4; // protection 4 turns
    EXPECT_EQ(fire(artillery, target), Command_result::protection_in_force);
    state.turn = 5;

    state.find_unit(artillery)->shots_fired = 3;
    EXPECT_EQ(fire(artillery, target), Command_result::no_shot_left);
    state.find_unit(artillery)->shots_fired = 2;
    state.find_unit(artillery)->ammunition  = 0;
    EXPECT_EQ(fire(artillery, target), Command_result::out_of_ammunition);
    state.find_unit(artillery)->ammunition  = 1;
    EXPECT_EQ(fire(artillery, target), Command_result::ok);

    state.winner = 0;
    EXPECT_EQ(fire(artillery, target), Command_result::game_over);
}

TEST_F(Ranged_attack, without_city_defense_a_unit_does_not_fire_from_an_owned_city)
{
    const Tile_coordinate position{10, 11};
    const unit_id_t       helichop = add(0, helichop_type, home);
    const unit_id_t       panzer   = add(0, panzer_type,   home);
    const unit_id_t       struck   = add(1, infantry_unit_type, position);
    state.find_unit(struck)->hit_points = 100;
    set_terrain(home, find_city_terrain(4));
    const unit_id_t city = add(0, get_tiles().get_city_unit_type(4), home);
    EXPECT_EQ(fire(helichop, position), Command_result::no_fire_from_city);
    EXPECT_EQ(fire(panzer,   position), Command_result::ok);
    state.remove_unit(city); // a free city
    EXPECT_EQ(fire(helichop, position), Command_result::ok);
}

TEST_F(Ranged_attack, the_distance_is_above_one_and_up_to_the_range_also_over_the_edge)
{
    Tile_coordinate position{10, 1};
    const unit_id_t panzer = add(0, panzer_type, position);
    EXPECT_EQ(fire(panzer, position),                 Command_result::target_not_in_range);
    EXPECT_EQ(fire(panzer, Tile_coordinate{10, -1}),  Command_result::target_not_on_map);
    EXPECT_EQ(fire(panzer, Tile_coordinate{30, 300}), Command_result::target_not_on_map);
    for (int distance = 1; distance <= 4; ++distance) {
        position = state.map.neighbor(position, direction_north);
        add(1, infantry_unit_type, position);
        add(0, infantry_unit_type, state.map.neighbor(position, direction_north_east)); // sees it
        state.find_unit(panzer)->shots_fired = 0;
        EXPECT_EQ(fire(panzer, position), ((distance == 2) || (distance == 3)) ? Command_result::ok : Command_result::target_not_in_range) << distance;
    }
    EXPECT_EQ(position, (Tile_coordinate{10, 13}));
}

TEST_F(Ranged_attack, an_enemy_out_of_sight_gets_the_answer_of_an_empty_hex)
{
    place();
    const Tile_coordinate empty    {12, 10};
    const Tile_coordinate submerged{10,  8};
    const Tile_coordinate aside    { 8, 11};
    add(1, submarine_type, submerged);
    state.known_terrain[0].learn(empty,     state.map.get_terrain_tile(empty));
    state.known_terrain[0].learn(submerged, state.map.get_terrain_tile(submerged));
    state.find_unit(artillery)->shots_fired = -2; // more shots than a turn has
    EXPECT_EQ(fire(artillery, empty), Command_result::ok);
    ASSERT_LE(state.map.distance(beside_target, submerged), 2);
    EXPECT_EQ(fire(artillery, submerged), Command_result::ok);
    state.find_unit(spotter)->location = aside;
    ASSERT_GT(state.map.distance(aside, submerged), 2);
    EXPECT_EQ(fire(artillery, submerged), Command_result::ok);
    for (const Known_event& event : reduce_all(0)) {
        EXPECT_EQ(event.other_player, no_player);
    }
    state.remove_unit(spotter);
    EXPECT_EQ(fire(artillery, target), Command_result::ok); // the artillery sees 2 hexes
    EXPECT_EQ(state.find_unit(artillery)->shots_fired, 2);
}

TEST_F(Ranged_attack, strike_values)
{
    place();
    // A = 4 * 13 / 10 * 5 / 10 * 30 / 10 = 7.8, in 1/10000
    state.find_unit(artillery)->experience = 13;
    Strike_values values = get_strike_values(get_tiles(), state.map, *state.find_unit(artillery), *state.find_unit(enemy), Attack_kind::ranged);
    EXPECT_EQ(values.attack_numerator,   78000);
    EXPECT_EQ(values.attack_denominator, 10000);
    EXPECT_EQ(values.defense_numerator,    500);
    // Not in a close attack
    values = get_strike_values(get_tiles(), state.map, *state.find_unit(artillery), *state.find_unit(enemy));
    EXPECT_EQ(values.attack_numerator,   2600);
    EXPECT_EQ(values.attack_denominator, 1000);
    // A neutral modifier gives the values of a close attack: 10 * 5 / 10, in a city with modifier 10
    set_terrain(target, find_city_terrain(4));
    const unit_id_t panzer = add(0, panzer_type, home);
    values = get_strike_values(get_tiles(), state.map, *state.find_unit(panzer), *state.find_unit(enemy), Attack_kind::ranged);
    EXPECT_EQ(values.attack_numerator,   5000);
    EXPECT_EQ(values.attack_denominator, 1000);
    EXPECT_EQ(values.defense_numerator,  50 * get_terrain_type_at(get_tiles(), state.map, target).defence_bonus);
}

TEST_F(Ranged_attack, strikes_everyone_once_and_nobody_strikes_back)
{
    place();
    add(0, panzer_type, home); // in the same hex, does not take part
    const unit_id_t helichop = add(1, helichop_type, target);
    state.find_unit(enemy)   ->hit_points = 100;
    state.find_unit(helichop)->hit_points = 100;
    Random    expected        = state.random;
    const int infantry_attack = (60000 + expected.uniform(180000)) / 40000; // 4 * 5 / 10 * 3 = 6
    const int infantry_damage = std::max(0, infantry_attack - ((500 + expected.uniform(1500)) / 400));
    const int air_attack      = (30000 + expected.uniform( 90000)) / 40000; // 1 * 3
    const int air_damage      = std::max(0, air_attack - ((1200 + expected.uniform(3600)) / 400));
    Unit      after           = *state.find_unit(artillery);
    ASSERT_EQ(fire(artillery, target), Command_result::ok);
    EXPECT_TRUE(state.random == expected);
    EXPECT_EQ(state.find_unit(enemy)   ->hit_points, 100 - infantry_damage);
    EXPECT_EQ(state.find_unit(helichop)->hit_points, 100 - air_damage);

    after.ammunition  = 17; // and no move points
    after.shots_fired = 1;
    EXPECT_TRUE(*state.find_unit(artillery) == after);

    const Game_event event = find_event(Event_type::ranged_attack, artillery);
    EXPECT_EQ(event.player,         0);
    EXPECT_EQ(event.other_player,   1);
    EXPECT_EQ(event.location,       home);
    EXPECT_EQ(event.other_location, target);
    ASSERT_EQ(event.participants.size(), 3u);
    EXPECT_EQ(event.participants[0].unit, artillery);
    EXPECT_EQ(event.participants[0].side, Battle_side_index::attacker);
    EXPECT_EQ(event.participants[1].unit, enemy);
    EXPECT_EQ(event.participants[2].unit, helichop);
    EXPECT_EQ(event.participants[2].side, Battle_side_index::defender);
    const std::vector<Strike> strikes{{.striker = 0, .target = 1, .damage = infantry_damage}, {.striker = 0, .target = 2, .damage = air_damage}};
    EXPECT_TRUE(event.strikes == strikes);
}

TEST_F(Ranged_attack, an_aircraft_that_fired_but_did_not_move_loses_fuel)
{
    const unit_id_t helichop = add(0, helichop_type, home);
    add(1, infantry_unit_type, Tile_coordinate{10, 11});
    const int fuel = state.find_unit(helichop)->fuel;
    ASSERT_EQ(fire(helichop, Tile_coordinate{10, 11}), Command_result::ok);
    ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
    ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.find_unit(helichop)->fuel, fuel - 1);
}

TEST_F(Ranged_attack, ammunition_is_filled_up_where_a_unit_repairs_and_the_shots_come_back)
{
    const unit_id_t outside   = add(0, artillery_type, home);
    const unit_id_t in_city   = add(0, artillery_type, get_city_location(0));
    const unit_id_t carried   = add(0, artillery_type, Tile_coordinate{14, 13});
    const unit_id_t transport = add(0, transport_type, Tile_coordinate{14, 13});
    load(transport, carried);
    EXPECT_EQ(state.find_unit(outside)->ammunition,  18);
    EXPECT_EQ(state.find_unit(outside)->shots_fired, 0);
    for (const unit_id_t unit : {outside, in_city, carried}) {
        state.find_unit(unit)->ammunition  = 2;
        state.find_unit(unit)->shots_fired = 3;
    }
    ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.find_unit(outside)->shots_fired, 3); // they come back when the own turn begins
    ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.find_unit(outside)->ammunition,  2);
    EXPECT_EQ(state.find_unit(in_city)->ammunition,  18);
    EXPECT_EQ(state.find_unit(carried)->ammunition,  18);
    for (const unit_id_t unit : {outside, in_city, carried}) {
        EXPECT_EQ(state.find_unit(unit)->shots_fired, 0);
    }
}

TEST_F(Ranged_attack, a_type_without_ammunition_needs_none)
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(artillery_type).ranged_attack_ammo = 0;
    place();
    state.find_unit(enemy)    ->hit_points = 100;
    state.find_unit(artillery)->ammunition = 0;
    for (int shot = 0; shot < 3; ++shot) {
        EXPECT_EQ(execute(tiles, state, 0, Ranged_attack_command{.unit = artillery, .target = target}, events), Command_result::ok);
        EXPECT_EQ(state.find_unit(artillery)->ammunition, 0);
    }
    EXPECT_EQ(execute(tiles, state, 0, Ranged_attack_command{.unit = artillery, .target = target}, events), Command_result::no_shot_left);
}

TEST_F(Ranged_attack, a_city_falls_only_with_its_last_defender)
{
    place();
    set_terrain(target, find_city_terrain(3));
    const unit_id_t city = add(1, get_tiles().get_city_unit_type(3), target);
    state.find_unit(city) ->hit_points = 0; // fallen, but defended
    state.find_unit(enemy)->hit_points = 100;
    ASSERT_EQ(fire(artillery, target), Command_result::ok);
    EXPECT_NE(state.find_unit(city), nullptr);

    state.find_unit(enemy)->hit_points = 1;
    ASSERT_NO_FATAL_FAILURE(fire_until([this]() -> bool { return state.find_unit(enemy) == nullptr; }));
    EXPECT_EQ(state.find_unit(city), nullptr);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, city).cause, Event_cause::ranged_attack);
    EXPECT_EQ(get_terrain_type_at(get_tiles(), state.map, target).city_size, 3);
    EXPECT_EQ(state.find_unit(artillery)->experience, 11); // for the city, not for the infantry
}

TEST_F(Ranged_attack, cargo_is_not_struck_and_is_destroyed_with_its_carrier)
{
    place();
    const unit_id_t transport = add(1, transport_type, target);
    load(transport, enemy);
    state.find_unit(transport)->hit_points = 1;
    ASSERT_NO_FATAL_FAILURE(fire_until([this, transport]() -> bool { return state.find_unit(transport) == nullptr; }));
    EXPECT_EQ(state.find_unit(enemy), nullptr);
    EXPECT_EQ(find_event(Event_type::ranged_attack,  artillery).strikes.size(), 1u);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, transport).cause, Event_cause::ranged_attack);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, enemy)    .cause, Event_cause::carrier_destroyed);
}

TEST_F(Ranged_attack, the_last_unit_of_a_player_can_fall)
{
    place();
    state.remove_unit(cities[1]);
    state.remove_unit(infantry[1]);
    state.find_unit(enemy)->hit_points = 1;
    ASSERT_NO_FATAL_FAILURE(fire_until([this]() -> bool { return state.find_unit(enemy) == nullptr; }));
    EXPECT_EQ(state.winner, 0);
    EXPECT_EQ(count_events(Event_type::game_won), 1);
}

// Player 0 fires at player 1; player 2 sees only the artillery, player 3 only the target
class Ranged_attack_knowledge : public Ranged_attack
{
protected:
    void SetUp() override
    {
        make_game(4);
        start_fighting();
        place();
        add(2, infantry_unit_type, Tile_coordinate{10, 15});
        add(3, infantry_unit_type, Tile_coordinate{11, 8});
    }

    void expect_nothing_of_the_artillery(const Known_event& event) const
    {
        for (const Battle_participant& participant : event.participants) {
            EXPECT_EQ(participant.unit,    enemy);
            EXPECT_EQ(participant.seen_by, 0u);
        }
        for (const Strike& strike : event.strikes) {
            EXPECT_EQ(strike.striker, unseen_participant);
        }
        EXPECT_NE(event.unit,      artillery);
        EXPECT_NE(event.unit_type, artillery_type);
        EXPECT_FALSE(event.location == std::optional<Tile_coordinate>{home});
    }

    // As if another unit of player 2 had fired from elsewhere, also unseen
    void change_who_fired()
    {
        constexpr uint32_t player_2 = 1u << 2u;
        for (Game_event& event : events) {
            if (event.type == Event_type::ranged_attack) {
                event.player          = 2;
                event.unit            = 999;
                event.unit_type       = 26;
                event.location        = Tile_coordinate{1, 1};
                event.seen_by         = player_2;
                event.participants[0] = Battle_participant{.unit = 999, .unit_type = 26, .side = Battle_side_index::attacker, .seen_by = player_2};
            } else {
                event.other_player  = 2;
                event.other_seen_by = player_2;
            }
        }
    }
};

TEST_F(Ranged_attack_knowledge, the_target_learns_the_damage_and_nothing_of_who_fired)
{
    state.find_unit(enemy)->hit_points = 4;
    const Game_state before = state;
    for (const Event_type wanted : {Event_type::unit_damaged, Event_type::unit_destroyed, Event_type::ranged_attack}) {
        const std::size_t event_count = (wanted == Event_type::ranged_attack) ? 1u : 2u; // a shot without damage has only itself
        state = before;
        ASSERT_NO_FATAL_FAILURE(fire_until([this, wanted, event_count]() -> bool { return (events.size() == event_count) && (count_events(wanted) == 1); }));
        const std::vector<Known_event> known = reduce_all(1);
        ASSERT_EQ(known.size(), event_count);
        EXPECT_EQ(known[0].type,         Event_type::ranged_attack);
        EXPECT_EQ(known[0].player,       no_player);
        EXPECT_EQ(known[0].unit,         no_unit_id);
        EXPECT_FALSE(known[0].location.has_value());
        EXPECT_EQ(known[0].other_player, 1);
        EXPECT_TRUE(known[0].other_location == std::optional<Tile_coordinate>{target});
        ASSERT_EQ(known[0].strikes.size(), 1u);
        EXPECT_EQ(known[0].strikes[0].damage, events[0].strikes[0].damage);
        for (const Known_event& event : known) {
            expect_nothing_of_the_artillery(event);
        }
        if (event_count == 2) {
            EXPECT_EQ(known[1].type,         wanted);
            EXPECT_EQ(known[1].cause,        Event_cause::ranged_attack);
            EXPECT_EQ(known[1].player,       1);
            EXPECT_EQ(known[1].unit,         enemy);
            EXPECT_EQ(known[1].other_player, no_player);
        }
        const std::vector<Known_event> known_to_witness = reduce_all(3);
        change_who_fired();
        EXPECT_TRUE(reduce_all(1) == known);
        EXPECT_TRUE(reduce_all(3) == known_to_witness);
    }
}

TEST_F(Ranged_attack_knowledge, a_third_player_learns_only_the_part_it_sees)
{
    state.find_unit(enemy)->hit_points = 1;
    ASSERT_NO_FATAL_FAILURE(fire_until([this]() -> bool { return state.find_unit(enemy) == nullptr; }));

    const std::vector<Known_event> sees_artillery = reduce_all(2);
    ASSERT_EQ(sees_artillery.size(), 1u);
    EXPECT_EQ(sees_artillery[0].player,       0);
    EXPECT_EQ(sees_artillery[0].unit,         artillery);
    EXPECT_TRUE(sees_artillery[0].location == std::optional<Tile_coordinate>{home});
    EXPECT_EQ(sees_artillery[0].other_player, no_player);
    EXPECT_FALSE(sees_artillery[0].other_location.has_value());
    EXPECT_EQ(sees_artillery[0].participants.size(), 1u);
    EXPECT_TRUE(sees_artillery[0].strikes.empty());

    const std::vector<Known_event> sees_target = reduce_all(3);
    ASSERT_EQ(sees_target.size(), 2u);
    EXPECT_EQ(sees_target[0].player,       no_player);
    EXPECT_EQ(sees_target[0].other_player, 1);
    EXPECT_TRUE(sees_target[0].other_location == std::optional<Tile_coordinate>{target});
    ASSERT_EQ(sees_target[0].strikes.size(), 1u);
    EXPECT_EQ(sees_target[0].strikes[0].damage, unknown_damage); // only who fights is told
    EXPECT_EQ(sees_target[1].type,         Event_type::unit_destroyed);
    EXPECT_EQ(sees_target[1].other_player, no_player);
    for (const Known_event& event : sees_target) {
        expect_nothing_of_the_artillery(event);
    }
}

TEST_F(Ranged_attack_knowledge, a_target_that_sees_the_unit_learns_who_fired)
{
    add(1, infantry_unit_type, Tile_coordinate{11, 13});
    state.find_unit(enemy)->hit_points = 100;
    ASSERT_NO_FATAL_FAILURE(fire_until([this]() -> bool { return count_events(Event_type::unit_damaged) == 1; }));
    const std::vector<Known_event> known = reduce_all(1);
    ASSERT_EQ(known.size(), 2u);
    EXPECT_EQ(known[0].player,             0);
    EXPECT_EQ(known[0].unit,               artillery);
    EXPECT_TRUE(known[0].location == std::optional<Tile_coordinate>{home});
    EXPECT_EQ(known[0].strikes[0].striker, 0);
    EXPECT_EQ(known[1].other_player,       0);
}

TEST_F(Ranged_attack_knowledge, who_sees_neither_hex_is_sent_nothing)
{
    state.remove_unit(state.units.back().id); // the unit of player 3 beside the target
    Player_view before;
    Player_view after;
    View_update update;
    make_player_view(get_tiles(), state, 3, {}, before);
    ASSERT_EQ(fire(artillery, target), Command_result::ok);
    EXPECT_TRUE(reduce_all(3).empty());
    make_player_view(get_tiles(), state, 3, events, after);
    EXPECT_EQ(make_view_update(before, after, update), View_change::none);
}

// The strikes that the event of a close attack has
class Battle_strikes : public Ranged_attack
{
protected:
    const Tile_coordinate beside_home{10, 12};
};

TEST_F(Battle_strikes, their_damage_is_the_sum_of_the_damage_events)
{
    const unit_id_t unit    = add(0, panzer_type, home);
    const unit_id_t fighter = add(0, 10,          home);
    const unit_id_t struck  = add(1, panzer_type, beside_home);
    for (const unit_id_t id : {unit, fighter, struck}) {
        state.find_unit(id)->hit_points = 200;
    }
    ASSERT_EQ(send(0, Move_command{.unit = unit, .target = beside_home}), Command_result::ok);
    const Game_event event = find_event(Event_type::attack, unit);
    ASSERT_EQ(event.participants.size(), 3u);
    ASSERT_EQ(event.strikes.size(),      24u); // 6 turns of 2 + 2
    EXPECT_EQ(event.strikes[0].striker,  0);
    EXPECT_EQ(event.strikes[1].striker,  1);
    EXPECT_EQ(event.strikes[2].striker,  2);
    EXPECT_EQ(event.strikes[2].target,   0);
    EXPECT_EQ(event.strikes[3].target,   1);
    for (int i = 0; i < 3; ++i) {
        const int damage = std::accumulate(
            event.strikes.begin(),
            event.strikes.end(),
            0,
            [i](const int sum, const Strike& strike) -> int { return sum + ((strike.target == i) ? strike.damage : 0); }
        );
        const unit_id_t id = event.participants[static_cast<std::size_t>(i)].unit;
        EXPECT_EQ(damage, 200 - state.find_unit(id)->hit_points);
        if (damage > 0) {
            EXPECT_EQ(find_event(Event_type::unit_damaged, id).amount, damage);
        }
    }
}

TEST_F(Battle_strikes, the_largest_battle_has_the_largest_counts)
{
    unit_id_t attacker{no_unit_id};
    for (int player = 0; player < 2; ++player) {
        const Tile_coordinate location = (player == 0) ? home : beside_home;
        set_terrain(location, find_city_terrain(4));
        add(player, get_tiles().get_city_unit_type(4), location);
        for (int i = 1; i < max_stack_size; ++i) {
            const unit_id_t id = add(player, infantry_unit_type, location);
            attacker = (player == 0) ? id : attacker;
        }
    }
    for (Unit& unit : state.units) {
        unit.hit_points = 100000;
    }
    ASSERT_EQ(send(0, Move_command{.unit = attacker, .target = beside_home}), Command_result::ok);
    EXPECT_EQ(events[0].participants.size(), static_cast<std::size_t>(max_battle_participant_count));
    EXPECT_EQ(events[0].strikes.size(),      static_cast<std::size_t>(max_strike_count));
}

} // namespace power_deluxe::test
