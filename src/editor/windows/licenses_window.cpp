#include "windows/licenses_window.hpp"

#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <span>
#include <string_view>

namespace editor {

namespace {

void text_unformatted(const std::string_view text)
{
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
}

} // anonymous namespace

Licenses_window::Licenses_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Open Source Licenses", "open_source_licenses"}
{
    set_show_in_menu(false); // listed in the Help menu
    set_default_visibility(erhe::imgui::Window_visibility::hidden);
    set_initial_placement("", 0.6f, 0.8f);
    update_filtered();
}

void Licenses_window::update_filtered()
{
    const std::span<const erhe::licenses::Entry> entries = erhe::licenses::get_entries();
    m_libraries.clear();
    m_assets.clear();
    for (std::size_t i = 0, end = entries.size(); i < end; ++i) {
        const erhe::licenses::Entry& entry = entries[i];
        const bool pass =
            !m_filter.IsActive() ||
            m_filter.PassFilter(entry.name.data()) ||
            m_filter.PassFilter(entry.spdx.data()) ||
            m_filter.PassFilter(entry.purpose.data());
        if (pass) {
            std::vector<std::size_t>& group = (entry.kind == erhe::licenses::Entry_kind::library) ? m_libraries : m_assets;
            group.push_back(i);
        }
    }
}

void Licenses_window::imgui_group(const char* title, const std::vector<std::size_t>& indices)
{
    const std::span<const erhe::licenses::Entry> entries = erhe::licenses::get_entries();

    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s (%d)", title, static_cast<int>(indices.size()));

    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(indices.size()));
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const std::size_t            index = indices[static_cast<std::size_t>(row)];
            const erhe::licenses::Entry& entry = entries[index];
            ImGui::PushID(static_cast<int>(index));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            // The visible name is the label, so MCP and tests can address the row
            if (ImGui::Selectable(entry.name.data(), index == m_selected, ImGuiSelectableFlags_SpanAllColumns)) {
                m_selected = index;
            }
            ImGui::TableNextColumn();
            text_unformatted(entry.spdx);
            ImGui::TableNextColumn();
            text_unformatted(entry.purpose);
            ImGui::PopID();
        }
    }
    clipper.End();
}

void Licenses_window::imgui_list()
{
    const float height = 0.45f * ImGui::GetContentRegionAvail().y;
    const ImGuiTableFlags table_flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable;
    if (ImGui::BeginTable("licenses", 3, table_flags, ImVec2{0.0f, height})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name",    ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("License", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Used for", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableHeadersRow();
        imgui_group("Libraries and code", m_libraries);
        imgui_group("Assets",             m_assets);
        ImGui::EndTable();
    }
}

void Licenses_window::imgui_details()
{
    const std::span<const erhe::licenses::Entry> entries = erhe::licenses::get_entries();
    if (m_selected >= entries.size()) {
        return;
    }
    const erhe::licenses::Entry& entry = entries[m_selected];
    if (ImGui::BeginChild("details", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_Borders)) {
        ImGui::PushTextWrapPos(0.0f);
        text_unformatted(entry.name);
        text_unformatted(entry.url);
        if (ImGui::Button("Copy URL")) {
            ImGui::SetClipboardText(entry.url.data()); // the generated strings are null terminated
        }
        text_unformatted(entry.copyright_line);
        ImGui::Separator();
        text_unformatted(entry.license_text);
        ImGui::PopTextWrapPos();
    }
    ImGui::EndChild();
}

void Licenses_window::imgui()
{
    ImGui::SetNextItemWidth(-100.0f);
    if (m_filter.Draw("Filter")) {
        update_filtered();
    }
    imgui_list();
    imgui_details();
}

}
