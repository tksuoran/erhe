#include "game_fixture.hpp"

#include "building.hpp"
#include "player_view.hpp"
#include "random.hpp"
#include "state_hash.hpp"
#include "tile_shape.hpp"
#include "view_update.hpp"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr terrain_t coast          = 6;
constexpr terrain_t broken_bridge  = 10;
constexpr terrain_t bridge_ns      = 11;
constexpr terrain_t bridge_ne_sw   = 12;
constexpr terrain_t broken_road    = 22;
constexpr terrain_t rough          = 23; // a field, and no fortress
constexpr terrain_t other_plain    = 33;
constexpr terrain_t broken_field   = 38;
constexpr terrain_t broken_plain   = 40;
constexpr terrain_t forest         = 41;
constexpr terrain_t mountain       = 45;
constexpr unit_t    engineers_type = 5;
constexpr unit_t    panzer_type    = 7;
constexpr unit_t    fighter_type   = 10;
constexpr unit_t    boat_type      = 16;
constexpr unit_t    transport_type = 21;
constexpr unit_t    light_aa_type  = 23;

[[nodiscard]] auto bit(const direction_t direction) -> unsigned int
{
    return 1u << direction;
}

}

// Rule R17. The settler builds plain, road, field and fortress, the engineers plain, fortress and bridge.
class Buildings : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = 5; // after the protection (rule R4)
        settler    = add(0, Unit_settler, hex);
    }

    // After the changes that a test made without the rules
    void start_views()
    {
        for (int player = 0; player < 2; ++player) {
            make_player_view(get_tiles(), state, player, {}, views[player]);
        }
    }

    // The view of a player after the last command, made by an update and compared with a new one
    auto update_view(const int player) -> const Player_view&
    {
        Player_view fresh;
        View_update update;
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

    [[nodiscard]] auto build(const unit_id_t unit, const Building building) -> Command_result { return send(0, Build_command{.unit = unit, .building = building}); }

    void end_turns()
    {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    }

    [[nodiscard]] auto get_terrain(const Tile_coordinate position) const -> terrain_t
    {
        return get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(position));
    }

    [[nodiscard]] auto get_shape(const Tile_coordinate position) const -> unsigned int
    {
        const int tile = state.map.get_terrain_tile(position);
        EXPECT_GE(tile, Base_tiles::count) << "no shape";
        return static_cast<unsigned int>(tile - Base_tiles::count) % static_cast<unsigned int>(Tile_group::width * Tile_group::height);
    }

    [[nodiscard]] auto next_to(const Tile_coordinate position, const direction_t direction) const -> Tile_coordinate { return state.map.neighbor(position, direction); }

    const Tile_coordinate hex{10, 10};
    unit_id_t             settler{no_unit_id};
    Player_view           views[2];
    View_change           change{View_change::none};
};

TEST_F(Buildings, are_refused_with_the_reason)
{
    EXPECT_EQ(build(settler, Building::none),     Command_result::unit_can_not_build);
    EXPECT_EQ(build(settler, Building::bridge),   Command_result::unit_can_not_build);
    EXPECT_EQ(build(infantry[0], Building::road), Command_result::unit_can_not_build);
    EXPECT_EQ(build(cities[0], Building::plain),  Command_result::unit_can_not_build);
    EXPECT_EQ(build(999, Building::plain),        Command_result::no_such_unit);
    EXPECT_EQ(build(infantry[1], Building::plain), Command_result::not_own_unit);
    EXPECT_EQ(send(1, Build_command{.unit = infantry[1], .building = Building::plain}), Command_result::not_current_player);
    EXPECT_EQ(build(infantry[0], Building::fortress), Command_result::can_not_build_here); // in a city

    EXPECT_EQ(build(settler, Building::plain), Command_result::already_built);
    set_terrain(hex, other_plain); // another picture with the same values
    EXPECT_EQ(build(settler, Building::plain), Command_result::already_built);
    set_terrain(hex, mountain);
    EXPECT_EQ(build(settler, Building::road), Command_result::can_not_build_here);
    set_terrain(hex, rough);
    EXPECT_EQ(build(settler, Building::fortress), Command_result::can_not_build_here);

    set_terrain(hex, Terrain_default);
    EXPECT_EQ(build(settler, Building::fortress), Command_result::ok);
    EXPECT_EQ(build(settler, Building::fortress), Command_result::already_building);
    const unit_id_t transport = add(0, transport_type, {10, 9});
    const unit_id_t cargo     = add(0, Unit_settler,   {10, 9});
    load(transport, cargo);
    EXPECT_EQ(build(cargo, Building::road), Command_result::unit_is_carried);
}

