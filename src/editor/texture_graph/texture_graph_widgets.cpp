#ifndef IMGUI_DEFINE_MATH_OPERATORS
#   define IMGUI_DEFINE_MATH_OPERATORS
#endif

#include "texture_graph/texture_graph_widgets.hpp"

#include "graph_editor/graph_editor_widgets.hpp" // imgui_enum_combo, imgui_color_edit

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/nodes/texture_target_size.hpp"
#include "texture_graph/nodes/texture_target_tables.hpp"

#include "erhe_math/hermite.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

using erhe::texgen::Gradient_stop;
using erhe::texgen::Gradient_interpolation;
using erhe::texgen::Curve_point;
using erhe::texgen::Point_2d;
using erhe::texgen::Spline_point;

void imgui_bake_refusals(const Bake_refusal_cache& refusals, const std::uint64_t bake_serial)
{
    for (const Bake_refusal& refusal : refusals.get_refusals()) {
        if (refusal.bake_serial != bake_serial) {
            continue;
        }
        char text[256];
        const fmt::format_to_n_result<char*> result = fmt::format_to_n(
            text, sizeof(text) - 1, "{} slot not compressed: {}", c_str(refusal.slot), refusal.reason
        );
        *result.out = '\0';
        graph_wrapped_text(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, text);
    }
}

auto imgui_target_size_rows(Target_size& target_size, const float scale) -> bool
{
    bool changed    = false;
    int  mode_index = static_cast<int>(target_size.get_mode());
    graph_parameter_row("Resolution");
    if (imgui_enum_combo("size_mode", mode_index, c_target_size_mode_labels, c_target_size_mode_count, scale)) {
        target_size.set_mode(static_cast<Target_size_mode>(mode_index));
        changed = true;
    }
    if (target_size.get_mode() == Target_size_mode::absolute) {
        int size_index = target_size.get_size_index();
        graph_parameter_row("Size");
        if (imgui_enum_combo("size", size_index, texture_target_tables::c_size_names, texture_target_tables::c_size_count, scale)) {
            target_size.set_size_index(size_index);
            changed = true;
        }
        return changed;
    }
    int scale_index = target_size.get_scale_index();
    graph_parameter_row("Scale");
    // The widest resolved size leaves the combo the same width at every one.
    const float text_width = ImGui::CalcTextSize("2048").x;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - text_width - ImGui::GetStyle().ItemSpacing.x);
    if (imgui_enum_combo("size_scale", scale_index, c_target_scale_labels, c_target_scale_count, scale)) {
        target_size.set_scale_index(scale_index);
        changed = true;
    }
    ImGui::SameLine();
    ImGui::Text("%d", target_size.get_size());
    return changed;
}

