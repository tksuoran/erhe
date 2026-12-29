#include "key_group.hpp"

#include <array>
#include <cstddef>

namespace power_deluxe {

namespace {

constexpr ImU32 neutral_fill = IM_COL32(58, 58, 58, 255);

// By Key_group. The colors stay apart for red-green blindness; each group also has a mark of its own.
constexpr std::array<Group_style, 7> c_groups{{
    {"Move the unit",   IM_COL32(255, 220,  79, 255), IM_COL32(76, 70, 49, 255)},
    {"Choose the unit", IM_COL32(105, 225, 173, 255), IM_COL32(53, 71, 63, 255)},
    {"Unit orders",     IM_COL32( 88, 175, 254, 255), IM_COL32(51, 64, 76, 255)},
    {"Engineers",       IM_COL32(255, 146,  94, 255), IM_COL32(76, 59, 52, 255)},
    {"Map",             IM_COL32(247, 193, 239, 255), IM_COL32(74, 66, 73, 255)},
    {"Help",            IM_COL32(230, 230, 230, 255), neutral_fill},
    {"Mouse",           IM_COL32(230, 230, 230, 255), neutral_fill}
}};

}

auto get_style(const Key_group group) -> const Group_style&
{
    return c_groups[static_cast<std::size_t>(group)];
}

} // namespace power_deluxe
