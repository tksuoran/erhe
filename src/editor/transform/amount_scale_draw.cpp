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

// Between the pixels of the view's image, which the scale uses, and those of the screen.
class Screen_mapping
{
public:
    explicit Screen_mapping(const Viewport_scene_view& view)
        : m_projection  {view.get_projection_viewport()}
        , m_window      {view.get_window_viewport()}
        , m_is_bottom_up{view.get_framebuffer_origin() == erhe::math::Framebuffer_origin::bottom_left}
    {
    }

    [[nodiscard]] auto is_valid() const -> bool
    {
        return (m_projection.width > 0) && (m_projection.height > 0) && (m_window.width > 0) && (m_window.height > 0);
    }

    [[nodiscard]] auto to_screen(const glm::vec2 place) const -> ImVec2
    {
        const float x = ((place.x - static_cast<float>(m_projection.x)) * static_cast<float>(m_window.width))  / static_cast<float>(m_projection.width);
        const float y = ((place.y - static_cast<float>(m_projection.y)) * static_cast<float>(m_window.height)) / static_cast<float>(m_projection.height);
        const float top    = static_cast<float>(m_window.y);
        const float bottom = top + static_cast<float>(m_window.height);
        return ImVec2{static_cast<float>(m_window.x) + x, m_is_bottom_up ? (bottom - y) : (top + y)};
    }

    [[nodiscard]] auto from_screen(const ImVec2 screen) const -> glm::vec2
    {
        const float x = screen.x - static_cast<float>(m_window.x);
        const float y = m_is_bottom_up ? (static_cast<float>(m_window.y + m_window.height) - screen.y) : (screen.y - static_cast<float>(m_window.y));
        return glm::vec2{
            static_cast<float>(m_projection.x) + ((x * static_cast<float>(m_projection.width))  / static_cast<float>(m_window.width)),
            static_cast<float>(m_projection.y) + ((y * static_cast<float>(m_projection.height)) / static_cast<float>(m_window.height))
        };
    }

private:
    erhe::math::Viewport m_projection;
    erhe::math::Viewport m_window;
    bool                 m_is_bottom_up{false};
};

// The sizes across the axis, in pixels.
class Scale_metrics
{
public:
    Scale_metrics()
        : font  {ImGui::GetFontSize()}
        , tick  {0.4f * font}
        , gap   {0.3f * font}
        , marker{0.5f * font}
    {
    }
    // From the edge of the area to the line: above a horizontal one the limit, the value and the marker.
    [[nodiscard]] auto get_line(const bool is_horizontal) const -> float
    {
        return is_horizontal ? ((2.0f * (font + gap)) + marker) : (marker + gap);
    }
    [[nodiscard]] auto get_depth(const bool is_horizontal) const -> float
    {
        return get_line(is_horizontal) + tick + gap + (is_horizontal ? font : (11.0f * font)); // beside a vertical one ticks and value
    }

    float font;
    float tick;
    float gap;
    float marker;
};

} // anonymous namespace

auto get_amount_scale_area(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view) -> Amount_scale_area
{
    const Screen_mapping mapping{view};
    if (!scale.is_active() || !mapping.is_valid()) {
        return {};
    }
    const Scale_metrics            metrics;
    const Amount_scale_parameters& parameters    = scale.get_parameters();
    const bool                     is_horizontal = (parameters.axis == Amount_scale_axis::horizontal);
    const auto at = [&](const float value) -> ImVec2 {
        const float place = scale.get_place(value);
        return mapping.to_screen(is_horizontal ? glm::vec2{place, parameters.pointer.y} : glm::vec2{parameters.pointer.x, place});
    };
    const ImVec2 a     = at(parameters.least);
    const ImVec2 b     = at(parameters.greatest);
    const float  depth = metrics.get_depth(is_horizontal);
    Amount_scale_area area{.start = mapping.to_screen(parameters.pointer)};
    if (is_horizontal) {
        const float text = ImGui::CalcTextSize(state.limit_text).x;
        area.min  = ImVec2{std::min(a.x, b.x) - metrics.font, 0.0f};
        area.size = ImVec2{std::max(std::abs(a.x - b.x), text) + (2.0f * metrics.font), depth};
    } else {
        area.min  = ImVec2{0.0f, std::min(a.y, b.y) - metrics.font};
        area.size = ImVec2{depth, std::abs(a.y - b.y) + (2.0f * metrics.font)};
    }
    return area;
}

