// The City tab of Touch_panel (doc/hextiles.md "The City tab")
#include "game/touch_panel.hpp"

#include "game/city_view.hpp"
#include "game/game.hpp"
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
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace hextiles {

namespace {

// The fill of a product by how the unit moves: greens and browns on the ground, blues at sea, violet in the air
constexpr std::array<ImVec4, Movement_type::bit_count> move_tints{{
    {0.30f, 0.32f, 0.50f, 1.0f}, // air
    {0.38f, 0.25f, 0.47f, 1.0f}, // advanced air
    {0.20f, 0.36f, 0.20f, 1.0f}, // light ground
    {0.40f, 0.30f, 0.16f, 1.0f}, // heavy ground
    {0.20f, 0.25f, 0.33f, 1.0f}, // reserved
    {0.10f, 0.38f, 0.42f, 1.0f}, // light sea
    {0.09f, 0.26f, 0.46f, 1.0f}, // heavy sea
    {0.12f, 0.13f, 0.36f, 1.0f}  // underwater
}};

[[nodiscard]] auto get_move_tint(const uint32_t move_type_bits) -> const ImVec4*
{
    const std::size_t bit = static_cast<std::size_t>(std::countr_zero(move_type_bits));
    return (bit < move_tints.size()) ? &move_tints[bit] : nullptr;
}

// The pauses follow None, in the first row below it
constexpr int first_pause_place = 1;

constexpr std::array<const char*, max_pause_turn_count> c_pause_labels{"Pause 1", "Pause 2", "Pause 3"};

constexpr const char* rename_popup = "Rename City";

constexpr float rename_size = 48.0f;

template <typename... Arguments>
void print(Unit_card::Text& out_text, fmt::format_string<Arguments...> format, Arguments&&... arguments)
{
    *fmt::format_to_n(out_text.data(), out_text.size() - 1, format, std::forward<Arguments>(arguments)...).out = '\0';
}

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
    m_product_question.city = no_unit_id;
}

auto Touch_panel::city_notice_imgui(const Dp_rectangle& region) -> float
{
    Player_control& control  = m_game.get_control();
    const bool      is_asked = m_product_question.city != no_unit_id;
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
    if (begin_region("##city_info", region)) {
        city_content_imgui(get_city_view());
    }
    end_region();
}

void Touch_panel::city_content_imgui(const City_view& city)
{
    Tile_renderer& tile_renderer = m_selection_window.get_tile_renderer();
    if (!city.has_card) {
        big_text("No city selected", ImGui::GetStyle().Colors[ImGuiCol_Text]);
        ImGui::TextDisabled("Tap a city on the map.");
    } else {
        const bool   is_own = city.city != no_unit_id;
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        const float  width  = ImGui::GetContentRegionAvail().x;
        unit_card_imgui(tile_renderer, city.card, is_own ? (rename_size + 4.0f) : 0.0f);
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
        pressed_direction = next_city_imgui(layout);
        draw_list->ChannelsSetCurrent(0);
        ImGui::BeginDisabled(m_game.get_recap().is_holding());
        for (int i = 0; i < count; ++i) {
            Touch_place cell{get_product_place(layout, i)};
            if (i == 0) {
                if (product_button(cell, city.products.front())) {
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
                if (pause_button(cell, pause)) {
                    pressed_pause = pause;
                }
            } else {
                const Product_state& state = city.products[static_cast<std::size_t>(i - max_pause_turn_count)];
                if (product_button(cell, state)) {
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
        select_city(pressed_direction.value());
    } else if (pressed_product.has_value()) {
        tap_product(pressed_product.value());
    } else if (pressed_pause.has_value()) {
        tap_pause(pressed_pause.value());
    }
}

// Rule R29; the one with the turns that are left is marked
auto Touch_panel::pause_button(const Touch_place& place, const int turns) -> bool
{
    const bool          is_current = get_city_view().pause_turns_left == turns;
    const bool          is_open    = m_game.get_control().is_own_turn();
    const Hexagon_state item       = hexagon_item(c_pause_labels[static_cast<std::size_t>(turns - 1)], place);
    const Button_colors colors     = get_button_colors(
        item.is_held ? Button_look::selected : (!is_open ? Button_look::disabled : (is_current ? Button_look::selected : Button_look::normal))
    );
    draw_hexagon(place, colors.fill, is_current ? get_button_colors(Button_look::selected).border : colors.border, is_current ? 2.5f : 1.0f);

    // The icon and the word, and the turns below them
    const Touch_place upper     = get_hexagon_line_place(place, 0.29f, 0.38f);
    ImFont* const     icon_font = m_imgui_renderer.material_design_font();
    const float       room      = (icon_font != nullptr) ? dp(20.0f) : 0.0f;
    const float       width     = std::min(ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize() * 15.0f / 16.0f, FLT_MAX, 0.0f, "Pause").x, std::max(1.0f, upper.get_size().x - room));
    Touch_place       text      = upper;
    text.min.x = std::round(upper.get_center().x - (0.5f * (room + width))) + room;
    text.max.x = text.min.x + width + 1.0f;
    if (icon_font != nullptr) {
        draw_icon(icon_font, ImVec2{text.min.x - (0.5f * room) - dp(1.0f), upper.get_center().y}, dp(16.0f), colors.symbol, touch_icons::c_bed);
    }
    fitted_text(text, 15.0f, ImVec2{0.0f, 0.5f}, colors.text, "Pause");
    std::array<char, 16> detail{};
    *fmt::format_to_n(detail.data(), detail.size() - 1, "{} turn{}{}", turns, (turns == 1) ? "" : "s", is_current ? " left" : "").out = '\0';
    fitted_text(get_hexagon_line_place(place, 0.71f, 0.40f), 13.0f, ImVec2{0.5f, 0.5f}, colors.text, detail.data());
    return item.is_pressed;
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

// One that can not be made now looks disabled, and a press tells the reason
auto Touch_panel::product_button(const Touch_place& place, const Product_state& state) -> bool
{
    constexpr float image_height = 20.0f;

    const Player_control&    control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    const Unit* const        city    = (view != nullptr) ? view->find_own_unit(get_city_view().city) : nullptr;
    if (city == nullptr) {
        return false;
    }
    const bool        is_none    = state.type == Unit_none;
    const bool        is_current = state.type == city->production;
    const bool        is_open    = (state.block == Product_block::none) && control.is_own_turn();
    const bool        is_asked   = (m_product_question.city == city->id) && (m_product_question.type == state.type);
    const char* const name       = is_none ? "None" : control.get_tiles()->get_unit_type(state.type).name.c_str();

    const Hexagon_state item   = hexagon_item(name, place);
    Button_colors       colors = get_button_colors(
        item.is_held ? Button_look::selected : (!is_open ? Button_look::disabled : (is_current ? Button_look::selected : Button_look::normal))
    );
    const ImVec4* const tint = is_none ? nullptr : get_move_tint(control.get_tiles()->get_unit_type(state.type).move_type_bits);
    if ((tint != nullptr) && !item.is_held && !(is_open && is_current)) {
        colors.fill   = is_open ? *tint : ImLerp(colors.fill, *tint, 0.4f);
        colors.border = is_open ? ImLerp(*tint, colors.text, 0.35f) : colors.border;
    }
    const ImVec4& border = is_asked ? waiting_color : (is_current ? get_button_colors(Button_look::selected).border : colors.border);
    draw_hexagon(place, colors.fill, border, (is_asked || is_current) ? 2.5f : 1.0f);
    fitted_text(get_hexagon_line_place(place, 0.29f, 0.38f), 15.0f, ImVec2{0.5f, 0.5f}, colors.text, name);

    std::array<char, 32> detail{};
    const int            turns = std::max(1, state.time - state.kept) + city->pause_turns_left;
    if (is_none) {
        *fmt::format_to_n(detail.data(), detail.size() - 1, "nothing").out = '\0';
    } else if (state.block == Product_block::no_way_out) {
        *fmt::format_to_n(detail.data(), detail.size() - 1, "no way out").out = '\0';
    } else if (state.block == Product_block::technology) {
        *fmt::format_to_n(detail.data(), detail.size() - 1, "tech {}", state.tech_level).out = '\0';
    } else {
        *fmt::format_to_n(detail.data(), detail.size() - 1, "{} turn{}{}", turns, (turns == 1) ? "" : "s", is_current ? " left" : "").out = '\0';
    }

    // The image and the turns, together in the middle of the lower line
    const Touch_place line        = get_hexagon_line_place(place, 0.71f, 0.40f);
    const float       image_width = dp(30.0f);
    const float       gap         = dp(3.0f);
    const float       text_size   = ImGui::GetFontSize() * 13.0f / 16.0f;
    const float       text_width  = std::min(
        ImGui::GetFont()->CalcTextSizeA(text_size, FLT_MAX, 0.0f, detail.data()).x,
        std::max(1.0f, line.get_size().x - image_width - gap)
    );
    const float       x           = std::round(line.get_center().x - (0.5f * (image_width + gap + text_width)));
    const ImVec2      image_center{x + (0.5f * image_width), line.get_center().y};
    Touch_place       text        = line;
    text.min.x = x + image_width + gap;
    text.max.x = text.min.x + text_width + 1.0f;
    fitted_text(text, 13.0f, ImVec2{0.0f, 0.5f}, colors.text, detail.data());
    if (is_none) {
        ImFont* const icon_font = m_imgui_renderer.material_design_font();
        if (icon_font != nullptr) {
            draw_icon(icon_font, image_center, dp(image_height), colors.symbol, touch_icons::c_close);
        }
    } else {
        Tile_renderer& tile_renderer = m_selection_window.get_tile_renderer();
        tile_renderer.draw_unit_tile(tile_renderer.get_single_unit_tile(city->player, state.type), glm::vec2{image_center.x, image_center.y}, dp(image_height));
        if (!is_open) { // dimmed under a veil of the fill
            const ImVec2 half{0.5f * image_width, 0.6f * dp(image_height)};
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2{image_center.x - half.x, image_center.y - half.y}, ImVec2{image_center.x + half.x, image_center.y + half.y},
                ImGui::GetColorU32(ImVec4{colors.fill.x, colors.fill.y, colors.fill.z, 0.6f})
            );
        }
    }
    return item.is_pressed;
}

// A change that loses progress is asked for with a first tap and made with a second one
void Touch_panel::tap_product(const Product_state& state)
{
    Player_control&          control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    const Unit* const        city    = (view != nullptr) ? view->find_own_unit(get_city_view().city) : nullptr;
    if (city == nullptr) {
        return;
    }
    const unit_id_t city_id = city->id;
    const unit_t    type    = state.type;
    if (!m_game.is_commanding()) {
        m_game.order_by_player([]() -> void {}); // goes back to now, as every order does
        return;
    }
    const Tiles&        tiles = *control.get_tiles();
    const char* const   name  = (type == Unit_none) ? "None" : tiles.get_unit_type(type).name.c_str();
    Unit_card::Text     refusal{};
    if (!control.is_own_turn()) {
        print(refusal, "It is not your turn");
    } else if (state.block == Product_block::no_way_out) {
        print(refusal, "{}: no way out of the city", name);
    } else if (state.block == Product_block::technology) {
        print(refusal, "{} needs technology {}", name, state.tech_level);
    }
    if (refusal[0] != '\0') {
        cancel_waiting();
        control.show_message(refusal.data());
        return;
    }
    if (type == city->production) {
        cancel_waiting();
        return;
    }
    const bool is_confirmed = (m_product_question.city == city_id) && (m_product_question.type == type);
    const int  progress     = city->production_progress;
    if (!is_confirmed && (state.kept < progress)) {
        Product_question& question = m_product_question;
        question.city     = city_id;
        question.type     = type;
        question.from     = city->production;
        question.progress = progress;
        question.turn     = view->turn;
        if (type == Unit_none) {
            print(question.title, "Make nothing?");
        } else {
            print(question.title, "{} in place of {}?", name, tiles.get_unit_type(city->production).name);
        }
        if (state.kept > 0) {
            print(question.detail, "Of {} turn{} of progress {} {} kept", progress, (progress == 1) ? "" : "s", state.kept, (state.kept == 1) ? "is" : "are");
        } else {
            print(question.detail, "{} turn{} of progress {} lost", progress, (progress == 1) ? "" : "s", (progress == 1) ? "is" : "are");
        }
        print(question.hint, "Tap {} again to change", name);
        control.show_message(std::string{});
        return;
    }
    cancel_waiting();
    control.show_message(std::string{});
    m_game.order_by_player([&control, city_id, type]() -> void { control.set_production(city_id, type); });
}

// On from a city that Next of the units has reached: to the next one that needs an order, as long as there is one.
// Else through the own cities, in the order of their ids.
void Touch_panel::select_city(const Search_direction direction)
{
    m_game.show_now();
    Player_control&          control = m_game.get_control();
    const Player_view* const view    = control.get_view();
    if (view == nullptr) {
        return;
    }
    control.cancel_aim();
    cancel_waiting();
    if (control.is_reached_by_next()) {
        const unit_id_t next_unit = control.find_next(direction);
        if ((next_unit != no_unit_id) && (next_unit != get_city_view().city)) {
            control.select_next(direction);
            return;
        }
    }
    const Tiles&    tiles    = *control.get_tiles();
    const unit_id_t current  = get_city_view().city;
    unit_id_t       first    = no_unit_id;
    unit_id_t       last     = no_unit_id;
    unit_id_t       previous = no_unit_id;
    unit_id_t       next     = no_unit_id;
    for (const Unit& unit : view->own_units) {
        if (!is_city(tiles, unit)) {
            continue;
        }
        first    = (first == no_unit_id) ? unit.id : std::min(first, unit.id);
        last     = std::max(last, unit.id);
        previous = ((unit.id < current) && (unit.id > previous)) ? unit.id : previous;
        next     = ((unit.id > current) && ((next == no_unit_id) || (unit.id < next))) ? unit.id : next;
    }
    const bool      is_previous = direction == Search_direction::previous;
    const unit_id_t found       = is_previous
        ? ((previous != no_unit_id) ? previous : last)
        : ((next     != no_unit_id) ? next     : first);
    if (found != no_unit_id) {
        control.pick_unit(found);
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

} // namespace hextiles
