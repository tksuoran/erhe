#include "combat.hpp"
#include "movement.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "rules_session.hpp"
#include "session_fixture.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hextiles::test {

// The host and one client, each played through a Player_control
class Player_control_test : public Session_fixture
{
protected:
    void SetUp() override
    {
        Session_fixture::SetUp();
        join("Ann");
        host_control.set_session(&host);
        client_control.set_session(clients[0].get());
        host_control.set_change_handler([this](const Control_change change) -> void { host_changes.push_back(change); });
        Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
        start(make_random_game_map(Start::with_city), parameters);
        ASSERT_TRUE(poll_until([this]() -> bool { return (host_control.get_view() != nullptr) && (client_control.get_view() != nullptr); }));
    }

    void finish_command(const Player_control& control)
    {
        ASSERT_TRUE(poll_until([&control]() -> bool { return !control.is_busy(); }));
    }

    // Ends the turn of the control, and waits until it has the next one
    void end_turn_and_wait(Player_control& control, Player_control& other)
    {
        control.end_round();
        finish_command(control);
        ASSERT_TRUE(poll_until([&other]() -> bool { return other.is_own_turn(); }));
        other.end_round();
        finish_command(other);
        ASSERT_TRUE(poll_until([&control]() -> bool { return control.is_own_turn() && !control.is_busy(); }));
    }

    [[nodiscard]] static auto find_unit(const Player_control& control, const unit_t type) -> const Unit*
    {
        const std::vector<Unit>& units = control.get_view()->own_units;
        const std::vector<Unit>::const_iterator i = std::find_if(units.begin(), units.end(), [type](const Unit& unit) -> bool { return unit.type == type; });
        return (i != units.end()) ? &*i : nullptr;
    }

    [[nodiscard]] static auto find_city(const Player_control& control) -> const Unit*
    {
        for (const Unit& unit : control.get_view()->own_units) {
            if (is_city(get_tiles(), unit)) {
                return &unit;
            }
        }
        return nullptr;
    }

    Player_control              host_control;
    Player_control              client_control;
    std::vector<Control_change> host_changes;
};

TEST_F(Player_control_test, the_turn_starts_with_a_unit_that_can_act)
{
    EXPECT_TRUE(host_control.is_own_turn());
    EXPECT_FALSE(client_control.is_own_turn());
    EXPECT_EQ(std::count(host_changes.begin(), host_changes.end(), Control_change::turn_started), 1);
    const Unit* const unit = host_control.get_selected_unit();
    ASSERT_NE(unit, nullptr);
    EXPECT_EQ(unit->type, Unit_settler);
    EXPECT_FALSE(host_control.get_neighbors().empty());
    EXPECT_EQ(host_control.get_waiting_count(), 1);
    EXPECT_EQ(client_control.get_selected_unit(), nullptr);
}

TEST_F(Player_control_test, clicks_cycle_the_units_of_a_hex)
{
    const Unit            settler  = *find_unit(host_control, Unit_settler);
    const Tile_coordinate position = settler.location;
    host_control.select_hex(position); // the settler is selected, so the city comes next
    ASSERT_NE(host_control.get_selected_unit(), nullptr);
    EXPECT_TRUE(is_city(get_tiles(), *host_control.get_selected_unit()));
    EXPECT_TRUE(host_control.get_neighbors().empty());
    host_control.select_hex(position);
    EXPECT_EQ(host_control.get_selected_unit()->id, settler.id);

    host_control.select_hex({static_cast<coordinate_t>((position.x + 8) % 20), position.y});
    EXPECT_EQ(host_control.get_selected_unit(), nullptr);
    EXPECT_TRUE(host_control.get_selected_hex().has_value());
    EXPECT_EQ(std::count(host_changes.begin(), host_changes.end(), Control_change::unit_picked), 0);
}

TEST_F(Player_control_test, the_map_is_told_when_the_program_picks_the_unit)
{
    const unit_id_t settler = find_unit(host_control, Unit_settler)->id;
    EXPECT_TRUE(host_control.get_orders().can_move(settler));
    EXPECT_FALSE(host_control.get_orders().can_move(find_city(host_control)->id));
    EXPECT_FALSE(host_control.is_reached_by_next());
    host_control.select_next(Search_direction::next); // the city makes nothing
    const unit_id_t city = find_city(host_control)->id;
    EXPECT_EQ(host_control.get_selected_unit()->id, city);
    EXPECT_TRUE(host_control.is_reached_by_next());
    host_control.select_next(Search_direction::next);
    EXPECT_EQ(host_control.get_selected_unit()->id, settler);
    EXPECT_EQ(std::count(host_changes.begin(), host_changes.end(), Control_change::unit_picked), 2);
    EXPECT_EQ(host_changes.back(), Control_change::unit_picked);
    host_control.skip_selected(); // the city is left
    EXPECT_EQ(host_control.get_selected_unit()->id, city);
    host_control.select_unit(city);
    EXPECT_FALSE(host_control.is_reached_by_next());
    EXPECT_TRUE(host_control.get_orders().can_move(settler)) << "a skipped unit can still move";
}

TEST_F(Player_control_test, only_the_player_of_the_turn_commands)
{
    const Unit before = *find_unit(client_control, Unit_settler);
    client_control.select_unit(before.id);
    client_control.move_selected(direction_south);
    client_control.end_round();
    EXPECT_FALSE(client_control.is_busy());
    EXPECT_EQ(client_control.get_selected_unit()->location, before.location);
}

