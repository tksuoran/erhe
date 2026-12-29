#include "listen_address.hpp"

#include <cstdlib>

namespace power_deluxe {

auto make_listen_address(const char* const listen_address) -> std::string
{
    return (listen_address != nullptr) ? std::string{listen_address} : std::string{c_all_ipv4_interfaces};
}

auto make_listen_address() -> std::string
{
    return make_listen_address(std::getenv("ERHE_POWER_DELUXE_LISTEN_ADDRESS"));
}

auto is_all_interfaces(const std::string& listen_address) -> bool
{
    return listen_address == c_all_ipv4_interfaces;
}

auto get_own_host_address(const std::string& listen_address) -> std::string
{
    return is_all_interfaces(listen_address) ? std::string{"127.0.0.1"} : listen_address;
}

} // namespace power_deluxe
