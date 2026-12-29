#include "connection_store.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace power_deluxe::test {

namespace {

[[nodiscard]] auto has_notice() -> bool
{
    std::string text;
    return erhe::file::get_file_notice(text);
}

void dismiss_notices()
{
    while (has_notice()) {
        erhe::file::dismiss_file_notice();
    }
}

}

class Connection_store_test : public testing::Test
{
protected:
    void SetUp() override
    {
        // The name has the time, so that two test runs at once do not meet
        const long long time = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_connection_" + std::to_string(time));
        path      = directory / "state" / "connection.json";
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory);
    }

    std::filesystem::path directory;
    std::filesystem::path path;
};

TEST_F(Connection_store_test, remembers_what_was_used_last)
{
    Connection_store store{path};
    EXPECT_TRUE(store.get_settings() == Connection_settings{});
    EXPECT_FALSE(std::filesystem::exists(path)); // written on use only

    store.remember_host("J\xc3\xb6rg \"J\"", 1000, Host_access::by_invitation, Host_reach::opened_by_router, "");
    const Connection_settings hosted{.player_name = "J\xc3\xb6rg \"J\"", .host_port = 1000, .host_access = Host_access::by_invitation, .host_reach = Host_reach::opened_by_router};
    EXPECT_TRUE(store.get_settings() == hosted);
    EXPECT_TRUE(Connection_store{path}.get_settings() == hosted);

    store.remember_join("Ann", "example.org", 2000);
    const Connection_settings joined{.player_name = "Ann", .address = "example.org", .port = 2000, .host_port = 1000, .host_access = Host_access::by_invitation, .host_reach = Host_reach::opened_by_router};
    EXPECT_TRUE(Connection_store{path}.get_settings() == joined);
}

TEST_F(Connection_store_test, remembers_the_public_address_also_while_it_is_not_used)
{
    Connection_store store{path};
    store.remember_host("Ann", 1000, Host_access::by_invitation, Host_reach::forwarded_by_hand, "game.example.org:40000");
    Connection_settings expected{.player_name = "Ann", .host_port = 1000, .host_access = Host_access::by_invitation, .host_reach = Host_reach::forwarded_by_hand, .public_address = "game.example.org:40000"};
    EXPECT_TRUE(Connection_store{path}.get_settings() == expected);

    store.remember_host("Ann", 1000, Host_access::by_invitation, Host_reach::opened_by_router, "game.example.org:40000");
    expected.host_reach = Host_reach::opened_by_router;
    EXPECT_TRUE(Connection_store{path}.get_settings() == expected);

    store.remember_host("Ann", 1000, Host_access::by_invitation, Host_reach::opened_by_router, "no address");
    expected.public_address.reset();
    EXPECT_TRUE(Connection_store{path}.get_settings() == expected);
}

TEST_F(Connection_store_test, the_reach_of_older_files_keeps_its_meaning)
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream{path} << "{\"open_to_internet\":true}";
    EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{.host_reach = Host_reach::opened_by_router});
    std::ofstream{path} << "{\"open_to_internet\":false}";
    EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{.host_reach = Host_reach::local_network});
    std::ofstream{path} << "{\"open_to_internet\":true,\"forwarded_by_hand\":true}"; // only by hand in the file: nothing is opened
    EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{.host_reach = Host_reach::forwarded_by_hand});
}

TEST_F(Connection_store_test, two_programs_keep_what_the_other_has_stored)
{
    Connection_store first {path};
    Connection_store second{path};
    first .remember_host("Ann", 1000, Host_access::open, Host_reach::local_network, "");
    second.remember_join("Bob", "127.0.0.1", 2000);
    const Connection_settings both{.player_name = "Bob", .address = "127.0.0.1", .port = 2000, .host_port = 1000, .host_access = Host_access::open, .host_reach = Host_reach::local_network};
    EXPECT_TRUE(Connection_store{path}.get_settings() == both);
}

TEST_F(Connection_store_test, what_can_not_be_used_is_ignored)
{
    std::filesystem::create_directories(path.parent_path());
    for (const std::string& text : {"", "{", "[]", "{\"name\":1,\"address\":[],\"port\":\"1\",\"host_port\":1.5,\"require_invitation\":1,\"open_to_internet\":\"true\",\"forwarded_by_hand\":1,\"public_address\":\"[::1]:5\"}", "{\"name\":\" Ann\",\"address\":\"\",\"port\":0,\"host_port\":65536}"}) {
        std::ofstream{path} << text;
        EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{}) << text;
    }
    std::ofstream{path} << "{\"name\":\"Ann\",\"port\":99999999999}";
    EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{.player_name = "Ann"});
}

TEST_F(Connection_store_test, a_file_of_a_newer_version_is_read_and_not_written)
{
    dismiss_notices();
    const std::string text = "{\"version\":99,\"name\":\"Ann\",\"port\":\"any\",\"new\":1}";
    std::filesystem::create_directories(path.parent_path());
    std::ofstream{path} << text;
    Connection_store store{path};
    EXPECT_EQ(store.get_settings().player_name, "Ann");
    EXPECT_FALSE(store.get_settings().port.has_value());
    EXPECT_TRUE(has_notice());
    store.remember_join("Bob", "example.org", 2000);
    EXPECT_EQ(store.get_settings().player_name, "Bob");
    store.remember_host("Bob", 1000, Host_access::open, Host_reach::local_network, "");
    EXPECT_EQ(erhe::file::read("test", path).value_or(""), text);
    dismiss_notices();
}

TEST_F(Connection_store_test, a_damaged_file_is_reported_once)
{
    std::filesystem::create_directories(path.parent_path());
    const std::string text = "{\"name\":\"Ann\",\"port\":\"x\"}";
    std::ofstream{path} << text;
    dismiss_notices();
    static_cast<void>(Connection_store{path, Settings_repair::none});
    EXPECT_TRUE(has_notice());
    EXPECT_EQ(erhe::file::read("test", path).value_or(""), text) << "an automated run leaves the file";

    dismiss_notices();
    static_cast<void>(Connection_store{path});
    EXPECT_TRUE(has_notice());
    dismiss_notices();
    EXPECT_TRUE(Connection_store{path}.get_settings() == Connection_settings{.player_name = "Ann"}) << "what is right is kept";
    EXPECT_FALSE(has_notice());
}

} // namespace power_deluxe::test
