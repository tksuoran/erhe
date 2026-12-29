#pragma once

#include "game/map_presenter.hpp"
#include "order_aim.hpp"
#include "touch_ui.hpp"
#include "types.hpp"

#include <optional>

namespace power_deluxe {

class Tile_renderer;

// The look of a direction button of the touch interface: the panel and the How to Play page draw the same

inline constexpr Button_colors attack_colors{{0.710f, 0.169f, 0.149f, 1.0f}, {0.965f, 0.561f, 0.529f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}};

enum class Direction_emphasis : unsigned int {
    none = 0,
    held,   // a finger is on it
    waiting // an attack that waits for its second tap
};

class Direction_drawing
{
public:
    Direction_use      use     {Direction_use::blocked};
    Step_risk          risk    {Step_risk::none};
    double             win     {0.0}; // of an attack
    Direction_emphasis emphasis{Direction_emphasis::none};
    std::optional<terrain_tile_t> terrain_tile; // of the hex; empty when it is not known
    std::optional<Hex_units>      units;        // as the map shows them
    bool                          has_enemy{false};
};

enum class Direction_look : unsigned int {
    grey = 0,   // not possible
    yellow,     // a step
    orange_red, // a step to terrain that can take hit points
    purple,     // a step after which the fuel does not bring the unit back
    red,        // an attack
    dark_red    // an enemy that can not be attacked now
};

[[nodiscard]] auto get_look(const Direction_drawing& drawing) -> Direction_look;
[[nodiscard]] auto c_str   (Direction_look look) -> const char*;

// The arrow is at the side of the middle of the honeycomb and points at the units and the terrain. Without an icon font an attack has no swords.
void draw_direction_button(Tile_renderer& tile_renderer, const Touch_place& place, direction_t direction, const Direction_drawing& drawing, ImFont* icon_font);

} // namespace power_deluxe