TEST_F(Player_control_test, a_neighbor_hex_is_a_move_and_a_refusal_has_a_reason)
{
    const unit_id_t       settler = host_control.get_selected_unit()->id;
    const Tile_coordinate target  = host_control.get_neighbors().front().position;
    host_control.order_selected(target);
    EXPECT_TRUE(host_control.is_busy());
    host_control.end_round(); // waits for no answer, so it is not sent
    finish_command(host_control);
    EXPECT_EQ(host_control.get_selected_unit()->id,       settler);
    EXPECT_EQ(host_control.get_selected_unit()->location, target);
    EXPECT_EQ(host_control.get_selected_hex(),            target);
    EXPECT_EQ(host_control.get_view()->turn, 1);

    while (host_control.get_waiting_count() > 0) {
        host_control.order_selected(host_control.get_neighbors().front().position);
        finish_command(host_control);
    }
    EXPECT_TRUE(host_control.get_message().empty());
    host_control.move_selected(direction_north);
    finish_command(host_control);
    EXPECT_FALSE(host_control.get_message().empty());
}

TEST_F(Player_control_test, the_move_area_has_the_hexes_that_the_move_points_reach)
{
    const Unit&        unit = *host_control.get_selected_unit();
    const Move_area*   area = host_control.get_move_area();
    ASSERT_NE(area, nullptr);
    ASSERT_GT(area->hexes.size(), 1u);
    EXPECT_EQ(area->hexes.front(), unit.location);
    const Game_state& state = host_control.get_known_state();
    Reach_map reach;
    reach.update(get_tiles(), state, unit, Path_mode::fewest_move_points);
    for (const Tile_coordinate position : area->hexes) {
        EXPECT_LE(reach.get_weight(position).value_or(1000), static_cast<uint64_t>(unit.move_points));
        const bool is_damage_hex = (std::find(area->damage_hexes.begin(), area->damage_hexes.end(), position) != area->damage_hexes.end());
        EXPECT_EQ(is_damage_hex, (position != unit.location) && (get_max_terrain_damage(get_tiles(), state, unit, position) > 0));
    }
    for (const Neighbor_hex& neighbor : host_control.get_neighbors()) {
        if (neighbor.use == Neighbor_use::move) {
            EXPECT_NE(std::find(area->hexes.begin(), area->hexes.end(), neighbor.position), area->hexes.end()) << "a neighbor that the unit can move to";
        }
    }
    for (const Area_edge& edge : area->edges) {
        const Tile_coordinate outside = state.map.neighbor(edge.position, edge.side);
        EXPECT_EQ(std::find(area->hexes.begin(), area->hexes.end(), outside), area->hexes.end()) << "an edge is a side to a hex outside of the area";
    }
    EXPECT_FALSE(area->edges.empty());
    EXPECT_EQ(client_control.get_move_area(), nullptr); // not its turn
}

TEST_F(Player_control_test, a_far_hex_is_a_move_to_over_several_turns)
{
    const unit_id_t    settler = host_control.get_selected_unit()->id;
    const Player_view& view    = *host_control.get_view();
    // The farthest known hex the settler can walk to
    const Map&      terrain = view.known_terrain.terrain;
    Tile_coordinate target  = host_control.get_selected_unit()->location;
    const Tile_coordinate home = target;
    terrain.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            if (!view.known_terrain.is_known(position) || (terrain.distance(home, position) <= terrain.distance(home, target))) {
                return;
            }
            const Unit& unit = *host_control.get_selected_unit();
            if ((get_terrain_type_at(get_tiles(), terrain, position).move_type_allow_mask & get_tiles().get_unit_type(unit.type).move_type_bits) != 0u) {
                target = position;
            }
        }
    );
    ASSERT_GE(terrain.distance(home, target), 3);
    host_control.order_selected(target);
    finish_command(host_control);
    ASSERT_TRUE(host_control.get_message().empty()) << host_control.get_message();
    EXPECT_NE(host_control.get_view()->find_own_unit(settler)->location, home);
    EXPECT_EQ(host_control.get_waiting_count(), 0);
    for (int turn = 1; (turn < 8) && (host_control.get_view()->find_own_unit(settler)->location != target); ++turn) {
        EXPECT_FALSE(host_control.get_move_to_path().empty());
        ASSERT_NO_FATAL_FAILURE(end_turn_and_wait(host_control, client_control));
    }
    EXPECT_EQ(host_control.get_view()->find_own_unit(settler)->location, target);
    EXPECT_GT(host_control.get_view()->turn, 1);
    EXPECT_FALSE(host_control.get_orders().get_move_to(settler).has_value());
}

TEST_F(Player_control_test, a_move_to_an_unexplored_hex_is_refused_and_one_toward_it_is_not)
{
    const Unit            settler = *host_control.get_selected_unit();
    const Player_view&    view    = *host_control.get_view();
    const Map&            terrain = view.known_terrain.terrain;
    const Tile_coordinate target{static_cast<coordinate_t>((settler.location.x + (terrain.width() / 2)) % terrain.width()), settler.location.y};
    ASSERT_FALSE(view.known_terrain.is_known(target));
    host_control.order_selected(target);
    EXPECT_FALSE(host_control.is_busy());
    EXPECT_EQ(host_control.get_message(), "The target is not explored");
    EXPECT_FALSE(host_control.get_orders().get_move_to(settler.id).has_value());

    EXPECT_EQ(host_control.order_move_toward(settler.id, target), Path_result::ok);
    finish_command(host_control);
    const Unit& moved = *host_control.get_view()->find_own_unit(settler.id);
    EXPECT_LT(terrain.distance(moved.location, target), terrain.distance(settler.location, target));
}

