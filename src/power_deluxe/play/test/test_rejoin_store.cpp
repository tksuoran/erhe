#include "rejoin_store.hpp"

#include "invitation.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace power_deluxe::test {

class Rejoin_store_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const testing::TestInfo* const info = testing::UnitTest::GetInstance()->current_test_info();
        // The name has the time, so that two test runs at once do not meet
        const long long time = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::path{testing::TempDir()} / (std::string{"power_deluxe_"} + info->name() + std::to_string(time)) / "rejoin";
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory.parent_path());
    }

    // Files written one after the other can have the same time
    void make_files_older()
    {
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
            std::filesystem::last_write_time(entry.path(), entry.last_write_time() - std::chrono::hours{1});
        }
    }

    [[nodiscard]] auto count_files() const -> int
    {
        return static_cast<int>(std::distance(std::filesystem::directory_iterator{directory}, std::filesystem::directory_iterator{}));
    }

    std::filesystem::path directory;
    Rejoin_ticket         ann{.address = "127.0.0.1", .port = 1, .player_name = "Ann",              .token = "a"};
    Rejoin_ticket         bob{.address = "127.0.0.1", .port = 1, .player_name = "../B\xc3\xb6" "b/\"", .token = "b"};
};

TEST_F(Rejoin_store_test, two_programs_keep_their_own_tickets)
{
    Rejoin_store first {directory};
    Rejoin_store second{directory};
    EXPECT_TRUE(first.get_tickets().empty());
    first .save(ann);
    make_files_older();
    second.save(bob);
    const Rejoin_store restarted{directory};
    ASSERT_EQ(restarted.get_tickets().size(), 2u);
    EXPECT_TRUE(restarted.get_tickets()[0] == bob); // the newest first
    EXPECT_TRUE(restarted.get_tickets()[1] == ann);
#if !defined(_WIN32) // it has no such bits: the directory inherits its access list
    EXPECT_EQ(std::filesystem::status(directory).permissions() & std::filesystem::perms::others_all, std::filesystem::perms::none);
#endif
}

TEST_F(Rejoin_store_test, a_later_game_replaces_the_ticket_and_an_old_one_removes_nothing)
{
    Rejoin_store store{directory};
    store.save(ann);
    Rejoin_ticket later = ann;
    later.token = "c";
    store.save(later);
    ASSERT_EQ(store.get_tickets().size(), 1u);
    EXPECT_TRUE(store.get_tickets()[0] == later);
    store.remove(ann);
    EXPECT_EQ(store.get_tickets().size(), 1u);
    store.remove(later);
    EXPECT_TRUE(store.get_tickets().empty());
    EXPECT_EQ(count_files(), 0);
    store.remove(later);
}

TEST_F(Rejoin_store_test, a_ticket_keeps_the_key_of_its_game)
{
    ann.key = erhe::net::Shared_key::make_random();
    ASSERT_TRUE(ann.key.has_value());
    Rejoin_store{directory}.save(ann);
    Rejoin_store store{directory};
    ASSERT_EQ(store.get_tickets().size(), 1u);
    EXPECT_TRUE(store.get_tickets()[0] == ann);
    store.remove(ann);
    EXPECT_EQ(count_files(), 0);
    // Not a ticket without a key
    std::ofstream{directory / "bad.json"} << "{\"address\":\"a\",\"port\":1,\"name\":\"b\",\"token\":\"c\",\"key\":\"d\"}";
    store.load();
    EXPECT_TRUE(store.get_tickets().empty());
}

TEST_F(Rejoin_store_test, bad_files_are_ignored_and_old_ones_removed)
{
    Rejoin_store store{directory};
    for (int port = 1; port <= 6; ++port) {
        ann.port = port;
        store.save(ann);
        make_files_older();
    }
    EXPECT_EQ(store.get_tickets().size(), Rejoin_store::max_ticket_count);
    EXPECT_EQ(store.get_tickets()[0].port, 6);
    EXPECT_EQ(count_files(), static_cast<int>(Rejoin_store::max_ticket_count));
    for (const std::string& text : {"", "{", "[]", "{\"address\":1}", "{\"address\":\"a\",\"port\":1,\"name\":\"b\"}"}) {
        std::ofstream{directory / "bad.json"} << text;
        store.load();
        EXPECT_EQ(store.get_tickets().size(), Rejoin_store::max_ticket_count) << text;
    }
}

} // namespace power_deluxe::test
