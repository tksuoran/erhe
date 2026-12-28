#include "fake_router.hpp"

#include "erhe_net/local_address.hpp"
#include "erhe_net/net_os.hpp"
#include "erhe_net/port_mapping.hpp"
#include "erhe_net/upnp_router.hpp"

#include <fmt/format.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace erhe::net;
using namespace erhe::net::test;

namespace {

using Protocol = Router_behavior::Protocol;

constexpr int                  c_port = 34567; // nobody listens there
constexpr std::chrono::minutes c_timeout{5}; // against a hang

[[nodiscard]] auto make_address(const std::string& text) -> in_addr
{
    in_addr address{};
    EXPECT_EQ(inet_pton(AF_INET, text.c_str(), &address), 1) << text;
    return address;
}

[[nodiscard]] auto count(const Fake_router::State& state, const std::string& request) -> std::ptrdiff_t
{
    return std::count(state.requests.begin(), state.requests.end(), request);
}

class Port_mapping_test_ends
{
public:
    Fake_router  router;
    Port_mapping mapping{router.get_clock()};
};

// Every request of these tests goes to the fake router: a test router is always set, and the access is test_router_only
class Port_mapping_test : public testing::Test
{
protected:
    [[nodiscard]] static auto make_settings(const Fake_router& fake_router) -> Port_mapping_settings
    {
        return Port_mapping_settings{.port = c_port, .description = "erhe test", .test_router = fake_router.get_test_router()};
    }

    [[nodiscard]] auto make_settings() const -> Port_mapping_settings { return make_settings(router); }

    void behave(const Router_behavior& behavior)
    {
        router.change([&behavior](Fake_router::State& state) -> void { state.behavior = behavior; });
    }

    // The first status that is not this one
    [[nodiscard]] static auto wait_while(const Port_mapping& port_mapping, const Port_mapping_state state) -> Port_mapping_status
    {
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + c_timeout;
        Port_mapping_status                         status   = port_mapping.get_status();
        while ((status.state == state) && (std::chrono::steady_clock::now() < deadline)) {
            status = port_mapping.wait_for_change(status, std::chrono::duration_cast<std::chrono::milliseconds>(c_timeout));
        }
        return status;
    }

    [[nodiscard]] auto wait_while(const Port_mapping_state state) const -> Port_mapping_status { return wait_while(mapping, state); }

    [[nodiscard]] auto start(const Router_behavior& behavior) -> Port_mapping_status
    {
        behave(behavior);
        mapping.start(make_settings());
        return wait_while(Port_mapping_state::asking);
    }

    void expect_failure(const Router_behavior& behavior, const Port_mapping_failure failure)
    {
        const Port_mapping_status status = start(behavior);
        EXPECT_EQ(status, (Port_mapping_status{.state = Port_mapping_state::failed, .failure = failure})) << c_str(status.state) << ", " << c_str(status.failure);
    }

    class Failure_case
    {
    public:
        Router_behavior      behavior;
        Port_mapping_failure failure{Port_mapping_failure::none};
    };

    // Each with a router of its own and all at once
    static void expect_failures(const std::span<const Failure_case> cases)
    {
        std::vector<std::unique_ptr<Port_mapping_test_ends>> ends;
        for (const Failure_case& failure_case : cases) {
            Port_mapping_test_ends& end = *ends.emplace_back(std::make_unique<Port_mapping_test_ends>());
            end.router.change([&failure_case](Fake_router::State& state) -> void { state.behavior = failure_case.behavior; });
            end.mapping.start(make_settings(end.router));
        }
        for (std::size_t i = 0; i < cases.size(); ++i) {
            const Port_mapping_status status = wait_while(ends[i]->mapping, Port_mapping_state::asking);
            EXPECT_EQ(status, (Port_mapping_status{.state = Port_mapping_state::failed, .failure = cases[i].failure}))
                << "case " << i << ": " << c_str(status.state) << ", " << c_str(status.failure);
            EXPECT_TRUE(ends[i]->router.get_state().entries.empty()) << "case " << i;
        }
    }

    void stop()
    {
        mapping.stop();
        EXPECT_EQ(wait_while(Port_mapping_state::closing), Port_mapping_status{});
    }

