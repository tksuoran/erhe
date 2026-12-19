#include "game_fixture.hpp"

#include "combat.hpp"
#include "player_view.hpp"
#include "state_hash.hpp"
#include "view_update.hpp"
#include "vision.hpp"

#include <algorithm>
#include <vector>

namespace hextiles::test {

namespace {

constexpr terrain_t forest         = 41;
constexpr terrain_t bridge         = 11; // light ground can be low there, and it costs 15
constexpr terrain_t deep_water     = 1;
constexpr unit_t    panzer_type    = 7;
constexpr unit_t    bomber_type    = 11;
constexpr unit_t    transport_type = 21;
constexpr unit_t    submarine_type = 22;
constexpr unit_t    artillery_type = 25;

}

// Rule R16. Infantry: 30 move points, vision 2, seen from 3; low 20, 1 and 1, defense x 1.5.
class Low_mode : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = 5; // after the protection
        set_terrain(hex, forest);
        unit = add(0, infantry_unit_type, hex);
        for (int player = 0; player < 2; ++player) {
            make_player_view(get_tiles(), state, player, {}, views[player]);
        }
    }

    [[nodiscard]] auto set_mode(const Unit_mode mode) -> Command_result { return send(0, Set_mode_command{.unit = unit, .mode = mode}); }
    [[nodiscard]] auto get     () const -> const Unit& { return *state.find_unit(unit); }

    // The view of a player after the last command, made by an update and compared with a new one
    auto update_view(const int player) -> const Player_view&
    {
        Player_view fresh;
        make_player_view(get_tiles(), state, player, events, fresh);
        change = make_view_update(views[player], fresh, update);
        if (change == View_change::changed) {
            EXPECT_EQ(apply_view_update(get_tiles(), update, views[player]), View_update_result::ok);
        } else {
            views[player].events.clear();
        }
        EXPECT_TRUE(views[player] == fresh);
        return views[player];
    }

    // Player 1 is told nothing at all
    void expect_unnoticed()
    {
        const Player_view before = views[1];
        static_cast<void>(update_view(1));
        EXPECT_EQ(change, View_change::none);
        EXPECT_EQ(views[1].find_enemy_unit(unit), nullptr);
        EXPECT_TRUE(views[1].events.empty());
        EXPECT_TRUE(views[1].visible == before.visible);
    }

    const Tile_coordinate hex{10, 10};
    unit_id_t             unit{no_unit_id};
    Player_view           views[2];
    View_update           update;
    View_change           change{View_change::none};
};

TEST_F(Low_mode, is_refused_with_the_reason)
{
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::already_in_mode);
    EXPECT_EQ(send(1, Set_mode_command{.unit = infantry[1], .mode = Unit_mode::low}), Command_result::not_current_player);
    EXPECT_EQ(send(0, Set_mode_command{.unit = infantry[1], .mode = Unit_mode::low}), Command_result::not_own_unit);
    EXPECT_EQ(send(0, Set_mode_command{.unit = 999,         .mode = Unit_mode::low}), Command_result::no_such_unit);
    EXPECT_EQ(send(0, Set_mode_command{.unit = cities[0],   .mode = Unit_mode::low}), Command_result::no_low_mode);
    EXPECT_EQ(send(0, Set_mode_command{.unit = infantry[0], .mode = Unit_mode::low}), Command_result::no_low_mode_here); // in a city
    const unit_id_t panzer    = add(0, panzer_type,    {12, 10});
    const unit_id_t transport = add(0, transport_type, {14, 10});
    set_terrain({12, 10}, forest);
    EXPECT_EQ(send(0, Set_mode_command{.unit = panzer, .mode = Unit_mode::low}), Command_result::no_low_mode);

    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_TRUE(events.empty());
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::already_in_mode);
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::ok);
    load(transport, unit);
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::unit_is_carried);
}

TEST_F(Low_mode, cuts_the_move_points_and_coming_up_gives_none_back)
{
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(get().move_points, 20);
    EXPECT_FALSE(get().moved);
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::ok);
    EXPECT_EQ(get().move_points, 20);
    state.find_unit(unit)->move_points = 5;
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(get().move_points, 5);

    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(get().mode,        Unit_mode::low); // it stays so
    EXPECT_EQ(get().move_points, 20);
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = {10, 9}}), Command_result::ok);
    EXPECT_EQ(get().mode,        Unit_mode::normal); // open terrain
    EXPECT_EQ(get().move_points, 5);
}

TEST_F(Low_mode, stays_where_the_terrain_allows_it)
{
    set_terrain({10, 9}, bridge);
    set_terrain({10, 11}, forest); // costs 30
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = {10, 11}}), Command_result::not_enough_move_points);
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = {10,  9}}), Command_result::ok);
    EXPECT_EQ(get().mode, Unit_mode::low);
}

