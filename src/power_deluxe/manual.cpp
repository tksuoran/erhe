#include "manual.hpp"

#include "android_activity.hpp"
#include "power_deluxe_log.hpp"

#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_window/browser.hpp"

#include <system_error>

namespace power_deluxe {

Manual::Manual(const Run_kind run_kind)
    : m_is_automated{is_automated_run(run_kind)}
{
    std::error_code error;
    m_path     = std::filesystem::absolute(erhe::file::get_resource_path("doc/manual.html"), error);
    m_is_there = !error && std::filesystem::is_regular_file(m_path, error);
    m_url      = erhe::window::make_file_url(m_path);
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
    if (!show_manual(erhe::file::to_string(m_path))) {
        static_cast<void>(erhe::window::open_file_in_browser(m_path)); // logs a failure
    }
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

} // namespace power_deluxe