TEST_F(Player_control_test, the_turn_goes_around)
{
    while (host_control.is_own_turn()) {
        host_control.end_round();
        finish_command(host_control);
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return client_control.is_own_turn(); }));
    ASSERT_NE(client_control.get_selected_unit(), nullptr);
    client_control.set_production(find_city(client_control)->id, infantry_unit_type);
    finish_command(client_control);
    int host_turn_count = 1;
    for (int turn = 0; (turn < 20) && (find_unit(client_control, infantry_unit_type) == nullptr); ++turn) {
        ASSERT_NO_FATAL_FAILURE(end_turn_and_wait(client_control, host_control));
        ++host_turn_count;
    }
    EXPECT_NE(find_unit(client_control, infantry_unit_type), nullptr);
    EXPECT_FALSE(client_control.get_reports().get_reports().empty());
    client_control.end_round();
    finish_command(client_control);
    ASSERT_TRUE(poll_until([this]() -> bool { return host_control.is_own_turn(); }));
    EXPECT_EQ(std::count(host_changes.begin(), host_changes.end(), Control_change::turn_started), host_turn_count + 1);
}

TEST_F(Player_control_test, a_step_into_a_hex_without_room_selects_the_unit_there)
{
    const unit_id_t settler = find_unit(host_control, Unit_settler)->id;
    const unit_id_t city    = find_city(host_control)->id;
    ASSERT_EQ(get_tiles().get_unit_type(Unit_settler).battle_type, get_tiles().get_unit_type(infantry_unit_type).battle_type);
    host_control.set_production(city, infantry_unit_type);
    finish_command(host_control);
    host_control.select_unit(settler);
    const std::span<const Neighbor_hex> neighbors = host_control.get_neighbors();
    const auto move = std::find_if(neighbors.begin(), neighbors.end(), [](const Neighbor_hex& neighbor) -> bool { return neighbor.use == Neighbor_use::move; });
    ASSERT_NE(move, neighbors.end());
    const Tile_coordinate outside = move->position;
    host_control.order_selected(outside);
    finish_command(host_control);
    ASSERT_EQ(host_control.get_view()->find_own_unit(settler)->location, outside);
    for (int turn = 0; (turn < 20) && (find_unit(host_control, infantry_unit_type) == nullptr); ++turn) {
        ASSERT_NO_FATAL_FAILURE(end_turn_and_wait(host_control, client_control));
    }
    const Unit* const infantry = find_unit(host_control, infantry_unit_type);
    ASSERT_NE(infantry, nullptr);
    const unit_id_t       infantry_id = infantry->id;
    const Tile_coordinate home        = infantry->location;

    host_control.select_unit(infantry_id);
    host_control.order_selected(outside); // a settler there: no room for an infantry
    EXPECT_FALSE(host_control.is_busy()) << "no command was sent";
    ASSERT_NE(host_control.get_selected_unit(), nullptr);
    EXPECT_EQ(host_control.get_selected_unit()->id, settler);
    EXPECT_EQ(host_control.get_view()->find_own_unit(infantry_id)->location, home);

    host_control.order_selected(home); // the city has room for the settler
    finish_command(host_control);
    EXPECT_EQ(host_control.get_view()->find_own_unit(settler)->location, home);
}

TEST_F(Player_control_test, resigning_waits_for_the_command_on_its_way)
{
    EXPECT_TRUE(host_control.is_playing());
    host_control.end_round();
    ASSERT_TRUE(host_control.is_busy());
    host_control.resign();
    ASSERT_TRUE(poll_until([this]() -> bool { return (client_control.get_view()->winner == 1) && !host_control.is_playing(); }));
    EXPECT_FALSE(client_control.is_playing()); // the game is over
    EXPECT_TRUE(host_control.get_view()->own_units.empty());
    EXPECT_TRUE(host_control.get_message().empty());
}

TEST_F(Player_control_test, resigning_outside_the_own_turn)
{
    ASSERT_FALSE(client_control.is_own_turn());
    client_control.resign();
    ASSERT_TRUE(poll_until([this]() -> bool { return host_control.get_view()->winner == 0; }));
    finish_command(client_control);
    client_control.resign(); // nothing to give up
    EXPECT_FALSE(client_control.is_busy());
}

TEST_F(Player_control_test, a_lost_connection_leaves_no_command_on_its_way)
{
    client_control.resign();
    ASSERT_TRUE(client_control.is_busy());
    clients[0]->close();
    EXPECT_FALSE(client_control.is_busy());
}

