#pragma once

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_licenses/licenses.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <vector>

namespace erhe::imgui {
    class Imgui_windows;
}

namespace editor {

// Help / Open Source Licenses: what the program contains (doc/editor/windows.md).
class Licenses_window : public erhe::imgui::Imgui_window
{
public:
    Licenses_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows);

    // Implements Imgui_window
    void imgui() override;

private:
    void update_filtered  ();
    void imgui_list       ();
    void imgui_group      (const char* title, const std::vector<std::size_t>& indices);
    void imgui_details    ();

    ImGuiTextFilter          m_filter;
    std::vector<std::size_t> m_libraries;
    std::vector<std::size_t> m_assets;
    std::size_t              m_selected{0};
};

}
