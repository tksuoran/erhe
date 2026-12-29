#include "game_fixture.hpp"
#include "random_game.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "definitions.hpp"
#include "player_view.hpp"
#include "view_update.hpp"

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace power_deluxe::test {

class View_updates : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        make_player_view(get_tiles(), state, 0, {}, view);
    }

    // The update from the current view to the view of the state
    [[nodiscard]] auto make_update() -> View_change
    {
        Player_view after;
        make_player_view(get_tiles(), state, 0, {}, after);
        return make_view_update(view, after, update);
    }

    [[nodiscard]] auto is_refused() -> bool
    {
        const Player_view  before = view;
        const bool         result = (apply_view_update(get_tiles(), update, view) == View_update_result::does_not_fit);
        EXPECT_TRUE(view == before);
        return result;
    }

    Player_view view;
    View_update update;
};

TEST_F(View_updates, what_the_player_can_not_notice_makes_no_update)
{
    add(1, infantry_unit_type, Tile_coordinate{10, 12});
    state.players[1].technology = 50;
    EXPECT_EQ(make_update(), View_change::none);
    state.players[0].technology = 50;
    EXPECT_EQ(make_update(), View_change::changed);
}

TEST_F(View_updates, an_update_has_only_the_changes)
{
    state.find_unit(infantry[0])->fuel = 3;
    EXPECT_EQ(make_update(), View_change::changed);
    ASSERT_EQ(update.own_units.size(), 1u);
    EXPECT_EQ(update.own_units[0].id, infantry[0]);
    EXPECT_TRUE(update.terrain.empty());
    EXPECT_TRUE(update.shown.empty());
    EXPECT_TRUE(update.hidden.empty());
    EXPECT_TRUE(update.enemy_units.empty());
}

TEST_F(View_updates, an_update_that_does_not_fit_changes_nothing)
{
    ASSERT_EQ(make_update(), View_change::none);
    const View_update valid = update;
    const Unit        unit  = view.own_units.at(0);
    const Enemy_unit  enemy{.id = 99, .player = 1, .type = 1, .location = Tile_coordinate{1, 1}};

    update.current_player = 2;                                                            EXPECT_TRUE(is_refused()); update = valid;
    update.current_player = -1;                                                           EXPECT_TRUE(is_refused()); update = valid;
    update.winner = 2;                                                                    EXPECT_TRUE(is_refused()); update = valid;
    update.eliminated_players = {3};                                                      EXPECT_TRUE(is_refused()); update = valid;
    update.shown  = {Tile_coordinate{20, 0}};                                             EXPECT_TRUE(is_refused()); update = valid;
    update.hidden = {Tile_coordinate{0, -1}};                                             EXPECT_TRUE(is_refused()); update = valid;
    update.terrain = {Terrain_change{.position = Tile_coordinate{0, 16}}};                EXPECT_TRUE(is_refused()); update = valid;
    update.terrain = {Terrain_change{.terrain_tile = 65535}};                             EXPECT_TRUE(is_refused()); update = valid;
    update.removed_own_units   = {infantry[1]};                                           EXPECT_TRUE(is_refused()); update = valid;
    update.removed_enemy_units = {99};                                                    EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].player     = 1;                        EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].type       = 1000;                     EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].production = -1;                       EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].location   = Tile_coordinate{-1, 0};   EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].player = 0;                       EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].type   = -1;                      EXPECT_TRUE(is_refused()); update = valid;
    update.events = {Known_event{.player = 7}};                                           EXPECT_TRUE(is_refused()); update = valid;
    update.events = {Known_event{.player = 0, .location = Tile_coordinate{50, 50}}};      EXPECT_TRUE(is_refused()); update = valid;
    const Known_event damage{.type = Event_type::terrain_damaged, .location = Tile_coordinate{1, 1}, .amount = 22};
    update.events = {damage}; update.events[0].location.reset();                          EXPECT_TRUE(is_refused()); update = valid;
    update.events = {damage}; update.events[0].amount = 1000;                             EXPECT_TRUE(is_refused()); update = valid;
    update.events = {damage}; update.events[0].amount = -1;                               EXPECT_TRUE(is_refused()); update = valid;
    update.events = {damage}; update.events[0].unit   = 5;                                EXPECT_TRUE(is_refused()); update = valid;
    update.turn  = 0;                                                                     EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].id       = unit.id;               EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].location = unit.location;         EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].hit_points = 1;                   EXPECT_TRUE(is_refused()); update = valid; // the game hides them
    view.parameters.enemy_health = Enemy_health::shown;
    update.enemy_units = {enemy};                                                         EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].hit_points = 1000;                EXPECT_TRUE(is_refused()); update = valid;
    view.parameters.enemy_health = Enemy_health::hidden;
    update.enemy_units = {enemy};
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
}

