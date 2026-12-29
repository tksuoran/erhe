#pragma once

#include <imgui/imgui.h>

namespace power_deluxe {

// The groups of the orders of a player: the keys of the Help window and the buttons of the touch interface have their colors
enum class Key_group : unsigned int {
    move = 0,
    choose,
    orders,
    engineers,
    map,
    help,
    mouse
};

class Group_style
{
public:
    const char* name;
    ImU32       color;
    ImU32       fill; // 15 % of the color over quiet_fill
};

[[nodiscard]] auto get_style(Key_group group) -> const Group_style&;

} // namespace power_deluxe
