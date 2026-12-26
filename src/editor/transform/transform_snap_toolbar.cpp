#include "transform/transform_snap_toolbar.hpp"

#include "app_context.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "transform/transform_tool_settings.hpp"
#include "windows/toolbar_button.hpp"

#include "erhe_imgui/flow_toolbar.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <array>
#include <span>

// From windows/IconsMaterialDesignIcons.h, as scene_view.cpp takes its icons.
#define ICON_MDI_RULER           "\xf3\xb0\x91\xad" // U+F046D
#define ICON_MDI_GRID            "\xf3\xb0\x8b\x81" // U+F02C1
#define ICON_MDI_ANGLE_ACUTE     "\xf3\xb0\xa4\xb7" // U+F0937
#define ICON_MDI_COMPASS_OUTLINE "\xf3\xb0\x86\x8c" // U+F018C

namespace editor {

namespace {

constexpr std::array<float, 11> c_translate_snap_values{0.001f, 0.01f, 0.1f, 0.2f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 100.0f};
constexpr std::array<float, 8>  c_rotate_snap_values   {5.0f, 10.0f, 15.0f, 20.0f, 30.0f, 45.0f, 60.0f, 90.0f};

class Snap_group
{
public:
    const char*            id;
    const char*            enable_icon;
    const char*            enable_text;
    const char*            enable_name;
    const char*            enable_tooltip;
    const char*            value_name;
    const char*            value_tooltip;
    const char*            value_format;
    const char*            widest_value;
    std::span<const float> values;
    const char*            absolute_icon;
    const char*            absolute_text;
    const char*            absolute_name;
    const char*            absolute_tooltip;
};

constexpr Snap_group c_move_snap{
    .id               = "move_snap",
    .enable_icon      = ICON_MDI_RULER "##enable",
    .enable_text      = "Move##enable",
    .enable_name      = "Move Snap",
    .enable_tooltip   = "Move Snap: a move goes in steps of the Move Snap Value. With Ctrl held it does so too while this is off.",
    .value_name       = "Move Snap Value",
    .value_tooltip    = "Move Snap Value: the step of a move in meters.",
    .value_format     = "%g m",
    .widest_value     = "0.001 m",
    .values           = c_translate_snap_values,
    .absolute_icon    = ICON_MDI_GRID "##absolute",
    .absolute_text    = "Abs##absolute",
    .absolute_name    = "Move Snap Absolute",
    .absolute_tooltip = "Move Snap Absolute: snap the anchor's resulting position coordinates to snap multiples; when off, snap the drag delta instead."
};

constexpr Snap_group c_rotate_snap{
    .id               = "rotate_snap",
    .enable_icon      = ICON_MDI_ANGLE_ACUTE "##enable",
    .enable_text      = "Rotate##enable",
    .enable_name      = "Rotate Snap",
    .enable_tooltip   = "Rotate Snap: a rotation goes in steps of the Rotate Snap Value. With Ctrl held it does so too while this is off.",
    .value_name       = "Rotate Snap Value",
    .value_tooltip    = "Rotate Snap Value: the step of a rotation in degrees.",
    .value_format     = "%g deg",
    .widest_value     = "90 deg",
    .values           = c_rotate_snap_values,
    .absolute_icon    = ICON_MDI_COMPASS_OUTLINE "##absolute",
    .absolute_text    = "Abs##absolute",
    .absolute_name    = "Rotate Snap Absolute",
    .absolute_tooltip = "Rotate Snap Absolute: snap the resulting absolute angle around the rotation axis to snap multiples; when off, snap the drag delta instead."
};

void snap_value_combo(const Snap_group& group, float& value)
{
    std::array<char, 32> text;
    ImFormatString(text.data(), text.size(), group.value_format, static_cast<double>(value));
    ImGui::SetNextItemWidth(ImGui::CalcTextSize(group.widest_value).x + (2.0f * ImGui::GetStyle().FramePadding.x) + ImGui::GetFrameHeight());
    if (ImGui::BeginCombo("##value", text.data(), ImGuiComboFlags_HeightLarge)) {
        for (const float candidate : group.values) {
            ImFormatString(text.data(), text.size(), group.value_format, static_cast<double>(candidate));
            const bool selected = (candidate == value);
            if (ImGui::Selectable(text.data(), selected)) {
                value = candidate;
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    erhe::imgui::set_item_debug_label(group.value_name);
    item_tooltip(group.value_tooltip);
}

void snap_group(
    App_context&      context,
    const Snap_group& group,
    bool&             enable,
    float&            value,
    bool&             absolute,
    ImFont* const     icon_font,
    const float       font_size
)
{
    const erhe::imgui::Flow_item flow_item{group.id};
    ImGui::PushID(group.id);
    if (toolbar_toggle_button(icon_font, font_size, group.enable_icon, group.enable_text, group.enable_name, enable)) {
        enable = !enable;
    }
    item_tooltip(group.enable_tooltip);
    ImGui::SameLine(0.0f, 2.0f);
    snap_value_combo(group, value);
    ImGui::SameLine(0.0f, 2.0f);
    if (toolbar_toggle_button(icon_font, font_size, group.absolute_icon, group.absolute_text, group.absolute_name, absolute)) {
        absolute = !absolute;
        // Persistent preference (Transform_tool_config); touch() schedules the autosave.
        context.app_settings->settings_store().touch();
    }
    item_tooltip(group.absolute_tooltip);
    ImGui::PopID();
}

} // anonymous namespace

void transform_snap_toolbar(App_context& context, Transform_tool_settings& settings, ImFont* const icon_font, const float font_size)
{
    Transform_tool_config& config = context.editor_settings->transform_tool;
    snap_group(context, c_move_snap, settings.translate_snap_enable, settings.translate_snap, config.translate_snap_absolute, icon_font, font_size);
    ImGui::SameLine();
    snap_group(context, c_rotate_snap, settings.rotate_snap_enable, settings.rotate_snap, config.rotate_snap_absolute, icon_font, font_size);
}

} // namespace editor