namespace {

constexpr const char*               c_mip_filter_names[]  = { "box", "lanczos", "kaiser", "mitchell" };
constexpr const char*               c_mip_class_names[]   = { "color", "normal", "data" };
constexpr const char*               c_mip_class_labels[]  = { "Color mips", "Normal mips", "Data mips" };
constexpr float                     c_mip_lobes_min       = 2.0f;
constexpr float                     c_mip_lobes_max       = 4.0f;
constexpr float                     c_mip_alpha_min       = 2.0f;
constexpr float                     c_mip_alpha_max       = 8.0f;
constexpr const char*               c_variance_key        = "normal_variance_roughness";
constexpr float                     c_variance_min        = 0.0f;
constexpr float                     c_variance_max        = 2.0f;

[[nodiscard]] auto clamp_round(const float value, const float min_value, const float max_value) -> float
{
    return std::round(std::clamp(value, min_value, max_value) * 100.0f) / 100.0f;
}

// The drag shows its own value; value takes the clamped, rounded one at the edit's end. True then.
[[nodiscard]] auto imgui_mip_slider(const char* label, float& value, const float min_value, const float max_value) -> bool
{
    ImGuiStorage* const storage = ImGui::GetStateStorage();
    const ImGuiID       id      = ImGui::GetID(label);
    float               shown   = (ImGui::GetActiveID() == id) ? storage->GetFloat(id, value) : value;
    ImGui::SliderFloat(label, &shown, min_value, max_value, "%.2f");
    if (ImGui::IsItemActive()) {
        storage->SetFloat(id, shown);
    }
    if (!ImGui::IsItemDeactivatedAfterEdit()) {
        return false;
    }
    value = clamp_round(shown, min_value, max_value);
    return true;
}

constexpr float pi = 3.14159265359f;

[[nodiscard]] auto clamp01(const float v) -> float
{
    return (v < 0.0f) ? 0.0f : (v > 1.0f) ? 1.0f : v;
}

// Evaluates the gradient at x for the display ramp. Alloc-free: the bracketing
// stops are found by linear scan (the stored stops are not kept sorted), so the
// per-frame node draw performs no heap allocation. Cubic is displayed as
// smoothstep (the true cubic ramp shows on the node's rendered thumbnail).
[[nodiscard]] auto evaluate_gradient(
    const std::vector<Gradient_stop>& stops,
    const Gradient_interpolation      interpolation,
    const float                       x
) -> ImVec4
{
    if (stops.empty()) {
        return ImVec4{0.0f, 0.0f, 0.0f, 1.0f};
    }
    const Gradient_stop* left  = nullptr;
    const Gradient_stop* right = nullptr;
    for (const Gradient_stop& s : stops) {
        if ((s.position <= x) && ((left  == nullptr) || (s.position > left->position ))) { left  = &s; }
        if ((s.position >= x) && ((right == nullptr) || (s.position < right->position))) { right = &s; }
    }
    if (left  == nullptr) { return ImVec4{right->color[0], right->color[1], right->color[2], right->color[3]}; }
    if (right == nullptr) { return ImVec4{left->color[0],  left->color[1],  left->color[2],  left->color[3]};  }
    if ((left == right) || (right->position <= left->position)) {
        return ImVec4{left->color[0], left->color[1], left->color[2], left->color[3]};
    }
    float t = (x - left->position) / (right->position - left->position);
    if (interpolation == Gradient_interpolation::constant) {
        return ImVec4{left->color[0], left->color[1], left->color[2], left->color[3]};
    }
    if ((interpolation == Gradient_interpolation::smoothstep) || (interpolation == Gradient_interpolation::cubic)) {
        t = 0.5f - (0.5f * std::cos(pi * t));
    }
    return ImVec4{
        left->color[0] + ((right->color[0] - left->color[0]) * t),
        left->color[1] + ((right->color[1] - left->color[1]) * t),
        left->color[2] + ((right->color[2] - left->color[2]) * t),
        left->color[3] + ((right->color[3] - left->color[3]) * t)
    };
}

// Evaluates the Hermite curve at x (mirror of the emitted GLSL, for the display
// polyline).
[[nodiscard]] auto evaluate_curve(const std::vector<Curve_point>& points, const float x) -> float
{
    if (points.empty()) {
        return x;
    }
    if (points.size() == 1) {
        return points[0].y;
    }
    std::size_t segment = points.size() - 2;
    for (std::size_t i = 0; (i + 1) < points.size(); ++i) {
        if ((i == (points.size() - 2)) || (x <= points[i + 1].x)) {
            segment = i;
            break;
        }
    }
    const Curve_point& a = points[segment];
    const Curve_point& b = points[segment + 1];
    float d = b.x - a.x;
    if (d < 1.0e-8f) {
        return a.y;
    }
    const float t = (x - a.x) / d;
    return erhe::math::hermite(t, d, a.y, a.right_slope, b.y, b.left_slope);
}

// Recomputes each point's tangent slopes from its neighbors (Catmull-Rom finite
// difference) so an edited curve stays smooth without tangent-handle editing.
void recompute_curve_slopes(std::vector<Curve_point>& points)
{
    // Scratch: the point coordinates as the shared slope helper reads them.
    static thread_local std::vector<float> xs;
    static thread_local std::vector<float> ys;
    xs.clear();
    ys.clear();
    for (const Curve_point& point : points) {
        xs.push_back(point.x);
        ys.push_back(point.y);
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const float slope = erhe::math::catmull_rom_slope(xs, ys, i);
        points[i].left_slope  = slope;
        points[i].right_slope = slope;
    }
}

// A square of uv space on screen, y down as row 0 of the image is uv.y = 0.
class Point_box
{
public:
    ImVec2 origin{};
    float  size  {1.0f};

    [[nodiscard]] auto to_screen(const float x, const float y) const -> ImVec2
    {
        return ImVec2{origin.x + (x * size), origin.y + (y * size)};
    }
    [[nodiscard]] auto to_uv(const ImVec2 screen) const -> ImVec2
    {
        return ImVec2{(screen.x - origin.x) / size, (screen.y - origin.y) / size};
    }
};

constexpr ImU32 c_point_color     = IM_COL32(230, 230, 230, 255);
constexpr ImU32 c_selected_color  = IM_COL32(255, 220,   0, 255);
constexpr ImU32 c_line_color      = IM_COL32(120, 205, 255, 255);
constexpr ImU32 c_handle_color    = IM_COL32(150, 150, 150, 255);

// Draws the background and quarter grid and places the box's hit area.
[[nodiscard]] auto begin_point_box(const float scale) -> Point_box
{
    static_cast<void>(scale);
    ImDrawList*  draw_list = ImGui::GetWindowDrawList();
    const ImRect rect      = graph_box(ImVec2{150.0f, 150.0f});
    const Point_box box{.origin = rect.Min, .size = rect.GetWidth()};
    const ImVec2 p1{box.origin.x + box.size, box.origin.y + box.size};
    draw_list->AddRectFilled(box.origin, p1, IM_COL32(24, 24, 24, 255));
    for (int i = 1; i < 4; ++i) {
        const float offset = box.size * static_cast<float>(i) / 4.0f;
        draw_list->AddLine(ImVec2{box.origin.x + offset, box.origin.y}, ImVec2{box.origin.x + offset, p1.y}, IM_COL32(50, 50, 50, 255));
        draw_list->AddLine(ImVec2{box.origin.x, box.origin.y + offset}, ImVec2{p1.x, box.origin.y + offset}, IM_COL32(50, 50, 50, 255));
    }
    draw_list->AddRect(box.origin, p1, IM_COL32(200, 200, 200, 255));
    ImGui::InvisibleButton("##box", ImVec2{box.size, box.size});
    return box;
}

[[nodiscard]] auto point_xy(const Point_2d& point) -> ImVec2
{
    return ImVec2{point.x, point.y};
}

[[nodiscard]] auto point_xy(const Spline_point& point) -> ImVec2
{
    return ImVec2{point.x, point.y};
}

// Index of the point nearest the mouse within the pick radius, -1 when none.
template <typename Point>
[[nodiscard]] auto pick_point(const std::vector<Point>& points, const Point_box& box, const float scale) -> int
{
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    int   nearest       = -1;
    float best_distance = 8.0f * scale;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const ImVec2 xy       = point_xy(points[i]);
        const ImVec2 screen   = box.to_screen(xy.x, xy.y);
        const float  distance = std::sqrt(((screen.x - mouse.x) * (screen.x - mouse.x)) + ((screen.y - mouse.y) * (screen.y - mouse.y)));
        if (distance < best_distance) {
            best_distance = distance;
            nearest       = static_cast<int>(i);
        }
    }
    return nearest;
}

