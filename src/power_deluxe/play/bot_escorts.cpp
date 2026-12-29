#include "bot.hpp"

#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <iterator>
#include <limits>

namespace power_deluxe {

namespace {

constexpr int escort_distance = 12; // the farthest that a warship is taken from to escort a ship

}

auto Bot::is_warship(const Unit_type& type) const -> bool
{
    return (type.battle_type == Battle_type::bit_sea) && (type.cargo_space == 0) && (type.city_size == 0) &&
        (*std::max_element(std::begin(type.attack), std::end(type.attack)) > 0);
}

// Once in a turn: the ships that carry units of a transport, and the air bases, each with a warship that stays next to it
void Bot::update_escorts()
{
    if (m_escort_serial == m_serial) {
        return;
    }
    m_escort_serial = m_serial;
    const Game_state& state = m_known.get_state();
    m_protected.clear();
    for (const Expedition& expedition : m_crossings.expeditions) {
        const Unit* const carrier = state.find_unit(expedition.carrier);
        if ((carrier != nullptr) && (m_tiles.get_unit_type(carrier->type).battle_type == Battle_type::bit_sea)) {
            m_protected.push_back(carrier->id);
        }
    }
    for (const Unit& unit : state.units) {
        if ((unit.player == m_player) && (unit.carrier == no_unit_id) && is_air_base(m_tiles.get_unit_type(unit.type))) {
            m_protected.push_back(unit.id);
        }
    }
    std::erase_if(
        m_escorts,
        [this, &state](const std::pair<const unit_id_t, unit_id_t>& entry) -> bool {
            return (std::find(m_protected.begin(), m_protected.end(), entry.first) == m_protected.end()) || (state.find_unit(entry.second) == nullptr);
        }
    );
    for (const unit_id_t protected_id : m_protected) {
        if (m_escorts.contains(protected_id)) {
            continue;
        }
        const Unit& ship          = *state.find_unit(protected_id);
        unit_id_t   best          = no_unit_id;
        int         best_distance = escort_distance + 1;
        for (const Unit& unit : state.units) {
            const bool is_taken = std::any_of(
                m_escorts.begin(), m_escorts.end(), [&unit](const std::pair<const unit_id_t, unit_id_t>& entry) -> bool { return entry.second == unit.id; }
            );
            const int distance = state.map.distance(unit.location, ship.location);
            if ((unit.player == m_player) && (unit.carrier == no_unit_id) && is_warship(m_tiles.get_unit_type(unit.type)) && !is_taken &&
                !is_assigned(unit.id) && (distance < best_distance)) {
                best          = unit.id;
                best_distance = distance;
            }
        }
        if (best != no_unit_id) {
            m_escorts[protected_id] = best;
        }
    }
}

// An escort stays next to its ship, and goes to the neighbor hex of it with the best way while it is farther
auto Bot::decide_escort(const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>
{
    out_is_decided = false;
    if (m_settings.escorts == Escort_policy::never) {
        return std::nullopt;
    }
    update_escorts();
    const std::map<unit_id_t, unit_id_t>::const_iterator entry = std::find_if(
        m_escorts.begin(), m_escorts.end(), [&unit](const std::pair<const unit_id_t, unit_id_t>& escort) -> bool { return escort.second == unit.id; }
    );
    if (entry == m_escorts.end()) {
        return std::nullopt;
    }
    const Game_state& state = m_known.get_state();
    const Unit* const ship  = state.find_unit(entry->first);
    if (ship == nullptr) {
        return std::nullopt;
    }
    out_is_decided = true;
    if (state.map.distance(unit.location, ship->location) <= 1) {
        return std::nullopt;
    }
    std::optional<Tile_coordinate> best;
    uint64_t                       best_weight = std::numeric_limits<uint64_t>::max();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate         position = state.map.neighbor(ship->location, direction);
        const std::optional<uint64_t> weight   = m_routes.get_weight(position);
        if (weight.has_value() && (weight.value() < best_weight)) {
            best        = position;
            best_weight = weight.value();
        }
    }
    if (!best.has_value()) {
        out_is_decided = false;
        return std::nullopt;
    }
    return step_along(unit, best.value());
}

} // namespace power_deluxe
