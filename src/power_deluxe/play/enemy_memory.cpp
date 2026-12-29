#include "enemy_memory.hpp"

#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

// Rule R5. A city repairs only while it produces nothing, so its damage is taken to stay.
// Rule R23: nothing is repaired in a city that an own ground or sea unit stands next to.
void Enemy_memory::repair(const Tiles& tiles, const Player_view& view)
{
    const Map& map = view.known_terrain.terrain;
    const auto is_besieged_by_own = [&tiles, &view, &map](const Tile_coordinate location) -> bool {
        return std::any_of(
            view.own_units.begin(),
            view.own_units.end(),
            [&tiles, &map, location](const Unit& unit) -> bool {
                const Unit_type& type = tiles.get_unit_type(unit.type);
                return (unit.carrier == no_unit_id) && !is_aircraft(type) && (type.city_size == 0) && is_neighbor(map, location, unit.location);
            }
        );
    };
    for (std::pair<const unit_id_t, Enemy_note>& entry : m_notes) {
        Enemy_note&      note = entry.second;
        const Unit_type& type = tiles.get_unit_type(note.type);
        if ((type.city_size == 0) && is_city_terrain(tiles, map, note.location) && !is_besieged_by_own(note.location)) {
            note.damage = std::max(0, note.damage - type.repair_per_turn);
        }
    }
}

void Enemy_memory::update(const Tiles& tiles, const Player_view& view)
{
    for (const Enemy_unit& enemy : view.enemy_units) {
        Enemy_note& note = m_notes[enemy.id];
        if (note.type != enemy.type) {
            note.damage = 0; // it has become a city
        }
        if (enemy.hit_points.has_value()) {
            note.damage = tiles.get_unit_type(enemy.type).hit_points - enemy.hit_points.value();
        }
        note.location = enemy.location;
        note.type     = enemy.type;
        note.player   = enemy.player;
        note.mode     = enemy.mode;
        note.turn     = view.turn;
    }
    std::erase_if(
        m_notes,
        [&view](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return view.players[static_cast<std::size_t>(entry.second.player)].eliminated ||
                (view.is_visible(entry.second.location) && (view.find_enemy_unit(entry.first) == nullptr));
        }
    );
}

void Enemy_memory::add_damage(const Player_view& view)
{
    for (const Known_event& event : view.events) {
        if (event.type != Event_type::unit_damaged) {
            continue;
        }
        const std::map<unit_id_t, Enemy_note>::iterator i = m_notes.find(event.unit);
        if (i != m_notes.end()) {
            i->second.damage = std::min(i->second.damage, -lowest_hit_points - event.amount) + event.amount; // a city can be hit without an end
        }
    }
}

auto Enemy_memory::get_notes() const -> const std::map<unit_id_t, Enemy_note>&
{
    return m_notes;
}

auto Enemy_memory::get_hit_points(const Tiles& tiles, const unit_id_t id, const unit_t type) const -> int
{
    const std::map<unit_id_t, Enemy_note>::const_iterator i      = m_notes.find(id);
    const int                                             damage = (i != m_notes.end()) ? i->second.damage : 0;
    const Unit_type& unit_type  = tiles.get_unit_type(type);
    const int        hit_points = unit_type.hit_points - damage;
    return (unit_type.city_size > 0) ? hit_points : std::max(1, hit_points); // a city fights on below 0 (rule R9)
}

auto Enemy_memory::has_lost_all(const Tiles& tiles, const unit_id_t id, const unit_t type) const -> bool
{
    const std::map<unit_id_t, Enemy_note>::const_iterator i = m_notes.find(id);
    return (i != m_notes.end()) && (i->second.damage >= tiles.get_unit_type(type).hit_points);
}

} // namespace power_deluxe