TEST_F(Low_mode, ends_in_a_carrier_and_in_a_city)
{
    const unit_id_t transport = add(0, transport_type, {10, 9});
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(send(0, Load_command{.carrier = transport, .unit = unit}), Command_result::ok);
    EXPECT_EQ(get().mode, Unit_mode::normal);

    const unit_id_t captor = add(0, infantry_unit_type, {15, 12});
    set_terrain({15, 12}, find_city_terrain(2));
    state.find_unit(captor)->mode = Unit_mode::low; // no move leads there in low mode
    EXPECT_EQ(send(0, Capture_command{.unit = captor, .name = {}}), Command_result::ok);
    EXPECT_EQ(state.find_unit(captor)->mode, Unit_mode::normal);
}

TEST_F(Low_mode, multiplies_the_attack_and_the_defense)
{
    const unit_id_t enemy  = add(1, infantry_unit_type, {10, 9});
    const auto      values = [this, enemy]() -> Strike_values { return get_strike_values(get_tiles(), state.map, *state.find_unit(enemy), get()); };
    const Strike_values normal = values();
    EXPECT_EQ(normal.defense_denominator, Strike_values::base_defense_denominator);
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    const Strike_values low = values();
    EXPECT_EQ(low.defense_numerator,   normal.defense_numerator * 15);
    EXPECT_EQ(low.defense_denominator, normal.defense_denominator * 10);
    EXPECT_EQ(low.attack_numerator,    normal.attack_numerator); // that of the enemy

    // Its own attack has a neutral factor, the one of a submarine is doubled
    EXPECT_EQ(get_strike_values(get_tiles(), state.map, get(), *state.find_unit(enemy)).attack_denominator, Strike_values::base_attack_denominator);
    const unit_id_t submarine = add(0, submarine_type, {15, 12});
    const unit_id_t ship      = add(1, transport_type, {15, 11});
    const int       attack    = get_strike_values(get_tiles(), state.map, *state.find_unit(submarine), *state.find_unit(ship)).attack_numerator;
    state.find_unit(submarine)->mode = Unit_mode::low;
    const Strike_values dived = get_strike_values(get_tiles(), state.map, *state.find_unit(submarine), *state.find_unit(ship), Attack_kind::ranged);
    const int           power = get_tiles().get_unit_type(submarine_type).ranged_attack_modifier;
    const bool          is_neutral = power == Strike_factors::neutral_modifier;
    EXPECT_EQ(dived.attack_numerator,   attack * 20 * (is_neutral ? 1 : power));
    EXPECT_EQ(dived.attack_denominator, Strike_values::base_attack_denominator * 10 * (is_neutral ? 1 : 10));
}

TEST_F(Low_mode, has_the_second_range_of_fire)
{
    const unit_id_t submarine = add(0, submarine_type, {15, 12});
    set_terrain({15, 12}, deep_water);
    static_cast<void>(add(1, transport_type, {15, 8}));
    static_cast<void>(add(0, infantry_unit_type, {16, 8})); // sees it
    const Ranged_attack_command shot{.unit = submarine, .target = {15, 8}}; // 4 away
    EXPECT_EQ(send(0, Set_mode_command{.unit = submarine, .mode = Unit_mode::low}), Command_result::ok);
    EXPECT_EQ(send(0, shot), Command_result::target_not_in_range);
    EXPECT_EQ(send(0, Set_mode_command{.unit = submarine, .mode = Unit_mode::normal}), Command_result::ok);
    EXPECT_EQ(send(0, shot), Command_result::ok);
}

TEST_F(Low_mode, the_unit_sees_less_and_learns_the_terrain_when_it_comes_up)
{
    EXPECT_TRUE(views[0].is_visible({10, 12}));
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_TRUE (update_view(0).is_visible({10, 11}));
    EXPECT_FALSE(views[0].is_visible({10, 12}));
    EXPECT_EQ(views[0].find_own_unit(unit)->mode, Unit_mode::low);

    set_terrain({10, 12}, deep_water);
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::ok);
    EXPECT_TRUE(update_view(0).is_visible({10, 12}));
    EXPECT_EQ(views[0].known_terrain.terrain.get_terrain_tile({10, 12}), get_tiles().get_terrain_tile_from_terrain(deep_water));
}

