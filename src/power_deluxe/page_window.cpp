#include "page_window.hpp"

#include "touch_ui.hpp"

#include <imgui/imgui.h>

namespace power_deluxe {

void Page_window::become_page(Touch_ui& touch_ui)
{
    m_touch_ui = &touch_ui;
    clear_initial_placement();
}

auto Page_window::is_page() const -> bool
{
    return m_touch_ui != nullptr;
}

auto Page_window::get_page_layout() const -> const Touch_layout&
{
    return m_touch_ui->get_layout();
}

auto Page_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_None;
}

auto Page_window::has_content() const -> bool
{
    return true;
}

auto Page_window::get_page_title() const -> const char*
{
    return get_title().c_str();
}

auto Page_window::can_go_back() const -> bool
{
    return true;
}

auto Page_window::get_page_body(const Touch_layout& layout) const -> const Dp_rectangle&
{
    return layout.page_body;
}

auto Page_window::get_page_head() const -> Page_head
{
    return Page_head::title;
}

void Page_window::on_back()
{
    hide_window();
}

void Page_window::on_page_opened()
{
}

void Page_window::go_back()
{
    if (can_go_back()) {
        on_back();
    }
}

void Page_window::back_button(const Touch_place& place)
{
    if (!can_go_back()) {
        return;
    }
    if (hexagon_button("Back", place, Button_look::normal, nullptr)) {
        m_is_back_pressed = true;
    }
    draw_arrow(place.get_center(), 0.45f * place.get_size().y, -90.0f, ImGui::GetStyle().Colors[ImGuiCol_Text]);
}

auto Page_window::flags() -> ImGuiWindowFlags
{
    return is_page() ? get_touch_window_flags() : window_flags();
}

auto Page_window::has_close_button() const -> bool
{
    return !is_page();
}

auto Page_window::is_available() const -> bool
{
    return has_content() && (!is_page() || (m_touch_ui->get_page() == this));
}

void Page_window::on_visibility_change(const erhe::imgui::Window_visibility visibility)
{
    if (!is_page()) {
        return;
    }
    if (visibility == erhe::imgui::Window_visibility::visible) {
        m_touch_ui->open_page(*this);
        on_page_opened();
    } else {
        m_touch_ui->close_page(*this);
    }
}

void Page_window::on_begin()
{
    if (is_page()) {
        place_next_window(m_touch_ui->get_layout().page_window);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    }
}

void Page_window::on_end()
{
    if (is_page()) {
        ImGui::PopStyleVar();
    }
}

void Page_window::imgui()
{
    if (!is_page()) {
        content_imgui();
        return;
    }
    const Touch_layout layout = m_touch_ui->get_layout();
    m_is_back_pressed = false;
    if (get_page_head() == Page_head::title) {
        back_button(Touch_place{layout.page_back});
        fitted_text(Touch_place{layout.page_title}, 24.0f, ImVec2{0.0f, 0.5f}, ImGui::GetStyle().Colors[ImGuiCol_Text], get_page_title());
    }
    if (begin_region(get_page_title(), get_page_body(layout))) {
        content_imgui();
    }
    end_region();
    if (m_is_back_pressed) {
        go_back();
    }
}

} // namespace power_deluxe
