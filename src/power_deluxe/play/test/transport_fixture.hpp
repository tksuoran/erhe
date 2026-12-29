#pragma once

#include "enemy_memory.hpp"
#include "game_fixture.hpp"
#include "game_rules.hpp"
#include "known_state.hpp"
#include "player_view.hpp"
#include "random.hpp"
#include "transport.hpp"
#include "transport_planner.hpp"

#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

namespace power_deluxe::test {

constexpr unit_t    parachute_type  = 3;
constexpr unit_t    panzer_type     = 7;
constexpr unit_t    at_fighter_type = 12;
constexpr unit_t    aircraft_type   = 14; // Air Transport
constexpr unit_t    helicopter_type = 15;
constexpr unit_t    cruiser_type    = 18;
constexpr unit_t    base_ship_type  = 19; // Carrier
constexpr unit_t    ship_type       = 21; // Transport
constexpr unit_t    artillery_type  = 25;
constexpr terrain_t calm_water      = 3;  // light and heavy sea, threat 15
constexpr terrain_t light_water     = 5;  // no heavy sea
constexpr terrain_t open_land       = 24; // threat 0, 10 move points

// What a transport did until it ended
class Transport_run
{
public:
    Transport_end            end          {Transport_end::none};
    Transport_obstacle       obstacle     {Transport_obstacle::none};
    std::string              text;
    int                      turns        {1};
    int                      landing_turn{0}; // of the last unload
    int                      first_turn   {0}; // in which the first unit was in the target
    int                      refused_count{0};
    std::vector<std::string> waits;            // the text of each turn that ended with one
    Transport_plan           first_plan;
    std::vector<unit_id_t>   left_behind;
};

// Plain 20 x 16 map with two islands in calm water: x 0 to 6 with a city of player 0 in {3, 8}, and x 11 to 15. All is known.
class Transport_fixture : public Game_fixture
{
protected:
    void SetUp() override;

    void make_islands(int width, int height, const std::function<bool(Tile_coordinate)>& is_land, terrain_t water = calm_water);
    void learn_all();
    auto add_city(int player, Tile_coordinate position) -> unit_id_t;

    // Five islands of all kinds of land in all kinds of water on 30 x 20, with own cities in the first two of the returned centers
    [[nodiscard]] auto make_random_islands(Random& random) -> std::vector<Tile_coordinate>;
    [[nodiscard]] auto add_random_carrier (Random& random, Tile_coordinate city) -> unit_id_t; // an aircraft in the city or a ship near it

    // As a bot does after each view of player 0
    void look();

    [[nodiscard]] auto plan_all(std::initializer_list<unit_id_t> units, Tile_coordinate goal, double max_risk = 0.5) -> Transport_plans;
    [[nodiscard]] auto plan    (std::initializer_list<unit_id_t> units, Tile_coordinate goal, Transport_way way, double max_risk = 0.5) -> Transport_plan;
    void               expect_obstacle(Transport_way way, unit_id_t unit, Tile_coordinate goal, Transport_obstacle obstacle);

    // Until the transport ends. The action is called before each own turn after the first one, with its number.
    void run(unit_id_t carrier, const std::vector<unit_id_t>& units, Tile_coordinate goal, Transport_run& out_run, const std::function<void(int)>& action = {}, double max_risk = 0.5);
    void end_turn();

    const Tile_coordinate          home_city{3, 8};
    const Tile_coordinate          target{13, 8};
    Known_state                    known;
    Enemy_memory                   memory;
    Player_view                    view;
    Transport_planner              planner{get_tiles()};
    std::vector<Transport_carrier> carriers;
    std::vector<Unit>              units;
    Transport_request              request;
};

} // namespace power_deluxe::test