TEST_F(Buildings, the_definitions_have_who_builds_what)
{
    for (const Building_info& info : get_buildings()) {
        EXPECT_EQ(&get_building_info(info.building), &info);
        const bool is_engineering = (info.building == Building::bridge) || (info.building == Building::demolition);
        EXPECT_EQ(can_build(get_tiles().get_unit_type(Unit_settler),   info.building), !is_engineering) << info.name;
        EXPECT_EQ(can_build(get_tiles().get_unit_type(engineers_type), info.building), is_engineering || (info.building == Building::plain) || (info.building == Building::fortress)) << info.name;
    }
    const Unit_type&    type  = get_tiles().get_unit_type(Unit_settler);
    const Terrain_type& plain = get_tiles().get_terrain_type(Terrain_default);
    EXPECT_EQ(get_build_turns(type, Building::plain,      plain), 0);
    EXPECT_EQ(get_build_turns(type, Building::road,       plain), 0);
    EXPECT_EQ(get_build_turns(type, Building::field,      plain), 1);
    EXPECT_EQ(get_build_turns(type, Building::fortress,   plain), 2);
    EXPECT_EQ(get_build_turns(type, Building::field,      get_tiles().get_terrain_type(rough)), 3);
    EXPECT_EQ(get_build_turns(type, Building::bridge,     get_tiles().get_terrain_type(coast)), 3);
    EXPECT_EQ(get_build_turns(type, Building::demolition, plain), 0);
}

// Rule R25
TEST_F(Buildings, a_type_that_builds_bridges_builds_a_fortress_in_one_turn)
{
    const Tile_coordinate site      = next_to(hex, direction_south);
    const unit_id_t       engineers = add(0, engineers_type, site);
    EXPECT_EQ(get_build_turns(get_tiles().get_unit_type(engineers_type), Building::fortress, get_tiles().get_terrain_type(Terrain_default)), 1);
    EXPECT_EQ(build(engineers, Building::fortress), Command_result::ok);
    EXPECT_EQ(state.find_unit(engineers)->build_turns_left, 1);
    EXPECT_EQ(get_terrain(site), Terrain_default);
    end_turns();
    EXPECT_EQ(get_terrain(site), Terrain_fortress);
    EXPECT_EQ(state.find_unit(engineers)->building, Building::none);
}

// Rule R25
TEST_F(Buildings, a_demolition_breaks_the_terrain_at_once_and_turns_a_fortress_into_plain)
{
    const Tile_coordinate site        = next_to(hex, direction_south);
    const unit_id_t       engineers   = add(0, engineers_type, site);
    const int             move_points = state.find_unit(engineers)->move_points;
    EXPECT_EQ(build(settler, Building::demolition), Command_result::unit_can_not_build);

    set_terrain(site, Terrain_road);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::ok);
    EXPECT_EQ(get_terrain(site), broken_road);
    EXPECT_EQ(state.find_unit(engineers)->building, Building::none);
    EXPECT_EQ(state.find_unit(engineers)->move_points, move_points);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::can_not_build_here); // nothing is left to break

    set_terrain(site, Terrain_field);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::ok);
    EXPECT_EQ(get_terrain(site), broken_field);

    set_terrain(site, Terrain_default);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::ok);
    EXPECT_EQ(get_terrain(site), broken_plain);

    set_terrain(site, Terrain_fortress);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::ok);
    EXPECT_EQ(get_terrain(site), Terrain_default);

    set_terrain(site, mountain);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::can_not_build_here);
}

