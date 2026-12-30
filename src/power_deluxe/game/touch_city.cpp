// The City tab of Touch_panel (doc/power_deluxe.md "The City tab")
#include "game/touch_panel.hpp"

#include "game/city_view.hpp"
#include "game/game.hpp"
#include "game/product_buttons.hpp"
#include "game/selection_window.hpp"
#include "game/ui_style.hpp"
#include "game_state.hpp"
#include "player_control.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_icons.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"
#include "unit_type.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace power_deluxe {

namespace {

// The pauses follow None, in the first row below it
constexpr int first_pause_place = 1;

constexpr const char* rename_popup = "Rename City";

constexpr float rename_size = 48.0f;

void colored_line(const ImVec4& color, const char* const text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
}

}

auto Touch_panel::get_city_view() const -> const City_view&
{
    return m_selection_window.get_city_view();
}

auto Touch_panel::get_product_question() const -> const Product_question&
{
    return m_product_question;
}

void Touch_panel::cancel_waiting()
{
    m_drag.reset();
    m_panel_drag = false;
    m_risky_direction.reset();
    m_product_question.clear();
}

auto Touch_panel::city_notice_imgui(const Dp_rectangle& region) -> float
{
    Player_control& control  = m_game.get_control();
    const bool      is_asked = m_product_question.is_asked();
    const Notice notice{
        .title       = is_asked ? m_product_question.title.data() : control.get_message().c_str(),
        .detail      = is_asked ? m_product_question.detail.data() : "",
        .hint        = is_asked ? m_product_question.hint.data() : "",
        .title_color = &warning_color,
        .border      = is_asked ? &waiting_color : nullptr,
        .has_cancel  = is_asked
    };
    Notice_press press  = Notice_press::none;
    const float  height = notice_imgui(region, notice, press);
    if (press == Notice_press::cancel) {
        cancel_waiting();
    }
    return height;
}

void Touch_panel::city_info_imgui(const Dp_rectangle& whole_region)
{
    constexpr float notice_gap        = 8.0f;
    constexpr float least_info_height = 48.0f;

    Dp_rectangle region        = whole_region;
    const float  notice_height = city_notice_imgui(whole_region);
    if (notice_height > 0.0f) {
        region.size.y -= notice_height + notice_gap;
        if (region.size.y < least_info_height) {
            return;
        }
    }
    if (begin_region("##city_info", region, get_info_padding(), (m_touch_ui.get_layout().info_density == Info_density::compact) ? ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_None)) {
        city_content_imgui(get_city_view());
    }
    end_region();
}

void Touch_panel::city_content_imgui(const City_view& city)
{
    Tile_renderer& tile_renderer = m_selection_window.get_tile_renderer();
    if (!city.has_card) {
        big_text("No city selected", ImGui::GetStyle().Colors[ImGuiCol_Text]);
        if (m_touch_ui.get_layout().info_density == Info_density::compact) { // the button takes its place
            if (city.idle_city == no_unit_id) {
                ImGui::TextDisabled("Tap a city on the map.");
            }
        } else {
            ImGui::TextDisabled("Tap a city on the map.");
        }
    } else {
        const bool   is_own = city.city != no_unit_id;
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        const float  width  = ImGui::GetContentRegionAvail().x;
        unit_card_imgui(tile_renderer, city.card, m_touch_ui.get_layout().info_density, is_own ? (rename_size + 4.0f) : 0.0f);
        if (is_own) {
            const ImVec2 after = ImGui::GetCursorScreenPos();
            Touch_place  place{Dp_rectangle{}};
            place.min = ImVec2{corner.x + width - dp(rename_size), corner.y};
            place.max = ImVec2{corner.x + width, corner.y + dp(rename_size)};
            const Player_control& control = m_game.get_control();
            const Button_colors   colors  = get_button_colors(control.is_own_turn() ? Button_look::normal : Button_look::disabled);
            if (hexagon_button("Rename", place, colors, get_button_colors(Button_look::selected), nullptr)) {
                open_rename();
            }
            ImFont* const icon_font = m_imgui_renderer.material_design_font();
            if (icon_font != nullptr) {
                draw_icon(icon_font, place.get_center(), dp(22.0f), colors.symbol, touch_icons::c_pencil);
            }
            ImGui::SetCursorScreenPos(after);
            if (m_touch_ui.get_layout().info_density == Info_density::compact) {
                compact_production_imgui(city);
                return;
            }
            production_imgui(city);
            ImGui::TextUnformatted(city.fields.data());
            ImGui::TextDisabled("%s", city.defense.data());
        }
    }
    if ((city.city == no_unit_id) && (city.idle_city != no_unit_id)) {
        if (hexagon_text_button(city.idle_label.data(), 220.0f)) {
            m_game.show_now();
            m_game.get_control().cancel_aim();
            m_game.get_control().pick_unit(city.idle_city);
        }
    }
}