    Fake_router  router;
    Port_mapping mapping{router.get_clock()};
};

const Router_behavior c_nat_pmp{.nat_pmp = Protocol::answers};
const Router_behavior c_upnp   {.nat_pmp = Protocol::garbage, .upnp = Protocol::answers}; // garbage ends NAT-PMP at once

[[nodiscard]] auto make_open_status(const int external_port, const std::string& address = "203.0.113.7") -> Port_mapping_status
{
    return Port_mapping_status{.state = Port_mapping_state::open, .public_address = address, .external_port = external_port};
}

}

TEST(Public_address, is_not_private_shared_or_special)
{
    for (const char* const text : {"1.1.1.1", "9.255.255.255", "11.0.0.0", "100.63.255.255", "100.128.0.0", "172.15.0.1", "172.32.0.0", "192.167.0.1", "203.0.113.7", "223.255.255.255"}) {
        EXPECT_TRUE(is_public_address(make_address(text))) << text;
        EXPECT_EQ(get_ipv4_scope(text), Ipv4_scope::internet) << text;
    }
    for (const char* const text : {
        "0.0.0.0", "0.1.2.3", "10.0.0.1", "10.255.255.255", "100.64.0.0", "100.127.255.255", "127.0.0.1", "169.254.1.1", "172.16.0.1", "172.31.255.255",
        "192.0.0.2", "192.168.1.1", "224.0.0.1", "240.0.0.1", "255.255.255.255"
    }) {
        EXPECT_FALSE(is_public_address(make_address(text))) << text;
        EXPECT_EQ(get_ipv4_scope(text), Ipv4_scope::local) << text;
    }
    for (const char* const text : {"", "1.1.1", "1.1.1.256", "1.1.1.1.", "example.org", "::1"}) {
        EXPECT_EQ(get_ipv4_scope(text), Ipv4_scope::not_ipv4) << text;
    }
}

TEST(Router_url, leads_to_the_router_only)
{
    const in_addr router = make_address("192.168.7.1");
    EXPECT_EQ(parse_router_url("http://192.168.7.1:5000/a/b.xml?c=1", router), (Router_url{.port = 5000, .path = "/a/b.xml?c=1"}));
    EXPECT_EQ(parse_router_url("http://192.168.7.1", router), Router_url{});
    for (const std::string& text : {
        "", "http://", "http://192.168.7.2/", "http://router/", "https://192.168.7.1/", "http://192.168.7.1:0/", "http://192.168.7.1:65536/", "http://192.168.7.1:/",
        "http://192.168.7.1:80x/", "http://a@192.168.7.1/", "http://192.168.7.1@a/", "http://192.168.7.1/a b", "http://192.168.7.1/a\r\nb", "ftp://192.168.7.1/"
    }) {
        EXPECT_FALSE(parse_router_url(text, router).has_value()) << text;
    }
    EXPECT_FALSE(parse_router_url("http://192.168.7.1/" + std::string(1000, 'a'), router).has_value());

    const Router_url base{.port = 5000, .path = "/a/b.xml"};
    EXPECT_EQ(resolve_router_url("/control", base, router), (Router_url{.port = 5000, .path = "/control"}));
    EXPECT_EQ(resolve_router_url("control",  base, router), (Router_url{.port = 5000, .path = "/control"}));
    EXPECT_EQ(resolve_router_url("http://192.168.7.1:1/c", base, router), (Router_url{.port = 1, .path = "/c"}));
    EXPECT_FALSE(resolve_router_url("http://10.0.0.1/c", base, router).has_value());
    EXPECT_FALSE(resolve_router_url("", base, router).has_value());
}

TEST(Search_answer, names_the_description_of_a_router)
{
    const in_addr     router = make_address("192.168.7.1");
    const std::string target = "urn:schemas-upnp-org:device:InternetGatewayDevice:1";
    const std::string location{"http://192.168.7.1:5000/d.xml"};
    EXPECT_EQ(parse_search_answer("HTTP/1.1 200 OK\r\nlocation:" + location + "\r\nSt: " + target + "\r\n\r\n", router), (Router_url{.port = 5000, .path = "/d.xml"}));
    EXPECT_FALSE(parse_search_answer("HTTP/1.1 200 OK\r\nLOCATION: " + location + "\r\nST: upnp:rootdevice\r\n\r\n", router).has_value());
    EXPECT_FALSE(parse_search_answer("HTTP/1.1 404 No\r\nLOCATION: " + location + "\r\nST: " + target + "\r\n\r\n", router).has_value());
    EXPECT_FALSE(parse_search_answer("HTTP/1.1 200 OK\r\nLOCATION: http://10.0.0.1/\r\nST: " + target + "\r\n\r\n", router).has_value());
    for (const std::string& text : {"", "\n", "HTTP/1.1 200", "HTTP/1.1 200\n:\n::\n", "NOTIFY * HTTP/1.1\r\n\r\n"}) {
        EXPECT_FALSE(parse_search_answer(text, router).has_value()) << text;
    }
}