// Rule R25: a broken bridge lets no ground unit stay
TEST_F(Buildings, a_bridge_is_not_demolished_under_the_unit_that_stands_on_it)
{
    const Tile_coordinate site      = next_to(hex, direction_south);
    const unit_id_t       engineers = add(0, engineers_type, site);
    set_terrain(site, bridge_ns);
    EXPECT_EQ(build(engineers, Building::demolition), Command_result::unit_could_not_stay);
    EXPECT_EQ(get_terrain(site), bridge_ns);
}

// Rule R25: from the bank, a bridge with nobody on it comes down
TEST_F(Buildings, a_neighbor_hex_is_demolished_at_once_for_no_move_points)
{
    const Tile_coordinate site        = next_to(hex, direction_south);
    const Tile_coordinate bridge      = next_to(site, direction_south);
    const unit_id_t       engineers   = add(0, engineers_type, site);
    const int             move_points = state.find_unit(engineers)->move_points;
    set_terrain(bridge, bridge_ns);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = bridge}), Command_result::ok);
    EXPECT_EQ(get_terrain(bridge), broken_bridge);
    EXPECT_EQ(state.find_unit(engineers)->location,    site);
    EXPECT_EQ(state.find_unit(engineers)->move_points, move_points);
    EXPECT_EQ(state.find_unit(engineers)->building,    Building::none);

    set_terrain(bridge, Terrain_road);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = site}), Command_result::ok); // the own hex named
    EXPECT_EQ(get_terrain(site), broken_plain);
    EXPECT_EQ(get_terrain(bridge), Terrain_road);
}

// Rule R25
TEST_F(Buildings, a_neighbor_demolition_is_refused_with_the_reason)
{
    const Tile_coordinate site      = next_to(hex, direction_south);
    const Tile_coordinate target    = next_to(site, direction_south_east);
    const unit_id_t       engineers = add(0, engineers_type, site);
    set_terrain(target, Terrain_road);

    const Tile_coordinate far_hex = next_to(target, direction_south_east);
    set_terrain(far_hex, Terrain_road);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = far_hex}), Command_result::target_not_neighbor);
    EXPECT_EQ(get_terrain(far_hex), Terrain_road);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = Tile_coordinate{-1, 5}}), Command_result::target_not_on_map);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::fortress, .target = target}), Command_result::not_own_hex);
    EXPECT_EQ(send(0, Build_command{.unit = settler, .building = Building::demolition, .target = target}), Command_result::unit_can_not_build);

    set_terrain(target, find_city_terrain(2));
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = target}), Command_result::can_not_build_here);
    EXPECT_EQ(get_terrain(target), find_city_terrain(2));

    // A broken bridge holds no ground unit, own or enemy
    set_terrain(target, bridge_ne_sw);
    const unit_id_t panzer = add(0, panzer_type, target);
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = target}), Command_result::unit_could_not_stay);
    EXPECT_EQ(get_terrain(target), bridge_ne_sw);
    state.find_unit(panzer)->player = 1;
    EXPECT_EQ(send(0, Build_command{.unit = engineers, .building = Building::demolition, .target = target}), Command_result::unit_could_not_stay);
    EXPECT_EQ(check_demolition_near(get_tiles(), state, *state.find_unit(engineers)), Command_result::ok); // its own hex still can be
}

TEST_F(Buildings, a_road_is_there_at_once_for_no_move_points)
{
    const int      move_points = state.find_unit(settler)->move_points;
    const uint64_t roll        = Random{state.random}.next();
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_EQ(get_terrain(hex), Terrain_road);
    EXPECT_EQ(get_shape(hex), 0u); // alone
    EXPECT_EQ(state.find_unit(settler)->move_points, move_points);
    EXPECT_EQ(state.find_unit(settler)->building,    Building::none);
    EXPECT_TRUE(events.empty());
    EXPECT_EQ(Random{state.random}.next(), roll);
    EXPECT_EQ(build(settler, Building::road), Command_result::already_built);
    EXPECT_EQ(build(settler, Building::plain), Command_result::ok); // and away again
    EXPECT_EQ(state.map.get_terrain_tile(hex), Terrain_default);
}

