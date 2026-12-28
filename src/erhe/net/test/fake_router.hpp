#pragma once

#include "erhe_net/port_mapping.hpp"
#include "erhe_time/manual_clock.hpp"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace httplib { class Server; }

namespace erhe::net::test {

// What a router on 127.0.0.1 answers. It opens nothing: it keeps a list.
class Router_behavior
{
public:
    enum class Protocol : unsigned int {
        silent = 0,
        answers,
        garbage,   // in place of every answer
        too_short, // the first bytes of every answer
        hangs      // takes the request and does not answer, and the time stands
    };

    Protocol    nat_pmp               {Protocol::silent};
    Protocol    upnp                  {Protocol::silent};
    Protocol    soap                  {Protocol::answers}; // after the description, for the requests of UPnP
    std::string external_address      {"203.0.113.7"};
    int         nat_pmp_result        {0};                 // of requests to open a port
    int         upnp_error            {0};                 // the same
    uint32_t    nat_pmp_lease_s       {0};                 // 0: what is asked for
    std::string location;                                  // in the search answer; empty: the own description
    std::string description;                               // empty: the one of a router
    std::size_t description_size      {0};                 // fills up the description
    std::string last_request;                              // UPnP after the search: the client waits in vain after its answer
};

class Fake_router
{
public:
    class Entry
    {
    public:
        std::string client;
        int         port   {0};
        uint32_t    lease_s{0};
        std::string description;

        auto operator==(const Entry& other) const -> bool = default;
    };

    class State
    {
    public:
        Router_behavior          behavior;
        std::map<int, Entry>     entries;        // by the external port
        std::vector<std::string> requests;       // the names of those that came, in order
    };

    Fake_router();
    ~Fake_router();

    [[nodiscard]] auto get_test_router() const -> Test_router;
    [[nodiscard]] auto get_http_port  () const -> int;
    [[nodiscard]] auto get_clock      () -> erhe::time::Manual_clock&; // for the Port_mapping; it stands but for pass_time_of_answer()

    void change(const std::function<void(State&)>& change);
    [[nodiscard]] auto get_state() const -> State;

    // False when the condition never holds
    [[nodiscard]] auto wait_until(const std::function<bool(const State&)>& condition) const -> bool;

private:
    void run_udp           ();
    void pass_time_of_answer(); // the client waits for an answer that does not come
    // These return whether the client waits for another answer
    [[nodiscard]] auto answer_nat_pmp(const std::string& request, std::string& out_answer) -> bool;
    [[nodiscard]] auto answer_search (const std::string& request, std::string& out_answer) -> bool;
    void answer_upnp       (const std::string& action, const std::string& body, int& out_status, std::string& out_answer);
    [[nodiscard]] auto make_description() const -> std::string; // with the mutex

    erhe::time::Manual_clock         m_clock;
    mutable std::mutex               m_mutex;
    mutable std::condition_variable  m_changed;
    State                            m_state;
    bool                             m_is_ending{false};
    std::unique_ptr<httplib::Server> m_server;
    int                              m_http_port      {0};
    int                              m_nat_pmp_port   {0};
    int                              m_ssdp_port      {0};
    int                              m_nat_pmp_socket {-1};
    int                              m_ssdp_socket    {-1};
    std::thread                      m_http_thread;
    std::thread                      m_udp_thread;
};

} // namespace erhe::net::test
