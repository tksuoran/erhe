#include "map_view_source.hpp"

#include "player_view.hpp"
#include "tiles.hpp"
#include "view_step.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

Map_view_source::~Map_view_source() noexcept = default;

void Map_view_source::set_change_handler(Change_handler handler)
{
    m_change_handler = std::move(handler);
}

void Map_view_source::set_step_handler(Step_handler handler)
{
    m_step_handler = std::move(handler);
}

void Map_view_source::notify_step(const View_step& step, const Step_kind kind) const
{
    if (m_step_handler) {
        m_step_handler(step, kind);
    }
}

auto Map_view_source::has_step_handler() const -> bool
{
    return static_cast<bool>(m_step_handler);
}

void Map_view_source::go_to_report(const Report&)
{
}

void Map_view_source::pick_unit(const unit_id_t unit)
{
    select_unit(unit);
    notify(Control_change::unit_picked);
}

void Map_view_source::notify(const Control_change change) const
{
    if (m_change_handler) {
        m_change_handler(change);
    }
}

auto find_next_unit(const Tiles& tiles, const Player_view& view, const Tile_coordinate position, const unit_id_t selected_unit) -> unit_id_t
{
    // The city comes first, then the other units in the order of their ids
    unit_id_t first             = no_unit_id;
    unit_id_t next              = no_unit_id;
    bool      has_seen_selected = false;
    const auto visit = [position, selected_unit, &first, &next, &has_seen_selected](const Unit& unit) -> void {
        if ((unit.location != position) || (unit.carrier != no_unit_id)) {
            return;
        }
        if (first == no_unit_id) {
            first = unit.id;
        }
        if (has_seen_selected && (next == no_unit_id)) {
            next = unit.id;
        }
        if (unit.id == selected_unit) {
            has_seen_selected = true;
        }
    };
    for (const Unit& unit : view.own_units) {
        if (is_city(tiles, unit)) {
            visit(unit);
        }
    }
    for (const Unit& unit : view.own_units) {
        if (!is_city(tiles, unit)) {
            visit(unit);
        }
    }
    return (next != no_unit_id) ? next : first;
}

auto Move_area::find_fuel_risk(const Tile_coordinate position) const -> const Fuel_risk*
{
    const std::vector<Fuel_risk>::const_iterator i = std::find_if(
        fuel_risks.begin(), fuel_risks.end(),
        [position](const Fuel_risk& risk) -> bool { return risk.position == position; }
    );
    return (i != fuel_risks.end()) ? &*i : nullptr;
}

auto has_city_unit(const Tiles& tiles, const Player_view& view, const Tile_coordinate position) -> bool
{
    const auto is_city_here = [&tiles, position](const auto& unit) -> bool {
        return (unit.location == position) && (tiles.get_unit_type(unit.type).city_size > 0);
    };
    return
        std::any_of(view.own_units  .begin(), view.own_units  .end(), is_city_here) ||
        std::any_of(view.enemy_units.begin(), view.enemy_units.end(), is_city_here);
}

} // namespace power_deluxe
