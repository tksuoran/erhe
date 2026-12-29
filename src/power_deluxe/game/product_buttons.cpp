#include "game/product_buttons.hpp"

#include "game/product_combo.hpp"
#include "game/ui_style.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "tile_renderer.hpp"
#include "tiles.hpp"
#include "touch_icons.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"
#include "unit_type.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace power_deluxe {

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

constexpr std::array<const char*, max_pause_turn_count> c_pause_labels{"Pause 1", "Pause 2", "Pause 3"};

template <typename... Arguments>
void print(Unit_card::Text& out_text, fmt::format_string<Arguments...> format, Arguments&&... arguments)
{
    *fmt::format_to_n(out_text.data(), out_text.size() - 1, format, std::forward<Arguments>(arguments)...).out = '\0';
}

}

void Product_question::clear()
{
    city = no_unit_id;
}

auto Product_question::is_asked() const -> bool
{
    return city != no_unit_id;
}

auto Product_question::is_valid(const Player_view& view) const -> bool
{
    const Unit* const unit = view.find_own_unit(city);
    return (unit != nullptr) && (unit->production == from) && (unit->production_progress == progress) && (view.turn == turn);
}

// Rule R29; the one with the turns that are left is marked
auto pause_button(const Touch_place& place, const Player_control& control, ImFont* const icon_font, const Unit& city, const int turns) -> bool
{
    const bool          is_current = city.pause_turns_left == turns;
    const bool          is_open    = control.is_own_turn();
    const Hexagon_state item       = hexagon_item(c_pause_labels[static_cast<std::size_t>(turns - 1)], place);
    const Button_colors colors     = get_button_colors(
        item.is_held ? Button_look::selected : (!is_open ? Button_look::disabled : (is_current ? Button_look::selected : Button_look::normal))
    );
    draw_hexagon(place, colors.fill, is_current ? get_button_colors(Button_look::selected).border : colors.border, is_current ? 2.5f : 1.0f);

    // The icon and the word, and the turns below them
    const Touch_place upper     = get_hexagon_line_place(place, 0.29f, 0.38f);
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

// One that can not be made now looks disabled, and a press tells the reason
auto product_button(
    const Touch_place&      place,
    const Player_control&   control,
    Tile_renderer&          tile_renderer,
    ImFont* const           icon_font,
    const Unit&             city,
    const Product_state&    state,
    const Product_question& question
) -> bool
{
    constexpr float image_height = 20.0f;

    const bool        is_none    = state.type == Unit_none;
    const bool        is_current = state.type == city.production;
    const bool        is_open    = (state.block == Product_block::none) && control.is_own_turn();
    const bool        is_asked   = (question.city == city.id) && (question.type == state.type);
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
    const int            turns = std::max(1, state.time - state.kept) + city.pause_turns_left;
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
        if (icon_font != nullptr) {
            draw_icon(icon_font, image_center, dp(image_height), colors.symbol, touch_icons::c_close);
        }
    } else {
        tile_renderer.draw_unit_tile(tile_renderer.get_single_unit_tile(city.player, state.type), glm::vec2{image_center.x, image_center.y}, dp(image_height));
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
auto tap_product_of(Player_control& control, const Player_view& view, const Unit& city, const Product_state& state, Product_question& question) -> Product_tap
{
    const unit_t        type  = state.type;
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
        question.clear();
        control.show_message(refusal.data());
        return Product_tap::refused;
    }
    if (type == city.production) {
        question.clear();
        return Product_tap::current;
    }
    const bool is_confirmed = (question.city == city.id) && (question.type == type);
    const int  progress     = city.production_progress;
    if (!is_confirmed && (state.kept < progress)) {
        question.city     = city.id;
        question.type     = type;
        question.from     = city.production;
        question.progress = progress;
        question.turn     = view.turn;
        if (type == Unit_none) {
            print(question.title, "Make nothing?");
        } else {
            print(question.title, "{} in place of {}?", name, tiles.get_unit_type(city.production).name);
        }
        if (state.kept > 0) {
            print(question.detail, "Of {} turn{} of progress {} {} kept", progress, (progress == 1) ? "" : "s", state.kept, (state.kept == 1) ? "is" : "are");
        } else {
            print(question.detail, "{} turn{} of progress {} lost", progress, (progress == 1) ? "" : "s", (progress == 1) ? "is" : "are");
        }
        print(question.hint, "Tap {} again to change", name);
        control.show_message(std::string{});
        return Product_tap::asked;
    }
    question.clear();
    control.show_message(std::string{});
    return Product_tap::change;
}

} // namespace power_deluxe
