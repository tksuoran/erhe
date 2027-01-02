#include "transform/amount_scale_draw.hpp"
#include "transform/amount_scale.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <ranges>
#include <utility>
#include <vector>

namespace editor {

namespace {

constexpr ImU32 c_line_color  = IM_COL32(210, 215, 225, 255);
constexpr ImU32 c_label_color = IM_COL32(190, 195, 205, 255);
constexpr ImU32 c_value_color = IM_COL32( 90, 170, 255, 255);
constexpr ImU32 c_over_color  = IM_COL32(230,  90,  70, 255); // over the limit
constexpr ImU32 c_limit_color = IM_COL32(255, 220,  90, 255);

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

// The heights, in pixels.
class Scale_metrics
{
public:
    explicit Scale_metrics(const Amount_scale_state& state)
        : font  {ImGui::GetFontSize()}
        , tick  {0.4f * font}
        , gap   {0.3f * font}
        , marker{0.5f * font}
        , value {(state.limit_text != nullptr) ? (font + gap) : 0.0f}
        , line  {value + font + gap + marker}
        , height{line + tick + gap + font}
    {
    }

    float font;
    float tick;
    float gap;
    float marker;
    float value; // from the top to the row of the value, under that of the limit
    float line;
    float height;
};

} // anonymous namespace

auto get_amount_scale_inset() -> float
{
    return ImGui::GetFontSize();
}

auto get_amount_scale_size(const Amount_scale& scale, const Amount_scale_state& state) -> ImVec2
{
    const float text = (state.limit_text != nullptr) ? ImGui::CalcTextSize(state.limit_text).x : 0.0f;
    return ImVec2{std::max(scale.get_parameters().length, text) + (2.0f * get_amount_scale_inset()), Scale_metrics{state}.height};
}

void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, const ImVec2 min)
{
    ImDrawList* const              draw_list  = ImGui::GetWindowDrawList();
    const Scale_metrics            metrics    {state};
    const Amount_scale_parameters& parameters = scale.get_parameters();
    const float                    left       = min.x + get_amount_scale_inset();
    const float                    right      = left + parameters.length;
    const float                    line       = min.y + metrics.line;
    const float                    tick       = metrics.tick;
    const auto at = [&scale, left](const float value) -> float {
        return left + scale.get_place(value);
    };

    draw_list->AddLine(ImVec2{left, line}, ImVec2{right, line}, c_line_color, 2.0f);
    if (state.limit < (0.999f * parameters.greatest)) {
        draw_list->AddLine(ImVec2{at(state.limit), line}, ImVec2{at(parameters.greatest), line}, c_over_color, 3.0f);
    }

    // The ticks, and the labels that have room: 0 and the ends first.
    static thread_local std::vector<Amount_tick>             ticks;
    static thread_local std::vector<std::pair<float, float>> taken;
    Text text;
    scale.get_ticks(ticks);
    taken.clear();
    const auto add_label = [&](const float value) {
        format_value(text, parameters, value);
        const float size   = ImGui::CalcTextSize(text.data()).x;
        const float middle = at(value);
        const float half   = 0.5f * (size + (0.8f * metrics.font));
        const std::pair<float, float> range{middle - half, middle + half};
        if (std::ranges::any_of(taken, [&range](const std::pair<float, float>& other) { return (range.first < other.second) && (other.first < range.second); })) {
            return;
        }
        taken.push_back(range);
        draw_list->AddText(ImVec2{middle - (0.5f * size), line + tick + metrics.gap}, c_label_color, text.data());
    };
    add_label(0.0f);
    add_label(parameters.greatest);
    add_label(parameters.least);
    float last_tick = at(0.0f);
    for (const Amount_tick& entry : ticks) {
        const float place = at(entry.value);
        if ((entry.value != 0.0f) && !entry.is_major && (std::abs(place - last_tick) < 4.0f)) {
            continue;
        }
        last_tick = place;
        draw_list->AddLine(ImVec2{place, line}, ImVec2{place, line + (entry.is_major ? tick : (0.5f * tick))}, c_line_color, 1.0f);
    }
    for (const Amount_tick& entry : ticks | std::views::reverse) { // the larger values first: near 0 the ticks are close
        if (entry.is_major) {
            add_label(entry.value);
        }
    }
    draw_list->AddLine(ImVec2{left,  line}, ImVec2{left,  line + tick}, c_line_color, 1.0f);
    draw_list->AddLine(ImVec2{right, line}, ImVec2{right, line + tick}, c_line_color, 1.0f);

    // The marker at the value, which it tells, and the limit.
    Text value_text;
    format_value(text, parameters, state.value);
    fmt::format_to(std::back_inserter(value_text), "{} {}", parameters.label, text.data());
    value_text.push_back('\0');
    const float value_width = ImGui::CalcTextSize(value_text.data()).x;
    const float tip         = at(state.value);
    const float marker      = metrics.marker;
    draw_list->AddTriangleFilled(ImVec2{tip, line}, ImVec2{tip - (0.7f * marker), line - marker}, ImVec2{tip + (0.7f * marker), line - marker}, c_value_color);
    draw_list->AddText(ImVec2{std::clamp(tip - (0.5f * value_width), left, std::max(left, right - value_width)), min.y + metrics.value}, c_value_color, value_text.data());
    if (state.limit_text != nullptr) {
        draw_list->AddText(ImVec2{left, min.y}, c_limit_color, state.limit_text);
    }
}

} // namespace editor