// In three lines without the image: what it makes and when it is ready, the bar, and the fields
void Touch_panel::compact_production_imgui(const City_view& city)
{
    constexpr float line_height = 21.0f;
    constexpr float bar_height  = 6.0f;

    const ImVec4* const colors = ImGui::GetStyle().Colors;
    const ImVec2        corner {ImGui::GetCursorScreenPos().x, ImGui::GetWindowPos().y + dp(4.0f + rename_size)};
    const float         width  {ImGui::GetContentRegionAvail().x};
    Touch_place         line   {Dp_rectangle{}};
    line.min = corner;
    line.max = ImVec2{corner.x + width, corner.y + dp(line_height)};
    const bool   is_idle     = !city.has_product_image && (city.pause_turns_left == 0);
    const float  makes_width = std::min(ImGui::CalcTextSize(city.makes.data()).x + 1.0f, width);
    Touch_place  makes       = line;
    makes.max.x = makes.min.x + makes_width;
    fitted_text(makes, 16.0f, ImVec2{0.0f, 0.5f}, is_idle ? warning_color : colors[ImGuiCol_Text], city.makes.data());
    if (city.has_product_image) {
        Touch_place ready = line;
        ready.min.x = makes.max.x + dp(12.0f);
        fitted_text(ready, 14.0f, ImVec2{1.0f, 0.5f}, colors[ImGuiCol_TextDisabled], city.ready.data());
        ImDrawList* const draw_list = ImGui::GetWindowDrawList();
        const ImVec2      bar       {corner.x, line.max.y + dp(2.0f)};
        const float       share     = std::clamp(static_cast<float>(city.progress) / static_cast<float>(std::max(1, city.time)), 0.0f, 1.0f);
        draw_list->AddRectFilled(bar, ImVec2{bar.x + width, bar.y + dp(bar_height)}, IM_COL32_BLACK, dp(0.5f * bar_height));
        if (share > 0.0f) {
            draw_list->AddRectFilled(bar, ImVec2{bar.x + std::max(dp(2.0f), std::round(share * width)), bar.y + dp(bar_height)}, ImGui::GetColorU32(new_color), dp(0.5f * bar_height));
        }
    }
    Touch_place fields = line;
    fields.min.y = line.max.y + dp(10.0f);
    fields.max.y = fields.min.y + dp(line_height);
    fitted_text(fields, 14.0f, ImVec2{0.0f, 0.5f}, colors[ImGuiCol_TextDisabled], city.fields.data());
    ImGui::SetCursorScreenPos(corner);
    ImGui::Dummy(ImVec2{width, fields.max.y - corner.y});
}