TEST_F(Buildings, a_road_joins_roads_cities_fortresses_and_bridges)
{
    set_terrain(next_to(hex, direction_north),      find_city_terrain(2));
    set_terrain(next_to(hex, direction_south),      Terrain_fortress);
    set_terrain(next_to(hex, direction_south_west), bridge_ne_sw);
    set_terrain(next_to(hex, direction_north_west), broken_road);
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_EQ(get_shape(hex), bit(direction_north) | bit(direction_south) | bit(direction_south_west) | bit(direction_north_west));
    EXPECT_EQ(get_terrain(next_to(hex, direction_north)),      find_city_terrain(2));
    EXPECT_EQ(get_terrain(next_to(hex, direction_south)),      Terrain_fortress);
    EXPECT_EQ(get_terrain(next_to(hex, direction_south_west)), bridge_ne_sw);

    const Tile_coordinate next = next_to(hex, direction_north_east);
    ASSERT_EQ(send(0, Move_command{.unit = settler, .target = next}), Command_result::ok);
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_NE(get_shape(next) & bit(direction_south_west), 0u);
    EXPECT_NE(get_shape(hex)  & bit(direction_north_east), 0u); // the older one is fitted
    EXPECT_EQ(build(settler, Building::plain), Command_result::ok);
    EXPECT_EQ(get_shape(hex)  & bit(direction_north_east), 0u);
    ASSERT_EQ(send(0, Move_command{.unit = settler, .target = hex}), Command_result::ok);
}

TEST_F(Buildings, roads_join_over_the_edge_of_the_map)
{
    for (const Tile_coordinate corner : {Tile_coordinate{0, 0}, Tile_coordinate{19, 15}}) {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate neighbor = next_to(corner, direction);
            place_terrain(get_tiles(), state.map, corner, Terrain_road);
            const Placed_hexes changed = place_terrain(get_tiles(), state.map, neighbor, Terrain_road);
            EXPECT_EQ(changed.size(), 2u);
            EXPECT_EQ(get_shape(corner),   bit(direction));
            EXPECT_EQ(get_shape(neighbor), bit((direction + 3) % direction_count));
            place_terrain(get_tiles(), state.map, neighbor, Terrain_default);
            EXPECT_EQ(get_shape(corner), 0u);
        }
        place_terrain(get_tiles(), state.map, corner, Terrain_default);
    }
}

TEST_F(Buildings, a_forest_is_fitted_when_a_part_of_it_is_cleared_and_other_neighbors_stay_as_they_are)
{
    const Tile_coordinate north = next_to(hex, direction_north);
    const Tile_coordinate south = next_to(hex, direction_south);
    set_terrain(hex,   forest);
    set_terrain(north, forest);
    update_group_terrain(get_tiles(), state.map, hex);
    update_group_terrain(get_tiles(), state.map, north);
    ASSERT_EQ(get_shape(north), bit(direction_south));
    set_terrain(south, mountain); // without the shape that fits it
    const Map before = state.map;
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_EQ(get_terrain(north), forest);
    EXPECT_EQ(get_shape(north), 0u);
    state.map.for_each_tile(
        [this, &before, north](const Tile_coordinate position) -> void {
            if ((position != hex) && (position != north)) {
                EXPECT_EQ(state.map.get_terrain_tile(position), before.get_terrain_tile(position));
            }
        }
    );
}

