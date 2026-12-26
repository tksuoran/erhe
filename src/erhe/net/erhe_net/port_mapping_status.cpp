#include "erhe_net/port_mapping.hpp"

#include <utility>

namespace erhe::net {

auto c_str(const Port_mapping_state state) -> const char*
{
    switch (state) {
        case Port_mapping_state::closed:  return "closed";
        case Port_mapping_state::asking:  return "asking";
        case Port_mapping_state::open:    return "open";
        case Port_mapping_state::failed:  return "failed";
        case Port_mapping_state::lost:    return "lost";
        case Port_mapping_state::closing: return "closing";
    }
    return "?";
}

auto c_str(const Port_mapping_failure failure) -> const char*
{
    switch (failure) {
        case Port_mapping_failure::none:              return "ok";
        case Port_mapping_failure::no_test_router:    return "no test router";
        case Port_mapping_failure::no_router:         return "no router";
        case Port_mapping_failure::no_answer:         return "no answer";
        case Port_mapping_failure::bad_answer:        return "bad answer";
        case Port_mapping_failure::refused:           return "refused";
        case Port_mapping_failure::port_taken:        return "port taken";
        case Port_mapping_failure::permanent_only:    return "permanent only";
        case Port_mapping_failure::no_public_address: return "no public address";
        case Port_mapping_failure::not_available:     return "not available";
    }
    return "?";
}

auto Port_mapping::get_status() const -> Port_mapping_status
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_status;
}

auto Port_mapping::wait_for_change(const Port_mapping_status& known, const std::chrono::milliseconds time) const -> Port_mapping_status
{
    std::unique_lock<std::mutex> lock{m_mutex};
    static_cast<void>(m_changed.wait_for(lock, time, [this, &known]() -> bool { return !(m_status == known); }));
    return m_status;
}

void Port_mapping::change_status(Port_mapping_status status)
{
    m_status = std::move(status);
    m_changed.notify_all();
}

} // namespace erhe::net
