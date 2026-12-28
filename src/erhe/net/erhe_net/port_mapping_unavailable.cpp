#include "erhe_net/port_mapping.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/request_limit.hpp" // the destructor of the member needs the class

namespace erhe::net {

Port_mapping::Port_mapping(const erhe::time::Clock& clock)
    : m_clock{clock}
{
}

Port_mapping::~Port_mapping() noexcept = default;

void Port_mapping::start(const Port_mapping_settings&)
{
    log_net->info("Port mapping: {}", c_str(Port_mapping_failure::not_available));
    const std::lock_guard<std::mutex> lock{m_mutex};
    change_status(Port_mapping_status{.state = Port_mapping_state::failed, .failure = Port_mapping_failure::not_available});
}

void Port_mapping::stop()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    change_status(Port_mapping_status{});
}

} // namespace erhe::net
