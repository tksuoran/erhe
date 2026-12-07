#include "graph_editor/graph_editor_widgets.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cstddef>

namespace editor {

namespace {

// Bounds-checked entry, for the combo preview and the list rows. See the header
// note: an unchecked names[index] crashed the #251 Phase 5 pilot when the enum
// was driven out of range through a graph file / MCP set_parameter.
[[nodiscard]] auto safe_name(const char* const* names, const int count, const int index) -> const char*
{
    if ((names == nullptr) || (index < 0) || (index >= count) || (names[index] == nullptr)) {
        return "?";
    }
    return names[index];
}

// The width a graph_parameter_row() set for the next item, else the default.
[[nodiscard]] auto next_item_width(const float scale) -> float
{
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if ((g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0) {
        return g.NextItemData.Width;
    }
    return 140.0f * scale;
}

// The node whose parameter rows are being drawn; ImGui runs on one thread.
class Parameter_rows
{
public:
    ImGuiStorage* storage{nullptr};
    ImGuiID       label_width_id{0};      // last frame's widest label, in font sizes
    ImGuiID       next_label_width_id{0}; // this frame's widest label so far
};
Parameter_rows s_parameter_rows{};

} // anonymous namespace

void graph_parameter_rows_begin()
{
    ImGuiStorage* storage = ImGui::GetStateStorage();
    s_parameter_rows = Parameter_rows{
        .storage             = storage,
        .label_width_id      = ImGui::GetID("##parameter_label_width"),
        .next_label_width_id = ImGui::GetID("##parameter_label_width_next")
    };
    storage->SetFloat(s_parameter_rows.label_width_id, storage->GetFloat(s_parameter_rows.next_label_width_id, 0.0f));
    storage->SetFloat(s_parameter_rows.next_label_width_id, 0.0f);
}

void graph_parameter_rows_end()
{
    s_parameter_rows = Parameter_rows{};
}

void graph_parameter_row(const char* label)
{
    const ImGuiStyle& style       = ImGui::GetStyle();
    const float       font_size   = ImGui::GetFontSize();
    const char*       label_end   = ImGui::FindRenderedTextEnd(label);
    const ImVec2      label_size  = ImGui::CalcTextSize(label, label_end);
    float             label_width = label_size.x;
    if (s_parameter_rows.storage != nullptr) {
        ImGuiStorage& storage = *s_parameter_rows.storage;
        const float widest = std::max(storage.GetFloat(s_parameter_rows.next_label_width_id, 0.0f), label_size.x / font_size);
        storage.SetFloat(s_parameter_rows.next_label_width_id, widest);
        label_width = std::max(label_width, storage.GetFloat(s_parameter_rows.label_width_id, 0.0f) * font_size);
    }
    const float  column = std::min(label_width, 0.5f * ImGui::GetContentRegionAvail().x);
    const ImVec2 pos    = ImGui::GetCursorScreenPos();
    const ImVec2 text_min{pos.x, pos.y + style.FramePadding.y};
    const ImVec2 text_max{pos.x + column, pos.y + ImGui::GetFrameHeight()};
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), text_min, text_max, text_max.x, label, label_end, &label_size);
    ImGui::SetCursorScreenPos(ImVec2{pos.x + column + style.ItemSpacing.x, pos.y});
    ImGui::SetNextItemWidth(-FLT_MIN);
}

auto imgui_index_stepper(const char* id, int& index, const int count) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    if (ImGui::ArrowButton("##prev", ImGuiDir_Left) && (count > 0)) {
        index = ((index + count) - 1) % count;
        changed = true;
    }
    ImGui::SameLine();
    if (ImGui::ArrowButton("##next", ImGuiDir_Right) && (count > 0)) {
        index = (index + 1) % count;
        changed = true;
    }
    ImGui::PopID();
    return changed;
}

auto imgui_enum_combo(const char* id, int& index, const char* const* names, const int count, const float scale) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(next_item_width(scale));
    if (ImGui::BeginCombo("##combo", safe_name(names, count, index))) {
        for (int i = 0; i < count; ++i) {
            const bool is_selected = (i == index);
            ImGui::PushID(i);
            if (ImGui::Selectable(safe_name(names, count, i), is_selected) && (i != index)) {
                index   = i;
                changed = true;
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

auto imgui_enum_combo(const char* id, int& index, const std::vector<std::string>& names, const float scale) -> bool
{
    const int   count   = static_cast<int>(names.size());
    const char* preview = ((index >= 0) && (index < count)) ? names[static_cast<std::size_t>(index)].c_str() : "?";
    bool        changed = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(next_item_width(scale));
    if (ImGui::BeginCombo("##combo", preview)) {
        for (int i = 0; i < count; ++i) {
            const bool is_selected = (i == index);
            ImGui::PushID(i);
            if (ImGui::Selectable(names[static_cast<std::size_t>(i)].c_str(), is_selected) && (i != index)) {
                index   = i;
                changed = true;
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

auto imgui_color_edit(const char* id, float color[4], const float scale) -> bool
{
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(next_item_width(scale));
    // NoInputs leaves just the swatch, which opens ImGui's picker popup on
    // click - the whole point here. AlphaPreviewHalf shows the alpha in the
    // swatch itself, since these colors are RGBA.
    const bool changed = ImGui::ColorEdit4(
        "##color",
        color,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf
    );
    ImGui::PopID();
    return changed;
}

} // namespace editor