TEST_F(Port_mapping_test, opens_and_closes_by_nat_pmp)
{
    EXPECT_EQ(mapping.get_status(), Port_mapping_status{});
    EXPECT_EQ(start(c_nat_pmp), make_open_status(c_port));
    const Fake_router::State open = router.get_state();
    ASSERT_EQ(open.entries.size(), 1u);
    EXPECT_EQ(open.entries.at(c_port), (Fake_router::Entry{.client = "127.0.0.1", .port = c_port, .lease_s = 3600, .description = {}}));
    EXPECT_EQ(count(open, "search"), 0);
    stop();
    EXPECT_TRUE(router.get_state().entries.empty());
}

TEST_F(Port_mapping_test, opens_and_closes_by_upnp)
{
    EXPECT_EQ(start(c_upnp), make_open_status(c_port));
    const Fake_router::State open = router.get_state();
    ASSERT_EQ(open.entries.size(), 1u);
    EXPECT_EQ(open.entries.at(c_port), (Fake_router::Entry{.client = "127.0.0.1", .port = c_port, .lease_s = 3600, .description = "erhe test"}));
    stop();
    EXPECT_TRUE(router.get_state().entries.empty());
}

TEST_F(Port_mapping_test, closes_when_the_object_goes_away)
{
    for (const Router_behavior& behavior : {c_nat_pmp, c_upnp}) {
        behave(behavior);
        {
            Port_mapping other{router.get_clock()};
            other.start(make_settings());
            ASSERT_TRUE(router.wait_until([](const Fake_router::State& state) -> bool { return !state.entries.empty(); }));
        }
        EXPECT_TRUE(router.get_state().entries.empty());
    }
}

TEST_F(Port_mapping_test, starts_again)
{
    EXPECT_EQ(start(c_nat_pmp), make_open_status(c_port));
    Port_mapping_settings settings = make_settings();
    settings.port = c_port + 1;
    mapping.start(settings); // without a stop()
    EXPECT_EQ(wait_while(Port_mapping_state::asking), make_open_status(c_port + 1));
    EXPECT_FALSE(router.get_state().entries.contains(c_port));
    stop();
    EXPECT_TRUE(router.get_state().entries.empty());
    EXPECT_EQ(start(c_upnp), make_open_status(c_port));
}

TEST_F(Port_mapping_test, without_a_test_router_nobody_is_asked)
{
    behave(c_nat_pmp);
    Port_mapping_settings settings = make_settings();
    settings.test_router.reset();
    ASSERT_EQ(settings.access, Router_access::test_router_only);
    mapping.start(settings);
    EXPECT_EQ(wait_while(Port_mapping_state::asking), (Port_mapping_status{.state = Port_mapping_state::failed, .failure = Port_mapping_failure::no_test_router}));
    stop();
}

TEST_F(Port_mapping_test, renews_at_half_of_the_lease)
{
    for (const Router_behavior& behavior : {c_nat_pmp, c_upnp}) {
        const std::string     name     = (behavior.upnp == Protocol::answers) ? "AddPortMapping" : "nat-pmp map";
        Port_mapping_settings settings = make_settings();
        settings.lease = std::chrono::seconds{1};
        behave(behavior);
        mapping.start(settings);
        EXPECT_EQ(wait_while(Port_mapping_state::asking), make_open_status(c_port));
        const std::ptrdiff_t old_count = count(router.get_state(), name);
        for (int i = 1; i <= 2; ++i) {
            const std::chrono::steady_clock::time_point begin = router.get_clock().now();
            router.get_clock().advance_to_next_deadline();
            EXPECT_EQ(router.get_clock().now() - begin, std::chrono::milliseconds{500});
            EXPECT_TRUE(router.wait_until([&](const Fake_router::State& state) -> bool { return count(state, name) == (old_count + i); }));
        }
        EXPECT_EQ(mapping.get_status(), make_open_status(c_port));
        stop();
        EXPECT_TRUE(router.get_state().entries.empty());
    }
}

