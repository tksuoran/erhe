#include "erhe_imgui/ui_layout_scaler.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace erhe::imgui {

namespace {

// With the menu bar of this frame; ImGuiViewport::WorkPos has that of the frame before.
[[nodiscard]] auto get_work_rect() -> ImRect
{
    return static_cast<ImGuiViewportP*>(ImGui::GetMainViewport())->GetBuildWorkRect();
}

constexpr float c_least_center_share = 0.25f; // of the dockspace, per axis

[[nodiscard]] auto is_docked(const ImGuiID dock_id) -> bool
{
    if (dock_id == 0) {
        return false;
    }
    ImGuiDockNode* const node = ImGui::DockBuilderGetNode(dock_id);
    if (node == nullptr) {
        return true;
    }
    // A window alone in a floating node has a size of its own; with several, the host window of the node has it.
    const ImGuiDockNode* const root = ImGui::DockNodeGetRootNode(node);
    return !root->IsFloatingNode() || !root->IsLeafNode() || (root->Windows.Size > 1);
}

// ImGuiDockNode::HasCentralNodeChild, which ImGui has only after the first frame with the node
[[nodiscard]] auto holds_central_node(const ImGuiDockNode* const node) -> bool
{
    return (node != nullptr) && (node->IsCentralNode() || holds_central_node(node->ChildNodes[0]) || holds_central_node(node->ChildNodes[1]));
}

[[nodiscard]] auto has_layout_of_its_own(const ImGuiWindow& window) -> bool
{
    constexpr ImGuiWindowFlags not_floating = ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip;
    constexpr ImGuiWindowFlags fixed        = ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;
    return
        ((window.Flags & not_floating) == 0    ) &&
        ((window.Flags & fixed       ) != fixed) && // the root window
        !is_docked(window.DockId);
}

} // anonymous namespace

void Ui_layout_scaler::capture(const ImGuiID root_dock_id)
{
    m_panels.clear();
    m_floating_windows.clear();
    const ImRect work_rect = get_work_rect();
    m_work_position = work_rect.Min - ImGui::GetMainViewport()->Pos;
    m_work_size     = work_rect.GetSize();
    const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(root_dock_id);
    if (root != nullptr) {
        capture_panels(root);
    }
    capture_floating_windows();
}

void Ui_layout_scaler::capture_loaded(const ImGuiID root_dock_id)
{
    capture(root_dock_id);
    const ImGuiDockNode* const root = ImGui::DockBuilderGetNode(root_dock_id);
    if (root != nullptr) { // the floating windows have places in the viewport of then
        m_work_position = root->Pos;
        m_work_size     = root->Size;
    }
}

void Ui_layout_scaler::capture_panels(const ImGuiDockNode* const root)
{
    m_dockspace_size = root->Size;
    m_center_size    = root->Size;

    const ImGuiDockNode* node       = root;
    bool                 is_in_grid = false;
    while (node->IsSplitNode()) {
        const ImGuiDockNode* const child_0 = node->ChildNodes[0];
        const ImGuiDockNode* const child_1 = node->ChildNodes[1];
        const bool                 is_center_0 = holds_central_node(child_0);
        if (is_center_0 == holds_central_node(child_1)) {
            break;
        }
        const ImGuiDockNode* const center = is_center_0 ? child_0 : child_1;
        const ImGuiDockNode* const panel  = is_center_0 ? child_1 : child_0;
        is_in_grid = is_in_grid || node->IsCrossSplitEngaged();
        const int axis = static_cast<int>(node->SplitAxis);
        const bool has_size = panel->IsVisible && (panel->Size[axis] > 0.0f); // a loaded node has none before its first frame
        m_panels.push_back(
            Panel{
                .id         = panel->ID,
                .axis       = axis,
                .size_ref   = panel->SizeRef[axis],
                .size       = has_size ? panel->Size[axis] : panel->SizeRef[axis],
                .is_shown   = has_size && center->IsVisible,
                .is_in_grid = is_in_grid
            }
        );
        if (!is_in_grid) {
            m_center_size = center->Size;
        }
        node = center;
    }
}

void Ui_layout_scaler::capture_floating_windows()
{
    ImGuiContext& context         = *ImGui::GetCurrentContext();
    const ImVec2  viewport_origin = ImGui::GetMainViewport()->Pos;
    for (const ImGuiWindow* const window : context.Windows) {
        if (has_layout_of_its_own(*window)) {
            m_floating_windows.push_back(Floating_window{.id = window->ID, .position = window->Pos - viewport_origin, .size = window->SizeFull});
        }
    }
    // Windows of the saved layout which were not open yet
    for (ImGuiWindowSettings* settings = context.SettingsWindows.begin(); settings != nullptr; settings = context.SettingsWindows.next_chunk(settings)) {
        if (settings->IsChild || settings->WantDelete || (settings->Size.x <= 0) || is_docked(settings->DockId) || (ImGui::FindWindowByID(settings->ID) != nullptr)) {
            continue;
        }
        m_floating_windows.push_back(
            Floating_window{
                .id       = settings->ID,
                .position = ImVec2{static_cast<float>(settings->Pos.x),  static_cast<float>(settings->Pos.y)},
                .size     = ImVec2{static_cast<float>(settings->Size.x), static_cast<float>(settings->Size.y)}
            }
        );
    }
}

void Ui_layout_scaler::apply(const ImVec2 dockspace_size, const float factor)
{
    apply_to_panels(dockspace_size, factor);
    apply_to_floating_windows(factor);
    ImGui::MarkIniSettingsDirty();
}

