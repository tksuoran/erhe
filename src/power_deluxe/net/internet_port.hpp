#pragma once

#include "erhe_net/port_mapping.hpp"

#include <chrono>
#include <optional>

namespace power_deluxe {

class Host_session;
class Program_clock;

enum class Run_kind : unsigned int {
    by_a_person = 0,
    automated // a script, or without a window: it never asks the router of the network
};

// Also by the value of ERHE_AUTOMATED_TEST: anything but "0"
[[nodiscard]] auto is_automated_run(Run_kind run_kind, const char* automated_test) -> bool;
[[nodiscard]] auto is_automated_run(Run_kind run_kind) -> bool; // of this process

// Which router is asked
class Router_settings
{
public:
    erhe::net::Router_access              access{erhe::net::Router_access::test_router_only};
    std::optional<erhe::net::Test_router> test_router;
    std::chrono::seconds                  lease{3600};

    auto operator==(const Router_settings& other) const -> bool = default;
};

// The texts are those of the environment variables ERHE_AUTOMATED_TEST and ERHE_TEST_ROUTER, nullptr when there is none.
// The second one is "<SSDP port>,<NAT-PMP port>[,<lease in seconds>]" at 127.0.0.1; with any text in it no other router is asked.
[[nodiscard]] auto make_router_settings(Run_kind run_kind, const char* automated_test, const char* test_router) -> Router_settings;
[[nodiscard]] auto make_router_settings(Run_kind run_kind) -> Router_settings; // of this process

// What the failure means for the person who hosts, and what to do about it
[[nodiscard]] auto get_failure_text(erhe::net::Port_mapping_failure failure) -> const char*;

// The port of the own lobby and game in the router, for players elsewhere (doc/power_deluxe.md "Open to the Internet")
class Internet_port
{
public:
    Internet_port(const Router_settings& settings, const Program_clock& clock);

    // Asks the router to open the port at which the host listens. Does nothing and returns false unless the host has an
    // open lobby or game and a key, and the port is one: a game without a key is never opened.
    auto open (const Host_session& host, int port) -> bool;
    void close(); // returns at once

    [[nodiscard]] auto get_status() const -> erhe::net::Port_mapping_status;

private:
    Router_settings         m_settings;
    erhe::net::Port_mapping m_mapping;
};

} // namespace power_deluxe