TEST_F(Port_mapping_test, renews_by_the_lease_that_the_router_gives)
{
    EXPECT_EQ(start(Router_behavior{.nat_pmp = Protocol::answers, .nat_pmp_lease_s = 0xffffffffu}), make_open_status(c_port));
    stop();
    Router_behavior behavior = c_nat_pmp;
    behavior.nat_pmp_lease_s = 1;
    Port_mapping_settings settings = make_settings();
    settings.lease = std::chrono::seconds{10};
    behave(behavior);
    const std::ptrdiff_t old_count = count(router.get_state(), "nat-pmp map");
    mapping.start(settings);
    router.get_clock().advance_to_next_deadline();
    EXPECT_TRUE(router.wait_until([old_count](const Fake_router::State& state) -> bool { return count(state, "nat-pmp map") >= (old_count + 2); }));
}

TEST_F(Port_mapping_test, tells_a_new_address_and_a_lost_port)
{
    for (const Router_behavior& good : {c_nat_pmp, c_upnp}) {
        Port_mapping_settings settings = make_settings();
        settings.lease = std::chrono::seconds{1};
        behave(good);
        mapping.start(settings);
        Port_mapping_status status = wait_while(Port_mapping_state::asking);
        EXPECT_EQ(status, make_open_status(c_port));

        Router_behavior behavior = good;
        behavior.external_address = "203.0.113.8";
        behave(behavior);
        router.get_clock().advance_to_next_deadline();
        status = mapping.wait_for_change(status, c_timeout);
        EXPECT_EQ(status, make_open_status(c_port, "203.0.113.8"));

        behavior.external_address = "100.64.1.1";
        behave(behavior);
        router.get_clock().advance_to_next_deadline();
        status = mapping.wait_for_change(status, c_timeout);
        EXPECT_EQ(status, (Port_mapping_status{.state = Port_mapping_state::lost, .failure = Port_mapping_failure::no_public_address}));
        EXPECT_TRUE(router.get_state().entries.empty());

        behave(good);
        router.get_clock().advance_to_next_deadline();
        EXPECT_EQ(mapping.wait_for_change(status, c_timeout), make_open_status(c_port));
        stop();
        EXPECT_TRUE(router.get_state().entries.empty());
    }
}

TEST_F(Port_mapping_test, leaves_the_ports_of_others_alone)
{
    const Fake_router::Entry other{.client = "192.168.7.20", .port = c_port, .lease_s = 100, .description = "other"};
    const Fake_router::Entry other_program{.client = "127.0.0.1", .port = 80, .lease_s = 100, .description = "program"};
    for (const Router_behavior& behavior : {c_nat_pmp, c_upnp}) {
        router.change([&other](Fake_router::State& state) -> void { state.entries[c_port] = other; });
        EXPECT_EQ(start(behavior), make_open_status(c_port + 1));
        stop();
        EXPECT_EQ(router.get_state().entries, (std::map<int, Fake_router::Entry>{{c_port, other}}));
    }
    router.change([&](Fake_router::State& state) -> void {
        for (int i = 0; i < 100; ++i) {
            state.entries[c_port + i] = ((i % 2) == 0) ? other : other_program;
        }
    });
    const std::map<int, Fake_router::Entry> before = router.get_state().entries;
    expect_failure(c_upnp, Port_mapping_failure::port_taken);
    EXPECT_EQ(router.get_state().entries, before);
}

TEST_F(Port_mapping_test, takes_back_what_this_computer_left)
{
    router.change([](Fake_router::State& state) -> void { state.entries[c_port] = Fake_router::Entry{.client = "127.0.0.1", .port = c_port, .lease_s = 5, .description = "old"}; });
    EXPECT_EQ(start(c_upnp), make_open_status(c_port));
    EXPECT_EQ(router.get_state().entries.at(c_port).lease_s, 3600u);
    stop();
    EXPECT_TRUE(router.get_state().entries.empty());
}

TEST_F(Port_mapping_test, a_port_that_others_got_meanwhile_is_not_closed)
{
    EXPECT_EQ(start(c_upnp), make_open_status(c_port));
    const Fake_router::Entry other{.client = "192.168.7.20", .port = c_port, .lease_s = 100, .description = "other"};
    router.change([&other](Fake_router::State& state) -> void { state.entries[c_port] = other; });
    stop();
    EXPECT_EQ(router.get_state().entries, (std::map<int, Fake_router::Entry>{{c_port, other}}));
}

