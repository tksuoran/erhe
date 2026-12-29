#include "internet_port.hpp"
#include "session_fixture.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <optional>

using erhe::net::Port_mapping_failure;
using erhe::net::Port_mapping_state;
using erhe::net::Port_mapping_status;
using erhe::net::Router_access;
using erhe::net::Test_router;

namespace power_deluxe::test {

TEST(Router_settings, only_a_person_reaches_the_router_of_the_network)
{
    const Router_settings nobody;
    ASSERT_EQ(nobody.access, Router_access::test_router_only);
    ASSERT_FALSE(nobody.test_router.has_value());

    EXPECT_EQ(make_router_settings(Run_kind::by_a_person, nullptr, nullptr).access, Router_access::router_of_network);
    EXPECT_EQ(make_router_settings(Run_kind::by_a_person, "0",     nullptr).access, Router_access::router_of_network);
    EXPECT_EQ(make_router_settings(Run_kind::by_a_person, "1",     nullptr), nobody);
    EXPECT_EQ(make_router_settings(Run_kind::automated,   nullptr, nullptr), nobody);
    EXPECT_EQ(make_router_settings(Run_kind::automated,   "0",     nullptr), nobody);
    for (const Run_kind run_kind : {Run_kind::by_a_person, Run_kind::automated}) {
        EXPECT_EQ(make_router_settings(run_kind, nullptr, "1000,2000"),   (Router_settings{.test_router = Test_router{.ssdp_port = 1000, .nat_pmp_port = 2000}}));
        EXPECT_EQ(make_router_settings(run_kind, nullptr, "1000,2000,4"), (Router_settings{.test_router = Test_router{.ssdp_port = 1000, .nat_pmp_port = 2000}, .lease = std::chrono::seconds{4}}));
        for (const char* const text : {"", ",", "1000", "1000,", "0,0", "1000,65536", "1000,2000,0", "1000,2000,3,4", "192.168.1.1", "1000, 2000", "-1,2"}) {
            EXPECT_EQ(make_router_settings(run_kind, nullptr, text), nobody) << text;
        }
    }
}

class Internet_port_test : public Session_fixture
{
protected:
    // No router is asked: it fails at once where it would ask one
    Internet_port internet_port{Router_settings{}, clock};

    [[nodiscard]] auto has_asked() -> bool
    {
        Port_mapping_status status = internet_port.get_status();
        // After close() the state is closing until the worker thread has ended its run
        EXPECT_TRUE(poll_until([this, &status]() -> bool {
            status = internet_port.get_status();
            return (status.state != Port_mapping_state::asking) && (status.state != Port_mapping_state::closing);
        }));
        EXPECT_TRUE((status.state == Port_mapping_state::closed) || (status.failure == Port_mapping_failure::no_test_router));
        return status.state == Port_mapping_state::failed;
    }
};

TEST_F(Internet_port_test, opens_for_a_host_that_listens_and_has_a_key_only)
{
    EXPECT_FALSE(internet_port.open(host, port));
    EXPECT_FALSE(has_asked());

    open(Host_settings{.reach = Host_reach::opened_by_router});
    EXPECT_FALSE(internet_port.open(host, port)) << "the host has no key";
    EXPECT_FALSE(has_asked());
    host.close();

    open(Host_settings{.access = Host_access::by_invitation});
    EXPECT_FALSE(internet_port.open(host, 0));
    EXPECT_FALSE(internet_port.open(host, 65536));
    EXPECT_FALSE(has_asked());
    EXPECT_TRUE(internet_port.open(host, port));
    EXPECT_TRUE(has_asked());
    internet_port.close();
    EXPECT_FALSE(has_asked());

    host.close();
    EXPECT_FALSE(internet_port.open(host, port)) << "the lobby is closed";
    EXPECT_FALSE(has_asked());
}

} // namespace power_deluxe::test