// On maps of everything: only the built hex is another terrain afterwards, and the shapes are those that the editor would give
TEST_F(Buildings, no_neighbor_becomes_another_terrain)
{
    Random random{17};
    for (int i = 0; i < 2000; ++i) {
        Map map = make_map(8, 8, Terrain_default);
        map.for_each_tile([&map, &random](const Tile_coordinate position) -> void { map.set_terrain_tile(position, static_cast<terrain_tile_t>(1 + random.uniform(54))); });
        map.for_each_tile([&map](const Tile_coordinate position) -> void { update_group_terrain(get_tiles(), map, position); });
        const Map             before = map;
        const Tile_coordinate position{static_cast<coordinate_t>(random.uniform(8)), static_cast<coordinate_t>(random.uniform(8))};
        const terrain_t       terrain = get_building_info(static_cast<Building>(1 + random.uniform(building_count))).terrain;
        const Placed_hexes    changed = place_terrain(get_tiles(), map, position, terrain);
        EXPECT_EQ(get_tiles().get_terrain_from_tile(map.get_terrain_tile(position)), terrain);
        map.for_each_tile(
            [&map, &before, &changed, position](const Tile_coordinate other) -> void {
                const bool is_changed = map.get_terrain_tile(other) != before.get_terrain_tile(other);
                EXPECT_EQ(is_changed, std::find(changed.begin(), changed.end(), other) != changed.end());
                EXPECT_TRUE(!is_changed || (map.distance(position, other) <= 1));
                if (other != position) {
                    EXPECT_EQ(get_tiles().get_terrain_from_tile(map.get_terrain_tile(other)), get_tiles().get_terrain_from_tile(before.get_terrain_tile(other)));
                }
            }
        );
    }
}

TEST_F(Buildings, a_fortress_takes_two_turns_and_is_told_to_its_owner_only)
{
    static_cast<void>(add(1, infantry_unit_type, {10, 12})); // sees the hex
    start_views();
    EXPECT_EQ(build(settler, Building::fortress), Command_result::ok);
    EXPECT_EQ(get_terrain(hex), Terrain_default);
    EXPECT_EQ(update_view(0).find_own_unit(settler)->build_turns_left, 2);
    static_cast<void>(update_view(1));
    EXPECT_EQ(change, View_change::none); // not even that something is going on

    end_turns();
    EXPECT_EQ(state.find_unit(settler)->building, Building::fortress);
    EXPECT_EQ(state.find_unit(settler)->build_turns_left, 1);
    EXPECT_EQ(get_terrain(hex), Terrain_default);
    static_cast<void>(update_view(0));
    static_cast<void>(update_view(1));

    end_turns();
    EXPECT_EQ(get_terrain(hex), Terrain_fortress);
    EXPECT_EQ(state.find_unit(settler)->building, Building::none);
    EXPECT_EQ(state.find_unit(settler)->build_turns_left, 0);
    const Game_event event = find_event(Event_type::building_finished, settler);
    EXPECT_EQ(event.amount, static_cast<int>(Building::fortress));
    const Player_view& own = update_view(0);
    ASSERT_EQ(own.events.size(), 1u);
    EXPECT_EQ(own.events.front().amount, static_cast<int>(Building::fortress));
    const Player_view& other = update_view(1);
    EXPECT_TRUE(other.events.empty());
    EXPECT_EQ(other.known_terrain.terrain.get_terrain_tile(hex), Terrain_fortress); // it sees what is there now
}

TEST_F(Buildings, who_does_not_see_the_hex_keeps_the_old_terrain)
{
    const Tile_coordinate north = next_to(hex, direction_north);
    set_terrain(north, Terrain_road);
    const unit_id_t watcher = add(1, infantry_unit_type, {10, 11});
    state.find_unit(watcher)->location = {10, 7}; // sees two hexes: {10, 9}, and not {10, 10} that it has seen
    start_views();
    ASSERT_TRUE (views[1].is_visible(north));
    ASSERT_FALSE(views[1].is_visible(hex));
    ASSERT_TRUE (views[1].known_terrain.is_known(hex));

    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_EQ(update_view(0).known_terrain.terrain.get_terrain_tile(hex), state.map.get_terrain_tile(hex));
    const Player_view& view = update_view(1);
    EXPECT_EQ(view.known_terrain.terrain.get_terrain_tile(hex), Terrain_default);
    EXPECT_EQ(view.known_terrain.terrain.get_terrain_tile(north), state.map.get_terrain_tile(north)); // in sight, with its new shape
    EXPECT_EQ(get_shape(north), bit(direction_south));
    EXPECT_TRUE(view.events.empty());

    // It learns the terrain when it sees the hex
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    static_cast<void>(update_view(1));
    EXPECT_EQ(send(1, Move_command{.unit = watcher, .target = {10, 8}}), Command_result::ok);
    EXPECT_EQ(update_view(1).known_terrain.terrain.get_terrain_tile(hex), state.map.get_terrain_tile(hex));
}