TEST_F(View_updates, values_no_unit_can_have_are_refused)
{
    ASSERT_EQ(make_update(), View_change::none);
    const View_update valid = update;
    const Unit        unit  = *view.find_own_unit(infantry[0]);
    const Unit_type&  type  = get_tiles().get_unit_type(unit.type);

    update.own_units = {unit}; update.own_units[0].experience          = -1;                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].experience          = 16;                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].hit_points          = type.hit_points + 1;          EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].hit_points          = -2147483647 - 1;              EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].terrain_defense     = -2147483647 - 1;              EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].terrain_defense     = type.terrain_defense + 1;     EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].fuel                = type.fuel + 1;                EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].move_points         = type.move_points[0] + 1;      EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].cargo_used          = -1;                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].loading_count       = 1;                            EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].ammunition          = -1;                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].ammunition          = 1;                            EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].shots_fired         = 1;                            EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].production_progress = -1;                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].pause_turns_left    = 1;                            EXPECT_TRUE(is_refused()); update = valid; // of a city only
    update.own_units = {*view.find_own_unit(cities[0])}; update.own_units[0].pause_turns_left = max_pause_turn_count + 1; EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].name                = std::string(33, 'x');         EXPECT_TRUE(is_refused()); update = valid;
    const Mode_values low = get_mode_values(type, Unit_mode::low);
    update.own_units = {unit}; update.own_units[0].mode                = Unit_mode::low;               EXPECT_TRUE(is_refused()); update = valid; // with the move points of normal mode
    update.own_units = {unit}; update.own_units[0].mode = Unit_mode::low; update.own_units[0].move_points = low.move_points;
    update.own_units[0].carrier = cities[0];                                                           EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {*view.find_own_unit(cities[0])}; update.own_units[0].mode = Unit_mode::low;    EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {Enemy_unit{.id = 99, .player = 1, .type = 7, .location = Tile_coordinate{1, 1}, .mode = Unit_mode::low}};
    EXPECT_TRUE(is_refused()); update = valid;
    const auto set_building = [this, &unit](const Building building, const int turns) -> void {
        update.own_units = {unit};
        update.own_units[0].building          = building;
        update.own_units[0].build_turns_left = turns;
    };
    set_building(Building::none,     1); EXPECT_TRUE(is_refused()); update = valid;
    set_building(Building::fortress, 0); EXPECT_TRUE(is_refused()); update = valid;
    set_building(Building::fortress, 3); EXPECT_TRUE(is_refused()); update = valid;
    set_building(Building::plain,    1); EXPECT_TRUE(is_refused()); update = valid; // is there at once
    set_building(Building::bridge,   1); EXPECT_TRUE(is_refused()); update = valid; // not by an infantry
    set_building(Building::fortress, 1); update.own_units[0].carrier = cities[0]; EXPECT_TRUE(is_refused()); update = valid;
    for (int i = 0; i < max_unit_count; ++i) {
        update.own_units.push_back(unit);
        update.own_units.back().id = static_cast<unit_id_t>(1000 + i);
    }
    EXPECT_TRUE(is_refused()); // one too many with those of the view
}

