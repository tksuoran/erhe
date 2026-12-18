#include "game_event.hpp"

namespace hextiles {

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
        default:                             return "?";
    }
}

auto is_known_to(const Game_event& event, const int player) -> bool
{
    return
        (player == event.player) ||
        (player == event.other_player) ||
        ((event.seen_by & (1u << static_cast<uint32_t>(player))) != 0u);
}

} // namespace hextiles
