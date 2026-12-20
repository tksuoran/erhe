#include "erhe_net/port_mapping.hpp"
#include "erhe_net/nat_pmp.hpp"
#include "erhe_net/net_log.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/request_limit.hpp"
#include "erhe_net/upnp_router.hpp"

#include "erhe_verify/verify.hpp"

#include <natpmp.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

#if !defined(ERHE_OS_WINDOWS)
#   include <signal.h>
#endif

namespace erhe::net {

namespace {

constexpr int                       c_nat_pmp_port = 5351;
constexpr int                       c_ssdp_port    = 1900;
constexpr int                       external_port_count = 5; // the own one and the next ones
constexpr std::chrono::milliseconds closing_time {2000};
constexpr std::chrono::milliseconds shortest_wait{250};

[[nodiscard]] auto to_text(const in_addr address) -> std::string
{
    std::array<char, INET_ADDRSTRLEN> text{};
    return (inet_ntop(AF_INET, &address, text.data(), static_cast<socklen_t>(text.size())) != nullptr) ? std::string{text.data()} : std::string{};
}

// libnatpmp knows how each system tells its default gateway; this sends nothing
[[nodiscard]] auto find_default_gateway() -> std::optional<in_addr>
{
    natpmp_t  nat_pmp{};
    const int result = initnatpmp(&nat_pmp, 0, 0);
    in_addr   address{};
    address.s_addr = nat_pmp.gateway;
    if (nat_pmp.s > 0) {
        closenatpmp(&nat_pmp);
    }
    return ((result == 0) && (address.s_addr != 0)) ? std::optional<in_addr>{address} : std::nullopt;
}

// Blocked for the thread, a write to a closed connection is an error result; httplib has no flag for it
void block_broken_pipe_signal()
{
#if !defined(ERHE_OS_WINDOWS)
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &signals, nullptr);
#endif
}

// What the router has opened for the port of this computer
class Router_port
{
public:
    Router_port(const Request_limit& limit, const Port_mapping_settings& settings)
        : m_limit   {limit}
        , m_settings{settings}
    {
    }

    // Leaves nothing open when it fails
    [[nodiscard]] auto open() -> Port_mapping_failure
    {
        if (is_stopped()) {
            return Port_mapping_failure::no_answer;
        }
        m_nat_pmp.reset();
        m_upnp.reset();
        const bool                   is_test = m_settings.test_router.has_value();
        const std::optional<in_addr> router  = find_router();
        if (!router.has_value()) {
            return Port_mapping_failure::no_router;
        }
        const int nat_pmp_port = is_test ? m_settings.test_router.value().nat_pmp_port : c_nat_pmp_port;
        const int ssdp_port    = is_test ? m_settings.test_router.value().ssdp_port    : c_ssdp_port;

        m_nat_pmp.emplace(m_limit, router.value(), nat_pmp_port);
        const Port_mapping_failure nat_pmp_failure = close_after(open_by_nat_pmp(m_settings.port));
        log_net->info("Port mapping: NAT-PMP: {}", c_str(nat_pmp_failure));
        if ((nat_pmp_failure == Port_mapping_failure::none) || (nat_pmp_failure == Port_mapping_failure::no_public_address) || is_stopped()) {
            return nat_pmp_failure;
        }
        m_nat_pmp.reset();

        m_upnp.emplace(m_limit, router.value(), ssdp_port, is_test ? Router_search::unicast : Router_search::unicast_and_multicast);
        const Port_mapping_failure upnp_failure = close_after(open_by_upnp());
        log_net->info("Port mapping: UPnP: {}", c_str(upnp_failure));
        return (upnp_failure == Port_mapping_failure::none) ? upnp_failure : std::max(nat_pmp_failure, upnp_failure);
    }

    // The external port and the address can be others afterwards. When it fails the port can still be open.
    [[nodiscard]] auto renew() -> Port_mapping_failure
    {
        if (m_nat_pmp.has_value()) {
            return open_by_nat_pmp(m_external_port);
        }
        const Port_mapping_failure failure = read_address();
        return (failure == Port_mapping_failure::none) ? map_by_upnp(m_external_port) : failure;
    }