TEST_F(View_updates, an_attack_that_can_not_be_shown_is_refused)
{
    ASSERT_EQ(make_update(), View_change::none);
    const Known_event valid{
        .type           = Event_type::ranged_attack,
        .player         = 1,
        .other_player   = 0,
        .unit           = 50,
        .unit_type      = 25,
        .location       = Tile_coordinate{5, 5},
        .other_location = Tile_coordinate{5, 8},
        .participants   = {Battle_participant{.unit = 50, .unit_type = 25}, Battle_participant{.unit = 60, .unit_type = 2, .side = Battle_side_index::defender}},
        .strikes        = {Strike{.striker = 0, .target = 1, .damage = 3}}
    };
    update.events = {valid};
    Known_event& event = update.events[0];
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
    event.player = no_player;                         EXPECT_TRUE(is_refused()); event = valid; // it names the unit
    event.other_player = no_player;                   EXPECT_TRUE(is_refused()); event = valid;
    event.location.reset();                           EXPECT_TRUE(is_refused()); event = valid;
    event.other_location.reset();                     EXPECT_TRUE(is_refused()); event = valid;
    event.type = Event_type::unit_damaged;            EXPECT_TRUE(is_refused()); event = valid;
    event.participants[1].unit      = no_unit_id;     EXPECT_TRUE(is_refused()); event = valid;
    event.participants[1].unit_type = 1000;           EXPECT_TRUE(is_refused()); event = valid;
    event.strikes[0].target         = 2;              EXPECT_TRUE(is_refused()); event = valid;
    event.strikes[0].target         = -1;             EXPECT_TRUE(is_refused()); event = valid;
    event.strikes[0].target         = 0;              EXPECT_TRUE(is_refused()); event = valid; // itself
    event.strikes[0].striker        = 2;              EXPECT_TRUE(is_refused()); event = valid;
    event.strikes[0].striker        = -2;             EXPECT_TRUE(is_refused()); event = valid;
    event.strikes[0].damage         = -2;             EXPECT_TRUE(is_refused()); event = valid;
    event.strikes.resize(max_strike_count + 1);       EXPECT_TRUE(is_refused()); event = valid;

    // Fired from out of sight
    event.participants.erase(event.participants.begin());
    event.strikes   = {Strike{.striker = unseen_participant, .target = 0, .damage = 3}};
    event.player    = no_player;
    event.unit      = no_unit_id;
    event.unit_type = Unit_none;
    event.location.reset();
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
    event.type = Event_type::unit_destroyed;
    event.participants.clear();
    event.strikes     .clear();
    EXPECT_TRUE(is_refused()); // only an attack has an unknown player
}

TEST_F(View_updates, a_carried_unit_needs_its_carrier)
{
    constexpr unit_t      transport_type = 21; // light and heavy ground
    constexpr unit_t      helichop_type  = 15; // carries heavy ground, is cargo of the carrier
    constexpr unit_t      carrier_type   = 19;
    constexpr unit_t      light_aa_type  = 23;
    const Tile_coordinate sea{10, 10};
    const unit_id_t       transport = add(0, transport_type,     sea);
    const unit_id_t       cargo     = add(0, infantry_unit_type, sea);
    load(transport, cargo);
    ASSERT_EQ(make_update(), View_change::changed);
    const View_update valid   = update;
    const Player_view before  = view;
    const auto        carried = [this, cargo]() -> Unit& {
        return *std::find_if(update.own_units.begin(), update.own_units.end(), [cargo](const Unit& unit) -> bool { return unit.id == cargo; });
    };
    carried().carrier  = 999;                   EXPECT_TRUE(is_refused()); update = valid;
    carried().carrier  = cargo;                 EXPECT_TRUE(is_refused()); update = valid;
    carried().carrier  = infantry[0];           EXPECT_TRUE(is_refused()); update = valid; // takes no cargo
    carried().carrier  = infantry[1];           EXPECT_TRUE(is_refused()); update = valid; // of the other player
    carried().location = Tile_coordinate{9, 9}; EXPECT_TRUE(is_refused()); update = valid;
    ASSERT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);

    // The carrier goes and its cargo stays
    update = View_update{.turn = view.turn, .removed_own_units = {transport}};
    EXPECT_TRUE(is_refused());
    update.removed_own_units.push_back(cargo);
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);

    // A carrier with cargo can be cargo itself
    view = before;
    const unit_id_t ship     = add(0, carrier_type,  sea);
    const unit_id_t helichop = add(0, helichop_type, sea);
    const unit_id_t light_aa = add(0, light_aa_type, sea);
    load(helichop, light_aa);
    load(ship, helichop);
    ASSERT_EQ(make_update(), View_change::changed);
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
}

TEST_F(View_updates, units_that_carry_each_other_are_refused)
{
    // Only definitions in which two types carry each other allow a circle
    constexpr unit_t helichop_type = 15;
    Tiles            tiles = get_tiles();
    tiles.get_unit_type(helichop_type).cargo_types = ~0u;
    Unit first{.id = 900, .player = 0, .type = helichop_type, .location = Tile_coordinate{10, 10}, .hit_points = 1, .carrier = 901};
    Unit second = first;
    second.id      = 901;
    second.carrier = 900;
    update.own_units = {first, second};
    EXPECT_EQ(apply_view_update(tiles, update, view), View_update_result::does_not_fit);
    update.own_units[1].carrier = no_unit_id;
    EXPECT_EQ(apply_view_update(tiles, update, view), View_update_result::ok);
}

