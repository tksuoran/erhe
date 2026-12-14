#include "ai_driver.hpp"

#include "erhe_window/window.hpp"

#include <cstdlib>
#include <string_view>

namespace editor {

auto is_ai_driver() -> bool
{
    static const bool s_ai_driver = []() {
        const char* const value = std::getenv("ERHE_AI_DRIVER");
        return (value != nullptr) && (value[0] == '1');
    }();
    return s_ai_driver;
}

auto is_deterministic_clock() -> bool
{
    static const bool s_deterministic_clock = []() {
        const char* const value = std::getenv("ERHE_DETERMINISTIC_CLOCK");
        return (value != nullptr) && (value[0] == '1');
    }();
    return s_deterministic_clock;
}

auto is_default_layout() -> bool
{
    static const bool s_default_layout = []() {
        const char* const value = std::getenv("ERHE_DEFAULT_LAYOUT");
        return (value != nullptr) && (value[0] == '1');
    }();
    return s_default_layout;
}

auto is_automated_test_run() -> bool
{
    static const bool s_automated_test_run = []() {
        const char* const value = std::getenv("ERHE_AUTOMATED_TEST");
        return (value != nullptr) && (value[0] == '1');
    }();
    return s_automated_test_run;
}

namespace {

constexpr std::string_view c_automated_test_title_prefix{"[AUTOMATED TEST - input ignored] "};

}

auto get_automated_test_mode(const erhe::window::Context_window& context_window) -> Automated_test_mode
{
    return (context_window.get_device_input() == erhe::window::Device_input::ignore) ? Automated_test_mode::on : Automated_test_mode::off;
}

void set_editor_window_title(erhe::window::Context_window& context_window, const std::string& title)
{
    const bool        is_marked = title.starts_with(c_automated_test_title_prefix);
    const std::string plain     = is_marked ? title.substr(c_automated_test_title_prefix.size()) : title;
    const bool        is_on     = (get_automated_test_mode(context_window) == Automated_test_mode::on);
    context_window.set_title(is_on ? (std::string{c_automated_test_title_prefix} + plain) : plain);
}

void set_automated_test_mode(erhe::window::Context_window& context_window, const Automated_test_mode mode)
{
    context_window.set_device_input((mode == Automated_test_mode::on) ? erhe::window::Device_input::ignore : erhe::window::Device_input::accept);
    set_editor_window_title(context_window, std::string{context_window.get_window_configuration().title});
}

}
