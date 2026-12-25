#include "demo_params_serialization.hpp"
#include "settings_serialization.hpp"

#include <erhe_codegen/config_io.hpp>
#include <erhe_file/damaged_file.hpp>
#include <erhe_file/file.hpp>

#include "test_check.hpp"

#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

class Fixture
{
public:
    Fixture()
        : directory{std::filesystem::temp_directory_path() / "erhe_codegen_test_damaged"}
        , path     {(directory / "params.json").string()}
    {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
        std::filesystem::create_directories(directory);
        std::string notice;
        while (erhe::file::get_file_notice(notice)) {
            erhe::file::dismiss_file_notice();
        }
    }
    ~Fixture()
    {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }

    void write(const std::string& text) const
    {
        CODEGEN_TEST_CHECK(erhe::file::write_file_via_temp(path, text));
    }
    [[nodiscard]] auto get_copy() const -> std::string
    {
        return std::filesystem::exists(path + ".damaged") ? erhe::file::read("test", path + ".damaged").value_or("") : std::string{};
    }
    [[nodiscard]] static auto get_notice() -> std::string
    {
        std::string notice;
        return erhe::file::get_file_notice(notice) ? notice : std::string{};
    }

    std::filesystem::path directory;
    std::string           path;
};

const float c_default_scale = Demo_params{}.scale;

void test_good_file_is_not_reported()
{
    std::printf("test_good_file_is_not_reported... ");
    const Fixture fixture;
    Demo_params params{};
    CODEGEN_TEST_CHECK(erhe::codegen::load_config<Demo_params>(fixture.path).scale == c_default_scale); // no file
    params.scale = 3.25f;
    CODEGEN_TEST_CHECK(erhe::codegen::save_config(params, fixture.path));
    CODEGEN_TEST_CHECK(erhe::codegen::load_config<Demo_params>(fixture.path).scale == 3.25f);
    CODEGEN_TEST_CHECK(Fixture::get_notice().empty());
    CODEGEN_TEST_CHECK(fixture.get_copy().empty());
    std::printf("PASSED\n");
}

// Text that is not well formed is not read at all, whatever comes before the damage.
void test_malformed_file_is_kept()
{
    std::printf("test_malformed_file_is_kept... ");
    for (const char* const text : {
        "x{ \"_version\": 2, \"scale\": 3.25 }",
        "{ \"_version\": 2, \"scale\": 3.25",
        "{ \"_version\": 2, \"scale\": 3.25 \"a\" }",
        "[ 1 ]"
    }) {
        const Fixture fixture;
        fixture.write(text);
        const Demo_params params = erhe::codegen::load_config<Demo_params>(fixture.path);
        CODEGEN_TEST_CHECK(params.scale == c_default_scale);
        CODEGEN_TEST_CHECK(erhe::codegen::save_config(params, fixture.path));
        CODEGEN_TEST_CHECK(fixture.get_copy() == text);
        CODEGEN_TEST_CHECK(Fixture::get_notice().find("params.json.damaged") != std::string::npos);
    }
    std::printf("PASSED\n");
}

void test_wrong_values_keep_the_right_ones()
{
    std::printf("test_wrong_values_keep_the_right_ones... ");
    const Fixture     fixture;
    const std::string text = R"({ "_version": 3, "window_width": "wide", "window_height": 99999999999, "fullscreen": true, "render_scale": [1], "username": null })";
    fixture.write(text);
    const Settings settings = erhe::codegen::load_config<Settings>(fixture.path);
    CODEGEN_TEST_CHECK(settings.window_width  == Settings{}.window_width);
    CODEGEN_TEST_CHECK(settings.window_height == Settings{}.window_height);
    CODEGEN_TEST_CHECK(settings.fullscreen);
    CODEGEN_TEST_CHECK(fixture.get_copy() == text);
    const std::string notice = Fixture::get_notice();
    CODEGEN_TEST_CHECK(notice.find("window_width, window_height, render_scale") != std::string::npos);
    CODEGEN_TEST_CHECK(notice.find("username") == std::string::npos); // null is no value
    std::printf("PASSED\n");
}

void test_float_out_of_range_keeps_the_default()
{
    std::printf("test_float_out_of_range_keeps_the_default... ");
    const Fixture fixture;
    fixture.write(R"({ "scale": -7.5e+299 })");
    const Demo_params params = erhe::codegen::load_config<Demo_params>(fixture.path);
    CODEGEN_TEST_CHECK(params.scale == c_default_scale);
    CODEGEN_TEST_CHECK(Fixture::get_notice().find("scale") != std::string::npos);
    std::printf("PASSED\n");
}

void test_empty_file_and_read_only()
{
    std::printf("test_empty_file_and_read_only... ");
    const Fixture fixture;
    fixture.write("");
    CODEGEN_TEST_CHECK(erhe::codegen::load_config<Demo_params>(fixture.path).scale == c_default_scale);
    CODEGEN_TEST_CHECK(Fixture::get_notice().find("empty") != std::string::npos);
    fixture.write("{");
    erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
    CODEGEN_TEST_CHECK(erhe::codegen::load_config<Demo_params>(fixture.path).scale == c_default_scale);
    CODEGEN_TEST_CHECK(!erhe::codegen::save_config(Demo_params{}, fixture.path));
    erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_write);
    CODEGEN_TEST_CHECK(fixture.get_copy().empty());
    std::printf("PASSED\n");
}

