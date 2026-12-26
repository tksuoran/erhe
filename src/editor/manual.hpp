#pragma once

#include <filesystem>
#include <string>

namespace erhe::window { class Context_window; }

namespace editor {

// Help > Manual: doc/manual.html of a package (doc/editor/windows.md "Help menu"). Main thread.
class Manual
{
public:
    Manual(); // looks for the file, once

    void open(const erhe::window::Context_window& context_window); // an unattended run only counts

    [[nodiscard]] auto is_there      () const -> bool;
    [[nodiscard]] auto get_tooltip   () const -> const char*;
    [[nodiscard]] auto get_url       () const -> const std::string&;
    [[nodiscard]] auto get_open_count() const -> int;

private:
    bool                  m_is_there{false};
    std::filesystem::path m_path;
    std::string           m_url;
    int                   m_open_count{0};
};

}
