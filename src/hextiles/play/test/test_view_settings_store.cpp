#include "view_settings_store.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace hextiles::test {

TEST(View_settings_store, keeps_the_settings_and_ignores_what_it_can_not_read)
{
    const long long             time      = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory = std::filesystem::path{testing::TempDir()} / ("hextiles_view_" + std::to_string(time));
    const std::filesystem::path path      = directory / "state" / "view.json";
    View_settings_store store{path};
    EXPECT_EQ(store.get().animation, Animation_mode::on);
    EXPECT_EQ(store.get().selection, Selection_style::pulse);
    store.set(store.get());
    EXPECT_FALSE(std::filesystem::exists(path)); // written on a change only

    const View_settings changed{.animation = Animation_mode::off, .selection = Selection_style::blink};
    store.set(changed);
    EXPECT_TRUE(View_settings_store{path}.get() == changed);
    for (const std::string& text : {"", "{", "[]", "{\"animation\":1,\"selection\":false}", "{\"selection\":\"?\"}"}) {
        std::ofstream{path} << text;
        EXPECT_TRUE(View_settings_store{path}.get() == View_settings{}) << text;
    }
    std::filesystem::remove_all(directory);
}

} // namespace hextiles::test