TEST(View_updates_of_a_game, the_updates_of_a_random_game_give_the_full_views)
{
    for (const Start start : {Start::with_city, Start::without_city}) {
        for (int player_count = 2; player_count <= 4; ++player_count) {
            Game_state               state = make_random_game_state(uint64_t{30} + static_cast<uint64_t>(player_count), player_count, start);
            Random                   random{77};
            std::vector<Game_event>  events;
            std::vector<std::string> names;
            for (const Player& player : state.players) {
                names.push_back(player.name);
            }
            std::vector<Player_view> views;
            for (int player = 0; player < player_count; ++player) {
                views.push_back(make_empty_view(player, state.map.width(), state.map.height(), get_public_parameters(state.parameters), names));
            }
            Player_view full;
            View_update update;
            int         unnoticed_count = 0;
            for (int attempt = 0; (attempt < 8000) && (state.winner == no_player); ++attempt) {
                const Game_command command = make_random_command_of_any_kind(state, start, random);
                if (execute(get_tiles(), state, state.current_player, command, events) != Command_result::ok) {
                    continue;
                }
                for (int player = 0; player < player_count; ++player) {
                    Player_view& view = views[player];
                    make_player_view(get_tiles(), state, player, events, full);
                    if (make_view_update(view, full, update) == View_change::none) {
                        ++unnoticed_count;
                        view.events.clear();
                    } else {
                        ASSERT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
                    }
                    ASSERT_TRUE(view == full) << "attempt " << attempt << " player " << player;
                }
            }
            EXPECT_GT(unnoticed_count, 0);
        }
    }
}

// Each case changes one thing of an update, to the last valid value and to the next one
class View_limits : public View_updates
{
protected:
    using Change = std::function<void(View_update& update, int value)>;

    void expect_range(const char* const name, const int min_value, const int max_value, const Change& change)
    {
        for (const int value : {min_value, max_value}) {
            EXPECT_TRUE(is_taken(change, value)) << name << " " << value;
        }
        for (const int value : {min_value - 1, max_value + 1}) {
            EXPECT_FALSE(is_taken(change, value)) << name << " " << value;
        }
    }

    void expect_count(const char* const name, const int max_count, const Change& change)
    {
        EXPECT_TRUE (is_taken(change, max_count))     << name << " " << max_count;
        EXPECT_FALSE(is_taken(change, max_count + 1)) << name << " " << (max_count + 1);
    }

    [[nodiscard]] auto is_taken(const Change& change, const int value) const -> bool
    {
        View_update changed{.turn = view.turn, .technology = view.technology};
        change(changed, value);
        Player_view after = view;
        return apply_view_update(get_tiles(), changed, after) == View_update_result::ok;
    }

    [[nodiscard]] auto get_hex(const int index) const -> Tile_coordinate
    {
        const int width = view.known_terrain.terrain.width();
        return Tile_coordinate{static_cast<coordinate_t>(index % width), static_cast<coordinate_t>(index / width)};
    }

    const unit_t city_type{get_tiles().get_city_unit_type(4)};
};

