#include "transport_fixture.hpp"

#include "rule_helpers.hpp"

#include <algorithm>

namespace hextiles::test {

void Transport_fixture::SetUp()
{
    Game_fixture::SetUp();
    make_islands(20, 16, [](const Tile_coordinate position) -> bool { return (position.x <= 6) || ((position.x >= 11) && (position.x <= 15)); });
    static_cast<void>(add_city(0, home_city));
}

void Transport_fixture::make_islands(const int width, const int height, const std::function<bool(Tile_coordinate)>& is_land, const terrain_t water)
{
    state.map = make_map(width, height, water);
    state.units.clear();
    state.known_terrain.clear();
    state.turn                  = state.parameters.protection_turn_count + 1; // one round for each turn
    state.round                 = 1;
    state.current_player        = 0;
    state.players[0].technology = 70;
    state.map.for_each_tile(
        [this, &is_land](const Tile_coordinate position) -> void {
            if (is_land(position)) {
                set_terrain(position, open_land);
            }
        }
    );
    memory = Enemy_memory{};
    // Keeps player 1 in the game, out of the way of everybody
    static_cast<void>(add(1, get_tiles().get_city_unit_type(4), Tile_coordinate{static_cast<coordinate_t>(width - 1), 0}));
    learn_all();
}

void Transport_fixture::learn_all()
{
    state.known_terrain.resize(state.players.size());
    state.known_terrain[0].reset(state.map.width(), state.map.height());
    state.map.for_each_tile(
        [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
    );
}

auto Transport_fixture::add_city(const int player, const Tile_coordinate position) -> unit_id_t
{
    set_terrain(position, find_city_terrain(4));
    const unit_id_t city = add(player, get_tiles().get_city_unit_type(4), position);
    learn_all();
    return city;
}

auto Transport_fixture::make_random_islands(Random& random) -> std::vector<Tile_coordinate>
{
    std::vector<Tile_coordinate> centers;
    for (int i = 0; i < 5; ++i) {
        centers.push_back(Tile_coordinate{static_cast<coordinate_t>(random.uniform(29)), static_cast<coordinate_t>(random.uniform(20))}); // player 1 has a city in {29, 0}
    }
    const int radius = 2 + random.uniform(3);
    const Map layout = make_map(30, 20, calm_water);
    make_islands(
        30, 20,
        [&centers, &layout, radius](const Tile_coordinate position) -> bool {
            return std::any_of(centers.begin(), centers.end(), [&layout, radius, position](const Tile_coordinate center) -> bool { return layout.distance(center, position) <= radius; });
        }
    );
    state.map.for_each_tile(
        [this, &random](const Tile_coordinate position) -> void {
            constexpr terrain_t lands [] = {24, 24, 41, 31, 45, 20, 8, 28}; // plain, forest, plain, mountain, road, swamp, peak
            constexpr terrain_t waters[] = {3, 3, 3, 4, 5, 2, 6, 1};        // coast is the one before the last
            const bool          is_land  = get_terrain_type_at(get_tiles(), state.map, position).threat == 0;
            set_terrain(position, is_land ? lands[random.uniform(8)] : waters[random.uniform(8)]);
        }
    );
    set_terrain({29, 0}, 47); // nobody on land goes by the city of player 1, which the player has not seen
    static_cast<void>(add_city(0, centers[0]));
    if (centers[1] != centers[0]) {
        static_cast<void>(add_city(0, centers[1]));
    }
    return centers;
}

auto Transport_fixture::add_random_carrier(Random& random, const Tile_coordinate city) -> unit_id_t
{
    if (random.uniform(2) == 0) {
        return add(0, aircraft_type, city);
    }
    Tile_coordinate place = city;
    state.map.hex_circle(
        city, 1, 8,
        [this, &place, city](const Tile_coordinate position) -> void {
            const bool can_enter = (get_terrain_type_at(get_tiles(), state.map, position).move_type_allow_mask & get_tiles().get_unit_type(ship_type).move_type_bits) != 0u;
            place = ((place == city) && can_enter) ? position : place;
        }
    );
    return add(0, ship_type, place);
}

void Transport_fixture::look()
{
    make_player_view(get_tiles(), state, 0, events, view);
    known .update(get_tiles(), view);
    memory.update(get_tiles(), view);
    planner.update(known.get_state(), 0, memory);
}

auto Transport_fixture::plan_all(const std::initializer_list<unit_id_t> ids, const Tile_coordinate goal, const double max_risk) -> Transport_plans
{
    look();
    units.clear();
    for (const unit_id_t id : ids) {
        units.push_back(*state.find_unit(id));
    }
    planner.find_carriers(units, carriers);
    request = Transport_request{.units = units, .target = goal, .carriers = carriers, .max_risk = max_risk};
    return planner.plan_all(request);
}

auto Transport_fixture::plan(const std::initializer_list<unit_id_t> ids, const Tile_coordinate goal, const Transport_way way, const double max_risk) -> Transport_plan
{
    return plan_all(ids, goal, max_risk)[static_cast<std::size_t>(way)];
}

void Transport_fixture::expect_obstacle(const Transport_way way, const unit_id_t unit, const Tile_coordinate goal, const Transport_obstacle obstacle)
{
    EXPECT_STREQ(c_str(plan({unit}, goal, way).obstacle), c_str(obstacle)) << c_str(way);
}

void Transport_fixture::end_turn()
{
    for (int player = 0; player < state.get_player_count(); ++player) {
        ASSERT_EQ(execute(get_tiles(), state, player, End_round_command{}, events), Command_result::ok);
    }
}

void Transport_fixture::run(
    const unit_id_t                 carrier,
    const std::vector<unit_id_t>&   ids,
    const Tile_coordinate           goal,
    Transport_run&                  out_run,
    const std::function<void(int)>& action,
    const double                    max_risk
)
{
    constexpr int command_limit = 5000;
    out_run = Transport_run{};
    Transport transport{get_tiles(), carrier, ids, goal, max_risk};
    for (int count = 0; count < command_limit; ++count) {
        look();
        const Transport_step step = transport.next(planner);
        if ((count == 0) && (step.end == Transport_end::none)) {
            out_run.first_plan = transport.get_plan();
        }
        ASSERT_EQ((step.command.has_value() ? 1 : 0) + ((step.wait != Transport_wait::none) ? 1 : 0) + ((step.end != Transport_end::none) ? 1 : 0), 1);
        if (step.end != Transport_end::none) {
            out_run.end         = step.end;
            out_run.obstacle    = transport.get_obstacle();
            out_run.text        = transport.get_text();
            out_run.left_behind = transport.get_left_behind();
            out_run.first_round = (out_run.first_round == 0) ? out_run.rounds : out_run.first_round;
            return;
        }
        if (step.command.has_value()) {
            const Command_result result = execute(get_tiles(), state, 0, step.command.value(), events);
            if (result != Command_result::ok) {
                ++out_run.refused_count;
                ADD_FAILURE() << c_str(result) << " in round " << out_run.rounds << ", command " << step.command.value().index();
                transport.on_refused(planner);
            } else if (std::holds_alternative<Unload_command>(step.command.value())) {
                out_run.landing_round = out_run.rounds;
            }
            continue;
        }
        const auto is_there = [this, goal](const unit_id_t id) -> bool { return (state.find_unit(id) != nullptr) && (state.find_unit(id)->location == goal); };
        if ((out_run.first_round == 0) && std::any_of(ids.begin(), ids.end(), is_there)) {
            out_run.first_round = out_run.rounds;
        }
        out_run.waits.push_back(transport.get_text());
        ASSERT_NO_FATAL_FAILURE(end_turn());
        ++out_run.rounds;
        if (action) {
            action(out_run.rounds);
        }
    }
    FAIL() << "the transport does not end";
}

} // namespace hextiles::test
