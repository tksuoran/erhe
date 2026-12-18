#include "erhe_net/connection.hpp"

namespace erhe::net {

auto c_str(const Connection_state state) -> const char*
{
    switch (state) {
        case Connection_state::closed:     return "closed";
        case Connection_state::listening:  return "listening";
        case Connection_state::connecting: return "connecting";
        case Connection_state::connected:  return "connected";
        case Connection_state::closing:    return "closing";
        default:                           return "?";
    }
}

auto c_str(const Send_result result) -> const char*
{
    switch (result) {
        case Send_result::queued:          return "queued";
        case Send_result::queue_full:      return "queue full";
        case Send_result::too_large:       return "too large";
        case Send_result::not_connected:   return "not connected";
        case Send_result::connection_lost: return "connection lost";
        default:                           return "?";
    }
}

auto c_str(const Disconnect_reason reason) -> const char*
{
    switch (reason) {
        case Disconnect_reason::local_request:   return "local request";
        case Disconnect_reason::peer_closed:     return "peer closed";
        case Disconnect_reason::connect_failed:  return "connect failed";
        case Disconnect_reason::connection_lost: return "connection lost";
        case Disconnect_reason::protocol_error:  return "protocol error";
        default:                                 return "?";
    }
}

} // namespace erhe::net