TEST_F(View_limits, the_amount_of_each_event)
{
    const int most_infantry_damage = get_tiles().get_unit_type(infantry_unit_type).hit_points - 1; // with the last one it is destroyed
    const int terrain_type_count   = static_cast<int>(get_tiles().get_terrain_type_count());
    const auto change_amount = [](const Event_type type, const unit_t unit_type) -> Change {
        return [type, unit_type](View_update& changed, const int amount) -> void {
            changed.events = {Known_event{.type = type, .player = 0, .other_player = 1, .unit = 5, .unit_type = unit_type, .location = Tile_coordinate{1, 1}, .amount = amount}};
        };
    };
    for (int i = 0; i < event_type_count; ++i) {
        const Event_type type       = static_cast<Event_type>(i);
        const bool       is_builder = (type == Event_type::building_finished) || (type == Event_type::building_ended);
        if (type == Event_type::unit_damaged) {
            expect_range("unit_damaged", 0, most_infantry_damage, change_amount(type, infantry_unit_type));
            expect_range("unit_damaged of a city", 0, battle_round_count * max_stack_size * max_strike_result, change_amount(type, city_type));
        } else if (type == Event_type::terrain_damaged) {
            expect_range("terrain_damaged", 0, terrain_type_count - 1, change_amount(type, Unit_none));
        } else {
            expect_range(std::to_string(i).c_str(), is_builder ? 1 : 0, is_builder ? building_count : 0, change_amount(type, infantry_unit_type));
        }
    }
    expect_range(
        "damage of a strike", unknown_damage, max_strike_result,
        [](View_update& changed, const int damage) -> void {
            changed.events = {
                Known_event{
                    .type           = Event_type::attack,
                    .player         = 0,
                    .other_player   = 1,
                    .unit           = 5,
                    .unit_type      = infantry_unit_type,
                    .location       = Tile_coordinate{1, 1},
                    .other_location = Tile_coordinate{1, 2},
                    .participants   = {Battle_participant{.unit = 5, .unit_type = 2}, Battle_participant{.unit = 6, .unit_type = 2, .side = Battle_side_index::defender}},
                    .strikes        = {Strike{.striker = 0, .target = 1, .damage = damage}}
                }
            };
        }
    );
}

TEST_F(View_limits, the_values_of_the_player_and_its_units)
{
    const Unit own_infantry = *view.find_own_unit(infantry[0]);
    const Unit own_city     = *view.find_own_unit(cities[0]);
    view.parameters.enemy_health = Enemy_health::shown;
    const auto change_enemy = [](const unit_t type) -> Change {
        return [type](View_update& changed, const int hit_points) -> void {
            changed.enemy_units = {Enemy_unit{.id = 99, .player = 1, .type = type, .location = Tile_coordinate{1, 1}, .hit_points = hit_points}};
        };
    };
    const auto change_own = [](const Unit& unit) -> Change {
        return [unit](View_update& changed, const int hit_points) -> void {
            changed.own_units = {unit};
            changed.own_units[0].hit_points = hit_points;
        };
    };
    const int infantry_hit_points = get_tiles().get_unit_type(infantry_unit_type).hit_points;
    const int city_hit_points     = get_tiles().get_unit_type(city_type).hit_points;
    expect_range("own infantry",   1,                 infantry_hit_points, change_own  (own_infantry));
    expect_range("own city",       lowest_hit_points, city_hit_points,     change_own  (own_city));
    expect_range("enemy infantry", 1,                 infantry_hit_points, change_enemy(infantry_unit_type));
    expect_range("enemy city",     lowest_hit_points, city_hit_points,     change_enemy(city_type));

    expect_range("turn", 1, highest_turn, [](View_update& changed, const int turn) -> void { changed.turn = turn; changed.technology = 0; });
    for (const int turn : {1, 30, highest_turn}) {
        expect_range(
            "technology", 0, view.parameters.starting_technology + turn,
            [turn](View_update& changed, const int technology) -> void { changed.turn = turn; changed.technology = technology; }
        );
        expect_range(
            "production progress", 0, turn,
            [turn, &own_city](View_update& changed, const int progress) -> void {
                changed.turn      = turn;
                changed.own_units = {own_city};
                changed.own_units[0].production_progress = progress;
            }
        );
    }
}