// The image of the product beside what it is, its progress and the turns left
void Touch_panel::production_imgui(const City_view& city)
{
    constexpr float image_width  = 84.0f;
    constexpr float text_x       = 92.0f;
    constexpr float bar_height   = 8.0f;

    ImGui::Dummy(ImVec2{0.0f, dp(4.0f)});
    if (!city.has_product_image) {
        colored_line((city.pause_turns_left > 0) ? ImGui::GetStyle().Colors[ImGuiCol_Text] : warning_color, city.makes.data());
        return;
    }
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ImGui::Indent(dp(text_x));
    ImGui::TextUnformatted(city.makes.data());
    const ImVec2 bar  = ImGui::GetCursorScreenPos();
    const float  size = ImGui::GetContentRegionAvail().x;
    ImGui::Dummy(ImVec2{size, dp(bar_height)});
    ImDrawList* const draw_list = ImGui::GetWindowDrawList();
    const float       share     = std::clamp(static_cast<float>(city.progress) / static_cast<float>(std::max(1, city.time)), 0.0f, 1.0f);
    draw_list->AddRectFilled(bar, ImVec2{bar.x + size, bar.y + dp(bar_height)}, IM_COL32_BLACK, dp(0.5f * bar_height));
    if (share > 0.0f) {
        draw_list->AddRectFilled(bar, ImVec2{bar.x + std::max(dp(2.0f), std::round(share * size)), bar.y + dp(bar_height)}, ImGui::GetColorU32(new_color), dp(0.5f * bar_height));
    }
    ImGui::TextUnformatted(city.ready.data());
    ImGui::Unindent(dp(text_x));
    const ImVec2 after = ImGui::GetCursorScreenPos();
    m_selection_window.get_tile_renderer().draw_unit_tile(city.product_image, glm::vec2{corner.x + (0.5f * dp(image_width)), 0.5f * (corner.y + after.y)}, dp(40.0f));
    ImGui::SetCursorScreenPos(after);
}

// The pauses stand between None and the other products.
// One region with Prev and Next, between which the products reach; the first product stays, the others scroll below these three
void Touch_panel::products_imgui(const Touch_layout& layout)
{
    const City_view&  city = get_city_view();
    const Touch_place first{layout.first_product};
    const Touch_place rest {layout.products};
    const int         count = city.products.empty() ? 0 : (static_cast<int>(city.products.size()) + max_pause_turn_count);
    float             scroll    {0.0f};
    float             max_scroll{0.0f};
    // Carried out at the end, since both make the list of products anew
    std::optional<Search_direction> pressed_direction;
    std::optional<Product_state>    pressed_product;
    std::optional<int>              pressed_pause;
    ImGui::SetCursorScreenPos(ImVec2{rest.min.x, first.min.y});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    const bool is_shown = ImGui::BeginChild(
        "##products", ImVec2{rest.get_size().x, rest.max.y - first.min.y}, ImGuiChildFlags_None,
        ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar
    );
    ImGui::PopStyleVar();
    if (is_shown) {
        // Prev and Next get the finger first and are drawn last: a product that scrolls goes under their points
        ImDrawList* const draw_list = ImGui::GetWindowDrawList();
        const ImVec2      origin    = ImGui::GetCursorScreenPos();
        scroll     = ImGui::GetScrollY();
        max_scroll = ImGui::GetScrollMaxY();
        draw_list->ChannelsSplit(2);
        draw_list->ChannelsSetCurrent(1);
        pressed_direction = next_imgui(layout.city_previous, layout.city_next);
        draw_list->ChannelsSetCurrent(0);
        ImGui::BeginDisabled(m_game.get_recap().is_holding());
        const Player_control&    control   = m_game.get_control();
        const Player_view* const view      = control.get_view();
        const Unit* const        own_city  = (view != nullptr) ? view->find_own_unit(city.city) : nullptr;
        Tile_renderer&           renderer  = m_selection_window.get_tile_renderer();
        ImFont* const            icon_font = m_imgui_renderer.material_design_font();
        for (int i = 0; (i < count) && (own_city != nullptr); ++i) {
            Touch_place cell{get_product_place(layout, i)};
            if (i == 0) {
                if (product_button(cell, control, renderer, icon_font, *own_city, city.products.front(), m_product_question)) {
                    pressed_product = city.products.front();
                }
                continue;
            }
            const float top = Touch_place{get_product_place(layout, 1 + ((i - 1) % product_column_count))}.min.y; // of its column
            cell.min.y -= scroll;
            cell.max.y -= scroll;
            ImGui::PushClipRect(ImVec2{rest.min.x, top}, rest.max, true);
            const int pause = i - first_pause_place + 1;
            if (pause <= max_pause_turn_count) {
                if (pause_button(cell, control, icon_font, *own_city, pause)) {
                    pressed_pause = pause;
                }
            } else {
                const Product_state& state = city.products[static_cast<std::size_t>(i - max_pause_turn_count)];
                if (product_button(cell, control, renderer, icon_font, *own_city, state, m_product_question)) {
                    pressed_product = state;
                }
            }
            ImGui::PopClipRect();
        }
        ImGui::EndDisabled();
        draw_list->ChannelsMerge();
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2{1.0f, (rest.min.y - first.min.y) + dp(get_product_height(count))});
    }
    ImGui::EndChild();
    if (max_scroll > 0.0f) { // the scroll bar, which only shows the place, in the margin
        const float height = rest.get_size().y;
        const float length = height * height / (height + max_scroll);
        const float x      = rest.max.x + dp(2.0f);
        const float y      = rest.min.y + ((height - length) * scroll / max_scroll);
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{x, y}, ImVec2{x + dp(4.0f), y + length}, ImGui::GetColorU32(ImGuiCol_ScrollbarGrab), dp(2.0f));
    }
    if (pressed_direction.has_value()) {
        select_next(pressed_direction.value());
    } else if (pressed_product.has_value()) {
        tap_product(pressed_product.value());
    } else if (pressed_pause.has_value()) {
        tap_pause(pressed_pause.value());
    }
}

