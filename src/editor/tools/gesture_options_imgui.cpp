#include "tools/gesture_options_imgui.hpp"
#include "tools/mesh_component_selection_tool.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr float c_most_amount = 1000.0f;
constexpr float c_key_column  = 16.0f; // in font sizes

constexpr ImVec4 c_key_color{0.70f, 0.80f, 0.95f, 1.0f};

// An amount of 0 is no operation, so the least is a ten thousandth of the limit where there is one.
[[nodiscard]] auto amount_imgui(const char* const label, float& amount, const float limit) -> bool
{
    if (!std::isfinite(limit)) {
        return ImGui::DragFloat(label, &amount, 0.001f, 0.0f, c_most_amount, "%.4f");
    }
    return ImGui::DragFloat(label, &amount, 0.002f * limit, 1.0e-4f * limit, limit, "%.4f", ImGuiSliderFlags_AlwaysClamp);
}

} // anonymous namespace

void option_key_imgui(const Option_keys keys, const char* const key)
{
    if (keys == Option_keys::shown) {
        ImGui::SameLine(c_key_column * ImGui::GetFontSize());
        ImGui::TextColored(c_key_color, "%s", key);
    }
}

auto bevel_options_imgui(erhe::geometry::operation::Bevel_edges_options& options, const float limit, const Option_keys keys) -> bool
{
    using erhe::geometry::operation::Bevel_corner;
    using erhe::geometry::operation::Bevel_offset_type;
    using erhe::geometry::operation::Bevel_shading;
    bool is_changed = amount_imgui("Amount", options.amount, limit);

    int offset_type = (options.offset_type == Bevel_offset_type::width) ? 1 : 0;
    if (ImGui::Combo("Offset Type", &offset_type, "Offset\0Width\0")) {
        options.offset_type = (offset_type == 1) ? Bevel_offset_type::width : Bevel_offset_type::offset;
        is_changed = true;
    }
    option_key_imgui(keys, "W");

    is_changed = ImGui::SliderInt("Segments", &options.segments, 1, c_bevel_max_segments, "%d", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    option_key_imgui(keys, "PageUp / PageDown, S + wheel");

    is_changed = ImGui::SliderFloat("Profile", &options.profile, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("0: straight chamfer, 0.5: quarter circle, 1: square corner (segments > 1)");
    }
    option_key_imgui(keys, "[ / ], Shift + wheel");

    is_changed = ImGui::Checkbox("Loop Slide", &options.loop_slide) || is_changed;
    option_key_imgui(keys, "L");

    bool is_smooth = (options.shading == Bevel_shading::smooth);
    if (ImGui::Checkbox("Smooth", &is_smooth)) {
        options.shading = is_smooth ? Bevel_shading::smooth : Bevel_shading::flat;
        is_changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("On: the bevel looks round, without hard edges, and the faces beside it stay as they are. Off: every new face is flat");
    }
    option_key_imgui(keys, "H");

    bool is_round = (options.corner == Bevel_corner::round);
    if (ImGui::Checkbox("Round Corners", &is_round)) {
        options.corner = is_round ? Bevel_corner::round : Bevel_corner::sharp;
        is_changed = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("On: two bevels that meet at a corner join round. Off: they meet in a crease");
    }
    option_key_imgui(keys, "R");

    ImGui::BeginDisabled(!is_round);
    is_changed = ImGui::DragFloat("Spread", &options.spread, 0.01f, 0.05f, c_bevel_max_spread, "%.2f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("How wide a round corner is: 1 begins it as far along the edges as the bevel is wide");
    }
    option_key_imgui(keys, "Ctrl + wheel");
    return is_changed;
}

auto inset_options_imgui(erhe::geometry::operation::Inset_faces_options& options, const float limit, const Option_keys keys) -> bool
{
    bool is_changed = amount_imgui("Thickness", options.thickness, limit);
    is_changed = ImGui::DragFloat("Depth", &options.depth, std::isfinite(limit) ? (0.002f * limit) : 0.001f, -c_most_amount, c_most_amount, "%.4f") || is_changed;
    option_key_imgui(keys, "Ctrl");
    is_changed = ImGui::Checkbox("Boundary",        &options.boundary)        || is_changed;
    option_key_imgui(keys, "B");
    is_changed = ImGui::Checkbox("Even Offset",     &options.even_offset)     || is_changed;
    option_key_imgui(keys, "E");
    is_changed = ImGui::Checkbox("Relative Offset", &options.relative_offset) || is_changed;
    option_key_imgui(keys, "R");
    is_changed = ImGui::Checkbox("Edge Rail",       &options.edge_rail)       || is_changed;
    is_changed = ImGui::Checkbox("Outset",          &options.outset)          || is_changed;
    option_key_imgui(keys, "O");
    is_changed = ImGui::Checkbox("Individual",      &options.individual)      || is_changed;
    option_key_imgui(keys, "I");
    is_changed = ImGui::Checkbox("Interpolate",     &options.interpolate)     || is_changed;
    return is_changed;
}

} // namespace editor