TEST_F(Player_control_test, a_lost_connection_leaves_everything_to_look_at)
{
    while (host_control.is_own_turn()) {
        host_control.end_round();
        finish_command(host_control);
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return client_control.is_own_turn(); }));
    client_control.set_production(find_city(client_control)->id, infantry_unit_type);
    finish_command(client_control);
    for (int turn = 0; (turn < 20) && client_control.get_reports().get_reports().empty(); ++turn) {
        ASSERT_NO_FATAL_FAILURE(end_turn_and_wait(client_control, host_control));
    }
    ASSERT_TRUE(client_control.is_own_turn());
    client_control.select_unit(find_unit(client_control, Unit_settler)->id);
    ASSERT_FALSE(client_control.get_neighbors().empty());
    const unit_id_t   settler      = client_control.get_selected_unit()->id;
    const std::size_t report_count = client_control.get_reports().get_reports().size();
    const Player_view before       = *client_control.get_view();

    clients[0]->close();
    client_control.on_session_closed();
    ASSERT_NE(client_control.get_view(), nullptr);
    EXPECT_TRUE(*client_control.get_view() == before);
    ASSERT_NE(client_control.get_selected_unit(), nullptr);
    EXPECT_EQ(client_control.get_selected_unit()->id, settler);
    EXPECT_EQ(client_control.get_reports().get_reports().size(), report_count);
    EXPECT_TRUE(client_control.get_neighbors().empty());
    EXPECT_FALSE(client_control.is_own_turn());
    EXPECT_FALSE(client_control.is_playing());
    EXPECT_EQ(client_control.check(End_round_command{}), Command_result::not_current_player);

    client_control.toggle_sentry_selected();
    client_control.move_selected(direction_south);
    client_control.resign();
    EXPECT_FALSE(client_control.get_orders().is_on_sentry(settler));
    EXPECT_FALSE(client_control.is_busy());
    client_control.select_hex(find_city(client_control)->location);
    EXPECT_TRUE(client_control.get_selected_hex().has_value());

    client_control.set_session(nullptr);
    EXPECT_EQ(client_control.get_view(), nullptr);
    EXPECT_TRUE(client_control.get_reports().get_reports().empty());
}

namespace {

// Gives a control any view, without a host that checks it
class View_source : public Session
{
public:
    View_source()
        : Session{get_shared_tiles()}
    {
        m_session_state = Session_state::playing;
        view = make_empty_view(0, 4, 4, Public_parameters{}, std::vector<std::string>{"A", "B"});
    }

    void poll (int) override {}
    void close() override {}
    [[nodiscard]] auto send_command(const Game_command&) -> uint32_t override { return no_request; }
    [[nodiscard]] auto send_message(int, const std::string&) -> uint32_t override { return no_request; }
    [[nodiscard]] auto get_view() const -> const Player_view* override { return &view; }

    void report() { report_view(view); }

    Player_view view;
};

}

TEST(Player_control_view, there_is_no_view_before_the_first_update)
{
    View_source    session;
    Player_control control;
    control.set_session(&session);
    EXPECT_EQ(control.get_view(), nullptr); // the session has an empty one
    EXPECT_FALSE(control.is_own_turn());
    session.view.turn = 0; // the number of the turn decides nothing
    session.report();
    EXPECT_EQ(control.get_view(), &session.view);
    EXPECT_TRUE(control.is_own_turn());
    control.set_session(&session);
    EXPECT_EQ(control.get_view(), nullptr);
    control.set_session(nullptr);
}

TEST_F(Player_control_test, pointing_at_a_hex_without_a_visible_enemy_shows_no_odds)
{
    ASSERT_NE(host_control.get_selected_unit(), nullptr);
    EXPECT_EQ(host_control.get_attack_odds(), nullptr);
    host_control.set_pointed_hex(host_control.get_neighbors().front().position);
    EXPECT_EQ(host_control.get_attack_odds(), nullptr);
    EXPECT_EQ(host_control.get_pointed_odds(), nullptr);
    host_control.set_pointed_hex(host_control.get_selected_unit()->location);
    EXPECT_EQ(host_control.get_attack_odds(), nullptr);
    host_control.set_pointed_hex(std::nullopt);
    EXPECT_EQ(host_control.get_pointed_odds(), nullptr);
}

TEST_F(Player_control_test, a_shot_needs_an_own_turn_and_tells_why_it_is_refused)
{
    const Unit settler = *find_unit(host_control, Unit_settler);
    host_control.select_unit(settler.id);
    const Ranged_attack_command command{.unit = settler.id, .target = settler.location};
    EXPECT_EQ(host_control.check(command), Command_result::no_ranged_attack);
    host_control.fire_selected(settler.location);
    EXPECT_TRUE(host_control.is_busy());
    ASSERT_NO_FATAL_FAILURE(finish_command(host_control));
    EXPECT_EQ(host_control.get_message(), c_str(Command_result::no_ranged_attack));

    client_control.select_unit(find_unit(client_control, Unit_settler)->id);
    client_control.fire_selected(settler.location);
    EXPECT_FALSE(client_control.is_busy());
}

namespace {

constexpr unit_t artillery = 25; // range 8, 3 shots

}

class Fire_control_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = state.parameters.protection_turn_count + 1;
        gun        = add(0, artillery, home);
        static_cast<void>(add(0, infantry_unit_type, {9, 9})); // sees the enemies
        static_cast<void>(add(1, heavy_panzer, target));
        session.emplace(state);
        control.set_session(&session.value());
        session->report();
        control.select_unit(gun);
    }

    void TearDown() override { control.set_session(nullptr); }

    static constexpr unit_t      heavy_panzer{8};
    const Tile_coordinate        home  {10, 13};
    const Tile_coordinate        target{10,  9};
    unit_id_t                    gun{no_unit_id};
    std::optional<Rules_session> session;
    Player_control               control;
};

