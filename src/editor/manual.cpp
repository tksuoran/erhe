#include "manual.hpp"

#include "ai_driver.hpp"
#include "editor_log.hpp"

#include "erhe_file/program_directories.hpp"
#include "erhe_window/browser.hpp"
#include "erhe_window/window.hpp"

#include <system_error>

namespace editor {

Manual::Manual()
{
    std::error_code error;
    m_path     = std::filesystem::absolute(erhe::file::get_resource_path("doc/manual.html"), error);
    m_is_there = !error && std::filesystem::is_regular_file(m_path, error);
    m_url      = erhe::window::make_file_url(m_path);
}

void Manual::open(const erhe::window::Context_window& context_window)
{
    if (!m_is_there) {
        return;
    }
    ++m_open_count;
    if (context_window.is_headless() || is_ai_driver() || is_automated_test_run()) {
        log_startup->info("An unattended run does not open {}", m_url);
        return;
    }
    static_cast<void>(erhe::window::open_file_in_browser(m_path)); // logs a failure
}

auto Manual::is_there() const -> bool
{
    return m_is_there;
}

auto Manual::get_tooltip() const -> const char*
{
    return m_is_there ? "Opens the manual in your browser" : "This copy of the editor has no manual; a download has the manual";
}

auto Manual::get_url() const -> const std::string&
{
    return m_url;
}

auto Manual::get_open_count() const -> int
{
    return m_open_count;
}

}
