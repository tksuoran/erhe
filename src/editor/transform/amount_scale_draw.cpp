#include "transform/amount_scale_draw.hpp"
#include "transform/amount_scale.hpp"

#include "scene/viewport_scene_view.hpp"

#include "erhe_math/viewport.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr ImU32 c_back_color    = IM_COL32( 16,  18,  22, 200);
constexpr ImU32 c_line_color    = IM_COL32(210, 215, 225, 255);
constexpr ImU32 c_label_color   = IM_COL32(190, 195, 205, 255);
constexpr ImU32 c_value_color   = IM_COL32( 90, 170, 255, 255);
constexpr ImU32 c_over_color    = IM_COL32(230,  90,  70, 255); // over the limit
constexpr ImU32 c_limit_color   = IM_COL32(255, 220,  90, 255);
constexpr ImU32 c_pointer_color = IM_COL32( 90, 170, 255, 110);

using Text = fmt::basic_memory_buffer<char, 128>;

// Ends with a zero, which is not in the size that fmt tells.
void format_value(Text& out, const Amount_scale_parameters& parameters, const float value)
{
    out.clear();
    if (parameters.kind == Amount_scale_kind::fraction) {
        fmt::format_to(std::back_inserter(out), "{:.4g}%", 100.0f * value);
    } else {
        fmt::format_to(std::back_inserter(out), "{:.4g}", value);
    }
    out.push_back('\0');
}

} // anonymous namespace