TEST_F(Fire_control_test, hiding_keeps_the_orders_of_the_unit_and_disbanding_ends_them)
{
    set_terrain({15, 5}, 41); // forest
    const unit_id_t unit = add(0, infantry_unit_type, {15, 5});
    session->report();
    control.select_unit(unit);
    control.toggle_sentry_selected();
    control.select_unit(unit);
    control.toggle_mode_selected();
    EXPECT_TRUE(session->commands.back() == Game_command{(Set_mode_command{.unit = unit, .mode = Unit_mode::low})});
    session->answer();
    EXPECT_EQ(control.get_selected_unit()->mode, Unit_mode::low);
    EXPECT_TRUE(control.get_orders().is_on_sentry(unit));
    control.toggle_mode_selected();
    session->answer();
    EXPECT_EQ(control.get_selected_unit()->mode, Unit_mode::normal);

    control.select_unit(gun);
    control.toggle_mode_selected();
    session->answer();
    EXPECT_EQ(control.get_message(), c_str(Command_result::no_low_mode));

    control.disband(unit);
    session->answer();
    EXPECT_EQ(state.find_unit(unit), nullptr);
    EXPECT_FALSE(control.get_orders().is_on_sentry(unit));
}

// Rule R25: the key aims, a click names the hex, Escape cancels, the key again takes the own hex
TEST_F(Fire_control_test, a_demolition_aims_at_the_hex_that_is_clicked)
{
    constexpr unit_t      engineers_type = 5;
    const Tile_coordinate site{15, 5};
    const Tile_coordinate north = state.map.neighbor(site, direction_north);
    const unit_id_t       unit  = add(0, engineers_type, site);
    session->report();
    control.select_unit(unit);
    const std::size_t command_count = session->commands.size();
    control.begin_demolition_selected();
    EXPECT_TRUE(control.is_aiming_demolition());
    EXPECT_FALSE(control.get_message().empty());
    control.cancel_aim();
    EXPECT_FALSE(control.is_aiming_demolition());
    EXPECT_EQ(session->commands.size(), command_count);

    control.begin_demolition_selected();
    control.demolish_at({15, 9}); // not a neighbor: refused here, nothing is sent
    EXPECT_FALSE(control.is_aiming_demolition());
    EXPECT_EQ(control.get_message(), c_str(Command_result::target_not_neighbor));
    EXPECT_EQ(session->commands.size(), command_count);

    control.begin_demolition_selected();
    control.demolish_at(north);
    EXPECT_TRUE(session->commands.back() == Game_command{(Build_command{.unit = unit, .building = Building::demolition, .target = north})});
    session->answer();
    control.begin_demolition_selected();
    control.begin_demolition_selected();
    EXPECT_TRUE(session->commands.back() == Game_command{(Build_command{.unit = unit, .building = Building::demolition})});
    session->answer();
    EXPECT_FALSE(control.is_aiming_demolition());
}

// Rule R25: with Shift a unit that demolishes and can not fire marks what it can demolish, and a right click demolishes there
TEST_F(Fire_control_test, shift_aims_a_demolition_at_the_marked_hexes)
{
    constexpr unit_t      engineers_type = 5;
    const Tile_coordinate site{15, 5};
    const Tile_coordinate north = state.map.neighbor(site, direction_north);
    const unit_id_t       unit  = add(0, engineers_type, site);
    session->report();
    control.select_unit(unit);
    EXPECT_FALSE(control.is_shift_demolition());
    EXPECT_TRUE(control.get_demolition_hexes().empty());
    control.set_fire_aim(Fire_aim::any_hex);
    EXPECT_TRUE(control.is_shift_demolition());
    const std::span<const Tile_coordinate> hexes = control.get_demolition_hexes();
    EXPECT_NE(std::find(hexes.begin(), hexes.end(), north), hexes.end());
    EXPECT_NE(std::find(hexes.begin(), hexes.end(), site), hexes.end());
    EXPECT_LE(hexes.size(), std::size_t{direction_count + 1});

    control.set_pointed_hex(north);
    ASSERT_NE(control.get_demolition_preview(), nullptr);
    EXPECT_EQ(control.get_demolition_preview()->now, Command_result::ok);
    EXPECT_TRUE(control.get_demolition_preview()->text.starts_with("Demolish: ")) << control.get_demolition_preview()->text;
    EXPECT_EQ(control.get_terrain_odds(), nullptr);

    const std::size_t command_count = session->commands.size();
    const Tile_coordinate far_hex = state.map.neighbor(north, direction_north);
    control.set_pointed_hex(far_hex);
    ASSERT_NE(control.get_demolition_preview(), nullptr);
    EXPECT_EQ(control.get_demolition_preview()->now, Command_result::target_not_neighbor);
    control.demolish_with_selected(far_hex); // refused here, nothing is sent
    EXPECT_EQ(control.get_message(), c_str(Command_result::target_not_neighbor));
    EXPECT_EQ(session->commands.size(), command_count);

    control.demolish_with_selected(north);
    EXPECT_TRUE(session->commands.back() == Game_command{(Build_command{.unit = unit, .building = Building::demolition, .target = north})});
    session->answer();

    control.select_unit(gun); // a unit that fires keeps Shift for firing
    EXPECT_FALSE(control.is_shift_demolition());
    EXPECT_TRUE(control.get_demolition_hexes().empty());
    control.set_fire_aim(Fire_aim::enemies_in_sight);
}