// Drag of one point on the box's hit area (the last item): grabs the picked
// point on activation, keeping its offset to the mouse, and follows the mouse
// while the item is active. Returns true when the point moved.
template <typename Point>
[[nodiscard]] auto drag_point(
    std::vector<Point>& points,
    const Point_box&    box,
    const bool          double_clicked,
    int&                selected,
    const float         scale
) -> bool
{
    ImGuiStorage* storage    = ImGui::GetStateStorage();
    const ImGuiID drag_key   = ImGui::GetID("##drag");
    const ImGuiID offset_x   = ImGui::GetID("##drag_dx");
    const ImGuiID offset_y   = ImGui::GetID("##drag_dy");
    const bool    box_active = ImGui::IsItemActive();
    if (ImGui::IsItemActivated()) {
        const int picked = double_clicked ? -1 : pick_point(points, box, scale);
        storage->SetInt(drag_key, picked);
        if (picked >= 0) {
            const ImVec2 mouse_uv = box.to_uv(ImGui::GetIO().MousePos);
            const ImVec2 xy       = point_xy(points[static_cast<std::size_t>(picked)]);
            storage->SetFloat(offset_x, xy.x - mouse_uv.x);
            storage->SetFloat(offset_y, xy.y - mouse_uv.y);
            selected = picked;
        }
    }
    bool changed = false;
    const int dragging = storage->GetInt(drag_key, -1);
    if (box_active && (dragging >= 0) && (dragging < static_cast<int>(points.size()))) {
        const ImVec2 mouse_uv = box.to_uv(ImGui::GetIO().MousePos);
        const float  x        = clamp01(mouse_uv.x + storage->GetFloat(offset_x, 0.0f));
        const float  y        = clamp01(mouse_uv.y + storage->GetFloat(offset_y, 0.0f));
        Point& point = points[static_cast<std::size_t>(dragging)];
        if ((point.x != x) || (point.y != y)) {
            point.x = x;
            point.y = y;
            changed = true;
        }
        selected = dragging;
    }
    if (!box_active) {
        storage->SetInt(drag_key, -1);
    }
    return changed;
}

[[nodiscard]] auto distance_to_segment(const ImVec2 p, const ImVec2 a, const ImVec2 b) -> float
{
    const ImVec2 ab{b.x - a.x, b.y - a.y};
    const float  length_squared = (ab.x * ab.x) + (ab.y * ab.y);
    const float  t = (length_squared > 0.0f) ? clamp01((((p.x - a.x) * ab.x) + ((p.y - a.y) * ab.y)) / length_squared) : 0.0f;
    const ImVec2 closest{a.x + (t * ab.x), a.y + (t * ab.y)};
    return std::sqrt(((p.x - closest.x) * (p.x - closest.x)) + ((p.y - closest.y) * (p.y - closest.y)));
}

// types/polygon.gd add_point(): the point goes onto the nearest edge.
void insert_polygon_point(std::vector<Point_2d>& points, const Point_2d point, const Polygon_shape shape)
{
    const std::size_t count = points.size();
    if (count < 3) {
        points.push_back(point);
        return;
    }
    const ImVec2 p        = point_xy(point);
    float        best     = distance_to_segment(p, point_xy(points.front()), point_xy(points.back()));
    std::size_t  insert_at = 0;
    for (std::size_t i = 0; (i + 1) < count; ++i) {
        const float distance = distance_to_segment(p, point_xy(points[i]), point_xy(points[i + 1]));
        if (distance < best) {
            best      = distance;
            insert_at = i + 1;
        }
    }
    if ((shape == Polygon_shape::open) && (insert_at == 0)) {
        const float to_first = std::hypot(points.front().x - point.x, points.front().y - point.y);
        const float to_last  = std::hypot(points.back().x  - point.x, points.back().y  - point.y);
        if (to_first > to_last) {
            insert_at = count;
        }
    }
    points.insert(points.begin() + static_cast<std::ptrdiff_t>(insert_at), point);
}

[[nodiscard]] auto bezier_point(const Spline_point* p, const float t) -> ImVec2
{
    const float u  = 1.0f - t;
    const float w0 = u * u * u;
    const float w1 = 3.0f * u * u * t;
    const float w2 = 3.0f * u * t * t;
    const float w3 = t * t * t;
    return ImVec2{
        (w0 * p[0].x) + (w1 * p[1].x) + (w2 * p[2].x) + (w3 * p[3].x),
        (w0 * p[0].y) + (w1 * p[1].y) + (w2 * p[2].y) + (w3 * p[3].y)
    };
}

