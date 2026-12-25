#include "erhe_window/window.hpp"

#include <fmt/format.h>

namespace erhe::window {

auto format_window_title(const char* window_name) -> std::string
{
    const char* month_name[] = {
        "January",
        "February",
        "March",
        "April",
        "May",
        "June",
        "July",
        "August",
        "September",
        "October",
        "November",
        "December"
    };

    const time_t now = time(0);
    tm* l = localtime(&now);
    return fmt::format(
        "{} {} {}. {}",
        window_name,
        month_name[l->tm_mon],
        l->tm_mday,
        1900 + l->tm_year
    );
}

auto format_window_title(const char* window_name, std::string_view backend_info) -> std::string
{
    if (backend_info.empty()) {
        return format_window_title(window_name);
    }
    const std::string decorated = fmt::format("{} - {}", window_name, backend_info);
    return format_window_title(decorated.c_str());
}

}
