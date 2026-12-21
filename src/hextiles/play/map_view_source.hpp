#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace hextiles {

class Player_view;
class Report;
class Report_log;
class Tiles;
class Unit;
class View_step;

enum class Step_kind : unsigned int;

enum class Control_change : unsigned int {
    selection = 0,
    view,         // the selection can have changed too
    turn_started, // follows the view; the first unit that can act is selected
    unit_picked   // follows the selection, also of the unit that was selected before: the map goes to it, as for turn_started
};

// What the selected unit can do with a neighbor hex
enum class Neighbor_use : unsigned int {
    none = 0,
    move,
    unload,
    attack
};

class Neighbor_hex
{
public:
    Tile_coordinate position;
    Neighbor_use    use{Neighbor_use::none};
};

// What the selected unit can fire at now (rule R15)
class Fire_range
{
public:
    Tile_coordinate              center;
    int                          distance{0};
    std::vector<Tile_coordinate> targets;     // hexes with enemies in sight
    std::vector<Tile_coordinate> other_hexes; // rule R21: the others that it can fire at, while the player aims at any hex
};

// Where the selected unit can go and stay within its move points of this round, and the border of that area
class Move_area
{
public:
    std::vector<Tile_coordinate> hexes;        // the location of the unit first
    std::vector<Tile_coordinate> damage_hexes;    // those of hexes where entering can take hit points
    std::vector<Tile_coordinate> fuel_risk_hexes; // those of hexes where entering can leave no fuel for the way back
    std::vector<Area_edge>       edges;
};

// Which hexes the player means with a shot
enum class Fire_aim : unsigned int {
    enemies_in_sight = 0,
    any_hex // rule R21
};

// What the map, the selection and the reports show: the game of a player or a replay. Nothing here commands.
class Map_view_source
{
public:
    using Change_handler = std::function<void(Control_change change)>;
    using Step_handler   = std::function<void(const View_step& step, Step_kind kind)>;

    virtual ~Map_view_source() noexcept;

    void set_change_handler(Change_handler handler);
    void set_step_handler  (Step_handler handler); // for each command that the view passes, before the change of the view

    virtual void select_hex (Tile_coordinate position) = 0; // again: the next unit in the hex
    virtual void select_unit(unit_id_t unit) = 0;
    void pick_unit(unit_id_t unit); // select_unit() for a unit that the player has not pointed at
    virtual void go_to_report(const Report& report); // a replay moves to the report; the game of a player does nothing

    [[nodiscard]] virtual auto get_view         () const -> const Player_view* = 0; // nullptr when there is no game
    [[nodiscard]] virtual auto get_tiles        () const -> const std::shared_ptr<const Tiles>& = 0; // of the game of the view; nullptr when there is none
    [[nodiscard]] virtual auto get_selected_hex () const -> std::optional<Tile_coordinate> = 0;
    [[nodiscard]] virtual auto get_selected_unit() const -> const Unit* = 0;
    [[nodiscard]] virtual auto get_neighbors    () const -> std::span<const Neighbor_hex> = 0;    // of the selected unit
    [[nodiscard]] virtual auto get_move_to_path () const -> std::span<const Tile_coordinate> = 0; // of the selected unit
    [[nodiscard]] virtual auto get_fire_range   () const -> const Fire_range* = 0;                // of the selected unit; nullptr when it can not fire
    [[nodiscard]] virtual auto get_move_area    () const -> const Move_area* = 0;                 // of the selected unit; nullptr when it can go nowhere
    [[nodiscard]] virtual auto get_reports      () const -> const Report_log& = 0;

protected:
    void notify     (Control_change change) const;
    void notify_step(const View_step& step, Step_kind kind) const;
    [[nodiscard]] auto has_step_handler() const -> bool;

private:
    Change_handler m_change_handler;
    Step_handler   m_step_handler;
};

// Of the uncarried units in Player_view::own_units that stand in the hex: the one after the selected unit, the city first; no_unit_id when none
[[nodiscard]] auto find_next_unit(const Tiles& tiles, const Player_view& view, Tile_coordinate position, unit_id_t selected_unit) -> unit_id_t;

// A city that the view shows, of anyone
[[nodiscard]] auto has_city_unit(const Tiles& tiles, const Player_view& view, Tile_coordinate position) -> bool;

} // namespace hextiles