// types/lattice.gd interpolate_point(): bilinear in the cell of (u, v).
[[nodiscard]] auto lattice_point_at(const float u, const float v, const int size_x, const int size_y, const std::vector<Point_2d>& points) -> Point_2d
{
    const float fu = u * static_cast<float>(size_x);
    const float fv = v * static_cast<float>(size_y);
    const int   ix = std::clamp(static_cast<int>(std::floor(fu)), 0, size_x - 1);
    const int   iy = std::clamp(static_cast<int>(std::floor(fv)), 0, size_y - 1);
    const float tx = fu - static_cast<float>(ix);
    const float ty = fv - static_cast<float>(iy);
    const auto at = [&](const int x, const int y) -> const Point_2d& {
        return points[static_cast<std::size_t>(x + ((size_x + 1) * y))];
    };
    const Point_2d& p00 = at(ix,     iy);
    const Point_2d& p01 = at(ix,     iy + 1);
    const Point_2d& p10 = at(ix + 1, iy);
    const Point_2d& p11 = at(ix + 1, iy + 1);
    const Point_2d p0{p00.x + ((p01.x - p00.x) * ty), p00.y + ((p01.y - p00.y) * ty)};
    const Point_2d p1{p10.x + ((p11.x - p10.x) * ty), p10.y + ((p11.y - p10.y) * ty)};
    return Point_2d{p0.x + ((p1.x - p0.x) * tx), p0.y + ((p1.y - p0.y) * tx)};
}

} // anonymous namespace

auto texture_gradient_editor(
    const char*                  id,
    std::vector<Gradient_stop>&  stops,
    Gradient_interpolation&      interpolation,
    const float                  scale
) -> bool
{
    bool changed = false;
    ImGui::PushID(id);

    ImDrawList*   draw_list = ImGui::GetWindowDrawList();
    ImGuiStorage* storage   = ImGui::GetStateStorage();
    const ImGuiID sel_key   = ImGui::GetID("##sel");
    const ImGuiID drag_key  = ImGui::GetID("##drag");
    int selected = storage->GetInt(sel_key, 0);

    const ImRect bar_rect = graph_box(ImVec2{150.0f, 18.0f});
    const float  width    = bar_rect.GetWidth();
    const float  bar_h    = bar_rect.GetHeight();
    const ImVec2 bar_p0   = bar_rect.Min;

    // Ramp.
    const int segments = 48;
    for (int i = 0; i < segments; ++i) {
        const float x0 = static_cast<float>(i)     / static_cast<float>(segments);
        const float x1 = static_cast<float>(i + 1) / static_cast<float>(segments);
        const ImVec4 c = evaluate_gradient(stops, interpolation, 0.5f * (x0 + x1));
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(ImVec4{c.x, c.y, c.z, 1.0f});
        draw_list->AddRectFilled(
            ImVec2{bar_p0.x + (x0 * width), bar_p0.y},
            ImVec2{bar_p0.x + (x1 * width), bar_p0.y + bar_h},
            col
        );
    }
    draw_list->AddRect(bar_p0, ImVec2{bar_p0.x + width, bar_p0.y + bar_h}, IM_COL32(200, 200, 200, 255));

    // Bar hit area - double-click adds a stop at the cursor.
    ImGui::InvisibleButton("##bar", ImVec2{width, bar_h});
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const float mx = clamp01((ImGui::GetIO().MousePos.x - bar_p0.x) / width);
        const ImVec4 c = evaluate_gradient(stops, interpolation, mx);
        stops.push_back(Gradient_stop{.position = mx, .color = {c.x, c.y, c.z, c.w}});
        selected = static_cast<int>(stops.size()) - 1;
        changed  = true;
    }

    // Stop tick marks on the bar.
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const float hx = bar_p0.x + (clamp01(stops[i].position) * width);
        const bool  is_selected = (static_cast<int>(i) == selected);
        draw_list->AddLine(
            ImVec2{hx, bar_p0.y}, ImVec2{hx, bar_p0.y + bar_h},
            is_selected ? IM_COL32(255, 220, 0, 255) : IM_COL32(20, 20, 20, 255),
            (is_selected ? 2.0f : 1.0f) * scale
        );
    }

    // Handle strip below the bar - one InvisibleButton, manual drag of the
    // nearest stop (kept in ImGuiStorage across frames so a drag stays on one
    // stop even as the mouse crosses others).
    const ImRect strip_rect = graph_box(ImVec2{150.0f, 10.0f});
    const float  handle_h   = strip_rect.GetHeight() - (2.0f * scale);
    const ImVec2 strip_p0   = strip_rect.Min;
    ImGui::InvisibleButton("##handles", strip_rect.GetSize());
    const bool strip_active = ImGui::IsItemActive();
    if (ImGui::IsItemActivated() && !stops.empty()) {
        const float mx = (ImGui::GetIO().MousePos.x - strip_p0.x) / width;
        int   nearest      = 0;
        float best_distance = 1.0e9f;
        for (std::size_t i = 0; i < stops.size(); ++i) {
            const float distance = std::fabs(stops[i].position - mx);
            if (distance < best_distance) {
                best_distance = distance;
                nearest       = static_cast<int>(i);
            }
        }
        selected = nearest;
        storage->SetInt(drag_key, nearest);
    }
    const int dragging = storage->GetInt(drag_key, -1);
    if (strip_active && (dragging >= 0) && (dragging < static_cast<int>(stops.size()))) {
        const float nx = clamp01((ImGui::GetIO().MousePos.x - strip_p0.x) / width);
        if (nx != stops[static_cast<std::size_t>(dragging)].position) {
            stops[static_cast<std::size_t>(dragging)].position = nx;
            changed = true;
        }
        selected = dragging;
    }
    if (!strip_active) {
        storage->SetInt(drag_key, -1);
    }
    for (std::size_t i = 0; i < stops.size(); ++i) {
        const float hx = strip_p0.x + (clamp01(stops[i].position) * width);
        const bool  is_selected = (static_cast<int>(i) == selected);
        const ImU32 handle_color = is_selected ? IM_COL32(255, 220, 0, 255) : IM_COL32(180, 180, 180, 255);
        const float half_width = 4.0f * scale;
        draw_list->AddTriangleFilled(
            ImVec2{hx - half_width, strip_p0.y + handle_h},
            ImVec2{hx + half_width, strip_p0.y + handle_h},
            ImVec2{hx,              strip_p0.y},
            handle_color
        );
    }

    // Interpolation stepper.
    static const char* const interpolation_names[] = {"Constant", "Linear", "Smoothstep", "Cubic"};
    int interpolation_index = static_cast<int>(interpolation);
    graph_line();
    if (imgui_enum_combo("Interp", interpolation_index, interpolation_names, 4, scale)) {
        interpolation = static_cast<Gradient_interpolation>(interpolation_index);
        changed = true;
    }

    // Selected stop color + delete.
    if ((selected >= 0) && (selected < static_cast<int>(stops.size()))) {
        Gradient_stop& stop = stops[static_cast<std::size_t>(selected)];
        // Swatch opening the deferred color picker, as for a color parameter.
        graph_line();
        if (imgui_color_edit("##stop_color", stop.color.data(), scale)) {
            changed = true;
        }
        if (stops.size() > 1) {
            graph_text_line();
            if (ImGui::SmallButton("Delete stop")) {
                stops.erase(stops.begin() + selected);
                selected = std::min(selected, static_cast<int>(stops.size()) - 1);
                changed  = true;
            }
        }
    }

    storage->SetInt(sel_key, selected);
    ImGui::PopID();
    return changed;
}

