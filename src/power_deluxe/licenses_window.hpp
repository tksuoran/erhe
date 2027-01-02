#pragma once

#include "page_window.hpp"

#include <cstddef>
#include <optional>
#include <string>

namespace power_deluxe {

// The libraries and assets of the program and their licences (doc/power_deluxe.md "Open source licenses")
class Licenses_window : public Page_window
{
public:
    Licenses_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows);

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto get_page_title() const -> const char* override;
    void on_back       () override; // from an entry to the list, then away
    void on_page_opened() override;

    [[nodiscard]] auto get_selected() const -> const std::optional<std::size_t>&;

private:
    void list_imgui ();
    void entry_imgui(std::size_t index);

    std::optional<std::size_t> m_selected;
    std::string                m_license_text; // of m_selected
    bool                       m_is_scroll_reset{false};
};

} // namespace power_deluxe
