#include "view_settings_store.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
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

TEST(View_settings_store, keeps_the_settings_and_ignores_what_it_can_not_read)
{
    const long long             time      = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_view_" + std::to_string(time));
    const std::filesystem::path path      = directory / "state" / "view.json";
    View_settings_store store{path};
    EXPECT_EQ(store.get().animation, Animation_mode::on);
    EXPECT_EQ(store.get().selection, Selection_style::pulse);
    EXPECT_EQ(store.get().sound, Sound_mode::on);
    EXPECT_EQ(store.get().move_marks,  Mark_display::on);
    EXPECT_EQ(store.get().health_bars, Mark_display::on);
    EXPECT_EQ(store.get().fuel_range,  Mark_display::on);
    EXPECT_EQ(store.get().production,  Mark_display::on);
    EXPECT_EQ(store.get().city_names,  Mark_display::on);
    EXPECT_EQ(store.get().grid,        Grid_display::off);
    EXPECT_EQ(store.get().svg_icons,   Mark_display::on);
    EXPECT_EQ(store.get().tile_set,    default_tile_set);
    store.set(store.get());
    store.save();
    EXPECT_FALSE(std::filesystem::exists(path)); // written on a change only

    const View_settings changed{.animation = Animation_mode::off, .selection = Selection_style::blink, .sound = Sound_mode::off, .volume = 35, .press_vibration = Press_vibration::off, .vibration_strength = 80, .move_marks = Mark_display::off, .health_bars = Mark_display::on, .fuel_range = Mark_display::off, .production = Mark_display::off, .city_names = Mark_display::off, .grid = Grid_display::second, .svg_icons = Mark_display::off, .recap_start = Recap_start::by_hand, .recap_speed = Recap_speed::half, .ui_font_size = 18.5f, .tile_set = "painted"};
    store.set(changed);
    EXPECT_TRUE(store.get() == changed);
    EXPECT_FALSE(std::filesystem::exists(path));
    store.save();
    EXPECT_TRUE(View_settings_store{path}.get() == changed);
    for (const std::string& text : {"", "{", "[]", "{\"animation\":1,\"selection\":false}", "{\"selection\":\"?\"}", "{\"sound\":1,\"volume\":\"9\"}", "{\"recap_speed\":2,\"play_recap_at_turn_start\":1}", "{\"recap_speed\":\"?\"}", "{\"ui_font_size\":\"18\"}", "{\"health_bars\":0,\"fuel_range\":\"off\"}", "{\"tile_set\":1}", "{\"tile_set\":\"\"}"}) {
        std::ofstream{path} << text;
        EXPECT_TRUE(View_settings_store{path}.get() == View_settings{}) << text;
    }
    std::ofstream{path} << "{\"volume\":1000}";
    EXPECT_EQ(View_settings_store{path}.get().volume, 100);
    std::ofstream{path} << "{\"vibration_strength\":0}";
    EXPECT_EQ(View_settings_store{path}.get().vibration_strength, least_vibration_strength);
    std::ofstream{path} << "{\"ui_font_size\":1}";
    EXPECT_EQ(View_settings_store{path}.get().ui_font_size, smallest_ui_font_size);
    std::filesystem::remove_all(directory);
}

TEST(View_settings_store, a_damaged_file_is_kept_beside_the_new_one)
{
    const long long             time      = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_view_damaged_" + std::to_string(time));
    const std::filesystem::path path      = directory / "view.json";
    std::filesystem::create_directories(directory);
    const std::string text = "{\"volume\":\"9\",\"ui_font_size\":19}";
    std::ofstream{path} << text;

    View_settings_store store{path};
    EXPECT_EQ(store.get().ui_font_size, 19.0f) << "the value that is right is used";
    View_settings settings = store.get();
    settings.volume = 12;
    store.set(settings);
    store.save();
    EXPECT_EQ(View_settings_store{path}.get().volume, 12);

    std::ifstream     stream{directory / "view.json.damaged"};
    const std::string kept{std::istreambuf_iterator<char>{stream}, {}};
    EXPECT_EQ(kept, text);
    stream.close();
    std::filesystem::remove_all(directory);
}

TEST(View_settings_store, a_file_of_a_newer_version_is_read_and_not_written)
{
    dismiss_notices();
    const long long             time      = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_view_newer_" + std::to_string(time));
    const std::filesystem::path path      = directory / "view.json";
    const std::string           text      = "{\"version\":99,\"volume\":35,\"sound\":\"surround\",\"new\":1}";
    std::filesystem::create_directories(directory);
    std::ofstream{path} << text;
    View_settings_store store{path};
    EXPECT_EQ(store.get().volume, 35);
    EXPECT_EQ(store.get().sound,  Sound_mode::on);
    EXPECT_TRUE(has_notice());
    dismiss_notices();
    View_settings changed = store.get();
    changed.volume = 70;
    store.set(changed);
    store.save();
    EXPECT_EQ(store.get().volume, 70);
    EXPECT_EQ(erhe::file::read("test", path).value_or(""), text);
    EXPECT_FALSE(std::filesystem::exists(path.string() + ".damaged"));
    std::filesystem::remove_all(directory);
}

TEST(View_settings_store, a_damaged_file_is_reported_once)
{
    const long long             time      = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_view_once_" + std::to_string(time));
    const std::filesystem::path path      = directory / "view.json";
    std::filesystem::create_directories(directory);
    for (const std::string& text : {"", "{", "{\"volume\":\"9\",\"ui_font_size\":19}"}) {
        std::ofstream{path} << text;
        dismiss_notices();
        const View_settings read_by_automated_run = View_settings_store{path, Settings_repair::none}.get();
        EXPECT_TRUE(has_notice()) << text;
        EXPECT_EQ(erhe::file::read("test", path).value_or(""), text) << "an automated run leaves the file";

        dismiss_notices();
        const View_settings read = View_settings_store{path}.get();
        EXPECT_TRUE(has_notice()) << text;
        EXPECT_TRUE(read == read_by_automated_run) << text;
        dismiss_notices();
        EXPECT_TRUE(View_settings_store{path}.get() == read) << text;
        EXPECT_FALSE(has_notice()) << text;
    }
    std::filesystem::remove_all(directory);
}

} // namespace power_deluxe::test
