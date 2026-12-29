#pragma once

#include "internet_port.hpp"

#include <filesystem>
#include <string>

namespace power_deluxe {

// The manual of a package, doc/manual.html in the resource root (doc/power_deluxe.md "The manual")
class Manual
{
public:
    explicit Manual(Run_kind run_kind);

    void open(); // in the browser of the system; an automated run only counts

    [[nodiscard]] auto is_there      () const -> bool;
    [[nodiscard]] auto get_tooltip   () const -> const char*;
    [[nodiscard]] auto get_url       () const -> const std::string&;
    [[nodiscard]] auto get_open_count() const -> int;

private:
    bool                  m_is_automated;
    bool                  m_is_there{false};
    std::filesystem::path m_path;
    std::string           m_url;
    int                   m_open_count{0};
};

} // namespace power_deluxe