TEST_F(Buildings, a_player_far_away_is_told_nothing_at_all)
{
    start_views();
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    static_cast<void>(update_view(1));
    EXPECT_EQ(change, View_change::none);
}

TEST_F(Buildings, a_field_takes_longer_on_rough_terrain)
{
    set_terrain(hex, rough);
    EXPECT_EQ(build(settler, Building::field), Command_result::ok);
    EXPECT_EQ(state.find_unit(settler)->build_turns_left, 3);
    for (int turn = 0; turn < 3; ++turn) {
        EXPECT_EQ(get_terrain(hex), rough);
        end_turns();
    }
    EXPECT_EQ(get_terrain(hex), Terrain_field);
}

TEST_F(Buildings, other_orders_end_the_work)
{
    state.find_unit(infantry[0])->location = {2, 2};
    const unit_id_t gun   = add(0, light_aa_type, {5, 5}); // it fires and builds a fortress
    static_cast<void>(add(1, panzer_type, {5, 7}));
    static_cast<void>(add(1, panzer_type, {2, 3}));
    const auto expect_ended = [this](const unit_id_t unit) -> void {
        const Game_event event = find_event(Event_type::building_ended, unit);
        EXPECT_EQ(event.cause,   Event_cause::new_order);
        EXPECT_EQ(event.amount,  static_cast<int>(Building::fortress));
        EXPECT_EQ(event.seen_by, 1u);
        EXPECT_EQ(state.find_unit(unit)->building,          Building::none);
        EXPECT_EQ(state.find_unit(unit)->build_turns_left, 0);
    };

    ASSERT_EQ(build(settler, Building::fortress), Command_result::ok);
    ASSERT_EQ(send(0, Move_command{.unit = settler, .target = {10, 9}}), Command_result::ok);
    expect_ended(settler);

    ASSERT_EQ(build(settler, Building::fortress), Command_result::ok);
    ASSERT_EQ(build(settler, Building::field), Command_result::ok);
    EXPECT_EQ(find_event(Event_type::building_ended, settler).amount, static_cast<int>(Building::fortress));
    EXPECT_EQ(state.find_unit(settler)->building, Building::field);

    ASSERT_EQ(build(infantry[0], Building::fortress), Command_result::ok);
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = {2, 3}}), Command_result::ok); // an attack
    EXPECT_EQ(find_event(Event_type::building_ended, infantry[0]).cause, Event_cause::new_order);

    ASSERT_EQ(build(gun, Building::fortress), Command_result::ok);
    ASSERT_EQ(send(0, Ranged_attack_command{.unit = gun, .target = {5, 7}}), Command_result::ok);
    expect_ended(gun);

    const unit_id_t transport = add(0, transport_type, {10, 8});
    const unit_id_t cargo     = add(0, infantry_unit_type, {11, 8});
    ASSERT_EQ(build(cargo, Building::fortress), Command_result::ok);
    ASSERT_EQ(send(0, Load_command{.carrier = transport, .unit = cargo}), Command_result::ok);
    expect_ended(cargo);

    // Not a refused one, and not hiding
    set_terrain({15, 12}, forest);
    const unit_id_t hidden = add(0, infantry_unit_type, {15, 12});
    ASSERT_EQ(build(hidden, Building::fortress), Command_result::ok);
    ASSERT_EQ(send(0, Move_command{.unit = hidden, .target = {0, 0}}), Command_result::target_not_neighbor);
    ASSERT_EQ(send(0, Set_mode_command{.unit = hidden, .mode = Unit_mode::low}), Command_result::ok);
    EXPECT_EQ(state.find_unit(hidden)->building, Building::fortress);
}

