#include "erhe_window/browser.hpp"
#include "erhe_window/window_log.hpp"

#include <fmt/format.h>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_error.h>
#   include <SDL3/SDL_misc.h>
#endif

#include <iterator>
#include <string_view>

namespace erhe::window {

auto make_file_url(const std::filesystem::path& path) -> std::string
{
    const std::u8string text = path.generic_u8string(); // "/a/b", "C:/a/b" or "//server/a"
    std::string         url  = text.starts_with(u8"//") ? "file:" : (text.starts_with(u8'/') ? "file://" : "file:///");
    for (const char8_t c : text) {
        const bool is_plain =
            ((c >= u8'a') && (c <= u8'z')) || ((c >= u8'A') && (c <= u8'Z')) || ((c >= u8'0') && (c <= u8'9')) ||
            (std::u8string_view{u8"/:-_.~"}.find(c) != std::u8string_view::npos);
        if (is_plain) {
            url.push_back(static_cast<char>(c));
        } else {
            fmt::format_to(std::back_inserter(url), "%{:02X}", static_cast<unsigned int>(c));
        }
    }
    return url;
}

auto open_file_in_browser(const std::filesystem::path& path) -> Open_file_result
{
    const std::string url = make_file_url(path);
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    if (SDL_OpenURL(url.c_str())) {
        return Open_file_result::opened;
    }
    log_window->error("The browser does not open {}: {}", url, SDL_GetError());
#else
    log_window->error("This window library can not open {} in a browser", url);
#endif
    return Open_file_result::not_opened;
}

} // namespace erhe::window