void test_load_and_repair()
{
    std::printf("test_load_and_repair... ");
    const Fixture fixture;
    CODEGEN_TEST_CHECK(erhe::codegen::load_and_repair_config<Settings>(fixture.path).window_width == Settings{}.window_width);
    CODEGEN_TEST_CHECK(!std::filesystem::exists(fixture.path)); // no file, none is made
    const std::string text = R"({ "_version": 3, "window_width": "wide", "fullscreen": true })";
    fixture.write(text);
    CODEGEN_TEST_CHECK(erhe::codegen::load_and_repair_config<Settings>(fixture.path).fullscreen);
    CODEGEN_TEST_CHECK(fixture.get_copy() == text);
    CODEGEN_TEST_CHECK(!Fixture::get_notice().empty());
    erhe::file::dismiss_file_notice();
    CODEGEN_TEST_CHECK(erhe::codegen::load_and_repair_config<Settings>(fixture.path).fullscreen);
    CODEGEN_TEST_CHECK(Fixture::get_notice().empty()); // told once
    std::printf("PASSED\n");
}

// A file that was reported is saved once by its owner, and not reported again
void test_needs_save()
{
    std::printf("test_needs_save... ");
    for (const char* const text : {
        "",
        "{ \"_version\": 3,",
        "[ 1 ]",
        R"({ "_version": 3, "window_width": "wide", "fullscreen": true })"
    }) {
        const Fixture fixture;
        fixture.write(text);
        bool           needs_save = false;
        const Settings settings   = erhe::codegen::load_config<Settings>(fixture.path, &needs_save);
        CODEGEN_TEST_CHECK(needs_save);
        CODEGEN_TEST_CHECK(!Fixture::get_notice().empty());
        CODEGEN_TEST_CHECK(erhe::codegen::save_config(settings, fixture.path));
        erhe::file::dismiss_file_notice();
        const Settings again = erhe::codegen::load_config<Settings>(fixture.path, &needs_save);
        CODEGEN_TEST_CHECK(!needs_save);
        CODEGEN_TEST_CHECK(Fixture::get_notice().empty());
        CODEGEN_TEST_CHECK(again.fullscreen == settings.fullscreen);
    }

    // No copy keeps the content of a read-only run
    const Fixture fixture;
    fixture.write("{");
    bool needs_save = true;
    erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_only);
    static_cast<void>(erhe::codegen::load_config<Settings>(fixture.path, &needs_save));
    erhe::codegen::set_config_persistence(erhe::codegen::Config_persistence::read_write);
    CODEGEN_TEST_CHECK(!needs_save);
    std::printf("PASSED\n");
}

// A newer version of the program wrote it: what this one can read is read, and the file stays as it is
void test_newer_file_is_left_alone()
{
    std::printf("test_newer_file_is_left_alone... ");
    for (const char* const text : {
        R"({ "_version": 99, "window_width": 1234, "fullscreen": true, "a_new_field": [1] })",
        R"({ "_version": 99, "window_width": 1234, "fullscreen": true, "render_scale": "a new type" })"
    }) {
        const Fixture fixture;
        fixture.write(text);
        bool     needs_save = true;
        Settings settings   = erhe::codegen::load_config<Settings>(fixture.path, &needs_save);
        CODEGEN_TEST_CHECK(!needs_save);
        CODEGEN_TEST_CHECK(settings.window_width == 1234);
        CODEGEN_TEST_CHECK(settings.fullscreen);
        CODEGEN_TEST_CHECK(settings.render_scale == Settings{}.render_scale);
        CODEGEN_TEST_CHECK(Fixture::get_notice().find("newer version") != std::string::npos);
        CODEGEN_TEST_CHECK(erhe::codegen::load_and_repair_config<Settings>(fixture.path).window_width == 1234);
        settings.window_width = 5;
        CODEGEN_TEST_CHECK(!erhe::codegen::save_config(settings, fixture.path));
        CODEGEN_TEST_CHECK(fixture.get_copy().empty());
        CODEGEN_TEST_CHECK(erhe::file::read("test", fixture.path).value_or("") == text);

        // The next file at the same path is this program's again
        fixture.write(R"({ "_version": 3, "window_width": 7 })");
        CODEGEN_TEST_CHECK(erhe::codegen::load_config<Settings>(fixture.path).window_width == 7);
        CODEGEN_TEST_CHECK(erhe::codegen::save_config(settings, fixture.path));
    }
    std::printf("PASSED\n");
}

} // namespace

void run_damaged_config_tests()
{
    test_good_file_is_not_reported();
    test_malformed_file_is_kept();
    test_wrong_values_keep_the_right_ones();
    test_float_out_of_range_keeps_the_default();
    test_empty_file_and_read_only();
    test_needs_save();
    test_load_and_repair();
    test_newer_file_is_left_alone();
}