TEST_F(Buildings, a_unit_that_can_not_hide_on_the_new_terrain_comes_up)
{
    set_terrain(hex, forest);
    static_cast<void>(add(1, infantry_unit_type, {10, 12}));
    ASSERT_EQ(send(0, Set_mode_command{.unit = settler, .mode = Unit_mode::low}), Command_result::ok);
    start_views();
    EXPECT_FALSE(views[0].is_visible({10, 12}));
    EXPECT_EQ(build(settler, Building::road), Command_result::ok);
    EXPECT_EQ(state.find_unit(settler)->mode, Unit_mode::normal);
    EXPECT_TRUE(update_view(0).is_visible({10, 12}));
    EXPECT_NE(update_view(1).find_enemy_unit(settler), nullptr);
}

TEST_F(Buildings, a_bridge_lets_heavy_ground_units_pass)
{
    const Tile_coordinate water = next_to(hex, direction_south_east);
    set_terrain(water, coast);
    const unit_id_t engineers = add(0, engineers_type, water);
    const unit_id_t panzer    = add(0, panzer_type,    next_to(water, direction_south));
    EXPECT_EQ(send(0, Move_command{.unit = panzer, .target = water}), Command_result::terrain_not_passable);
    EXPECT_EQ(build(engineers, Building::bridge), Command_result::no_bridge_end);
    EXPECT_EQ(build(settler,   Building::road),   Command_result::ok);
    EXPECT_EQ(build(engineers, Building::bridge), Command_result::ok);
    EXPECT_EQ(state.find_unit(engineers)->build_turns_left, 3);
    end_turns();
    end_turns();
    EXPECT_EQ(get_terrain(water), coast);
    end_turns();
    EXPECT_EQ(get_terrain(water), Terrain_bridge);
    EXPECT_EQ(get_shape(water), bit(direction_north_west));
    EXPECT_NE(get_shape(hex) & bit(direction_south_east), 0u);
    EXPECT_EQ(build(engineers, Building::bridge), Command_result::already_built);
    ASSERT_EQ(send(0, Move_command{.unit = engineers, .target = next_to(water, direction_north)}), Command_result::ok);
    EXPECT_EQ(send(0, Move_command{.unit = panzer, .target = water}), Command_result::ok);
}

TEST_F(Buildings, bridge_shapes_follow_all_six_neighbors)
{
    const Tiles& tiles = get_tiles();
    const int group = tiles.get_terrain_type(Terrain_bridge).group;
    ASSERT_GE(group, 0);
    for (unsigned int mask = 0; mask <= direction_mask_all; ++mask) {
        Map map = make_map(20, 16, coast);
        place_terrain(tiles, map, hex, Terrain_bridge);
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            if ((mask & bit(direction)) != 0u) {
                place_terrain(tiles, map, map.neighbor(hex, direction), Terrain_bridge);
            }
        }
        EXPECT_EQ(find_building_terrain(tiles, map, hex, Building::bridge).has_value(), mask != 0u);
        EXPECT_EQ(map.get_terrain_tile(hex), tiles.get_terrain_group_tile(group, mask));
        EXPECT_EQ(tiles.get_terrain_from_tile(map.get_terrain_tile(hex)), Terrain_bridge);
        map.set_terrain_tile(hex, Terrain_bridge);
        update_group_terrain(tiles, map, hex);
        EXPECT_EQ(map.get_terrain_tile(hex), tiles.get_terrain_group_tile(group, mask));
    }
}

TEST_F(Buildings, a_bridge_bends_branches_and_disconnects_when_an_end_breaks)
{
    const Tiles& tiles = get_tiles();
    const Tile_coordinate end = next_to(hex, direction_north);
    place_terrain(tiles, state.map, end, Terrain_road);
    place_terrain(tiles, state.map, next_to(hex, direction_south_east), Terrain_fortress);
    place_terrain(tiles, state.map, hex, Terrain_bridge);
    EXPECT_EQ(get_shape(hex), bit(direction_north) | bit(direction_south_east));
    EXPECT_EQ(get_shape(end), bit(direction_south));
    place_terrain(tiles, state.map, next_to(hex, direction_south_west), find_city_terrain(2));
    EXPECT_EQ(get_shape(hex), bit(direction_north) | bit(direction_south_east) | bit(direction_south_west));
    place_terrain(tiles, state.map, end, broken_road);
    EXPECT_EQ(get_shape(hex), bit(direction_south_east) | bit(direction_south_west));
}