auto texture_curve_editor(
    const char*               id,
    std::vector<Curve_point>& points,
    const float               scale
) -> bool
{
    bool changed = false;
    ImGui::PushID(id);

    ImDrawList*   draw_list = ImGui::GetWindowDrawList();
    ImGuiStorage* storage   = ImGui::GetStateStorage();
    const ImGuiID sel_key   = ImGui::GetID("##sel");
    const ImGuiID drag_key  = ImGui::GetID("##drag");
    int selected = storage->GetInt(sel_key, -1);

    const ImRect rect   = graph_box(ImVec2{150.0f, 90.0f});
    const float  width  = rect.GetWidth();
    const float  height = rect.GetHeight();
    const ImVec2 p0     = rect.Min;

    // Box + quarter grid.
    draw_list->AddRectFilled(p0, ImVec2{p0.x + width, p0.y + height}, IM_COL32(24, 24, 24, 255));
    for (int i = 1; i < 4; ++i) {
        const float gx = p0.x + (width  * static_cast<float>(i) / 4.0f);
        const float gy = p0.y + (height * static_cast<float>(i) / 4.0f);
        draw_list->AddLine(ImVec2{gx, p0.y}, ImVec2{gx, p0.y + height}, IM_COL32(50, 50, 50, 255));
        draw_list->AddLine(ImVec2{p0.x, gy}, ImVec2{p0.x + width, gy}, IM_COL32(50, 50, 50, 255));
    }
    draw_list->AddRect(p0, ImVec2{p0.x + width, p0.y + height}, IM_COL32(200, 200, 200, 255));

    // Curve polyline (y up).
    const auto to_screen = [&](const float cx, const float cy) -> ImVec2 {
        return ImVec2{p0.x + (clamp01(cx) * width), p0.y + ((1.0f - clamp01(cy)) * height)};
    };
    const int polyline_samples = 48;
    ImVec2 previous{};
    for (int i = 0; i <= polyline_samples; ++i) {
        const float cx = static_cast<float>(i) / static_cast<float>(polyline_samples);
        const ImVec2 screen = to_screen(cx, evaluate_curve(points, cx));
        if (i > 0) {
            draw_list->AddLine(previous, screen, IM_COL32(120, 205, 255, 255), 1.5f * scale);
        }
        previous = screen;
    }

    // Box hit area for add / remove (double-click) and drag start.
    ImGui::InvisibleButton("##box", ImVec2{width, height});
    const bool box_active = ImGui::IsItemActive();
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        // Nearest existing point in screen space.
        int   nearest       = -1;
        float best_distance = 1.0e9f;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const ImVec2 sp = to_screen(points[i].x, points[i].y);
            const float  distance = std::fabs(sp.x - mouse.x) + std::fabs(sp.y - mouse.y);
            if (distance < best_distance) {
                best_distance = distance;
                nearest       = static_cast<int>(i);
            }
        }
        const bool is_interior = (nearest > 0) && (nearest < (static_cast<int>(points.size()) - 1));
        if ((best_distance < (10.0f * scale)) && is_interior) {
            points.erase(points.begin() + nearest);
            recompute_curve_slopes(points);
            selected = -1;
            changed  = true;
        } else {
            const float mx = clamp01((mouse.x - p0.x) / width);
            const float my = clamp01(1.0f - ((mouse.y - p0.y) / height));
            std::size_t insert_at = points.size();
            for (std::size_t i = 0; i < points.size(); ++i) {
                if (mx < points[i].x) {
                    insert_at = i;
                    break;
                }
            }
            points.insert(points.begin() + insert_at, Curve_point{.x = mx, .y = my, .left_slope = 0.0f, .right_slope = 0.0f});
            recompute_curve_slopes(points);
            selected = static_cast<int>(insert_at);
            changed  = true;
        }
    }
    if (ImGui::IsItemActivated()) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        int   nearest       = -1;
        float best_distance = 1.0e9f;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const ImVec2 sp = to_screen(points[i].x, points[i].y);
            const float  distance = std::fabs(sp.x - mouse.x) + std::fabs(sp.y - mouse.y);
            if (distance < best_distance) {
                best_distance = distance;
                nearest       = static_cast<int>(i);
            }
        }
        selected = (best_distance < (16.0f * scale)) ? nearest : -1;
        storage->SetInt(drag_key, selected);
    }
    const int dragging = storage->GetInt(drag_key, -1);
    if (box_active && (dragging >= 0) && (dragging < static_cast<int>(points.size()))) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const float  my    = clamp01(1.0f - ((mouse.y - p0.y) / height));
        Curve_point& point = points[static_cast<std::size_t>(dragging)];
        const int    last  = static_cast<int>(points.size()) - 1;
        if ((dragging == 0) || (dragging == last)) {
            point.x = (dragging == 0) ? 0.0f : 1.0f; // endpoints keep their x
        } else {
            const float lo = points[static_cast<std::size_t>(dragging - 1)].x + 0.001f;
            const float hi = points[static_cast<std::size_t>(dragging + 1)].x - 0.001f;
            point.x = std::min(std::max((mouse.x - p0.x) / width, lo), hi);
        }
        point.y = my;
        recompute_curve_slopes(points);
        selected = dragging;
        changed  = true;
    }
    if (!box_active) {
        storage->SetInt(drag_key, -1);
    }

    // Control points.
    for (std::size_t i = 0; i < points.size(); ++i) {
        const ImVec2 sp = to_screen(points[i].x, points[i].y);
        const bool   is_selected = (static_cast<int>(i) == selected);
        draw_list->AddCircleFilled(
            sp,
            (is_selected ? 4.5f : 3.5f) * scale,
            is_selected ? IM_COL32(255, 220, 0, 255) : IM_COL32(230, 230, 230, 255)
        );
    }

    storage->SetInt(sel_key, selected);
    ImGui::PopID();
    return changed;
}

