#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <optional>
#include <string>

namespace power_deluxe {

class Attack_odds;
class Demolition_preview;
class Game_state;
class Route;
class Terrain_odds;
class Tiles;
class Unit;

// An order of the selected unit that waits for something: for its target on the map, or, of an attack, for the second tap
enum class Order_mode : unsigned int {
    none = 0,
    attack, // of a neighbor hex; never without its target
    go_to,
    fire,
    demolish,
    unload,
    load      // waits for one of the units that the carrier can take, not for a hex
};

[[nodiscard]] auto c_str(Order_mode mode) -> const char*;

enum class Aim_confirmation : unsigned int {
    none = 0,  // the first hex gets the order: key M of the desktop
    second_tap // the first hex is shown with what the order would do
};

class Order_aim
{
public:
    Order_mode                     mode        {Order_mode::none};
    Aim_confirmation               confirmation{Aim_confirmation::none};
    unit_id_t                      unit        {no_unit_id};
    std::optional<Tile_coordinate> target; // only with second_tap
};

// What the order would do at the target of the aim. Made when the target or the view changes, so that showing it allocates nothing.
class Order_preview
{
public:
    bool        is_possible{false};
    std::string title;  // of a refused target: why
    std::string detail; // can be empty
};

// What a tap on a direction button does
enum class Direction_use : unsigned int {
    blocked = 0, // nothing; the reason tells why
    move,
    load,        // into a carrier, whose terrain the unit could not enter
    unload,
    attack
};

[[nodiscard]] auto c_str(Direction_use use) -> const char*;

enum class Step_risk : unsigned int {
    none = 0,
    terrain_damage,
    fuel // the way back to fuel is lost
};

[[nodiscard]] auto c_str(Step_risk risk) -> const char*;

class Direction_state
{
public:
    Tile_coordinate position;
    Direction_use   use    {Direction_use::blocked};
    const char*     reason {""}; // of blocked
    Step_risk       risk   {Step_risk::none};
    unit_id_t       carrier{no_unit_id}; // of load
    double          win    {0.0}; // of attack: the chances that the enemy and that the own side is destroyed
    double          lose   {0.0};
};

// The texts of the previews; each clears and fills out_preview
void describe_attack    (const Tiles& tiles, const Attack_odds& odds, Order_preview& out_preview);
void describe_shot      (const Tiles& tiles, const Attack_odds& odds, Order_preview& out_preview);
void describe_shot      (const Terrain_odds& odds, Order_preview& out_preview); // at a hex without an enemy in sight
void describe_demolition(const Demolition_preview& demolition, Order_preview& out_preview);
void describe_way       (const Tiles& tiles, const Game_state& state, const Unit& unit, const Route& route, Tile_coordinate target, const std::string& place_name, Order_preview& out_preview);
void describe_unloading (const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate target, Order_preview& out_preview);
void describe_refusal   (const char* reason, Order_preview& out_preview);

} // namespace power_deluxe