void Ui_layout_scaler::apply_to_panels(const ImVec2 dockspace_size, const float factor)
{
    if (m_panels.empty() || (m_dockspace_size.x <= 0.0f) || (m_dockspace_size.y <= 0.0f)) {
        return;
    }
    const float          separator_size = ImGui::GetStyle().DockingSeparatorSize;
    std::array<float, 2> panel_factor{factor, factor};
    std::array<float, 2> grid_factor {1.0f, 1.0f};
    for (int axis = 0; axis < 2; ++axis) {
        float panels     = 0.0f;
        float separators = 0.0f;
        for (const Panel& panel : m_panels) {
            if ((panel.axis == axis) && panel.is_shown && !panel.is_in_grid) {
                panels     += panel.size;
                separators += separator_size;
            }
        }
        const float dockspace_factor = dockspace_size[axis] / m_dockspace_size[axis];
        if (panels > 0.0f) {
            // A center that the user made smaller than the least share keeps its size.
            const float least_center = std::min(c_least_center_share * dockspace_size[axis], dockspace_factor * m_center_size[axis]);
            const float room         = (dockspace_size[axis] - separators - least_center) / panels;
            panel_factor[axis] = std::clamp(room, std::min(factor, dockspace_factor), factor);
        }
        if (m_center_size[axis] > 0.0f) {
            grid_factor[axis] = (dockspace_size[axis] - separators - (panel_factor[axis] * panels)) / m_center_size[axis];
        }
    }
    for (const Panel& panel : m_panels) {
        ImGuiDockNode* const node = ImGui::DockBuilderGetNode(panel.id);
        if (node == nullptr) {
            continue;
        }
        const float node_factor = panel.is_in_grid ? grid_factor[panel.axis] : panel_factor[panel.axis];
        node->SizeRef[panel.axis] = (node_factor == 1.0f) ? panel.size_ref : std::max(1.0f, std::round(node_factor * panel.size));
    }
}

void Ui_layout_scaler::apply_to_floating_windows(const float factor)
{
    const ImVec2 viewport_origin = ImGui::GetMainViewport()->Pos;
    const ImRect work_rect       = get_work_rect();
    const ImVec2 work_position   = work_rect.Min - viewport_origin;
    const ImVec2 work_size       = work_rect.GetSize();
    const bool   is_unchanged    = (factor == 1.0f) && (work_size.x == m_work_size.x) && (work_size.y == m_work_size.y);
    for (const Floating_window& entry : m_floating_windows) {
        ImVec2 position = entry.position;
        ImVec2 size     = entry.size;
        if (!is_unchanged) {
            for (int axis = 0; axis < 2; ++axis) {
                size[axis] = std::min(std::round(factor * entry.size[axis]), work_size[axis]);
                // The free space is divided as before: a window at an edge stays there, and all of it can be reached.
                const float old_free = m_work_size[axis] - entry.size[axis];
                const float share    = (old_free > 0.0f) ? std::clamp((entry.position[axis] - m_work_position[axis]) / old_free, 0.0f, 1.0f) : 0.5f;
                position[axis] = work_position[axis] + std::round(share * (work_size[axis] - size[axis]));
            }
        }
        ImGuiWindow* const window = ImGui::FindWindowByID(entry.id);
        if (window != nullptr) {
            if ((window->Flags & (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) == 0) {
                ImGui::SetWindowSize(window, size);
            }
            if ((window->Flags & ImGuiWindowFlags_NoMove) == 0) {
                ImGui::SetWindowPos(window, viewport_origin + position);
            }
            continue;
        }
        ImGuiWindowSettings* const settings = ImGui::FindWindowSettingsByID(entry.id);
        if (settings != nullptr) {
            settings->Pos  = ImVec2ih{position};
            settings->Size = ImVec2ih{size};
        }
    }
}

auto make_scaled_style(const ImGuiStyle& base, const float scale) -> ImGuiStyle
{
    ImGuiStyle style = base;
    if (scale == 1.0f) {
        return style; // ScaleAllSizes() would still cut fractions off
    }
    style.ScaleAllSizes(scale);

    // ScaleAllSizes() cuts a line of one pixel down to none, and ImGui uses the whole part of _MainScale as a line width.
    constexpr std::array<float ImGuiStyle::*, 17> line_sizes{
        &ImGuiStyle::_MainScale,
        &ImGuiStyle::WindowBorderSize,
        &ImGuiStyle::ChildBorderSize,
        &ImGuiStyle::PopupBorderSize,
        &ImGuiStyle::FrameBorderSize,
        &ImGuiStyle::ImageBorderSize,
        &ImGuiStyle::TabBorderSize,
        &ImGuiStyle::TabBarBorderSize,
        &ImGuiStyle::TabBarOverlineSize,
        &ImGuiStyle::TreeLinesSize,
        &ImGuiStyle::DragDropTargetBorderSize,
        &ImGuiStyle::ColorMarkerSize,
        &ImGuiStyle::InputTextCursorSize,
        &ImGuiStyle::SeparatorSize,
        &ImGuiStyle::SeparatorTextBorderSize,
        &ImGuiStyle::DockingSeparatorSize,
        &ImGuiStyle::MouseCursorScale
    };
    for (float ImGuiStyle::* const size : line_sizes) {
        style.*size = std::max(style.*size, std::min(base.*size, 1.0f));
    }
    return style;
}

} // namespace erhe::imgui
