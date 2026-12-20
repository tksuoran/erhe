#include "game_fixture.hpp"

#include "player_view.hpp"
#include "view_update.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

constexpr unit_t missile_type = 28; // city attack modifier 0

}

class Capture : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        free_city = state.map.neighbor(get_city_location(0), direction_north);
        state.map.set_terrain_tile(free_city, get_tiles().get_terrain_tile_from_terrain(find_city_terrain(3)));
    }

    Tile_coordinate free_city; // city terrain of size 3 without a city unit
};

TEST_F(Capture, the_unit_becomes_the_city)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    Unit* unit = state.find_unit(infantry[0]);
    unit->experience = 13;
    const int unit_count = state.get_unit_count(0);

    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0], .name = "Oulu"}), Command_result::ok);
    EXPECT_EQ(unit->id,              infantry[0]);
    EXPECT_EQ(unit->type,            get_tiles().get_city_unit_type(3));
    EXPECT_TRUE(is_city(get_tiles(), *unit));
    EXPECT_EQ(unit->player,          0);
    EXPECT_TRUE(unit->location == free_city);
    EXPECT_EQ(unit->hit_points,      8);
    EXPECT_EQ(unit->terrain_defense, 0);
    EXPECT_EQ(unit->move_points,     0);
    EXPECT_EQ(unit->experience,      13);
    EXPECT_EQ(unit->production,      Unit_none);
    EXPECT_EQ(unit->name,            "Oulu");
    EXPECT_EQ(state.get_unit_count(0), unit_count);
}

TEST_F(Capture, the_city_sees_further_than_the_unit)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    // A city of size 3 has vision 3, infantry 2: this hex is at distance 3 from the free city only
    Tile_coordinate far_hex = free_city;
    for (int i = 0; i < 3; ++i) {
        far_hex = state.map.neighbor(far_hex, direction_south_east);
    }
    state.known_terrain[0].known.assign(state.known_terrain[0].known.size(), false); // forget everything
    ASSERT_EQ(state.map.distance(free_city, far_hex), 3);
    ASSERT_FALSE(state.known_terrain[0].is_known(far_hex));
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0]}), Command_result::ok);
    EXPECT_TRUE(state.known_terrain[0].is_known(far_hex));
}

TEST_F(Capture, a_name_is_optional)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0]}), Command_result::ok);
    EXPECT_TRUE(state.find_unit(infantry[0])->name.empty());
}

TEST_F(Capture, a_captured_city_keeps_the_name_of_the_place_until_it_is_renamed)
{
    state.city_names = {City_name{.location = free_city, .name = "Oulu"}};
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    ASSERT_EQ(send(0, Capture_command{.unit = infantry[0]}), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->name, "Oulu");
    EXPECT_EQ(send(0, Rename_city_command{.city = infantry[0], .name = "Kemi"}), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->name, "Kemi");

    EXPECT_EQ(send(0, Rename_city_command{.city = infantry[0], .name = ""}), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->name, "Kemi");

    // The name stays with the place when the city is destroyed
    state.remove_unit(infantry[0]);
    EXPECT_EQ(*find_city_name(state.city_names, free_city), "Kemi");
}

TEST_F(Capture, the_others_know_the_name_that_a_city_had_when_they_last_saw_it)
{
    const Tile_coordinate place = get_city_location(0);
    const auto get_known_name = [this, place]() -> std::string {
        Player_view view;
        make_player_view(get_tiles(), state, 1, {}, view);
        return view.get_city_name(place);
    };
    const auto rename = [this](const char* const name) -> void {
        ASSERT_EQ(send(0, Rename_city_command{.city = cities[0], .name = name}), Command_result::ok);
    };
    state.city_names = {City_name{.location = place, .name = "Oulu"}};
    rename("Kemi");
    EXPECT_EQ(get_known_name(), ""); // the other player has never seen the hex

    const unit_id_t scout = add(1, infantry_unit_type, state.map.neighbor(free_city, direction_north)); // sees it from 2 hexes
    EXPECT_EQ(get_known_name(), "Kemi");
    rename("Turku");
    EXPECT_EQ(get_known_name(), "Turku"); // while it is in sight

    state.remove_unit(scout);
    rename("Vaasa");
    EXPECT_EQ(get_known_name(), "Turku");
    add(1, infantry_unit_type, state.map.neighbor(free_city, direction_north));
    EXPECT_EQ(get_known_name(), "Vaasa");
}