auto texture_polygon_editor(
    const char*            id,
    std::vector<Point_2d>& points,
    const Polygon_shape    shape,
    const float            scale
) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    ImDrawList*   draw_list = ImGui::GetWindowDrawList();
    ImGuiStorage* storage   = ImGui::GetStateStorage();
    const ImGuiID sel_key   = ImGui::GetID("##sel");
    int selected = storage->GetInt(sel_key, -1);

    const Point_box box = begin_point_box(scale);
    const bool double_clicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (double_clicked) {
        const int picked = pick_point(points, box, scale);
        if (picked >= 0) {
            if (points.size() > 3) {
                points.erase(points.begin() + picked);
                changed = true;
            }
            selected = -1;
        } else {
            const ImVec2 uv = box.to_uv(ImGui::GetIO().MousePos);
            insert_polygon_point(points, Point_2d{clamp01(uv.x), clamp01(uv.y)}, shape);
            changed = true;
        }
    }
    if (drag_point(points, box, double_clicked, selected, scale)) {
        changed = true;
    }

    const std::size_t count      = points.size();
    const std::size_t edge_count = (shape == Polygon_shape::closed) ? count : ((count > 0) ? (count - 1) : 0);
    for (std::size_t i = 0; (count > 1) && (i < edge_count); ++i) {
        const Point_2d& a = points[i];
        const Point_2d& b = points[(i + 1) % count];
        draw_list->AddLine(box.to_screen(a.x, a.y), box.to_screen(b.x, b.y), c_line_color, 1.5f * scale);
    }
    for (std::size_t i = 0; i < count; ++i) {
        const bool is_selected = (static_cast<int>(i) == selected);
        draw_list->AddCircleFilled(box.to_screen(points[i].x, points[i].y), (is_selected ? 4.5f : 3.5f) * scale, is_selected ? c_selected_color : c_point_color);
    }

    storage->SetInt(sel_key, selected);
    ImGui::PopID();
    return changed;
}

