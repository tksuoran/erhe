#include "file_util.hpp"

#include <gtest/gtest.h>

#include <filesystem>

namespace hextiles {

TEST(File_util, a_path_becomes_an_address_for_a_browser)
{
    EXPECT_EQ(make_file_url("/opt/hextiles-0.1/manual.html"),               "file:///opt/hextiles-0.1/manual.html");
    EXPECT_EQ(make_file_url("/a b/50%/#1?/manual.html"),                    "file:///a%20b/50%25/%231%3F/manual.html");
    EXPECT_EQ(make_file_url("C:/Games/manual.html"),                        "file:///C:/Games/manual.html");
    EXPECT_EQ(make_file_url(std::filesystem::path{u8"/p\u00e4/manual.html"}), "file:///p%C3%A4/manual.html");
#if defined(_WIN32) // elsewhere // is the same as /
    EXPECT_EQ(make_file_url("//server/games/manual.html"),                  "file://server/games/manual.html");
#endif
}

} // namespace hextiles