TEST_F(Capture, the_name_of_a_place_comes_with_its_terrain)
{
    const Tile_coordinate last{19, 15};
    state.city_names = {City_name{.location = free_city, .name = "Oulu"}, City_name{.location = last, .name = "Kemi"}};
    std::sort(
        state.city_names.begin(), state.city_names.end(), [](const City_name& a, const City_name& b) -> bool { return is_location_before(a.location, b.location); }
    );
    Player_view before;
    Player_view after;
    reveal_terrain(get_tiles(), state, *state.find_unit(infantry[0]));
    make_player_view(get_tiles(), state, 0, {}, before);
    ASSERT_FALSE(before.known_terrain.is_known(last));
    EXPECT_EQ(before.get_city_name(free_city), "Oulu");
    EXPECT_TRUE(before.get_city_name(last).empty());

    add(0, infantry_unit_type, last);
    make_player_view(get_tiles(), state, 0, {}, after);
    View_update update;
    ASSERT_EQ(make_view_update(before, after, update), View_change::changed);
    ASSERT_EQ(update.city_names, (std::vector<City_name>{{.location = last, .name = "Kemi"}}));
    Player_view client = before;
    EXPECT_EQ(apply_view_update(get_tiles(), update, client), View_update_result::ok);
    EXPECT_TRUE(client == after);

    before = after;
    state.city_names.clear();
    set_city_name(state.known_terrain[0].city_names, City_name{.location = last, .name = "Turku"});
    make_player_view(get_tiles(), state, 0, {}, after);
    ASSERT_EQ(make_view_update(before, after, update), View_change::changed);
    EXPECT_EQ(update.city_names.size(), 1u);
    EXPECT_EQ(apply_view_update(get_tiles(), update, client), View_update_result::ok);
    EXPECT_TRUE(client == after);

    for (const City_name& bad : {City_name{.location = last, .name = ""}, City_name{.location = last, .name = "a\nb"}, City_name{.location = Tile_coordinate{500, 1}, .name = "x"}}) {
        update.city_names = {bad};
        client = before;
        EXPECT_EQ(apply_view_update(get_tiles(), update, client), View_update_result::does_not_fit);
    }
    update.city_names = {City_name{.location = last, .name = "x"}, City_name{.location = last, .name = "y"}};
    EXPECT_EQ(apply_view_update(get_tiles(), update, client), View_update_result::does_not_fit);
}

TEST_F(Capture, refusals)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);

    EXPECT_EQ(send(0, Capture_command{.unit = no_unit_id}),   Command_result::no_such_unit);
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[1]}),  Command_result::not_own_unit);
    EXPECT_EQ(send(1, Capture_command{.unit = infantry[1]}),  Command_result::not_current_player);

    const std::string long_name(max_name_length + 1, 'a');
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0], .name = long_name}), Command_result::name_not_valid);

    const unit_id_t missile = add(0, missile_type, free_city);
    EXPECT_EQ(send(0, Capture_command{.unit = missile}), Command_result::unit_can_not_capture);

    const unit_id_t carried = add(0, infantry_unit_type, free_city);
    state.find_unit(carried)->carrier = infantry[0];
    EXPECT_EQ(send(0, Capture_command{.unit = carried}), Command_result::unit_is_carried);
}

