#include "host_key_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace power_deluxe::test {

class Host_key_store_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const long long time = std::chrono::steady_clock::now().time_since_epoch().count(); // two test runs at once do not meet
        directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_host_keys_" + std::to_string(time)) / "keys";
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory.parent_path());
    }

    std::filesystem::path directory;
};

TEST_F(Host_key_store_test, each_recording_has_its_key_after_a_restart)
{
    const std::optional<erhe::net::Shared_key> a = erhe::net::Shared_key::make_random();
    const std::optional<erhe::net::Shared_key> b = erhe::net::Shared_key::make_random();
    ASSERT_TRUE(a.has_value() && b.has_value());
    {
        Host_key_store store{directory};
        EXPECT_FALSE(store.find("games/a.jsonl").has_value());
        store.save("games/a.jsonl", a.value());
        store.save("games/b.jsonl", b.value());
    }
    const Host_key_store restarted{directory};
    EXPECT_TRUE(restarted.find("elsewhere/a.jsonl") == a);
    EXPECT_TRUE(restarted.find("games/b.jsonl") == b);
    EXPECT_FALSE(restarted.find("games/c.jsonl").has_value());
#if !defined(_WIN32) // it has no such bits: the directory inherits its access list
    const std::filesystem::perms others = std::filesystem::perms::others_all | std::filesystem::perms::group_all;
    EXPECT_EQ(std::filesystem::status(directory).permissions() & others, std::filesystem::perms::none);
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
        EXPECT_EQ(entry.status().permissions() & others, std::filesystem::perms::none);
    }
#endif
}

TEST_F(Host_key_store_test, a_bad_file_is_no_key_and_old_ones_are_removed)
{
    const std::optional<erhe::net::Shared_key> key = erhe::net::Shared_key::make_random();
    ASSERT_TRUE(key.has_value());
    Host_key_store store{directory};
    for (std::size_t i = 0; i < Host_key_store::max_key_count + 3; ++i) {
        store.save(std::to_string(i) + ".jsonl", key.value());
        for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
            std::filesystem::last_write_time(entry.path(), entry.last_write_time() - std::chrono::hours{1});
        }
    }
    EXPECT_EQ(static_cast<std::size_t>(std::distance(std::filesystem::directory_iterator{directory}, std::filesystem::directory_iterator{})), Host_key_store::max_key_count);
    EXPECT_FALSE(store.find("0.jsonl").has_value());
    EXPECT_TRUE (store.find("5.jsonl").has_value());
    std::ofstream{directory / "5.jsonl.key"} << "0123";
    EXPECT_FALSE(store.find("5.jsonl").has_value());
}

} // namespace power_deluxe::test
