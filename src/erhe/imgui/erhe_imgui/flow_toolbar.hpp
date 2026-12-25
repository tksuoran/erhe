#pragma once

struct ImGuiWindow;

namespace erhe::imgui {

// A toolbar at the top of the current window whose items go to the next line where the window ends
// (doc/erhe/imgui.md "Flow toolbar"). The items lie beside each other as in a menu bar.
class Flow_toolbar
{
public:
    Flow_toolbar();
    ~Flow_toolbar() noexcept;
    Flow_toolbar(const Flow_toolbar&) = delete;
    auto operator=(const Flow_toolbar&) -> Flow_toolbar& = delete;

private:
    ImGuiWindow* m_window;
    float        m_menu_bar_height;
    float        m_top;
};

// What is drawn during its life stays on one line of a Flow_toolbar. Does nothing outside one.
class Flow_item
{
public:
    // The name is unique among the items of the toolbar's ID scope.
    explicit Flow_item(const char* name);
    ~Flow_item() noexcept;
    Flow_item(const Flow_item&) = delete;
    auto operator=(const Flow_item&) -> Flow_item& = delete;

private:
    unsigned int m_id{0}; // 0 outside a Flow_toolbar
};

} // namespace erhe::imgui