void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view)
{
    ImDrawList* const           draw_list           = ImGui::GetWindowDrawList();
    const erhe::math::Viewport& window_viewport     = view.get_window_viewport();
    const erhe::math::Viewport& projection_viewport = view.get_projection_viewport();
    if (!scale.is_active() || (draw_list == nullptr) || (projection_viewport.width < 1) || (projection_viewport.height < 1)) {
        return;
    }
    const Amount_scale_parameters& parameters    = scale.get_parameters();
    const bool                     is_horizontal = (parameters.axis == Amount_scale_axis::horizontal);
    const bool                     is_bottom_up  = view.get_framebuffer_origin() == erhe::math::Framebuffer_origin::bottom_left;
    const ImVec2 screen_min{static_cast<float>(window_viewport.x), static_cast<float>(window_viewport.y)};
    const ImVec2 screen_max{screen_min.x + static_cast<float>(window_viewport.width), screen_min.y + static_cast<float>(window_viewport.height)};
    const auto to_screen = [&](const glm::vec2 place) -> ImVec2 {
        const float x = ((place.x - static_cast<float>(projection_viewport.x)) * static_cast<float>(window_viewport.width))  / static_cast<float>(projection_viewport.width);
        const float y = ((place.y - static_cast<float>(projection_viewport.y)) * static_cast<float>(window_viewport.height)) / static_cast<float>(projection_viewport.height);
        return ImVec2{screen_min.x + x, is_bottom_up ? (screen_max.y - y) : (screen_min.y + y)};
    };
    const float font_size = ImGui::GetFontSize();
    const float tick      = 0.4f * font_size;
    const float gap       = 0.3f * font_size;

    // The line of the scale is beside the place where the edit started, on the side that has room.
    const ImVec2 start = to_screen(parameters.pointer);
    const float  apart = 3.5f * font_size;
    const float  depth = is_horizontal ? (4.0f * font_size) : (12.0f * font_size); // across the line, with the texts
    const float  line  = is_horizontal
        ? (((start.y + apart + depth) < screen_max.y) ? (start.y + apart) : (start.y - apart - font_size))
        : (((start.x + apart + depth) < screen_max.x) ? (start.x + apart) : (start.x - apart - depth));
    // A point of the scale: along the axis by value, across it in pixels from the line.
    const auto at = [&](const float value, const float across) -> ImVec2 {
        const float  place = scale.get_place(value);
        const ImVec2 point = to_screen(is_horizontal ? glm::vec2{place, parameters.pointer.y} : glm::vec2{parameters.pointer.x, place});
        return is_horizontal ? ImVec2{point.x, line + across} : ImVec2{line + across, point.y};
    };
    const ImVec2 low_end     = at(parameters.least,    0.0f);
    const ImVec2 high_end    = at(parameters.greatest, 0.0f);
    const ImVec2 line_min{std::min(low_end.x, high_end.x), std::min(low_end.y, high_end.y)};
    const ImVec2 line_max{std::max(low_end.x, high_end.x), std::max(low_end.y, high_end.y)};

    Text text;
    Text value_text;
    format_value(text, parameters, state.value);
    fmt::format_to(std::back_inserter(value_text), "{} {}", parameters.label, text.data());
    value_text.push_back('\0');
    const ImVec2 value_size = ImGui::CalcTextSize(value_text.data());
    const ImVec2 limit_size = (*state.limit_text != '\0') ? ImGui::CalcTextSize(state.limit_text) : ImVec2{0.0f, 0.0f};
    const float  marker     = 0.5f * font_size;

    draw_list->PushClipRect(screen_min, screen_max, true);
    const float  label_depth = is_horizontal ? font_size : (4.0f * font_size);
    const ImVec2 back_min = is_horizontal
        ? ImVec2{line_min.x - font_size, line - marker - (3.0f * gap) - ((limit_size.x > 0.0f) ? (2.0f * font_size) : font_size)}
        : ImVec2{line - marker - gap, line_min.y - font_size};
    const ImVec2 back_max = is_horizontal
        ? ImVec2{std::max(line_max.x + font_size, line_min.x + limit_size.x), line + tick + gap + label_depth + gap}
        : ImVec2{line + tick + gap + label_depth + gap, line_max.y + font_size};
    draw_list->AddRectFilled(back_min, back_max, c_back_color, 0.4f * font_size);

    // The line, in another color from the limit on.
    draw_list->AddLine(low_end, high_end, c_line_color, 2.0f);
    const bool is_limit_on_scale = std::isfinite(state.limit) && (state.limit < (0.999f * parameters.greatest));
    if (is_limit_on_scale) {
        draw_list->AddLine(at(state.limit, 0.0f), high_end, c_over_color, 3.0f);
    }

    // The ticks, and the labels that have room: 0 and the end first.
    static thread_local std::vector<Amount_tick>             ticks;
    static thread_local std::vector<std::pair<float, float>> taken; // along the axis
    scale.get_ticks(ticks);
    taken.clear();
    const auto add_label = [&](const float value) {
        format_value(text, parameters, value);
        const ImVec2 size   = ImGui::CalcTextSize(text.data());
        const ImVec2 place  = at(value, tick + gap);
        const float  middle = is_horizontal ? place.x : place.y;
        const float  half   = 0.5f * (is_horizontal ? (size.x + (0.8f * font_size)) : size.y);
        const std::pair<float, float> range{middle - half, middle + half};
        if (std::ranges::any_of(taken, [&range](const std::pair<float, float>& other) { return (range.first < other.second) && (other.first < range.second); })) {
            return;
        }
        taken.push_back(range);
        draw_list->AddText(is_horizontal ? ImVec2{place.x - (0.5f * size.x), place.y} : ImVec2{place.x, place.y - (0.5f * size.y)}, c_label_color, text.data());
    };
    add_label(0.0f);
    add_label(parameters.greatest);
    add_label(parameters.least);
    float last_tick = scale.get_place(0.0f);
    for (const Amount_tick& entry : ticks) {
        const float place = scale.get_place(entry.value);
        if ((entry.value != 0.0f) && !entry.is_major && (std::abs(place - last_tick) < 4.0f)) {
            continue;
        }
        last_tick = place;
        draw_list->AddLine(at(entry.value, 0.0f), at(entry.value, entry.is_major ? tick : (0.5f * tick)), c_line_color, 1.0f);
    }
    for (const Amount_tick& entry : ticks | std::views::reverse) { // the larger values first: near 0 the ticks are close
        if (entry.is_major) {
            add_label(entry.value);
        }
    }
    for (const float value : {parameters.least, parameters.greatest}) {
        draw_list->AddLine(at(value, 0.0f), at(value, tick), c_line_color, 1.0f);
    }

    // Where the pointer is along the axis, and the marker at the value that the edit has.
    if (const std::optional<glm::vec2> pointer = view.get_position_in_viewport(); pointer.has_value()) {
        const ImVec2 place = to_screen(pointer.value());
        draw_list->AddLine(place, is_horizontal ? ImVec2{place.x, line} : ImVec2{line, place.y}, c_pointer_color, 1.0f);
    }
    const ImVec2 tip = at(state.value, 0.0f);
    if (is_horizontal) {
        draw_list->AddTriangleFilled(tip, ImVec2{tip.x - (0.7f * marker), tip.y - marker}, ImVec2{tip.x + (0.7f * marker), tip.y - marker}, c_value_color);
        const float top = line - marker - gap - font_size;
        const float x   = std::clamp(tip.x - (0.5f * value_size.x), back_min.x + gap, std::max(back_min.x + gap, back_max.x - gap - value_size.x));
        draw_list->AddText(ImVec2{x, top}, c_value_color, value_text.data());
        draw_list->AddText(ImVec2{back_min.x + font_size, top - font_size - gap}, c_limit_color, state.limit_text);
    } else {
        draw_list->AddTriangleFilled(tip, ImVec2{tip.x - marker, tip.y - (0.7f * marker)}, ImVec2{tip.x - marker, tip.y + (0.7f * marker)}, c_value_color);
        const ImVec2 corner{back_max.x + gap, tip.y - (0.5f * font_size)};
        draw_list->AddRectFilled(ImVec2{corner.x - gap, corner.y - gap}, ImVec2{corner.x + value_size.x + gap, corner.y + font_size + gap}, c_back_color, 0.3f * font_size);
        draw_list->AddText(corner, c_value_color, value_text.data());
    }
    draw_list->PopClipRect();
}

} // namespace editor
