#include "game_event.hpp"

namespace power_deluxe {

auto is_battle(const Event_type type) -> bool
{
    return (type == Event_type::attack) || (type == Event_type::ranged_attack);
}

auto c_str(const Event_cause cause) -> const char*
{
    switch (cause) {
        case Event_cause::none:              return "none";
        case Event_cause::combat:            return "in combat";
        case Event_cause::terrain:           return "by the terrain";
        case Event_cause::out_of_fuel:       return "without fuel";
        case Event_cause::carrier_destroyed: return "with its carrier";
        case Event_cause::city_undefended:   return "without defenders";
        case Event_cause::resigned:          return "by resignation";
        case Event_cause::ranged_attack:     return "by a ranged attack";
        case Event_cause::disbanded:         return "by its owner";
        case Event_cause::new_order:           return "for another order";
        case Event_cause::no_bridge_end:       return "without a bridge end";
        case Event_cause::unit_could_not_stay: return "for a unit in the hex";
        case Event_cause::turn_limit:          return "by the turn limit";
        default:                             return "?";
    }
}

auto is_known_to(const Game_event& event, const int player) -> bool
{
    const bool is_shot_at_terrain = event.type == Event_type::terrain_damaged; // whoever fired learns only what it sees
    return
        ((player == event.player) && !is_shot_at_terrain) ||
        (player == event.other_player) ||
        ((event.seen_by & (1u << static_cast<uint32_t>(player))) != 0u);
}

} // namespace power_deluxe