TEST_F(Fire_control_test, a_unit_that_builds_for_turns_is_not_asked_and_has_no_move_to)
{
    const unit_id_t unit = add(0, Unit_settler, {15, 5});
    state.find_unit(unit)->move_points = 0;
    session->report();
    control.select_unit(unit);
    ASSERT_EQ(control.order_move_to(unit, {15, 3}), Path_result::ok);
    control.build_with_selected(Building::road); // at once, so the way goes on
    EXPECT_TRUE(session->commands.back() == Game_command{(Build_command{.unit = unit, .building = Building::road})});
    session->answer();
    EXPECT_TRUE(control.get_orders().get_move_to(unit).has_value());
    EXPECT_EQ(control.get_selected_unit()->building, Building::none);

    control.build_with_selected(Building::road);
    session->answer();
    EXPECT_EQ(control.get_message(), c_str(Command_result::already_built));

    control.build_with_selected(Building::fortress);
    session->answer();
    EXPECT_EQ(control.get_selected_unit()->building, Building::fortress);
    EXPECT_FALSE(control.get_orders().get_move_to(unit).has_value());
    state.find_unit(unit)->move_points = 40;
    session->report();
    EXPECT_FALSE(control.get_orders().is_waiting(unit));
    control.move_selected(direction_north);
    session->answer();
    EXPECT_EQ(control.get_selected_unit()->building, Building::none);
}

TEST_F(Fire_control_test, the_range_and_its_targets_are_shown)
{
    const Fire_range* range = control.get_fire_range();
    ASSERT_NE(range, nullptr);
    EXPECT_EQ(range->center,   home);
    EXPECT_EQ(range->distance, 8);
    EXPECT_EQ(range->targets,  (std::vector<Tile_coordinate>{target}));
    control.select_unit(cities[0]);
    EXPECT_EQ(control.get_fire_range(), nullptr);
}

TEST_F(Fire_control_test, a_click_on_an_enemy_in_range_fires_and_a_refusal_moves_nobody)
{
    for (int shot = 1; shot <= 3; ++shot) {
        control.order_selected(target);
        ASSERT_EQ(session->commands.size(), static_cast<std::size_t>(shot));
        EXPECT_TRUE(session->commands.back() == Game_command{(Ranged_attack_command{.unit = gun, .target = target})});
        session->answer();
        EXPECT_TRUE(control.get_message().empty()) << control.get_message();
    }
    EXPECT_EQ(control.get_fire_range(), nullptr); // no shot left
    const int move_points = state.find_unit(gun)->move_points;
    control.order_selected(target);
    ASSERT_EQ(session->commands.size(), 4u);
    session->answer();
    EXPECT_EQ(control.get_message(), c_str(Command_result::no_shot_left));
    EXPECT_EQ(state.find_unit(gun)->location,    home);
    EXPECT_EQ(state.find_unit(gun)->move_points, move_points);
    EXPECT_FALSE(control.get_orders().get_move_to(gun).has_value());
}

// Rule R21
TEST_F(Fire_control_test, aiming_at_any_hex_shows_the_range_and_the_odds_for_the_terrain)
{
    const Tile_coordinate empty{10, 11};
    state.known_terrain[0].learn(empty, state.map.get_terrain_tile(empty));
    session->report();
    control.set_pointed_hex(empty);
    EXPECT_EQ(control.get_terrain_odds(), nullptr);
    ASSERT_NE(control.get_fire_range(), nullptr);
    EXPECT_TRUE(control.get_fire_range()->other_hexes.empty());

    control.set_fire_aim(Fire_aim::any_hex);
    ASSERT_NE(control.get_terrain_odds(), nullptr);
    EXPECT_DOUBLE_EQ(control.get_terrain_odds()->chance, 0.5);
    EXPECT_EQ(control.get_terrain_odds()->chance_text, "One shot turns the plain into broken plain: 50%");
    EXPECT_EQ(control.get_terrain_odds()->now, Command_result::ok);
    const std::vector<Tile_coordinate>& hexes = control.get_fire_range()->other_hexes;
    EXPECT_EQ(std::count(hexes.begin(), hexes.end(), empty), 1);
    for (const Tile_coordinate hex : hexes) {
        EXPECT_GT(state.map.distance(home, hex), 1);
        EXPECT_LE(state.map.distance(home, hex), 8);
        EXPECT_EQ(control.check(Ranged_attack_command{.unit = gun, .target = hex}), Command_result::ok);
    }
    control.fire_selected(empty);
    EXPECT_TRUE(session->commands.back() == Game_command{(Ranged_attack_command{.unit = gun, .target = empty})});
    session->answer();
    EXPECT_TRUE(control.get_message().empty()) << control.get_message();
    EXPECT_EQ(state.find_unit(gun)->shots_fired, 1);

    control.set_pointed_hex(target); // an enemy in sight has the odds of a shot at it
    EXPECT_EQ(control.get_terrain_odds(), nullptr);
    EXPECT_NE(control.get_pointed_odds(), nullptr);
    control.set_fire_aim(Fire_aim::enemies_in_sight);
    EXPECT_TRUE(control.get_fire_range()->other_hexes.empty());
    control.order_selected(empty); // a plain click there is a move-to
    EXPECT_TRUE(std::holds_alternative<Move_command>(session->commands.back()));
}