    // Does nothing when the requests are stopped, so that it can be called once more with the time for the last ones
    void close()
    {
        if (!m_is_mapped || is_stopped()) {
            return;
        }
        const Port_mapping_failure failure = m_nat_pmp.has_value()
            ? m_nat_pmp.value().unmap(m_settings.port)
            : m_upnp   .value().unmap(m_settings.port, m_external_port);
        m_is_mapped = (failure != Port_mapping_failure::none) && is_stopped();
        log_net->info("Port mapping: external port {} closed: {}", m_external_port, c_str(failure));
    }

    [[nodiscard]] auto get_status() const -> Port_mapping_status
    {
        return Port_mapping_status{.state = Port_mapping_state::open, .public_address = to_text(m_address), .external_port = m_external_port};
    }

    [[nodiscard]] auto get_time_to_renewal() const -> std::chrono::milliseconds
    {
        return std::max(std::chrono::milliseconds{m_lease} / 2, get_time_to_retry());
    }

    // A router that gives very short leases is not asked more often than this
    [[nodiscard]] auto get_time_to_retry() const -> std::chrono::milliseconds
    {
        return std::max(std::chrono::milliseconds{m_settings.lease} / 60, shortest_wait);
    }

private:
    [[nodiscard]] auto is_stopped() const -> bool
    {
        return m_limit.get_time(Request_limit::poll_interval).count() <= 0;
    }

    [[nodiscard]] auto find_router() const -> std::optional<in_addr>
    {
        if (m_settings.test_router.has_value()) {
            in_addr address{};
            address.s_addr = htonl(INADDR_LOOPBACK);
            return address;
        }
        return (m_settings.access == Router_access::router_of_network) ? find_default_gateway() : std::nullopt;
    }

    [[nodiscard]] auto close_after(const Port_mapping_failure failure) -> Port_mapping_failure
    {
        if (failure != Port_mapping_failure::none) {
            close();
        }
        return failure;
    }

    [[nodiscard]] auto read_address() -> Port_mapping_failure
    {
        const Port_mapping_failure failure = m_nat_pmp.has_value()
            ? m_nat_pmp.value().get_external_address(m_address)
            : m_upnp   .value().get_external_address(m_address);
        return ((failure == Port_mapping_failure::none) && !is_public_address(m_address)) ? Port_mapping_failure::no_public_address : failure;
    }

    [[nodiscard]] auto open_by_nat_pmp(const int preferred_external_port) -> Port_mapping_failure
    {
        const Port_mapping_failure address_failure = read_address();
        if (address_failure != Port_mapping_failure::none) {
            return address_failure;
        }
        Nat_pmp::Mapping mapping;
        m_is_mapped     = true; // also when the answer gets lost
        m_external_port = preferred_external_port;
        const Port_mapping_failure failure = m_nat_pmp.value().map(m_settings.port, preferred_external_port, get_lease_s(), mapping);
        if (failure == Port_mapping_failure::none) {
            m_external_port = mapping.external_port;
            m_lease         = std::min(m_settings.lease, std::chrono::seconds{mapping.lease_s});
        }
        return failure;
    }

    [[nodiscard]] auto open_by_upnp() -> Port_mapping_failure
    {
        Port_mapping_failure failure = m_upnp.value().find();
        if (failure == Port_mapping_failure::none) {
            failure = read_address();
        }
        if (failure != Port_mapping_failure::none) {
            return failure;
        }
        for (int i = 0; i < external_port_count; ++i) {
            const int next_port = m_settings.port + i;
            failure = map_by_upnp((next_port <= 65535) ? next_port : (m_settings.port - i));
            if (failure != Port_mapping_failure::port_taken) {
                break;
            }
        }
        return failure;
    }

    [[nodiscard]] auto map_by_upnp(const int external_port) -> Port_mapping_failure
    {
        m_is_mapped     = true; // also when the answer gets lost
        m_external_port = external_port;
        m_lease         = m_settings.lease;
        const Port_mapping_failure failure = m_upnp.value().map(m_settings.port, external_port, get_lease_s(), m_settings.description);
        if (failure == Port_mapping_failure::port_taken) {
            m_is_mapped = false;
        }
        return failure;
    }

    [[nodiscard]] auto get_lease_s() const -> uint32_t
    {
        return static_cast<uint32_t>(m_settings.lease.count());
    }