TEST_F(Port_mapping_test, tells_why_the_router_does_not_open_the_port)
{
    const std::array<Failure_case, 5> cases{{
        {Router_behavior{.nat_pmp = Protocol::answers, .nat_pmp_result = 2}, Port_mapping_failure::refused},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .upnp_error = 606}, Port_mapping_failure::refused},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .upnp_error = 718}, Port_mapping_failure::port_taken},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .upnp_error = 725}, Port_mapping_failure::permanent_only},
        {Router_behavior{}, Port_mapping_failure::no_answer}
    }};
    expect_failures(cases);

    // What one protocol refuses the other one may do
    EXPECT_EQ(start(Router_behavior{.nat_pmp = Protocol::answers, .upnp = Protocol::answers, .nat_pmp_result = 2}), make_open_status(c_port));
}

TEST_F(Port_mapping_test, a_router_without_a_public_address_opens_nothing)
{
    for (const char* const address : {"0.0.0.0", "10.0.0.2", "100.100.1.1", "127.0.0.1", "169.254.3.3", "192.168.1.2"}) {
        expect_failure(Router_behavior{.nat_pmp = Protocol::answers, .external_address = address}, Port_mapping_failure::no_public_address);
        expect_failure(Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .external_address = address}, Port_mapping_failure::no_public_address);
    }
    expect_failure(Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .external_address = "", .last_request = "GetExternalIPAddress"}, Port_mapping_failure::no_public_address);
    const Fake_router::State state = router.get_state();
    EXPECT_EQ(count(state, "nat-pmp map") + count(state, "AddPortMapping"), 0);
}

TEST_F(Port_mapping_test, bad_answers_open_nothing)
{
    const std::string elsewhere =
        "<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>http://192.0.2.1/control</controlURL></service>";
    const std::array<Failure_case, 13> cases{{
        {Router_behavior{.nat_pmp = Protocol::garbage}, Port_mapping_failure::no_answer}, // of another version
        {Router_behavior{.nat_pmp = Protocol::too_short}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::garbage}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::too_short}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .soap = Protocol::garbage, .last_request = "GetExternalIPAddress"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .soap = Protocol::too_short, .last_request = "GetExternalIPAddress"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .external_address = "1.2.3.4.5", .last_request = "GetExternalIPAddress"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .external_address = std::string(5000, '1'), .last_request = "GetExternalIPAddress"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .external_address = std::string(50000, '1'), .last_request = "GetExternalIPAddress"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .location = "http://192.0.2.1/description.xml"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .description = "<root><service>", .last_request = "description"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .description_size = 1000000, .last_request = "description"}, Port_mapping_failure::bad_answer},
        {Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .description = elsewhere, .last_request = "description"}, Port_mapping_failure::bad_answer}
    }};
    expect_failures(cases);
}

TEST_F(Port_mapping_test, stops_while_it_asks)
{
    // The time stands in this test: only the stop ends a wait. Between the searches:
    behave(Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::hangs});
    mapping.start(make_settings());
    ASSERT_TRUE(router.wait_until([](const Fake_router::State& state) -> bool { return count(state, "search") > 0; }));
    stop();

    // While the router holds a request: the wait ends all the same
    {
        Port_mapping other{router.get_clock()};
        behave(Router_behavior{.nat_pmp = Protocol::garbage, .upnp = Protocol::answers, .soap = Protocol::hangs});
        other.start(make_settings());
        ASSERT_TRUE(router.wait_until([](const Fake_router::State& state) -> bool { return count(state, "GetExternalIPAddress") > 0; }));
    }
    behave(c_upnp);

    // At any moment: what was opened is closed
    for (int i = 0; i < 20; ++i) {
        mapping.start(make_settings());
        const std::ptrdiff_t wanted = static_cast<std::ptrdiff_t>(router.get_state().requests.size()) + 5 + (i % 10);
        static_cast<void>(router.wait_until([wanted](const Fake_router::State& state) -> bool {
            return (static_cast<std::ptrdiff_t>(state.requests.size()) >= wanted) || !state.entries.empty();
        }));
        stop();
        EXPECT_TRUE(router.get_state().entries.empty()) << i;
    }
}
