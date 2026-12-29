#pragma once

#include <string>

namespace power_deluxe {

constexpr const char* c_all_ipv4_interfaces = "0.0.0.0";

// The address at which the lobby of the program listens. The text is that of the environment variable
// ERHE_POWER_DELUXE_LISTEN_ADDRESS, nullptr when there is none; it is taken as it is, so one that cannot be used fails the listen.
[[nodiscard]] auto make_listen_address(const char* listen_address) -> std::string;
[[nodiscard]] auto make_listen_address() -> std::string; // of this process

[[nodiscard]] auto is_all_interfaces(const std::string& listen_address) -> bool;

// Where a client in the process of the host connects to
[[nodiscard]] auto get_own_host_address(const std::string& listen_address) -> std::string;

} // namespace power_deluxe
