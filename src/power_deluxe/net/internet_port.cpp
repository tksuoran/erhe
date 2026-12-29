#include "internet_port.hpp"

#include "host_session.hpp"
#include "program_clock.hpp"
#include "session_log.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <string_view>
#include <system_error>

namespace power_deluxe {

namespace {

constexpr int c_max_number = 65535; // of the ports, and enough for the lease

void read_test_router(std::string_view text, Router_settings& settings)
{
    std::array<int, 3> numbers{0, 0, static_cast<int>(settings.lease.count())};
    std::size_t        count = 0;
    while (!text.empty()) {
        const std::string_view       word   = text.substr(0, text.find(','));
        const bool                   is_end = word.size() == text.size();
        int                          number = 0;
        const std::from_chars_result result = std::from_chars(word.data(), word.data() + word.size(), number);
        const bool is_number = (result.ec == std::errc{}) && (result.ptr == (word.data() + word.size())) && (number >= 1) && (number <= c_max_number);
        if (!is_number || (count == numbers.size())) {
            return;
        }
        numbers[count] = number;
        ++count;
        text = is_end ? std::string_view{} : text.substr(word.size() + 1);
    }
    if (count < 2) {
        return;
    }
    settings.test_router = erhe::net::Test_router{.ssdp_port = numbers[0], .nat_pmp_port = numbers[1]};
    settings.lease       = std::chrono::seconds{numbers[2]};
}

}

auto is_automated_run(const Run_kind run_kind, const char* const automated_test) -> bool
{
    return (run_kind == Run_kind::automated) || ((automated_test != nullptr) && (std::string_view{automated_test} != "0"));
}

auto is_automated_run(const Run_kind run_kind) -> bool
{
    return is_automated_run(run_kind, std::getenv("ERHE_AUTOMATED_TEST"));
}

auto make_router_settings(const Run_kind run_kind, const char* const automated_test, const char* const test_router) -> Router_settings
{
    Router_settings settings;
    if (test_router != nullptr) {
        read_test_router(test_router, settings); // when it can not be read, no router is asked
        return settings;
    }
    settings.access = is_automated_run(run_kind, automated_test) ? erhe::net::Router_access::test_router_only : erhe::net::Router_access::router_of_network;
    return settings;
}

auto make_router_settings(const Run_kind run_kind) -> Router_settings
{
    return make_router_settings(run_kind, std::getenv("ERHE_AUTOMATED_TEST"), std::getenv("ERHE_TEST_ROUTER"));
}

auto get_failure_text(const erhe::net::Port_mapping_failure failure) -> const char*
{
    using erhe::net::Port_mapping_failure;
    switch (failure) {
        case Port_mapping_failure::none:              return "";
        case Port_mapping_failure::no_test_router:    return "This is an automated run, which asks no router.";
        case Port_mapping_failure::no_router:         return "This computer has no router. Connect it to the network first.";
        case Port_mapping_failure::no_answer:         return "The router does not answer. Turn on UPnP or NAT-PMP in its settings, or forward the port by hand there.";
        case Port_mapping_failure::bad_answer:        return "The answer of the router cannot be used. Forward the port by hand in its settings.";
        case Port_mapping_failure::refused:           return "The router refuses. Allow UPnP or NAT-PMP for this computer in its settings, or forward the port by hand there.";
        case Port_mapping_failure::port_taken:        return "Other computers have this port and the next ones in the router. Close the lobby and choose another port.";
        case Port_mapping_failure::permanent_only:    return "The router opens ports for good only. Forward the port by hand in its settings, and end that after the game.";
        case Port_mapping_failure::no_public_address: return "The router has no public address: it is behind another one, or the provider shares one. Ask the provider, or let a player elsewhere host.";
        case Port_mapping_failure::not_available:     return "Power Deluxe cannot ask the router on this device. Forward the port by hand in the settings of the router.";
    }
    return "";
}

Internet_port::Internet_port(const Router_settings& settings, const Program_clock& clock)
    : m_settings{settings}
    , m_mapping {clock.get_limit_clock()}
{
}

auto Internet_port::open(const Host_session& host, const int port) -> bool
{
    const bool is_listening = host.get_session_state() != Session_state::closed;
    if (!is_listening || !host.get_key().has_value()) {
        log_session->error("The port is not opened to the Internet: the game has no key");
        return false;
    }
    if ((port < 1) || (port > c_max_number)) { // Host Game takes any number
        log_session->error("The port is not opened to the Internet: {} is no port", port);
        return false;
    }
    m_mapping.start(
        erhe::net::Port_mapping_settings{
            .port        = port,
            .description = "power_deluxe",
            .lease       = m_settings.lease,
            .access      = m_settings.access,
            .test_router = m_settings.test_router
        }
    );
    return true;
}

void Internet_port::close()
{
    m_mapping.stop();
}

auto Internet_port::get_status() const -> erhe::net::Port_mapping_status
{
    return m_mapping.get_status();
}

} // namespace power_deluxe
