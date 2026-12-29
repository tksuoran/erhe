#pragma once

#include "types.hpp"

#include <imgui/imgui.h>

#include <functional>
#include <span>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Page_window;
class Player_view;
class Unit;

// The order of the units in a table that the user sorts by a click on a header
class Unit_list
{
public:
    using Filter  = std::function<bool(const Unit& unit)>;
    using Compare = std::function<int (const Unit& a, const Unit& b, int column)>; // less than 0 when a comes first

    Unit_list(Filter filter, Compare compare);

    void on_change(); // the view has changed

    // Between BeginTable() and EndTable(), after the columns are set up
    void update(const Player_view& view);

    [[nodiscard]] auto get_ids() const -> const std::vector<unit_id_t>&;

private:
    Filter                 m_filter;
    Compare                m_compare;
    std::vector<unit_id_t> m_ids;
    bool                   m_is_old{true};
};

// The lists of the touch interface (doc/power_deluxe.md "Pages")

class Touch_column
{
public:
    int         id;     // of the sort specs
    const char* name;
    const char* widest; // the widest text of the column that is expected
};

// Begins a sortable table with the columns that fit, from the first, without scrolling sideways, and its header, which begins with the Back button of the page.
// Returns how many these are, 0 when nothing is to be drawn; call end_touch_list() only when it is not 0.
[[nodiscard]] auto begin_touch_list(Page_window& page, const char* name, std::span<const Touch_column> columns, float first_column_width) -> int;
void end_touch_list();

// A row in the first column, which is one item as wide as the table. The text of the column is drawn after it.
[[nodiscard]] auto touch_list_row(std::string_view label, bool is_selected) -> bool;

// Goes to the next column and places the cursor so that an item of this height is in the middle of the row
void touch_list_cell(float item_height);
void touch_list_text(const ImVec4& color, const char* format, ...) IM_FMTARGS(2); // one such cell

[[nodiscard]] auto get_touch_row_height() -> float;

} // namespace power_deluxe
