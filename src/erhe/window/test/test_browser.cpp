#include "erhe_window/browser.hpp"

#include <gtest/gtest.h>

#include <filesystem>

using erhe::window::make_file_url;

TEST(Browser_test, file_url_encodes_what_an_address_can_not_hold)
{
    EXPECT_EQ(make_file_url("/opt/power_deluxe-0.1/manual.html"),               "file:///opt/power_deluxe-0.1/manual.html");
    EXPECT_EQ(make_file_url("/a b/50%/#1?/manual.html"),                    "file:///a%20b/50%25/%231%3F/manual.html");
    EXPECT_EQ(make_file_url("C:/Games/manual.html"),                        "file:///C:/Games/manual.html");
    EXPECT_EQ(make_file_url(std::filesystem::path{u8"/p\u00e4/manual.html"}), "file:///p%C3%A4/manual.html");
#if defined(_WIN32) // elsewhere // is the same as /
    EXPECT_EQ(make_file_url("//server/games/manual.html"),                  "file://server/games/manual.html");
#endif
}