TEST_F(View_limits, the_counts_of_the_lists)
{
    const int hex_count = static_cast<int>(view.visible.size());
    const terrain_tile_t tile = get_tiles().get_terrain_tile_from_terrain(Terrain_default);
    expect_count("terrain", hex_count, [tile](View_update& changed, const int count) -> void {
        changed.terrain.assign(static_cast<std::size_t>(count), Terrain_change{.position = Tile_coordinate{1, 1}, .terrain_tile = tile});
    });
    expect_count("shown",  hex_count, [](View_update& changed, const int count) -> void { changed.shown .assign(static_cast<std::size_t>(count), Tile_coordinate{1, 1}); });
    expect_count("hidden", hex_count, [](View_update& changed, const int count) -> void { changed.hidden.assign(static_cast<std::size_t>(count), Tile_coordinate{1, 1}); });
    expect_count("eliminated players", 2, [](View_update& changed, const int count) -> void { changed.eliminated_players.assign(static_cast<std::size_t>(count), 1); });
    expect_count("events", static_cast<int>(max_view_event_count), [](View_update& changed, const int count) -> void {
        changed.events.assign(static_cast<std::size_t>(count), Known_event{.type = Event_type::player_eliminated, .player = 1});
    });
    expect_count("removed own units", static_cast<int>(view.own_units.size()), [this](View_update& changed, const int count) -> void {
        changed.removed_own_units.assign(static_cast<std::size_t>(count), infantry[0]);
    });
    ASSERT_TRUE(view.known_terrain.city_names.empty());
    expect_count("city names", max_city_count, [this](View_update& changed, const int count) -> void {
        for (int i = 0; i < count; ++i) {
            changed.city_names.push_back(City_name{.location = get_hex(i), .name = "Oulu"});
        }
    });
    // Without a known one there is none to remove
    ASSERT_TRUE(view.enemy_units.empty());
    expect_count("removed enemy units", 0, [](View_update& changed, const int count) -> void { changed.removed_enemy_units.assign(static_cast<std::size_t>(count), 5); });
    // Of all battles of a view together
    expect_count("strikes", max_strike_count, [](View_update& changed, const int count) -> void {
        Known_event event{
            .type           = Event_type::attack,
            .player         = 0,
            .other_player   = 1,
            .location       = Tile_coordinate{1, 1},
            .other_location = Tile_coordinate{1, 2},
            .participants   = {Battle_participant{.unit = 5, .unit_type = 2}, Battle_participant{.unit = 6, .unit_type = 2, .side = Battle_side_index::defender}}
        };
        event.strikes.assign(static_cast<std::size_t>(count / 2), Strike{.striker = 0, .target = 1});
        changed.events.push_back(event);
        event.strikes.resize(static_cast<std::size_t>(count - (count / 2)), Strike{.striker = 0, .target = 1});
        changed.events.push_back(event);
    });
}

TEST_F(View_limits, the_units_of_a_player_and_of_a_hex)
{
    // Rows without the city of the player
    expect_count("enemy units of a player", max_unit_count, [this](View_update& changed, const int count) -> void {
        for (int i = 0; i < count; ++i) {
            changed.enemy_units.push_back(Enemy_unit{.id = static_cast<unit_id_t>(1000 + i), .player = 1, .type = infantry_unit_type, .location = get_hex(319 - (i % 200))});
        }
    });
    Unit new_infantry = *view.find_own_unit(infantry[0]);
    expect_count("own units", max_unit_count - static_cast<int>(view.own_units.size()), [this, &new_infantry](View_update& changed, const int count) -> void {
        for (int i = 0; i < count; ++i) {
            new_infantry.id       = static_cast<unit_id_t>(1000 + i);
            new_infantry.location = get_hex(319 - (i % 200));
            changed.own_units.push_back(new_infantry);
        }
    });
    const auto add_stack = [](View_update& changed, const int count) -> void {
        for (int i = 0; i < count; ++i) {
            changed.enemy_units.push_back(Enemy_unit{.id = static_cast<unit_id_t>(1000 + i), .player = 1, .type = infantry_unit_type, .location = Tile_coordinate{9, 9}});
        }
    };
    expect_count("enemy units in a hex", max_stack_size, add_stack);
    Unit own_infantry = *view.find_own_unit(infantry[0]);
    own_infantry.location = Tile_coordinate{9, 9};
    const auto add_own_stack = [&own_infantry](View_update& changed, const int count) -> void {
        for (int i = 0; i < count; ++i) {
            changed.own_units.push_back(own_infantry);
            changed.own_units.back().id = static_cast<unit_id_t>(1000 + i);
        }
    };
    expect_count("own units in a hex", max_stack_size, add_own_stack);

    // Cargo takes no place in the hex
    constexpr unit_t transport_type = 21;
    const Unit_type& transport      = get_tiles().get_unit_type(transport_type);
    EXPECT_TRUE(
        is_taken(
            [&own_infantry, &transport](View_update& changed, const int count) -> void {
                changed.own_units.push_back(Unit{.id = 900, .player = 0, .type = transport_type, .location = own_infantry.location, .hit_points = transport.hit_points});
                for (int i = 0; i < count; ++i) {
                    changed.own_units.push_back(own_infantry);
                    changed.own_units.back().id      = static_cast<unit_id_t>(1000 + i);
                    changed.own_units.back().carrier = 900;
                }
            },
            max_stack_size + 1
        )
    );
}

} // namespace power_deluxe::test