auto get_amount_scale_pointer(const Viewport_scene_view& view, const ImVec2 screen) -> glm::vec2
{
    const Screen_mapping mapping{view};
    return mapping.is_valid() ? mapping.from_screen(screen) : glm::vec2{0.0f};
}

void draw_amount_scale_pointer(const Amount_scale& scale, const Viewport_scene_view& view, const ImVec2 min)
{
    const Screen_mapping           mapping{view};
    const std::optional<glm::vec2> pointer = view.get_position_in_viewport();
    if (!scale.is_active() || !mapping.is_valid() || !pointer.has_value()) {
        return;
    }
    const Scale_metrics metrics;
    const bool          is_horizontal = (scale.get_parameters().axis == Amount_scale_axis::horizontal);
    const ImVec2        place         = mapping.to_screen(pointer.value());
    const float         line          = (is_horizontal ? min.y : min.x) + metrics.get_line(is_horizontal);
    ImGui::GetWindowDrawList()->AddLine(place, is_horizontal ? ImVec2{place.x, line} : ImVec2{line, place.y}, c_pointer_color, 1.0f);
}

void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view, const ImVec2 min)
{
    ImDrawList* const    draw_list = ImGui::GetWindowDrawList();
    const Screen_mapping mapping{view};
    if (!scale.is_active() || !mapping.is_valid()) {
        return;
    }
    const Scale_metrics            metrics;
    const Amount_scale_parameters& parameters    = scale.get_parameters();
    const bool                     is_horizontal = (parameters.axis == Amount_scale_axis::horizontal);
    const float                    font_size     = metrics.font;
    const float                    tick          = metrics.tick;
    const float                    gap           = metrics.gap;
    const float                    marker        = metrics.marker;
    const float                    line          = (is_horizontal ? min.y : min.x) + metrics.get_line(is_horizontal);
    // A point of the scale: along the axis by value, across it in pixels from the line.
    const auto at = [&](const float value, const float across) -> ImVec2 {
        const float  place = scale.get_place(value);
        const ImVec2 point = mapping.to_screen(is_horizontal ? glm::vec2{place, parameters.pointer.y} : glm::vec2{parameters.pointer.x, place});
        return is_horizontal ? ImVec2{point.x, line + across} : ImVec2{line + across, point.y};
    };
    const ImVec2 low_end  = at(parameters.least,    0.0f);
    const ImVec2 high_end = at(parameters.greatest, 0.0f);

    Text text;
    Text value_text;
    format_value(text, parameters, state.value);
    fmt::format_to(std::back_inserter(value_text), "{} {}", parameters.label, text.data());
    value_text.push_back('\0');
    const ImVec2 value_size = ImGui::CalcTextSize(value_text.data());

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

    // The marker at the value that the edit has.
    const ImVec2 tip = at(state.value, 0.0f);
    if (is_horizontal) {
        const float left  = std::min(low_end.x, high_end.x);
        const float right = std::max(low_end.x, high_end.x);
        draw_list->AddTriangleFilled(tip, ImVec2{tip.x - (0.7f * marker), tip.y - marker}, ImVec2{tip.x + (0.7f * marker), tip.y - marker}, c_value_color);
        const float top = line - marker - gap - font_size;
        const float x   = std::clamp(tip.x - (0.5f * value_size.x), left, std::max(left, right - value_size.x));
        draw_list->AddText(ImVec2{x, top}, c_value_color, value_text.data());
        draw_list->AddText(ImVec2{left, top - font_size - gap}, c_limit_color, state.limit_text);
    } else {
        draw_list->AddTriangleFilled(tip, ImVec2{tip.x - marker, tip.y - (0.7f * marker)}, ImVec2{tip.x - marker, tip.y + (0.7f * marker)}, c_value_color);
        draw_list->AddText(ImVec2{line + tick + gap + (4.5f * font_size), tip.y - (0.5f * font_size)}, c_value_color, value_text.data());
    }
}

} // namespace editor