TEST_F(Capture, refused_on_plain_terrain_and_where_a_city_exists)
{
    const unit_id_t on_plain = add(0, infantry_unit_type, Tile_coordinate{10, 10});
    EXPECT_EQ(send(0, Capture_command{.unit = on_plain}), Command_result::not_on_city_terrain);

    // The own city, and a city of the enemy
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0]}), Command_result::city_already_here);
    const unit_id_t in_enemy_city = add(0, infantry_unit_type, get_city_location(1));
    EXPECT_EQ(send(0, Capture_command{.unit = in_enemy_city}), Command_result::city_already_here);
}

TEST_F(Capture, a_name_of_the_longest_length_is_allowed)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    const std::string name(max_name_length, 'a');
    EXPECT_EQ(send(0, Capture_command{.unit = infantry[0], .name = name}), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->name, name);
}

// What a recording can not hold is refused, so that every game that was played can be read again
TEST_F(Capture, a_name_is_text_without_control_characters)
{
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    for (const std::string& name : {std::string{"a\x01" "b"}, std::string{"a\nb"}, std::string{"\x7f"}, std::string{"a\0b", 3}, std::string{"\xff"}, std::string{"a\xc3"}}) {
        EXPECT_EQ(send(0, Capture_command{.unit = infantry[0], .name = name}), Command_result::name_not_valid) << testing::PrintToString(name);
        EXPECT_EQ(send(0, Rename_city_command{.city = cities[0], .name = name}), Command_result::name_not_valid) << testing::PrintToString(name);
    }
    for (const char* const name : {"", " ", "J\xc3\xa4ms\xc3\xa4 \"2\""}) {
        EXPECT_EQ(send(0, Rename_city_command{.city = cities[0], .name = name}), Command_result::ok) << name;
    }
}

// The type editor can give a city fewer hit points than a captured one has
TEST_F(Capture, the_city_has_at_most_the_hit_points_of_its_type)
{
    Tiles tiles{HEXTILES_TEST_RESOURCE_DIR};
    ASSERT_EQ(send(0, Move_command{.unit = infantry[0], .target = free_city}), Command_result::ok);
    const unit_t city_type = tiles.get_city_unit_type(3);
    tiles.get_unit_type(city_type).hit_points = 5;
    Player_view before;
    Player_view after;
    make_player_view(tiles, state, 0, {}, before);
    ASSERT_EQ(execute(tiles, state, 0, Capture_command{.unit = infantry[0]}, events), Command_result::ok);
    EXPECT_EQ(state.find_unit(infantry[0])->hit_points, 5);
    make_player_view(tiles, state, 0, events, after);
    View_update update;
    ASSERT_EQ(make_view_update(before, after, update), View_change::changed);
    EXPECT_EQ(apply_view_update(tiles, update, before), View_update_result::ok);
}

TEST_F(Capture, rename_a_city)
{
    EXPECT_EQ(send(0, Rename_city_command{.city = cities[0], .name = "Kemi"}), Command_result::ok);
    EXPECT_EQ(state.find_unit(cities[0])->name, "Kemi");
    const std::string longest(max_name_length, 'b');
    EXPECT_EQ(send(0, Rename_city_command{.city = cities[0], .name = longest}), Command_result::ok);
}

TEST_F(Capture, rename_refusals)
{
    const std::string long_name(max_name_length + 1, 'b');
    EXPECT_EQ(send(0, Rename_city_command{.city = cities[0],   .name = long_name}), Command_result::name_not_valid);
    EXPECT_EQ(send(0, Rename_city_command{.city = infantry[0], .name = "x"}),       Command_result::not_a_city);
    EXPECT_EQ(send(0, Rename_city_command{.city = cities[1],   .name = "x"}),       Command_result::not_own_unit);
    EXPECT_EQ(send(0, Rename_city_command{.city = 999,         .name = "x"}),       Command_result::no_such_unit);
    EXPECT_EQ(send(1, Rename_city_command{.city = cities[1],   .name = "x"}),       Command_result::not_current_player);
}

} // namespace hextiles::test