auto texture_splines_editor(
    const char*                id,
    std::vector<Spline_point>& points,
    const float                scale
) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    ImDrawList*   draw_list = ImGui::GetWindowDrawList();
    ImGuiStorage* storage   = ImGui::GetStateStorage();
    const ImGuiID sel_key   = ImGui::GetID("##sel");
    int selected = storage->GetInt(sel_key, -1);

    const Point_box box = begin_point_box(scale);
    const bool double_clicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (double_clicked) {
        const int picked = pick_point(points, box, scale);
        if (picked >= 0) {
            const std::ptrdiff_t first = static_cast<std::ptrdiff_t>((picked / 4) * 4);
            points.erase(points.begin() + first, points.begin() + first + 4);
        } else {
            // A straight bezier across the click, its handles at the thirds.
            const ImVec2 uv = box.to_uv(ImGui::GetIO().MousePos);
            const float  y  = clamp01(uv.y);
            const float  x0 = clamp01(uv.x - 0.1f);
            const float  x3 = clamp01(uv.x + 0.1f);
            for (int i = 0; i < 4; ++i) {
                const float t = static_cast<float>(i) / 3.0f;
                points.push_back(Spline_point{.x = x0 + ((x3 - x0) * t), .y = y});
            }
        }
        selected = -1;
        changed  = true;
    }
    if (drag_point(points, box, double_clicked, selected, scale)) {
        changed = true;
    }

    const std::size_t bezier_count = points.size() / 4;
    for (std::size_t b = 0; b < bezier_count; ++b) {
        const Spline_point* p = &points[b * 4];
        draw_list->AddLine(box.to_screen(p[0].x, p[0].y), box.to_screen(p[1].x, p[1].y), c_handle_color, 1.0f * scale);
        draw_list->AddLine(box.to_screen(p[3].x, p[3].y), box.to_screen(p[2].x, p[2].y), c_handle_color, 1.0f * scale);
        constexpr int segments = 24;
        ImVec2 previous = box.to_screen(p[0].x, p[0].y);
        for (int i = 1; i <= segments; ++i) {
            const ImVec2 xy     = bezier_point(p, static_cast<float>(i) / static_cast<float>(segments));
            const ImVec2 screen = box.to_screen(xy.x, xy.y);
            draw_list->AddLine(previous, screen, c_line_color, 1.5f * scale);
            previous = screen;
        }
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const bool   is_selected = (static_cast<int>(i) == selected);
        const bool   is_end      = ((i % 4) == 0) || ((i % 4) == 3);
        const ImVec2 screen      = box.to_screen(points[i].x, points[i].y);
        const ImU32  color       = is_selected ? c_selected_color : c_point_color;
        if (is_end) {
            draw_list->AddCircleFilled(screen, (is_selected ? 4.5f : 3.5f) * scale, color);
        } else {
            draw_list->AddCircle(screen, (is_selected ? 4.5f : 3.5f) * scale, color, 0, 1.5f * scale);
        }
    }

    if ((selected >= 0) && (selected < static_cast<int>(points.size()))) {
        Spline_point& point = points[static_cast<std::size_t>(selected)];
        graph_line();
        ImGui::SetNextItemWidth(100.0f * scale);
        if (ImGui::DragFloat("Width", &point.width, 0.001f, 0.0f, 0.5f)) {
            changed = true;
        }
        graph_line();
        ImGui::SetNextItemWidth(100.0f * scale);
        if (ImGui::DragFloat("Offset", &point.offset, 0.01f)) {
            changed = true;
        }
    }

    storage->SetInt(sel_key, selected);
    ImGui::PopID();
    return changed;
}

auto texture_lattice_editor(
    const char*            id,
    int&                   size_x,
    int&                   size_y,
    std::vector<Point_2d>& points,
    const float            scale
) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    ImDrawList*   draw_list = ImGui::GetWindowDrawList();
    ImGuiStorage* storage   = ImGui::GetStateStorage();
    const ImGuiID sel_key   = ImGui::GetID("##sel");
    int selected = storage->GetInt(sel_key, -1);

    const Point_box box = begin_point_box(scale);
    if (drag_point(points, box, false, selected, scale)) {
        changed = true;
    }

    const int columns = size_x + 1;
    const int rows    = size_y + 1;
    const bool complete = (static_cast<int>(points.size()) == (columns * rows));
    for (int y = 0; complete && (y < rows); ++y) {
        for (int x = 0; x < columns; ++x) {
            const Point_2d& p = points[static_cast<std::size_t>(x + (columns * y))];
            if ((x + 1) < columns) {
                const Point_2d& q = points[static_cast<std::size_t>(x + 1 + (columns * y))];
                draw_list->AddLine(box.to_screen(p.x, p.y), box.to_screen(q.x, q.y), c_line_color, 1.5f * scale);
            }
            if ((y + 1) < rows) {
                const Point_2d& q = points[static_cast<std::size_t>(x + (columns * (y + 1)))];
                draw_list->AddLine(box.to_screen(p.x, p.y), box.to_screen(q.x, q.y), c_line_color, 1.5f * scale);
            }
        }
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const bool is_selected = (static_cast<int>(i) == selected);
        draw_list->AddCircleFilled(box.to_screen(points[i].x, points[i].y), (is_selected ? 4.5f : 3.5f) * scale, is_selected ? c_selected_color : c_point_color);
    }

    int new_size_x = size_x;
    int new_size_y = size_y;
    graph_line();
    ImGui::SetNextItemWidth(70.0f * scale);
    const bool x_changed = ImGui::DragInt("##size_x", &new_size_x, 0.05f, 1, texture_lattice_max_size);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70.0f * scale);
    const bool y_changed = ImGui::DragInt("Size##size_y", &new_size_y, 0.05f, 1, texture_lattice_max_size);
    new_size_x = std::clamp(new_size_x, 1, texture_lattice_max_size);
    new_size_y = std::clamp(new_size_y, 1, texture_lattice_max_size);
    if ((x_changed || y_changed) && complete && ((new_size_x != size_x) || (new_size_y != size_y))) {
        std::vector<Point_2d> resized;
        resized.reserve(static_cast<std::size_t>((new_size_x + 1) * (new_size_y + 1)));
        for (int y = 0; y <= new_size_y; ++y) {
            for (int x = 0; x <= new_size_x; ++x) {
                const float u = static_cast<float>(x) / static_cast<float>(new_size_x);
                const float v = static_cast<float>(y) / static_cast<float>(new_size_y);
                resized.push_back(lattice_point_at(u, v, size_x, size_y, points));
            }
        }
        points   = std::move(resized);
        size_x   = new_size_x;
        size_y   = new_size_y;
        selected = -1;
        changed  = true;
    }

    storage->SetInt(sel_key, selected);
    ImGui::PopID();
    return changed;
}