TEST_F(Buildings, a_bridge_that_lost_its_end_is_not_built_and_the_owner_is_told_why)
{
    const Tile_coordinate water = next_to(hex, direction_south);
    set_terrain(hex,   Terrain_road);
    set_terrain(water, coast);
    const unit_id_t engineers = add(0, engineers_type, water);
    static_cast<void>(add(1, infantry_unit_type, next_to(water, direction_south))); // sees it all
    ASSERT_EQ(build(engineers, Building::bridge), Command_result::ok);
    end_turns();
    ASSERT_EQ(build(settler, Building::plain), Command_result::ok);
    end_turns();
    start_views();
    end_turns();
    EXPECT_EQ(get_terrain(water), coast);
    const Game_event event = find_event(Event_type::building_ended, engineers);
    EXPECT_EQ(event.cause,   Event_cause::no_bridge_end);
    EXPECT_EQ(event.amount,  static_cast<int>(Building::bridge));
    EXPECT_EQ(event.seen_by, 1u);
    EXPECT_EQ(state.find_unit(engineers)->building, Building::none);
    EXPECT_TRUE(update_view(1).events.empty());
}

TEST_F(Buildings, nothing_is_built_under_a_ship_that_could_not_stay)
{
    set_terrain(hex, bridge_ns);
    const unit_id_t boat = add(0, boat_type, hex);
    EXPECT_EQ(build(settler, Building::road), Command_result::unit_could_not_stay);
    state.find_unit(boat)->location = next_to(hex, direction_north);
    EXPECT_EQ(build(settler, Building::fortress), Command_result::ok);
    end_turns();
    state.find_unit(boat)->location = hex;
    end_turns();
    EXPECT_EQ(get_terrain(hex), bridge_ns);
    EXPECT_EQ(find_event(Event_type::building_ended, settler).cause, Event_cause::unit_could_not_stay);

    state.remove_unit(boat);
    static_cast<void>(add(0, fighter_type, hex));
    EXPECT_EQ(build(settler, Building::road), Command_result::ok); // the aircraft can stay
}

// What Terrain_type::damaged_version names
TEST_F(Buildings, damaged_terrain_can_be_built_again)
{
    const auto expect_rebuilt = [this](const unit_id_t unit, const terrain_t damaged, const Building building) -> void {
        const Tile_coordinate position = state.find_unit(unit)->location;
        ASSERT_EQ(get_tiles().get_terrain_type(get_building_info(building).terrain).damaged_version, damaged);
        place_terrain(get_tiles(), state.map, position, damaged);
        ASSERT_EQ(build(unit, building), Command_result::ok) << damaged;
        for (int turn = 0; (turn < 3) && (state.find_unit(unit)->building != Building::none); ++turn) {
            end_turns();
        }
        EXPECT_EQ(get_terrain(position), get_building_info(building).terrain);
    };
    expect_rebuilt(settler, broken_road,  Building::road);
    expect_rebuilt(settler, broken_field, Building::field);
    expect_rebuilt(settler, broken_plain, Building::plain);
    set_terrain(hex, Terrain_fortress);
    expect_rebuilt(add(0, engineers_type, next_to(hex, direction_south)), broken_bridge, Building::bridge);
}

TEST_F(Buildings, only_a_unit_that_builds_changes_the_state_hash)
{
    const uint64_t before = get_state_hash(state);
    Unit&          unit   = *state.find_unit(settler);
    unit.building          = Building::fortress;
    unit.build_turns_left = 2;
    const uint64_t two_turns = get_state_hash(state);
    EXPECT_NE(two_turns, before);
    unit.build_turns_left = 1;
    EXPECT_NE(get_state_hash(state), two_turns);
    unit.building          = Building::none;
    unit.build_turns_left = 0;
    EXPECT_EQ(get_state_hash(state), before);
}

} // namespace power_deluxe::test
