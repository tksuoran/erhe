#include "read_message_store.hpp"

#include "protocol.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace power_deluxe::test {

class Read_message_store_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const long long time = std::chrono::steady_clock::now().time_since_epoch().count(); // two test runs at once do not meet
        directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_read_messages_" + std::to_string(time));
        path      = directory / "state" / "read_messages.json";
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory);
    }

    std::filesystem::path directory;
    std::filesystem::path path;
};

TEST_F(Read_message_store_test, a_mark_is_of_one_message_of_one_player)
{
    const std::vector<std::string> names{"Ann", "Bob"};
    const Player_message           message{.number = 3, .sender = 0, .receiver = 1, .turn = 2, .text = "hi"};
    const uint64_t                 mark = get_read_mark(names, 1, message);
    Player_message                 later = message;
    later.number = 4;
    EXPECT_EQ(mark, get_read_mark(names, 1, message));
    EXPECT_NE(mark, get_read_mark(names, 1, later));
    EXPECT_NE(mark, get_read_mark(names, 0, message));
    EXPECT_NE(mark, get_read_mark(std::vector<std::string>{"Ann", "Cid"}, 1, message));
}

TEST_F(Read_message_store_test, each_game_keeps_its_newest_mark_after_a_restart)
{
    Read_message_store first {path};
    Read_message_store second{path}; // another program
    first .replace(0, 10);
    second.replace(0, 20);
    first .replace(10, 11);
    const Read_message_store restarted{path};
    EXPECT_FALSE(restarted.has(10));
    EXPECT_TRUE (restarted.has(11));
    EXPECT_TRUE (restarted.has(20));
    for (uint64_t mark = 100; mark < 100 + Read_message_store::max_mark_count; ++mark) {
        first.replace(0, mark);
    }
    EXPECT_FALSE(first.has(11));
    EXPECT_TRUE (first.has(100));
}

TEST_F(Read_message_store_test, a_bad_file_has_no_marks)
{
    std::filesystem::create_directories(path.parent_path());
    for (const std::string text : {"", "{", "[]", "{\"marks\":1}", "{\"marks\":[\"a\",-1,1.5]}"}) {
        std::ofstream{path} << text;
        Read_message_store store{path};
        EXPECT_FALSE(store.has(1)) << text;
        store.replace(0, 1);
        EXPECT_TRUE(Read_message_store{path}.has(1)) << text;
    }
}

} // namespace power_deluxe::test
