#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace hextiles {

class Dp_rectangle;
class Touch_layout;
class Touch_ui;

// A window of the desktop interface that is a page of the touch interface (doc/hextiles.md "Pages")
class Page_window : public erhe::imgui::Imgui_window
{
public:
    using Imgui_window::Imgui_window;

    // Implements Imgui_window
    void imgui               () final;
    auto flags               () -> ImGuiWindowFlags final;
    auto has_close_button    () const -> bool       final;
    void on_begin            ()                     final;
    void on_end              ()                     final;
    void on_visibility_change(erhe::imgui::Window_visibility visibility) final;
    [[nodiscard]] auto is_available() const -> bool final;

    void become_page(Touch_ui& touch_ui); // by Touch_ui::add_page()

    // The Back button of the page and that of Android
    void go_back();

protected:
    virtual void content_imgui() = 0; // the same in the window and on the page

    [[nodiscard]] virtual auto window_flags() const -> ImGuiWindowFlags; // on the desktop
    [[nodiscard]] virtual auto has_content () const -> bool;             // false: nothing is drawn

    // Of the page
    [[nodiscard]] virtual auto get_page_title() const -> const char*;
    [[nodiscard]] virtual auto can_go_back   () const -> bool;
    [[nodiscard]] virtual auto get_page_body (const Touch_layout& layout) const -> const Dp_rectangle&;
    virtual void on_back(); // hides the window
    virtual void on_page_opened();

    [[nodiscard]] auto is_page() const -> bool;
    [[nodiscard]] auto get_page_layout() const -> const Touch_layout&; // only of a page

private:
    Touch_ui* m_touch_ui{nullptr}; // nullptr on the desktop
};

} // namespace hextiles
