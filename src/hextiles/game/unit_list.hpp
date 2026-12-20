#pragma once

#include "types.hpp"

#include <functional>
#include <vector>

struct ImGuiTableSortSpecs;

namespace hextiles {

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

} // namespace hextiles
