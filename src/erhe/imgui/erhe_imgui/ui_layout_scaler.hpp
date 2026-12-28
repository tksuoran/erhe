#pragma once

#include <imgui/imgui.h>

#include <vector>

struct ImGuiContext;
struct ImGuiDockNode;

namespace erhe::imgui {

// Scales docked panels and floating windows from a stored state of them (doc/erhe/imgui.md "UI scale")
class Ui_layout_scaler
{
public:
    // Both need the context of the layout as the current one.
    void capture       (ImGuiID root_dock_id);
    void capture_loaded(ImGuiID root_dock_id); // a layout that comes from a file and was in no frame yet
    void apply  (ImVec2 dockspace_size, float factor);

private:
    // A dock node beside the central node or, in_grid, one in a cross split grid that holds the central node
    class Panel
    {
    public:
        ImGuiID id       {0};
        int     axis     {0};
        float   size_ref {0.0f}; // as ImGui had it
        float   size     {0.0f}; // as shown
        bool    is_shown {false};
        bool    is_in_grid{false};
    };

    class Floating_window
    {
    public:
        ImGuiID id      {0};
        ImVec2  position{0.0f, 0.0f}; // in the viewport
        ImVec2  size    {0.0f, 0.0f};
    };

    void capture_panels          (const ImGuiDockNode* root);
    void capture_floating_windows();
    void apply_to_panels          (ImVec2 dockspace_size, float factor);
    void apply_to_floating_windows(float factor);

    std::vector<Panel>           m_panels;
    std::vector<Floating_window> m_floating_windows;
    ImVec2                       m_dockspace_size{0.0f, 0.0f};
    ImVec2                       m_center_size   {0.0f, 0.0f}; // of the central node, or of the grid that holds it
    ImVec2                       m_work_position {0.0f, 0.0f}; // the viewport without the menu bar
    ImVec2                       m_work_size     {0.0f, 0.0f};
};

// The sizes of the base style times scale. Lines stay visible at a scale below 1.
[[nodiscard]] auto make_scaled_style(const ImGuiStyle& base, float scale) -> ImGuiStyle;

} // namespace erhe::imgui