    const Request_limit&         m_limit;
    const Port_mapping_settings& m_settings;
    std::optional<Nat_pmp>       m_nat_pmp; // the one of the two that is in use
    std::optional<Upnp_router>   m_upnp;
    bool                         m_is_mapped    {false};
    int                          m_external_port{0};
    in_addr                      m_address      {};
    std::chrono::seconds         m_lease        {0};
};

[[nodiscard]] auto is_valid(const Port_mapping_settings& settings) -> bool
{
    const bool is_description = std::all_of(
        settings.description.begin(), settings.description.end(),
        [](const char c) -> bool { return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == ' '); }
    );
    return is_description && (settings.port >= 1) && (settings.port <= 65535) && (settings.lease.count() >= 1);
}

}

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
    }
    return "?";
}

Port_mapping::Port_mapping()
    : m_limit{std::make_unique<Request_limit>()}
{
}

Port_mapping::~Port_mapping() noexcept
{
    stop();
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_is_ending = true;
    }
    m_changed.notify_all();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void Port_mapping::start(const Port_mapping_settings& settings)
{
    ERHE_VERIFY(is_valid(settings));
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_wanted = settings;
    if (m_is_running) {
        m_is_asked_to_stop = true;
        m_limit->stop();
    }
    change_status(Port_mapping_status{.state = Port_mapping_state::asking});
    if (!m_thread.joinable()) {
        m_thread = std::thread{[this]() -> void { run(); }};
    }
}

void Port_mapping::stop()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_wanted.reset();
    if (m_is_running) {
        m_is_asked_to_stop = true;
        m_limit->stop();
    }
    change_status(Port_mapping_status{.state = m_is_running ? Port_mapping_state::closing : Port_mapping_state::closed});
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

void Port_mapping::set_status(const Port_mapping_status& status)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (!m_is_asked_to_stop) {
        change_status(status);
    }
}

auto Port_mapping::wait_for_stop(const std::chrono::milliseconds time) -> bool
{
    std::unique_lock<std::mutex> lock{m_mutex};
    return m_changed.wait_for(lock, time, [this]() -> bool { return m_is_asked_to_stop; });
}

void Port_mapping::run()
{
    block_broken_pipe_signal();
    std::unique_lock<std::mutex> lock{m_mutex};
    for (;;) {
        m_changed.wait(lock, [this]() -> bool { return m_wanted.has_value() || m_is_ending; });
        if (!m_wanted.has_value()) {
            return;
        }
        const Port_mapping_settings settings = std::move(m_wanted.value());
        m_wanted.reset();
        m_is_asked_to_stop = false;
        m_is_running       = true;
        m_limit->start();
        lock.unlock();
        keep_open(settings);
        lock.lock();
        m_is_running = false;
        if (m_is_asked_to_stop && !m_wanted.has_value()) {
            change_status(Port_mapping_status{});
        }
    }
}

void Port_mapping::keep_open(const Port_mapping_settings& settings)
{
    if ((settings.access == Router_access::test_router_only) && !settings.test_router.has_value()) {
        set_status(Port_mapping_status{.state = Port_mapping_state::failed, .failure = Port_mapping_failure::no_test_router});
        return;
    }
    Router_port          router_port{*m_limit, settings};
    Port_mapping_failure failure = router_port.open();
    if (failure != Port_mapping_failure::none) {
        // After a stop nothing was closed yet
        m_limit->start_last(closing_time);
        router_port.close();
        set_status(Port_mapping_status{.state = Port_mapping_state::failed, .failure = failure});
        return;
    }
    do {
        set_status(
            (failure == Port_mapping_failure::none)
                ? router_port.get_status()
                : Port_mapping_status{.state = Port_mapping_state::lost, .failure = failure}
        );
        if (wait_for_stop((failure == Port_mapping_failure::none) ? router_port.get_time_to_renewal() : router_port.get_time_to_retry())) {
            break;
        }
        failure = (failure == Port_mapping_failure::none) ? router_port.renew() : failure;
        if (failure != Port_mapping_failure::none) {
            router_port.close();
            failure = router_port.open(); // a router that was restarted has forgotten the port, and can have another address
        }
    } while (true);
    m_limit->start_last(closing_time);
    router_port.close();
}

} // namespace erhe::net
