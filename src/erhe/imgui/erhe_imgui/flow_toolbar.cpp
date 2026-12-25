#include "erhe_imgui/flow_toolbar.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

namespace erhe::imgui {

namespace {

constexpr int c_background_channel = 0;
constexpr int c_item_channel       = 1;

} // anonymous namespace

Flow_toolbar::Flow_toolbar()
    : m_window         {ImGui::GetCurrentWindow()}
    , m_menu_bar_height{m_window->MenuBarHeight}
    , m_top            {m_window->DC.CursorPos.y}
{
    m_window->DrawList->ChannelsSplit(2);
    m_window->DrawList->ChannelsSetCurrent(c_item_channel);
    m_window->DC.CursorPos.x      += ImGui::GetStyle().ItemSpacing.x;
    m_window->DC.LayoutType        = ImGuiLayoutType_Horizontal;
    m_window->DC.NavLayerCurrent   = ImGuiNavLayer_Menu;
    m_window->DC.MenuBarAppending  = true; // a menu opens above or below the clip rectangle of its item, not beside the window
    m_window->MenuBarHeight        = ImGui::GetFrameHeight(); // BeginMenu() opens its popup this far below the item
    ImGui::AlignTextToFramePadding();
}

Flow_toolbar::~Flow_toolbar() noexcept
{
    ImGui::NewLine();
    m_window->DC.LayoutType        = ImGuiLayoutType_Vertical;
    m_window->DC.NavLayerCurrent   = ImGuiNavLayer_Main;
    m_window->DC.MenuBarAppending  = false;
    m_window->MenuBarHeight        = m_menu_bar_height;
    m_window->DC.CursorPos.y      -= ImGui::GetStyle().ItemSpacing.y;

    m_window->DrawList->ChannelsSetCurrent(c_background_channel);
    m_window->DrawList->AddRectFilled(
        ImVec2{m_window->Pos.x, m_top},
        ImVec2{m_window->Pos.x + m_window->Size.x, m_window->DC.CursorPos.y},
        ImGui::GetColorU32(ImGuiCol_MenuBarBg)
    );
    m_window->DrawList->ChannelsMerge();
}

Flow_item::Flow_item(const char* const name)
{
    ImGuiWindow* const window = ImGui::GetCurrentWindow();
    if (window->DC.LayoutType != ImGuiLayoutType_Horizontal) {
        return;
    }
    m_id = window->GetID(name);
    // The width is that of the frame before: a new or wider item is in its place one frame later.
    const float width      = window->StateStorage.GetFloat(m_id, 0.0f);
    const float line_start = window->Pos.x + window->DC.Indent.x + ImGui::GetStyle().ItemSpacing.x;
    if ((window->DC.CursorPos.x > line_start) && (ImGui::GetContentRegionAvail().x < width)) {
        ImGui::NewLine();
        window->DC.CursorPos.x = line_start;
        ImGui::AlignTextToFramePadding();
    }
    const float line_top = window->DC.CursorPos.y;
    ImGui::PushClipRect(
        ImVec2{window->ClipRect.Min.x, line_top},
        ImVec2{window->ClipRect.Max.x, line_top + ImGui::GetFrameHeight()},
        true
    );
    ImGui::BeginGroup();
}

Flow_item::~Flow_item() noexcept
{
    if (m_id == 0) {
        return;
    }
    ImGui::EndGroup();
    ImGui::PopClipRect();
    ImGui::GetCurrentWindow()->StateStorage.SetFloat(m_id, ImGui::GetItemRectSize().x);
}

} // namespace erhe::imgui
