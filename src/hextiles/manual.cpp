#include "manual.hpp"

#include "file_util.hpp"
#include "hextiles_log.hpp"

#include "erhe_file/program_directories.hpp"

#if defined(ERHE_WINDOW_LIBRARY_SDL)
#   include <SDL3/SDL_error.h>
#   include <SDL3/SDL_misc.h>
#endif

#include <filesystem>
#include <system_error>

namespace hextiles {

Manual::Manual(const Run_kind run_kind)
    : m_is_automated{is_automated_run(run_kind)}
{
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    std::error_code             error;
    const std::filesystem::path path = std::filesystem::absolute(erhe::file::get_resource_path("doc/manual.html"), error);
    m_is_there = !error && std::filesystem::is_regular_file(path, error);
    m_url      = make_file_url(path);
#endif
}

void Manual::open()
{
    if (!m_is_there) {
        return;
    }
    ++m_open_count;
    if (m_is_automated) {
        log_startup->info("An automated run does not open {}", m_url);
        return;
    }
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    if (!SDL_OpenURL(m_url.c_str())) {
        log_startup->error("The browser does not open {}: {}", m_url, SDL_GetError());
    }
#endif
}

auto Manual::is_there() const -> bool
{
    return m_is_there;
}

auto Manual::get_tooltip() const -> const char*
{
    return m_is_there ? "Opens the manual in your browser" : "This copy of the game has no manual; the download has one";
}

auto Manual::get_url() const -> const std::string&
{
    return m_url;
}

auto Manual::get_open_count() const -> int
{
    return m_open_count;
}

} // namespace hextiles