TEST_F(Low_mode, an_enemy_loses_sight_of_the_unit_and_is_told_nothing_more)
{
    static_cast<void>(add(1, infantry_unit_type, {10, 12})); // 2 away
    EXPECT_NE(update_view(1).find_enemy_unit(unit), nullptr);

    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(update_view(1).find_enemy_unit(unit), nullptr);
    EXPECT_TRUE(views[1].events.empty());
    View_update expected{.turn = state.turn, .round = state.round, .current_player = 0, .technology = state.players[1].technology};
    expected.removed_enemy_units = {unit};
    EXPECT_TRUE(update == expected); // that it is gone, and nothing else

    set_terrain({10, 9}, bridge);
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = {10, 9}}), Command_result::ok);
    expect_unnoticed();
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    static_cast<void>(update_view(1));
    EXPECT_EQ(views[1].find_enemy_unit(unit), nullptr);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    static_cast<void>(update_view(1));

    set_terrain(hex, Terrain_default);
    EXPECT_EQ(send(0, Move_command{.unit = unit, .target = hex}), Command_result::ok); // where it has to come up
    const Enemy_unit* const seen = update_view(1).find_enemy_unit(unit);
    ASSERT_NE(seen, nullptr);
    EXPECT_EQ(seen->mode, Unit_mode::normal);
}

TEST_F(Low_mode, coming_up_in_sight_shows_the_unit)
{
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    static_cast<void>(add(1, infantry_unit_type, {10, 12}));
    EXPECT_EQ(update_view(1).find_enemy_unit(unit), nullptr);
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::ok);
    EXPECT_NE(update_view(1).find_enemy_unit(unit), nullptr);
}

TEST_F(Low_mode, an_enemy_next_to_the_unit_sees_it_and_its_mode)
{
    static_cast<void>(add(1, infantry_unit_type, {10, 11}));
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    const Enemy_unit* const seen = update_view(1).find_enemy_unit(unit);
    ASSERT_NE(seen, nullptr);
    EXPECT_EQ(seen->mode, Unit_mode::low);
    EXPECT_EQ(get_witness_mask(get_tiles(), state, get()), 3u);
}

// Each type has its own distance: a low settler is seen from 2
TEST_F(Low_mode, visible_from_range_decides_who_sees_the_unit)
{
    set_terrain({15, 12}, forest);
    const unit_id_t settler = add(0, Unit_settler, {15, 12});
    EXPECT_EQ(send(0, Set_mode_command{.unit = settler, .mode = Unit_mode::low}), Command_result::ok);
    const unit_id_t watcher = add(1, infantry_unit_type, {15, 10});
    EXPECT_NE(update_view(1).find_enemy_unit(settler), nullptr);
    state.find_unit(watcher)->location = {15, 9};
    EXPECT_EQ(update_view(1).find_enemy_unit(settler), nullptr);
}

TEST_F(Low_mode, a_shot_at_its_hex_tells_the_enemy_nothing_of_it)
{
    // An aircraft and the low infantry of player 0 in one hex: player 1 sees the aircraft alone
    const unit_id_t bomber = add(0, bomber_type, hex);
    static_cast<void>(add(1, infantry_unit_type, {10, 12}));
    const unit_id_t gun = add(1, artillery_type, {10, 15});
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    static_cast<void>(update_view(1));
    ASSERT_EQ(views[1].find_enemy_unit(unit),     nullptr);
    ASSERT_NE(views[1].find_enemy_unit(bomber), nullptr);
    state.find_unit(unit)->hit_points = 1;
    bool has_struck = false;
    for (int shot = 0; (shot < 3) && (state.find_unit(bomber) != nullptr); ++shot) {
        EXPECT_EQ(send(1, Ranged_attack_command{.unit = gun, .target = hex}), Command_result::ok);
        for (const Known_event& event : update_view(1).events) {
            EXPECT_NE(event.unit, unit);
            EXPECT_TRUE(std::none_of(event.participants.begin(), event.participants.end(), [this](const Battle_participant& participant) -> bool { return participant.unit == unit; }));
            has_struck = has_struck || is_battle(event.type);
        }
    }
    EXPECT_TRUE(has_struck);
}

TEST_F(Low_mode, only_a_low_unit_changes_the_state_hash)
{
    const uint64_t before = get_state_hash(state);
    state.find_unit(unit)->move_points = 20;
    const uint64_t normal = get_state_hash(state);
    EXPECT_EQ(set_mode(Unit_mode::low), Command_result::ok);
    EXPECT_NE(get_state_hash(state), normal);
    EXPECT_EQ(set_mode(Unit_mode::normal), Command_result::ok);
    EXPECT_EQ(get_state_hash(state), normal);
    state.find_unit(unit)->move_points = 30;
    EXPECT_EQ(get_state_hash(state), before);
}

} // namespace hextiles::test