TEST_F(Fire_control_test, the_odds_are_those_of_a_shot_in_range_and_of_an_attack_next_to_it)
{
    control.set_pointed_hex(target);
    ASSERT_NE(control.get_pointed_odds(), nullptr);
    EXPECT_EQ(control.get_pointed_odds()->duel.kind, Attack_kind::ranged);
    EXPECT_EQ(control.get_pointed_odds()->now,       Command_result::ok);
    for (int shot = 0; shot < 3; ++shot) {
        control.order_selected(target);
        session->answer();
    }
    ASSERT_NE(control.get_pointed_odds(), nullptr);
    EXPECT_EQ(control.get_pointed_odds()->now,        Command_result::no_shot_left);
    EXPECT_EQ(control.get_pointed_odds()->shots_left, 0);

    state.find_unit(gun)->location = state.map.neighbor(target, direction_south);
    session->report();
    ASSERT_NE(control.get_pointed_odds(), nullptr);
    EXPECT_EQ(control.get_pointed_odds()->duel.kind, Attack_kind::close);
}

// What a tap on a direction button does (doc/hextiles.md "Orders by touch")
class Order_aim_test : public Fire_control_test
{
protected:
    [[nodiscard]] auto get_direction(const Tile_coordinate from, const Tile_coordinate to) const -> direction_t
    {
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            if (state.map.neighbor(from, direction) == to) {
                return direction;
            }
        }
        ADD_FAILURE() << "not a neighbor";
        return direction_north;
    }

    auto select_new_unit(const unit_t type, const Tile_coordinate position) -> unit_id_t
    {
        const unit_id_t unit = add(0, type, position);
        session->report();
        control.select_unit(unit);
        return unit;
    }

    static constexpr unit_t    engineers_type{5};
    static constexpr terrain_t deep_water    {4};
};

TEST_F(Order_aim_test, a_direction_moves_attacks_or_tells_why_not)
{
    const Tile_coordinate south  = state.map.neighbor(target, direction_south);
    const unit_id_t       panzer = select_new_unit(heavy_panzer, south);
    const Direction_state attack = control.find_direction_state(direction_north);
    EXPECT_EQ(attack.use,      Direction_use::attack);
    EXPECT_EQ(attack.position, target);
    EXPECT_GT(attack.win + attack.lose, 0.0);
    EXPECT_LE(attack.win + attack.lose, 2.0);
    const Direction_state move = control.find_direction_state(direction_south);
    EXPECT_EQ(move.use,  Direction_use::move);
    EXPECT_EQ(move.risk, Step_risk::none);
    for (const Neighbor_hex& neighbor : control.get_neighbors()) { // the same as the marks on the map
        const Direction_use use = control.find_direction_state(get_direction(south, neighbor.position)).use;
        EXPECT_EQ(use, (neighbor.use == Neighbor_use::attack) ? Direction_use::attack : Direction_use::move);
    }

    state.parameters.protection_turn_count = state.turn;
    session->report();
    EXPECT_EQ(control.find_direction_state(direction_north).use, Direction_use::blocked);
    EXPECT_STREQ(control.find_direction_state(direction_north).reason, c_str(Command_result::protection_in_force));
    EXPECT_EQ(control.find_direction_state(direction_south).use, Direction_use::move);

    state.find_unit(panzer)->move_points = 0;
    session->report();
    EXPECT_EQ(control.find_direction_state(direction_south).use, Direction_use::blocked);
    EXPECT_STREQ(control.find_direction_state(direction_south).reason, c_str(Command_result::not_enough_move_points));

    state.current_player = 1;
    session->report();
    EXPECT_STREQ(control.find_direction_state(direction_south).reason, c_str(Command_result::not_current_player));
}

TEST_F(Order_aim_test, a_direction_loads_into_a_carrier_on_water_and_unloads_from_it)
{
    constexpr unit_t      transport_type = 21;
    const Tile_coordinate shore{15, 5};
    const Tile_coordinate sea = state.map.neighbor(shore, direction_south);
    set_terrain(sea, deep_water);
    const unit_id_t ship = add(0, transport_type, sea);
    const unit_id_t unit = select_new_unit(infantry_unit_type, shore);
    const Direction_state load_state = control.find_direction_state(direction_south);
    EXPECT_EQ(load_state.use,     Direction_use::load);
    EXPECT_EQ(load_state.carrier, ship);
    control.load(load_state.carrier, unit);
    session->answer();
    ASSERT_EQ(state.find_unit(unit)->carrier, ship);
    EXPECT_EQ(control.find_direction_state(direction_north).use, Direction_use::unload);

    EXPECT_EQ(control.check_order(Order_mode::go_to), Command_result::unit_is_carried);
    control.arm_order(Order_mode::unload);
    control.aim_at(shore);
    ASSERT_NE(control.get_preview(), nullptr);
    EXPECT_TRUE(control.get_preview()->is_possible);
    control.order_selected(shore);
    EXPECT_TRUE(session->commands.back() == Game_command{(Unload_command{.unit = unit, .target = shore})});
    session->answer();
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
    EXPECT_EQ(control.check_order(Order_mode::unload), Command_result::unit_not_carried);
}

TEST_F(Order_aim_test, load_waits_for_a_unit_and_not_for_a_hex)
{
    constexpr unit_t      transport_type = 21;
    const Tile_coordinate sea{15, 5};
    set_terrain(sea, deep_water);
    EXPECT_EQ(control.check_order(Order_mode::load), Command_result::not_cargo_of_carrier); // the gun carries nothing
    static_cast<void>(select_new_unit(transport_type, sea));
    control.arm_order(Order_mode::load);
    EXPECT_EQ(control.get_aim().mode, Order_mode::load);
    control.aim_at(state.map.neighbor(sea, direction_south));
    EXPECT_FALSE(control.get_aim().target.has_value());
    EXPECT_EQ(control.get_preview(), nullptr);
    control.select_unit(gun);
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
}

