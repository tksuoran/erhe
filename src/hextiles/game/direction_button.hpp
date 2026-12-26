#pragma once

#include "order_aim.hpp"
#include "touch_ui.hpp"
#include "types.hpp"

namespace hextiles {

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
};

// Without an icon font an attack has no swords
void draw_direction_button(const Touch_place& place, direction_t direction, const Direction_drawing& drawing, ImFont* icon_font);

} // namespace hextiles