auto imgui_bake_mip_rows(Bake_mip_settings& settings, const std::span<const Bake_filter_class> classes, const float scale) -> bool
{
    bool changed = false;
    for (const Bake_filter_class filter_class : classes) {
        const std::size_t index  = static_cast<std::size_t>(filter_class);
        Bake_mip_choice&  choice = settings.choices[index];
        ImGui::PushID(static_cast<int>(index));
        graph_parameter_row(c_mip_class_labels[index]);
        int filter_index = static_cast<int>(choice.filter);
        if (imgui_enum_combo("filter", filter_index, c_mip_filter_names, 4, scale)) {
            choice.filter = static_cast<erhe::graphics::Mip_filter>(filter_index);
            changed = true;
        }
        const bool reads_lobes = (choice.filter == erhe::graphics::Mip_filter::lanczos) || (choice.filter == erhe::graphics::Mip_filter::kaiser);
        if (reads_lobes) {
            graph_parameter_row("lobes");
            if (imgui_mip_slider("##lobes", choice.lobes, c_mip_lobes_min, c_mip_lobes_max)) {
                changed = true;
            }
        }
        if (choice.filter == erhe::graphics::Mip_filter::kaiser) {
            graph_parameter_row("kaiser alpha");
            if (imgui_mip_slider("##kaiser_alpha", choice.kaiser_alpha, c_mip_alpha_min, c_mip_alpha_max)) {
                changed = true;
            }
        }
        ImGui::PopID();
    }
    return changed;
}

void write_bake_mip_settings(nlohmann::json& out, const Bake_mip_settings& settings)
{
    nlohmann::json classes = nlohmann::json::object();
    for (std::size_t i = 0; i < settings.choices.size(); ++i) {
        const Bake_mip_choice& choice = settings.choices[i];
        classes[c_mip_class_names[i]] = {
            {"filter",       c_mip_filter_names[static_cast<std::size_t>(choice.filter)]},
            {"lobes",        choice.lobes},
            {"kaiser_alpha", choice.kaiser_alpha}
        };
    }
    out["mip_filter"] = std::move(classes);
}

auto read_bake_mip_settings(const nlohmann::json& in, Bake_mip_settings& settings) -> bool
{
    const nlohmann::json::const_iterator object = in.find("mip_filter");
    if ((object == in.end()) || !object->is_object()) {
        return false;
    }
    const Bake_mip_settings before = settings;
    for (std::size_t i = 0; i < settings.choices.size(); ++i) {
        const nlohmann::json::const_iterator entry = object->find(c_mip_class_names[i]);
        if ((entry == object->end()) || !entry->is_object()) {
            continue;
        }
        Bake_mip_choice& choice = settings.choices[i];
        if (const nlohmann::json::const_iterator filter = entry->find("filter"); (filter != entry->end()) && filter->is_string()) {
            const std::string name = filter->get<std::string>();
            for (std::size_t f = 0; f < 4; ++f) {
                if (name == c_mip_filter_names[f]) {
                    choice.filter = static_cast<erhe::graphics::Mip_filter>(f);
                    break;
                }
            }
        }
        if (const nlohmann::json::const_iterator lobes = entry->find("lobes"); (lobes != entry->end()) && lobes->is_number()) {
            choice.lobes = clamp_round(lobes->get<float>(), c_mip_lobes_min, c_mip_lobes_max);
        }
        if (const nlohmann::json::const_iterator alpha = entry->find("kaiser_alpha"); (alpha != entry->end()) && alpha->is_number()) {
            choice.kaiser_alpha = clamp_round(alpha->get<float>(), c_mip_alpha_min, c_mip_alpha_max);
        }
    }
    return !(before.choices == settings.choices);
}

auto imgui_normal_variance_row(float& strength) -> bool
{
    graph_parameter_row("Normal to roughness");
    return imgui_mip_slider("##normal_variance_roughness", strength, c_variance_min, c_variance_max);
}

void write_normal_variance(nlohmann::json& out, const float strength)
{
    out[c_variance_key] = strength;
}

auto read_normal_variance(const nlohmann::json& in, float& strength) -> bool
{
    const nlohmann::json::const_iterator value = in.find(c_variance_key);
    if ((value == in.end()) || !value->is_number()) {
        return false;
    }
    const float before = strength;
    strength = clamp_round(value->get<float>(), c_variance_min, c_variance_max);
    return strength != before;
}

} // namespace editor