TEST_F(Order_aim_test, an_armed_order_is_dropped_by_everything_else)
{
    const std::size_t command_count = session->commands.size();
    const auto arm = [this]() -> void {
        control.select_unit(gun);
        control.arm_order(Order_mode::go_to);
        ASSERT_EQ(control.get_aim().mode, Order_mode::go_to);
        ASSERT_EQ(control.get_preview(), nullptr);
    };
    arm();
    control.cancel_aim();
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
    arm();
    control.select_hex({0, 0});
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
    arm();
    session->report(); // what happens elsewhere keeps it
    EXPECT_EQ(control.get_aim().mode, Order_mode::go_to);
    state.current_player = 1;
    session->report();
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
    control.arm_order(Order_mode::go_to);
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
    EXPECT_EQ(control.get_message(), c_str(Command_result::not_current_player));
    state.current_player = 0;
    session->report();
    EXPECT_EQ(session->commands.size(), command_count);
    arm();
    control.toggle_mode_selected(); // any command, also one that is refused
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
}

TEST_F(Order_aim_test, the_way_of_go_to_is_shown_before_it_is_ordered)
{
    const Tile_coordinate near_hex = state.map.neighbor(home, direction_south);
    control.arm_order(Order_mode::go_to);
    control.aim_at(target);
    ASSERT_NE(control.get_preview(), nullptr);
    EXPECT_FALSE(control.get_preview()->is_possible);
    EXPECT_EQ(control.get_preview()->title, c_str(Path_result::enemy_in_target));
    EXPECT_TRUE(control.get_move_to_path().empty());
    control.aim_at(near_hex);
    EXPECT_TRUE(control.get_preview()->is_possible) << control.get_preview()->title;
    ASSERT_EQ(control.get_move_to_path().size(), 1u);
    EXPECT_EQ(control.get_move_to_path().front(), near_hex);
    EXPECT_FALSE(control.get_orders().get_move_to(gun).has_value());
    EXPECT_TRUE(session->commands.empty());

    state.find_unit(gun)->move_points = 0; // a step would be refused: the unit waits for the next turn
    session->report();
    EXPECT_NE(control.get_preview()->title.find("2 turns"), std::string::npos) << control.get_preview()->title;
    control.go_to_selected(near_hex);
    EXPECT_EQ(control.get_orders().get_move_to(gun), near_hex);
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
}

TEST_F(Order_aim_test, an_armed_shot_has_the_marks_and_the_odds_of_shift)
{
    const Tile_coordinate empty{10, 11};
    state.known_terrain[0].learn(empty, state.map.get_terrain_tile(empty));
    session->report();
    control.arm_order(Order_mode::fire);
    EXPECT_EQ(control.get_fire_aim(), Fire_aim::enemies_in_sight); // Shift is not held
    const std::vector<Tile_coordinate>& hexes = control.get_fire_range()->other_hexes;
    EXPECT_EQ(std::count(hexes.begin(), hexes.end(), empty), 1);
    control.aim_at(empty);
    EXPECT_TRUE(control.get_preview()->is_possible);
    EXPECT_EQ(control.get_preview()->title, "One shot turns the plain into broken plain: 50%");
    control.aim_at(target);
    EXPECT_TRUE(control.get_preview()->is_possible);
    EXPECT_TRUE(control.get_preview()->title.starts_with("Fire at ")) << control.get_preview()->title;
    control.aim_at(home);
    EXPECT_FALSE(control.get_preview()->is_possible);
    EXPECT_EQ(control.get_preview()->title, c_str(Command_result::target_not_in_range));
    control.cancel_aim();
    EXPECT_TRUE(control.get_fire_range()->other_hexes.empty());
}

TEST_F(Order_aim_test, an_armed_demolition_marks_its_hexes_and_key_m_does_not)
{
    const Tile_coordinate site{15, 5};
    static_cast<void>(select_new_unit(engineers_type, site));
    control.begin_demolition_selected();
    EXPECT_TRUE(control.is_aiming_demolition());
    EXPECT_TRUE(control.get_demolition_hexes().empty());
    control.arm_order(Order_mode::demolish);
    EXPECT_FALSE(control.is_aiming_demolition());
    EXPECT_FALSE(control.get_demolition_hexes().empty());
    const std::size_t command_count = session->commands.size();
    control.aim_at(site);
    EXPECT_TRUE(control.get_preview()->is_possible);
    EXPECT_TRUE(control.get_preview()->title.starts_with("Demolish: ")) << control.get_preview()->title;
    EXPECT_EQ(session->commands.size(), command_count);
    control.demolish_with_selected(site);
    EXPECT_EQ(session->commands.size(), command_count + 1);
}

TEST_F(Order_aim_test, an_attack_waits_and_ends_when_the_enemy_is_gone)
{
    static_cast<void>(select_new_unit(heavy_panzer, state.map.neighbor(target, direction_south)));
    control.aim_attack(target);
    EXPECT_EQ(control.get_aim().mode, Order_mode::attack);
    ASSERT_NE(control.get_preview(), nullptr);
    EXPECT_TRUE(control.get_preview()->is_possible);
    EXPECT_NE(control.get_preview()->title.find("win"), std::string::npos) << control.get_preview()->title;
    EXPECT_TRUE(session->commands.empty());
    std::erase_if(state.units, [this](const Unit& unit) -> bool { return unit.location == target; });
    session->report();
    EXPECT_EQ(control.get_aim().mode, Order_mode::none);
}

} // namespace hextiles::test
