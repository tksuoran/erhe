#pragma once

#include "erhe_time/clock.hpp"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace erhe::net {

class Request_limit;

enum class Port_mapping_state : unsigned int {
    closed = 0,
    asking,
    open,    // others can connect to the public address and the external port
    failed,  // nothing is open; get the reason and call start() to ask again
    lost,    // was open and is not any more; the router is asked again from time to time
    closing  // the port is being closed
};

// When two ways to ask fail, the later one of these is the one that is told
enum class Port_mapping_failure : unsigned int {
    none = 0,
    no_test_router,    // Router_access::test_router_only without a test router: nobody was asked
    no_router,         // this computer has no router
    no_answer,         // the router does not know UPnP and NAT-PMP, or they are off
    bad_answer,
    refused,
    port_taken,        // by other computers, also the next ports
    permanent_only,    // the router opens ports for good only, which would outlast a crash
    no_public_address, // the router is behind another one, or the provider shares addresses
    not_available      // the platform has no port mapping: nobody was asked
};

[[nodiscard]] auto c_str(Port_mapping_state   state  ) -> const char*;
[[nodiscard]] auto c_str(Port_mapping_failure failure) -> const char*;

enum class Router_access : unsigned int {
    test_router_only = 0, // for automated runs: never asks the router of the network
    router_of_network
};

// A router on this computer, at 127.0.0.1 (doc/erhe/net.md "Port mapping")
class Test_router
{
public:
    int ssdp_port   {0}; // UDP
    int nat_pmp_port{0}; // UDP

    auto operator==(const Test_router& other) const -> bool = default;
};

class Port_mapping_settings
{
public:
    int                        port{0};        // TCP, on this computer; the external one can differ
    std::string                description;    // for the list of the router: letters, digits and spaces
    std::chrono::seconds       lease{3600};    // renewed at half of it
    Router_access              access{Router_access::test_router_only};
    std::optional<Test_router> test_router;    // asked in place of the router of the network, whatever the access
};

class Port_mapping_status
{
public:
    Port_mapping_state   state  {Port_mapping_state::closed};
    Port_mapping_failure failure{Port_mapping_failure::none}; // failed and lost
    std::string          public_address;                      // IPv4; open only. Do not log it.
    int                  external_port{0};                    // open only

    auto operator==(const Port_mapping_status& other) const -> bool = default;
};

// Asks the router to let others connect to a TCP port of this computer, by NAT-PMP or UPnP, and keeps it open until
// stop() (doc/erhe/net.md "Port mapping"). The calls return at once; the requests run on a thread of the object.
class Port_mapping
{
public:
    explicit Port_mapping(const erhe::time::Clock& clock = erhe::time::get_steady_clock());
    ~Port_mapping() noexcept; // closes the port; waits for the router, at most a few seconds
    Port_mapping  (const Port_mapping&) = delete;
    auto operator=(const Port_mapping&) -> Port_mapping& = delete;

    void start(const Port_mapping_settings& settings); // closes what was open before
    void stop ();

    [[nodiscard]] auto get_status() const -> Port_mapping_status;

    // Returns the status once it is not the known one, or when the time is over
    [[nodiscard]] auto wait_for_change(const Port_mapping_status& known, std::chrono::milliseconds time) const -> Port_mapping_status;

private:
    void run           ();
    void keep_open     (const Port_mapping_settings& settings); // until stop()
    void set_status    (const Port_mapping_status& status);     // of the thread; not when it is to stop
    void change_status (Port_mapping_status status);            // with the mutex
    [[nodiscard]] auto wait_for_stop(std::chrono::steady_clock::time_point deadline) -> bool;

    const erhe::time::Clock&             m_clock;               // of the lease and of the waits for the router
    mutable std::mutex                   m_mutex;
    mutable std::condition_variable      m_changed;
    std::optional<Port_mapping_settings> m_wanted;              // not yet taken by the thread
    bool                                 m_is_asked_to_stop{false}; // what the thread keeps open
    bool                                 m_is_running      {false}; // the thread is in keep_open()
    bool                                 m_is_ending       {false}; // the object goes away
    Port_mapping_status                  m_status;
    std::unique_ptr<Request_limit>       m_limit;
    std::thread                          m_thread;              // from the first start()
};

} // namespace erhe::net
