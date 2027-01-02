#include "licenses_window.hpp"

#include "game/ui_style.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_licenses/licenses.hpp"
#include "erhe_version/version.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <span>
#include <string_view>

namespace power_deluxe {

namespace {

constexpr const char*      window_title = "Open Source Licenses";
constexpr std::string_view commit_key   = "@ERHE_COMMIT@"; // scripts/third_party_licenses.py COMMIT_KEY

void wrapped_text(const std::string_view text)
{
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
}

// A name over what it is used for; as high as a finger needs
[[nodiscard]] auto entry_row(const erhe::licenses::Entry& entry) -> bool
{
    const ImVec2 start        = ImGui::GetCursorScreenPos();
    const float  width        = ImGui::GetContentRegionAvail().x;
    const float  padding      = ImGui::GetStyle().FramePadding.y;
    const float  text_width   = std::max(1.0f, width - (2.0f * padding));
    const float  name_height  = ImGui::CalcTextSize(entry.name.data(), nullptr, false, text_width).y;
    const float  what_height  = ImGui::CalcTextSize(entry.purpose.data(), nullptr, false, text_width).y;
    const float  height       = name_height + what_height + (2.0f * padding);
    const bool   is_pressed   = ImGui::InvisibleButton(entry.name.data(), ImVec2{width, height});
    erhe::imgui::set_item_debug_label(entry.name);
    ImDrawList* const   draw_list = ImGui::GetWindowDrawList();
    const ImVec4* const colors    = ImGui::GetStyle().Colors;
    draw_list->AddRectFilled(
        start, ImVec2{start.x + width, start.y + height},
        ImGui::GetColorU32(colors[ImGui::IsItemActive() ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg]), ImGui::GetStyle().FrameRounding
    );
    draw_list->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{start.x + padding, start.y + padding},
        ImGui::GetColorU32(colors[ImGuiCol_Text]), entry.name.data(), entry.name.data() + entry.name.size(), text_width
    );
    draw_list->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{start.x + padding, start.y + padding + name_height},
        ImGui::GetColorU32(colors[ImGuiCol_TextDisabled]), entry.purpose.data(), entry.purpose.data() + entry.purpose.size(), text_width
    );
    return is_pressed;
}

}

Licenses_window::Licenses_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows)
    : Page_window{imgui_renderer, imgui_windows, window_title, "licenses"}
{
    set_initial_placement("", 0.5f, 0.75f);
    hide_window();
}

auto Licenses_window::get_selected() const -> const std::optional<std::size_t>&
{
    return m_selected;
}

auto Licenses_window::get_page_title() const -> const char*
{
    return m_selected.has_value() ? erhe::licenses::get_entries()[*m_selected].name.data() : window_title;
}

void Licenses_window::on_page_opened()
{
    m_selected.reset();
    m_is_scroll_reset = true;
}

void Licenses_window::on_back()
{
    if (m_selected.has_value()) {
        m_selected.reset();
        return;
    }
    hide_window();
}

void Licenses_window::list_imgui()
{
    const std::span<const erhe::licenses::Entry> entries = erhe::licenses::get_entries();
    const char* heading = nullptr;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const erhe::licenses::Entry& entry = entries[i];
        const char* const group = (entry.kind == erhe::licenses::Entry_kind::library) ? "Libraries and code" : "Assets";
        if (group != heading) {
            heading = group;
            ImGui::SeparatorText(group);
        }
        ImGui::PushID(static_cast<int>(i));
        if (entry_row(entry)) {
            m_selected        = i;
            m_is_scroll_reset = true;
            m_license_text    = entry.license_text;
            const std::size_t key = m_license_text.find(commit_key);
            if (key != std::string::npos) {
                m_license_text.replace(key, commit_key.size(), erhe::version::get_git_describe());
            }
        }
        ImGui::PopID();
    }
}

void Licenses_window::entry_imgui(const std::size_t index)
{
    const erhe::licenses::Entry& entry = erhe::licenses::get_entries()[index];
    wrapped_text(entry.spdx);
    wrapped_text(entry.purpose);
    wrapped_text(entry.copyright_line);
    wrapped_text(entry.url);
    if (push_button("Copy URL", ImVec2{0.0f, 0.0f})) {
        ImGui::SetClipboardText(entry.url.data()); // the generated strings are null terminated
    }
    ImGui::Separator();
    wrapped_text(m_license_text);
}

void Licenses_window::content_imgui()
{
    // The page has its back button and title; the window has its own
    if (!is_page() && m_selected.has_value()) {
        if (push_button("Back", ImVec2{0.0f, 0.0f})) {
            m_selected.reset();
            return;
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(get_page_title());
    }
    // The list and the entry share the window, and each entry begins at its top
    if (m_is_scroll_reset && m_selected.has_value()) {
        m_is_scroll_reset = false;
        ImGui::SetScrollY(0.0f);
    }
    if (m_selected.has_value()) {
        entry_imgui(*m_selected);
    } else {
        list_imgui();
    }
}

} // namespace power_deluxe