// The marked one ends the pause
void Touch_panel::tap_pause(const int turns)
{
    Player_control& control = m_game.get_control();
    const unit_id_t city    = get_city_view().city;
    const int       wanted  = (get_city_view().pause_turns_left == turns) ? 0 : turns;
    cancel_waiting();
    if (m_game.is_commanding() && !control.is_own_turn()) {
        control.show_message("It is not your turn");
        return;
    }
    control.show_message(std::string{});
    m_game.order_by_player([&control, city, wanted]() -> void { control.pause_city(city, wanted); }); // or goes back to now
}

void Touch_panel::tap_product(const Product_state& state)
{
    Player_control&          control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    const Unit* const        city    = (view != nullptr) ? view->find_own_unit(get_city_view().city) : nullptr;
    if (city == nullptr) {
        return;
    }
    if (!m_game.is_commanding()) {
        m_game.order_by_player([]() -> void {}); // goes back to now, as every order does
        return;
    }
    const unit_id_t city_id = city->id;
    const unit_t    type    = state.type;
    if (tap_product_of(control, *view, *city, state, m_product_question) == Product_tap::change) {
        m_game.order_by_player([&control, city_id, type]() -> void { control.set_production(city_id, type); });
    }
}

void Touch_panel::open_rename()
{
    Player_control&          control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    const Unit* const        city    = (view != nullptr) ? view->find_own_unit(get_city_view().city) : nullptr;
    cancel_waiting();
    if (!m_game.is_commanding()) {
        m_game.order_by_player([]() -> void {});
        return;
    }
    if (!control.is_own_turn() || (city == nullptr)) {
        control.show_message("It is not your turn");
        return;
    }
    m_city_name[city->name.copy(m_city_name.data(), m_city_name.size() - 1)] = '\0';
    m_renamed_city = city->id;
    m_opens_rename = true;
}

// The same function and limits as the Name field of the desktop; an empty name changes nothing
void Touch_panel::rename_imgui()
{
    const bool is_opening = m_opens_rename;
    if (m_opens_rename) {
        m_opens_rename = false;
        ImGui::OpenPopup(rename_popup);
    }
    if (!begin_question(rename_popup, Question_place::upper)) {
        return;
    }
    Player_control&          control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    const Unit* const        city    = (view != nullptr) ? view->find_own_unit(m_renamed_city) : nullptr;
    if ((city == nullptr) || !control.is_own_turn()) { // the question is over
        ImGui::CloseCurrentPopup();
        end_question();
        return;
    }
    if (is_opening) {
        ImGui::SetKeyboardFocusHere(); // which shows the on-screen keyboard
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    bool is_accepted = ImGui::InputText("##name", m_city_name.data(), m_city_name.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    erhe::imgui::set_item_debug_label("Name");
    is_accepted = question_button("OK") || is_accepted;
    same_line_for_question_button("Cancel");
    const bool is_canceled = question_button("Cancel");
    if (is_accepted && !is_canceled && (m_city_name[0] != '\0') && (city->name != m_city_name.data())) {
        control.rename_city(city->id, std::string{m_city_name.data()});
    }
    if (is_accepted || is_canceled) {
        ImGui::CloseCurrentPopup();
    }
    end_question();
}

} // namespace power_deluxe
