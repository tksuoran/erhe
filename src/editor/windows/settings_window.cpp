#include "windows/settings_window.hpp"

#include "app_context.hpp"
#include "app_rendering.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "editor_settings_store.hpp"
#include "scene/scene_root.hpp"
#include "renderers/indirect_diffuse.hpp"
#include "renderers/shader_variant_service.hpp"
#include "tools/debug_visualizations.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "windows/config_ui.hpp"
#include "windows/input_bindings_window.hpp"
#include "windows/inventory_window.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/present_calibration_cache.hpp"
#include "config/generated/camera_controls_config_serialization.hpp"
#include "config/generated/ddgi_config_serialization.hpp"
#include "config/generated/radiance_cascades_config_serialization.hpp"
#include "config/generated/debug_visualizations_settings_serialization.hpp"
#include "config/generated/developer_config.hpp"
#include "config/generated/developer_config_serialization.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/editor_settings_config_serialization.hpp"
#include "config/generated/culling_classification.hpp"
#include "config/generated/indirect_diffuse_source.hpp"
#include "config/generated/light_cluster_binning.hpp"
#include "config/generated/mouse_wheel_direction_setting.hpp"
#include "config/generated/shader_variant_path_setting.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"
#include "config/generated/graph_node_previews_config_serialization.hpp"
#include "config/generated/grid_config_serialization.hpp"
#include "config/generated/hotbar_config_serialization.hpp"
#include "config/generated/hud_config_serialization.hpp"
#include "config/generated/item_placement_config_serialization.hpp"
#include "config/generated/selection_config_serialization.hpp"
#include "config/generated/id_renderer_config_serialization.hpp"
#include "config/generated/inventory_config_serialization.hpp"
#include "config/generated/inventory_slot_serialization.hpp"
#include "config/generated/load_config_serialization.hpp"
#include "config/generated/mesh_component_style_serialization.hpp"
#include "config/generated/network_config_serialization.hpp"
#include "config/generated/physics_config_serialization.hpp"
#include "config/generated/preview_edge_lines_config_serialization.hpp"
#include "config/generated/render_style_appearance_serialization.hpp"
#include "config/generated/renderer_config.hpp"
#include "config/generated/renderer_config_serialization.hpp"
#include "config/generated/scene_config_serialization.hpp"
#include "config/generated/selection_outline_style_serialization.hpp"
#include "config/generated/shadow_bias_mode.hpp"
#include "config/generated/shadow_cull_mode.hpp"
#include "config/generated/shadow_filter_mode.hpp"
#include "config/generated/shadow_frustum_fit_config_serialization.hpp"
#include "config/generated/shadow_technique_mode.hpp"
#include "config/generated/sky_config_serialization.hpp"
#include "config/generated/wind_config_serialization.hpp"
#include "config/generated/specular_anti_aliasing_mode.hpp"
#include "config/generated/lod_cpu_selection.hpp"
#include "config/generated/text_renderer_config.hpp"
#include "config/generated/text_renderer_config_serialization.hpp"
#include "config/generated/threading_config.hpp"
#include "config/generated/threading_config_serialization.hpp"
#include "config/generated/thumbnails_config_serialization.hpp"
#include "config/generated/transform_tool_config_serialization.hpp"
#include "config/generated/viewport_config_data_serialization.hpp"
#include "config/generated/window_config.hpp"
#include "config/generated/window_config_serialization.hpp"

#include "erhe_codegen/config_io.hpp"
#include "erhe_codegen/field_info.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/generated/graphics_config_serialization.hpp"
#include "erhe_graphics/generated/opengl_config.hpp"
#include "erhe_graphics/generated/opengl_config_serialization.hpp"
#include "erhe_graphics/generated/vulkan_config.hpp"
#include "erhe_graphics/generated/vulkan_config_serialization.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config_serialization.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/cull_classification.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_xr/generated/headset_config_serialization.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

namespace editor {

void apply_mouse_wheel_direction(erhe::window::Context_window& window, const Mouse_wheel_direction_setting setting)
{
#if defined(__APPLE__)
    const bool platform_inverted = true;
#else
    const bool platform_inverted = false;
#endif
    const bool inverted =
        (setting == Mouse_wheel_direction_setting::inverted) ||
        ((setting == Mouse_wheel_direction_setting::platform_default) && platform_inverted);
    window.set_mouse_wheel_direction(inverted ? erhe::window::Mouse_wheel_direction::inverted : erhe::window::Mouse_wheel_direction::normal);
}

Settings_window::Settings_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Settings", "settings"}
    , m_context                {app_context}
{
    // Text search filter row at the top of the settings table: this window is
    // long enough that finding a single setting by scrolling is impractical.
    enable_filter();

    m_graphics_settings_subscription = app_message_bus.graphics_settings.subscribe(
        [&](Graphics_settings_message& /*message*/) {
            const std::string& current_preset_name = m_context.app_settings->graphics.current_graphics_preset.name;
            auto& graphics         = m_context.app_settings->graphics;
            auto& graphics_presets = graphics.graphics_presets;
            for (size_t i = 0, end = graphics_presets.size(); i < end; ++i) {
                if (current_preset_name == graphics_presets[i].name) {
                    m_graphics_preset_index = static_cast<int>(i);
                    return;
                }
            }
        }
    );
}

auto Settings_window::get_graphics_preset() -> Graphics_preset_entry&
{
    Graphics_settings&                  graphics         = m_context.app_settings->graphics;
    std::vector<Graphics_preset_entry>& graphics_presets = graphics.graphics_presets;
    Graphics_preset_entry&              graphics_preset  = graphics_presets.at(m_graphics_preset_index);
    return graphics_preset;
}

void Settings_window::on_graphics_preset_edited()
{
    Graphics_settings& graphics = m_context.app_settings->graphics;
    // A rename edits the active preset's identity; adopt the new name so
    // apply_active_preset() still matches it (and the collect callback
    // persists it as editor_settings.graphics_preset_name).
    graphics.current_graphics_preset.name = get_graphics_preset().name;
    graphics.apply_active_preset(*m_context.app_message_bus);
    graphics.mark_presets_dirty();
    m_context.app_settings->settings_store().touch();
}

void Settings_window::on_graphics_preset_selected()
{
    // The preset selected in the "Edit" combo is the active preset (there is
    // no separate "Use" step). Selection does not change the preset list, so
    // the preset file is not marked dirty - only the active-preset name in
    // editor_settings.json.
    Graphics_settings& graphics = m_context.app_settings->graphics;
    graphics.current_graphics_preset.name = get_graphics_preset().name;
    graphics.apply_active_preset(*m_context.app_message_bus);
    m_context.app_settings->settings_store().touch();
}

void Settings_window::imgui()
{
    reset();

    // Change detection for everything this window edits that autosaves into
    // editor_settings.json (reflected config sections, fonts, icon sizes,
    // debug-visualization style, ...): an edit anywhere in the window marks
    // the settings store dirty. Sampled before/after so only this window's
    // widgets count (an edit earlier in the frame gives a harmless false
    // positive - the store compares before writing). Graphics preset edits
    // additionally notify explicitly below (apply + preset file save).
    const bool item_edited_before_window = erhe::imgui::any_item_edited_this_frame();

    // Sync developer_mode from developer_config each frame so toggling the
    // checkbox in the Startup Configuration section takes effect immediately.
    if (m_context.developer_config != nullptr) {
        m_context.developer_mode = m_context.developer_config->enable || m_context.renderdoc;
    }

    const float ui_scale = m_context.app_settings->get_ui_scale();
    const ImVec2 button_size{110.0f * ui_scale, 0.0f};

    push_group(Property_row_id::settings_user_interface, "User Interface", ImGuiTreeNodeFlags_Framed);
    add_entry(Property_row_id::settings_ui_font_size, "UI Font Size", [this](){
        auto& imgui = m_context.app_settings->imgui;
        const float old_font_size = imgui.font_size;
        const bool font_size_changed = ImGui::DragFloat("UI Font Size", &imgui.font_size, 0.1f, 6.0f, 100.0f, "%.1f", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemActivated()) {
            m_font_sizes_at_edit_start = Font_sizes{
                .ui              = old_font_size,
                .material_design = imgui.material_design_font_size,
                .icon            = imgui.icon_font_size
            };
            m_context.imgui_renderer->begin_layout_scaling();
        }
        if (font_size_changed) {
            const float factor = imgui.font_size / m_font_sizes_at_edit_start.ui;
            imgui.material_design_font_size = factor * m_font_sizes_at_edit_start.material_design;
            imgui.icon_font_size            = factor * m_font_sizes_at_edit_start.icon;
            m_context.imgui_renderer->on_font_config_changed(imgui, erhe::imgui::Layout_scaling::scale);
        }
        if (ImGui::IsItemDeactivated()) {
            m_context.imgui_renderer->end_layout_scaling();
        }
    });

    add_entry(Property_row_id::settings_material_design_font_size, "Material Design Font Size", [this](){
        auto& imgui = m_context.app_settings->imgui;
        const bool font_size_changed = ImGui::DragFloat("Material Design Font Size", &imgui.material_design_font_size, 0.1f, 6.0f, 100.0f, "%.1f");
        if (font_size_changed) {
            m_context.imgui_renderer->on_font_config_changed(imgui);
        }
    });

    add_entry(Property_row_id::settings_icon_font_size, "Icon Font Size", [this](){
        auto& imgui = m_context.app_settings->imgui;
        const bool font_size_changed = ImGui::DragFloat("Icon Font Size", &imgui.icon_font_size, 0.1f, 6.0f, 100.0f, "%.1f");
        if (font_size_changed) {
            m_context.imgui_renderer->on_font_config_changed(imgui);
        }
    });

    add_entry(Property_row_id::settings_small_icon_size, "Small Icon Size", [this](){
        ImGui::DragInt("##", &m_context.app_settings->icon_settings.small_icon_size, 0.1f, 6, 512);
    });
    add_entry(Property_row_id::settings_large_icon_size, "Large Icon Size", [this](){
        ImGui::DragInt("##", &m_context.app_settings->icon_settings.large_icon_size, 0.1f, 6, 512);
    });

    add_entry(Property_row_id::settings_hotbar_icon_size, "Hotbar Icon Size", [this](){
        ImGui::DragInt("##", &m_context.app_settings->icon_settings.hotbar_icon_size, 0.1f, 6, 512);
    });

    add_entry(Property_row_id::settings_input_bindings, "Input Bindings", [this](){
        if (ImGui::Button("Edit Input Bindings...")) {
            m_context.input_bindings_window->show_window();
        }
    });

    pop_group();

    push_group(Property_row_id::settings_graphics, "Graphics", ImGuiTreeNodeFlags_Framed);

    auto& graphics = m_context.app_settings->graphics;
    add_entry(Property_row_id::settings_currently_used_preset, "Currently Used Preset", [&graphics]() {
        ImGui::TextUnformatted(graphics.current_graphics_preset.name.c_str());
    });
    
    add_entry(Property_row_id::settings_headlight_when_unlit, "Headlight When Unlit", [&graphics]() {
        ImGui::Checkbox("##", &graphics.headlight_when_unlit);
    });

    // Shows the path in effect (MCP set_graphics_settings sets it for the session); an edit stores it and applies it.
    add_entry(Property_row_id::settings_shader_variant_path, "Shader Variant Path", [this]() {
        if ((m_context.shader_variant_service == nullptr) || (m_context.editor_settings == nullptr)) {
            return;
        }
        // The stored setting while it is in effect, else the session path (backend_default never is a path).
        const erhe::scene_renderer::Shader_variant_path in_effect = m_context.shader_variant_service->get_path();
        const Shader_variant_path_setting               stored    = m_context.editor_settings->shader_variant_path;
        Shader_variant_path_setting path = (resolve_shader_variant_path(stored) == in_effect) ? stored : static_cast<Shader_variant_path_setting>(in_effect);
        if (imgui_enum_combo("##", path)) {
            m_context.editor_settings->shader_variant_path = path;
            m_context.shader_variant_service->set_path(resolve_shader_variant_path(path));
        }
    }, "How the standard shader's keys resolve: specialized variants built before their first draw, generic shaders first with the specialized variants built in the background, generic shaders alone, or the backend's default (generic first on Vulkan and Metal 4, specialized only on OpenGL and Metal). Takes effect at the next frame.");

    // The present calibration (doc/erhe/graphics.md "Present calibration
    // cache"): where it came from, and an explicit re-measure - deleting the
    // cache entry makes the next start run the probes (a compositor that got
    // faster is not detectable live).
    add_entry(Property_row_id::settings_present_calibration, "Present Calibration", [this]() {
        if (m_context.graphics_device == nullptr) {
            return;
        }
        // Fixed-capacity summary: no allocation per ImGui frame.
        erhe::graphics::Present_calibration_summary summary{};
        m_context.graphics_device->get_present_calibration_summary(summary);
        if (!summary.done) {
            ImGui::TextUnformatted("none on this presentation path");
            return;
        }
        ImGui::Text(
            "%s%s %s %s",
            erhe::graphics::c_str(summary.source),
            summary.valid ? "" : " (not valid)",
            summary.measured_utc.data(),
            summary.cache_file.data()
        );
        if (ImGui::Button("Re-measure at Next Start")) {
            const std::string deleted = m_context.graphics_device->remove_present_calibration_cache_entry("re-measure (Settings window)");
            m_present_calibration_feedback = deleted.empty()
                ? std::string{"no cache entry to delete"}
                : ("entry deleted: " + deleted + "; the next start measures");
        }
        if (!m_present_calibration_feedback.empty()) {
            ImGui::TextUnformatted(m_present_calibration_feedback.c_str());
        }
    });

    auto& graphics_presets = graphics.graphics_presets;
    if (!graphics_presets.empty()) {
        m_graphics_preset_names.resize(graphics_presets.size());
        for (std::size_t i = 0, end = graphics_presets.size(); i < end; ++i) {
            m_graphics_preset_names.at(i) = graphics_presets.at(i).name.c_str();
        }

        add_entry(Property_row_id::settings_edit, "Edit", [this](){
            const bool selection_changed = ImGui::Combo(
                "##edit_preset",
                &m_graphics_preset_index,
                m_graphics_preset_names.data(),
                static_cast<int>(m_graphics_preset_names.size())
            );
            if (selection_changed) {
                on_graphics_preset_selected();
            }
        });
        //// show_settings(graphics_presets.at(m_graphics_preset_index));
    }

    ImGui::NewLine();

    if (!graphics_presets.empty()) {
        // The preset selected in the "Edit" combo above is the active preset:
        // editing any of its fields applies it and schedules the preset file
        // save (on_graphics_preset_edited), so there is no separate "Use" /
        // "Save Presets" step. Keep the edit index in range (Remove may have
        // shrunk the list).
        if (m_graphics_preset_index < 0) {
            m_graphics_preset_index = 0;
        }
        if (m_graphics_preset_index >= static_cast<int>(graphics_presets.size())) {
            m_graphics_preset_index = static_cast<int>(graphics_presets.size()) - 1;
        }

        add_entry(Property_row_id::settings_preset_name, "Preset Name", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::InputText("##", &graphics_preset.name)) {
                on_graphics_preset_edited();
            }
        });

        add_entry(Property_row_id::settings_msaa_sample_count, "MSAA Sample Count", [this](){
            Graphics_preset_entry& graphics_preset                = get_graphics_preset();
            Graphics_settings&     graphics                       = m_context.app_settings->graphics;
            std::vector<int>&      msaa_sample_count_entry_values = graphics.msaa_sample_count_entry_values;
            for (
                m_msaa_sample_count_entry_index = 0;
                m_msaa_sample_count_entry_index < msaa_sample_count_entry_values.size();
                ++m_msaa_sample_count_entry_index
            ) {
                if (msaa_sample_count_entry_values[m_msaa_sample_count_entry_index] >= graphics_preset.msaa_sample_count) {
                    break;
                }
            }
            m_msaa_sample_count_entry_index = std::min(
                m_msaa_sample_count_entry_index,
                static_cast<int>(msaa_sample_count_entry_values.size() - 1)
            );

            const bool msaa_changed = ImGui::Combo(
                "##",
                &m_msaa_sample_count_entry_index,
                graphics.msaa_sample_count_entry_s_strings.data(),
                static_cast<int>(graphics.msaa_sample_count_entry_s_strings.size())
            );
            if (msaa_changed) {
                graphics_preset.msaa_sample_count = msaa_sample_count_entry_values[m_msaa_sample_count_entry_index];
                on_graphics_preset_edited();
            }
        });

        add_entry(Property_row_id::settings_shadows_enabled, "Shadows Enabled", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::Checkbox("##", &graphics_preset.shadow_enable)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_filtering, "Shadow Filtering", [this]() {
            Graphics_preset_entry&          graphics_preset = get_graphics_preset();
            const Shadow_filter_mode        current         = graphics_preset.shadow_filter;
            const erhe::codegen::Enum_info& enum_info        = get_enum_info(static_cast<const Shadow_filter_mode*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Shadow_filter_mode mode     = static_cast<Shadow_filter_mode>(value_info.value);
                    const bool               selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.shadow_filter = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
        add_entry(Property_row_id::settings_shadow_bias, "Shadow Bias", [this]() {
            Graphics_preset_entry&          graphics_preset = get_graphics_preset();
            const Shadow_bias_mode          current         = graphics_preset.shadow_bias;
            const erhe::codegen::Enum_info& enum_info        = get_enum_info(static_cast<const Shadow_bias_mode*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Shadow_bias_mode mode     = static_cast<Shadow_bias_mode>(value_info.value);
                    const bool             selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.shadow_bias = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
        add_entry(Property_row_id::settings_shadow_cull_mode, "Shadow Cull Mode", [this]() {
            Graphics_preset_entry&          graphics_preset = get_graphics_preset();
            const Shadow_cull_mode          current         = graphics_preset.shadow_cull_mode;
            const erhe::codegen::Enum_info& enum_info        = get_enum_info(static_cast<const Shadow_cull_mode*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Shadow_cull_mode mode     = static_cast<Shadow_cull_mode>(value_info.value);
                    const bool             selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.shadow_cull_mode = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
        add_entry(Property_row_id::settings_shadow_technique, "Shadow Technique", [this]() {
            Graphics_preset_entry&          graphics_preset = get_graphics_preset();
            const Shadow_technique_mode     current         = graphics_preset.shadow_technique;
            const erhe::codegen::Enum_info& enum_info        = get_enum_info(static_cast<const Shadow_technique_mode*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Shadow_technique_mode mode     = static_cast<Shadow_technique_mode>(value_info.value);
                    const bool                  selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.shadow_technique = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
        // Transparent shadows (doc/erhe/shadows.md "Transparent shadows").
        add_entry(Property_row_id::settings_shadow_tint, "Transparent Shadows", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::Checkbox("##", &graphics_preset.shadow_tint)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_depth_bias_constant, "Shadow Depth Bias (constant)", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_depth_bias_constant, 0.05f, -16.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_depth_bias_slope, "Shadow Depth Bias (slope)", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_depth_bias_slope, 0.05f, -16.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        // Receiver minimum bias scales (doc/erhe/shadows.md "Minimum bias");
        // 1 is the derived bound.
        add_entry(Property_row_id::settings_shadow_bias_texel_scale, "Shadow Bias Texel Scale", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_bias_texel_scale, 0.01f, 0.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_bias_origin_scale, "Shadow Bias Origin Scale", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_bias_origin_scale, 0.01f, 0.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        // The normal_offset bias mode's offsets in shadow texels.
        add_entry(Property_row_id::settings_shadow_normal_offset_texels, "Shadow Normal Offset (texels)", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_normal_offset_texels, 0.01f, 0.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_constant_bias_texels, "Shadow Constant Bias (texels)", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::DragFloat("##", &graphics_preset.shadow_constant_bias_texels, 0.01f, 0.0f, 16.0f, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_shadow_resolution, "Shadow Resolution", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            const int   shadow_resolution_values[] = {  256, 512, 1024, 1024 * 2, 1024 * 3, 1024 * 4, 1024 * 5, 1024 * 6, 1024 * 7, 1024 * 8 };
            const char* shadow_resolution_items [] = { "256", "512", "1024", "2048", "3072", "4096", "5120", "6144", "7168", "8192" };
            m_shadow_resolution_index = 0;
            int min_distance = std::numeric_limits<int>::max();
            for (int i = 0, end = IM_ARRAYSIZE(shadow_resolution_values); i < end; ++i) {
                int entry_distance = std::abs(shadow_resolution_values[i] - graphics_preset.shadow_resolution);
                if (entry_distance < min_distance) {
                    m_shadow_resolution_index = i;
                    min_distance = entry_distance;
                }
            }
            if (ImGui::Combo(
                "##",
                &m_shadow_resolution_index,
                shadow_resolution_items,
                IM_ARRAYSIZE(shadow_resolution_items),
                IM_ARRAYSIZE(shadow_resolution_items)
            )) {
                graphics_preset.shadow_resolution = shadow_resolution_values[m_shadow_resolution_index];
                on_graphics_preset_edited();
            }
        });
        {
            add_entry(
                Property_row_id::settings_shadow_depth_bits, "Shadow Depth Bits",
                [this]() {
                    Graphics_preset_entry& graphics_preset = get_graphics_preset();
                    std::vector<erhe::dataformat::Format> formats = m_context.graphics_device->get_supported_depth_stencil_formats();
                    std::set<int> depth_size_set;
                    for (const erhe::dataformat::Format format : formats) {
                        depth_size_set.insert(static_cast<int>(erhe::dataformat::get_depth_size_bits(format)));
                    }
                    if (depth_size_set.empty()) {
                        return;
                    }
                    std::vector<int> depth_sizes(depth_size_set.begin(), depth_size_set.end());
                    std::sort(depth_sizes.begin(), depth_sizes.end());

                    bool found = false;
                    for (size_t i = 0, end = depth_sizes.size(); i < end; ++i) {
                        if (depth_sizes[i] == graphics_preset.shadow_depth_bits) {
                            m_shadow_depth_bits_index = static_cast<int>(i);
                            found = true;
                            break;
                        }
                    }
                    if (!found) {
                        m_shadow_depth_bits_index = 0;
                    }

                    std::string preview_value = fmt::format("{} bits", depth_sizes.at(m_shadow_depth_bits_index));
                    if (ImGui::BeginCombo("##", preview_value.c_str())) {
                        for (size_t i = 0, end = depth_sizes.size(); i < end; ++i) {
                            std::string option_label = fmt::format("{} bits", depth_sizes.at(i));
                            if (ImGui::Selectable(option_label.c_str(), m_shadow_depth_bits_index == static_cast<int>(i))) {
                                m_shadow_depth_bits_index = static_cast<int>(i);
                                graphics_preset.shadow_depth_bits = depth_sizes.at(i);
                                on_graphics_preset_edited();
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
            );
        }

        //ImGui::SliderInt  ("Shadow Resolution",  &graphics_preset.shadow_resolution,  1, graphics.max_shadow_resolution);
        // Per light type light counts: shadow-mapped lights (directional + spot
        // share the 2D shadow map array, so their sum is bounded by its layer
        // limit) and lights shaded without a shadow map. The sum of all six is
        // bounded by the light UBO capacity (Graphics_settings::apply_limits).
        add_entry(Property_row_id::settings_directional_shadow_lights, "Directional Shadow Lights", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.directional_shadow_light_count, 0, std::min(graphics.max_depth_layers, graphics.max_light_count))) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_directional_lights_no_shadow, "Directional Lights (no shadow)", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.directional_unshadowed_light_count, 0, graphics.max_light_count)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_spot_shadow_lights, "Spot Shadow Lights", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.spot_shadow_light_count, 0, std::min(graphics.max_depth_layers, graphics.max_light_count))) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_spot_lights_no_shadow, "Spot Lights (no shadow)", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.spot_unshadowed_light_count, 0, graphics.max_light_count)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_point_lights_no_shadow, "Point Lights (no shadow)", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.point_unshadowed_light_count, 0, graphics.max_light_count)) {
                on_graphics_preset_edited();
            }
        });
        // Point lights use a separate R32F cube-map array for omnidirectional
        // shadows; these size that array independently of the 2D shadow map.
        add_entry(Property_row_id::settings_point_shadow_resolution, "Point Shadow Resolution", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            Graphics_settings&     graphics        = m_context.app_settings->graphics;
            if (ImGui::SliderInt("##", &graphics_preset.point_shadow_resolution, erhe::scene_renderer::c_min_point_shadow_resolution, std::min(graphics.max_shadow_resolution, 4096))) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_point_shadow_lights, "Point Shadow Lights", [this](){
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::SliderInt("##", &graphics_preset.point_shadow_light_count, 0, 8)) {
                on_graphics_preset_edited();
            }
        });
        // Specular anti-aliasing of the anisotropic BRDF
        // (doc/erhe/scene_renderer.md "Specular anti-aliasing"); the
        // SPECULAR_ANTI_ALIASING variant axis of the anisotropic variants.
        add_entry(Property_row_id::settings_specular_anti_aliasing, "Specular Anti-aliasing", [this]() {
            Graphics_preset_entry&            graphics_preset = get_graphics_preset();
            const Specular_anti_aliasing_mode current         = graphics_preset.specular_anti_aliasing;
            const erhe::codegen::Enum_info&   enum_info       = get_enum_info(static_cast<const Specular_anti_aliasing_mode*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Specular_anti_aliasing_mode mode     = static_cast<Specular_anti_aliasing_mode>(value_info.value);
                    const bool                        selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.specular_anti_aliasing = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
        // Flat draw color (the FLAT_DRAW_COLOR variant axis): unlit palette
        // color per draw, a fragment cost measurement mode.
        add_entry(Property_row_id::settings_flat_draw_color, "Flat Draw Color", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::Checkbox("##", &graphics_preset.flat_draw_color)) {
                on_graphics_preset_edited();
            }
        });
        // fp16 paths of the standard shader (doc/plans/shader_fp16.md), the
        // FP16_PATHS variant axis of the lit color variants: one checkbox per
        // erhe::scene_renderer::Fp16_path bit of the preset's mask.
        add_entry(Property_row_id::settings_shader_fp16_paths, "Shader fp16 Paths", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            class Path_entry { public: const char* label; erhe::scene_renderer::Fp16_path path; };
            static constexpr Path_entry c_paths[] = {
                {"Material",    erhe::scene_renderer::Fp16_path::material   },
                {"BRDF",        erhe::scene_renderer::Fp16_path::brdf       },
                {"Accumulate",  erhe::scene_renderer::Fp16_path::accumulate },
                {"Attenuation", erhe::scene_renderer::Fp16_path::attenuation},
                {"Visibility",  erhe::scene_renderer::Fp16_path::visibility }
            };
            uint32_t mask = static_cast<uint32_t>(graphics_preset.shader_fp16_paths);
            bool     edited = false;
            for (const Path_entry& entry : c_paths) {
                const uint32_t bit = static_cast<uint32_t>(entry.path);
                bool           on  = (mask & bit) != 0u;
                if (ImGui::Checkbox(entry.label, &on)) {
                    mask   = on ? (mask | bit) : (mask & ~bit);
                    edited = true;
                }
            }
            if (edited) {
                graphics_preset.shader_fp16_paths = static_cast<int>(mask);
                on_graphics_preset_edited();
            }
        });
        // Automatic level of detail selection (doc/editor/lod.md "Graphics
        // preset settings"): the switch, the pixel error threshold and the
        // global bias, read by the next frame's render settings snapshot.
        add_entry(Property_row_id::settings_lod_selection, "LOD Selection", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::Checkbox("##", &graphics_preset.lod_enabled)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_lod_threshold_pixels, "LOD Threshold (pixels)", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::SliderFloat("##", &graphics_preset.lod_threshold_pixels, 0.125f, 512.0f, "%.3f", ImGuiSliderFlags_Logarithmic)) {
                on_graphics_preset_edited();
            }
        });
        add_entry(Property_row_id::settings_lod_bias, "LOD Bias", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::SliderInt("##", &graphics_preset.lod_bias, -7, 7)) {
                on_graphics_preset_edited();
            }
        });
        // The hysteresis band (doc/editor/lod.md "Hysteresis"): 0 = none.
        add_entry(Property_row_id::settings_lod_hysteresis_band, "LOD Hysteresis Band", [this]() {
            Graphics_preset_entry& graphics_preset = get_graphics_preset();
            if (ImGui::SliderFloat("##", &graphics_preset.lod_hysteresis_band, 0.0f, erhe::scene_renderer::max_lod_hysteresis_band, "%.2f")) {
                on_graphics_preset_edited();
            }
        });
        // Where the CPU consumers read the levels (doc/editor/lod.md
        // "Graphics preset settings"): on_demand only under the GPU
        // culling classification.
        add_entry(Property_row_id::settings_lod_cpu_selection, "LOD CPU Selection", [this]() {
            Graphics_preset_entry&          graphics_preset = get_graphics_preset();
            const Lod_cpu_selection         current         = graphics_preset.lod_cpu_selection;
            const erhe::codegen::Enum_info& enum_info       = get_enum_info(static_cast<const Lod_cpu_selection*>(nullptr));
            if (ImGui::BeginCombo("##", std::string{::to_string(current)}.c_str())) {
                for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
                    const Lod_cpu_selection mode     = static_cast<Lod_cpu_selection>(value_info.value);
                    const bool              selected = (mode == current);
                    if (ImGui::Selectable(value_info.name, selected)) {
                        graphics_preset.lod_cpu_selection = mode;
                        on_graphics_preset_edited();
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
        });
    }

    add_entry(Property_row_id::settings_button_row, "", [this, button_size](){
        std::vector<Graphics_preset_entry>& graphics_presets = m_context.app_settings->graphics.graphics_presets;

        const bool add_pressed = ImGui::Button("Add", button_size);
        if (add_pressed || graphics_presets.empty()) {
            Graphics_preset_entry new_graphics_preset{
                .name = "New preset"
            };
            graphics_presets.push_back(new_graphics_preset);
            m_graphics_preset_index = static_cast<int>(graphics_presets.size() - 1);
            on_graphics_preset_edited();
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove", button_size)) {
            graphics_presets.erase(graphics_presets.begin() + m_graphics_preset_index);
            if (!graphics_presets.empty()) {
                m_graphics_preset_index = std::min(m_graphics_preset_index, static_cast<int>(graphics_presets.size()) - 1);
                on_graphics_preset_selected();
            }
            m_context.app_settings->graphics.mark_presets_dirty();
            m_context.app_settings->settings_store().touch();
        }
        // No "Use" button: the edited preset is the active preset, applied
        // from the edit site (on_graphics_preset_edited / _selected).
    });
    pop_group();

    const bool show_developer = (m_context.developer_config != nullptr) && m_context.developer_config->enable;

    // Thin forwarder to the shared reflection renderer (windows/config_ui.hpp),
    // so the many call sites below stay terse. label_override gives a distinct
    // group header when the same struct type is shown more than once.
    auto add_config_section = [this, show_developer](
        auto&                                                               section,
        const char*                                                         label_override      = nullptr,
        const std::function<void()>&                                        on_edit             = {},
        const std::function<const char*(const erhe::codegen::Field_info&)>& get_disabled_reason = {}
    ) {
        editor::add_config_section(*this, show_developer, section, label_override, on_edit, get_disabled_reason);
    };

    push_group(Property_row_id::settings_startup_configuration, "Startup Configuration", ImGuiTreeNodeFlags_Framed);
    if (m_context.graphics_config != nullptr) {
        add_config_section(*m_context.graphics_config);
        add_config_section(m_context.graphics_config->opengl);
        add_config_section(m_context.graphics_config->vulkan);
    }
    if (m_context.mesh_memory_config != nullptr) {
        add_config_section(*m_context.mesh_memory_config);
    }
    if (m_context.renderer_config != nullptr) {
        add_config_section(*m_context.renderer_config);
    }
    if (m_context.text_renderer_config != nullptr) {
        add_config_section(*m_context.text_renderer_config);
    }
    if (m_context.window_config != nullptr) {
        add_config_section(
            *m_context.window_config,
            nullptr,
            [this]() {
                if (m_context.context_window != nullptr) {
                    m_context.context_window->set_hdr_reference_white_nits(m_context.window_config->hdr_reference_white_nits);
                }
            },
            [this](const erhe::codegen::Field_info& field) -> const char* {
                const bool is_reference_white = (std::string_view{field.name} == "hdr_reference_white_nits");
                if (!is_reference_white || (m_context.context_window == nullptr) || m_context.context_window->get_hdr_state().white_level_is_absolute) {
                    return nullptr;
                }
                return "No effect on this display: SDR white is the system SDR white, which the display brightness sets.";
            }
        );
        if (m_context.context_window != nullptr) {
            add_entry(
                Property_row_id::settings_window_hdr_state,
                "Window HDR State",
                [this]() {
                    const erhe::window::Window_hdr_state hdr_state = m_context.context_window->get_hdr_state();
                    if (hdr_state.hdr_enabled) {
                        ImGui::Text("headroom %.2f of %.2f", hdr_state.hdr_headroom, hdr_state.hdr_potential_headroom);
                    } else {
                        ImGui::TextUnformatted("SDR");
                    }
                },
                "The HDR state of the display the window is on. Headroom is the display peak relative to SDR white, now and "
                "at the most the display reaches; the viewport tonemap peak follows the current value."
            );
        }
    }
    add_entry(Property_row_id::settings_button_row_2, "", [this, button_size](){
        if (ImGui::Button("Save Config", button_size)) { // save_config() reports a failure in the status line
            if (m_context.graphics_config != nullptr) {
                static_cast<void>(erhe::codegen::save_config(*m_context.graphics_config, "config/editor/erhe_graphics.json"));
            }
            if (m_context.mesh_memory_config != nullptr) {
                static_cast<void>(erhe::codegen::save_config(*m_context.mesh_memory_config, "config/editor/mesh_memory.json"));
            }
            if (m_context.renderer_config != nullptr) {
                static_cast<void>(erhe::codegen::save_config(*m_context.renderer_config, "config/editor/renderer.json"));
            }
            if (m_context.text_renderer_config != nullptr) {
                static_cast<void>(erhe::codegen::save_config(*m_context.text_renderer_config, "config/editor/text_renderer.json"));
            }
            if (m_context.window_config != nullptr) {
                static_cast<void>(erhe::codegen::save_config(*m_context.window_config, "config/editor/window.json"));
            }
        }
    });
    pop_group();

    if (m_context.editor_settings != nullptr) {
        Editor_settings_config& settings = *m_context.editor_settings;

        push_group(Property_row_id::settings_editor_settings, "Editor Settings", ImGuiTreeNodeFlags_Framed);
        add_entry(Property_row_id::settings_post_processing, "Post Processing", [&settings, this](){
            ImGui::BeginDisabled(m_context.force_post_processing_off);
            ImGui::Checkbox("##", &settings.post_processing);
            ImGui::EndDisabled();
            if (m_context.force_post_processing_off) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4{1.0f, 0.8f, 0.2f, 1.0f}, "forced off (--no-post-processing)");
            }
        }, "Enable Post Processing. Takes effect on next viewport creation.");
        add_entry(Property_row_id::settings_draw_lists, "Draw Lists", [&settings, this](){
            // Shows the value in effect; an edit makes the stored value
            // authoritative again (clears an MCP session-only override).
            App_settings& app_settings = *m_context.app_settings;
            bool use_draw_lists = app_settings.get_use_draw_lists();
            if (ImGui::Checkbox("##", &use_draw_lists)) {
                settings.use_draw_lists = use_draw_lists;
                app_settings.use_draw_lists_session_override.reset();
            }
        }, "Render content fill and shadow maps through persistent per-scene draw lists (doc/erhe/draw_list_renderer.md). Off = classic per-pass bucketing.");
        add_entry(Property_row_id::settings_exclude_unlit_primitives, "Exclude Unlit Primitives", [&settings, this](){
            if (ImGui::Checkbox("##", &settings.exclude_unlit_primitives) && (m_context.app_scenes != nullptr)) {
                // The draw lists bake shadow membership; push the edit to
                // them here, at the change site.
                m_context.app_scenes->set_exclude_unlit_from_shadows(settings.exclude_unlit_primitives);
            }
        }, "Unlit (KHR_materials_unlit) primitives - sky domes, backdrops, emissive decals - do not cast shadows and are ignored when framing the camera on scene open. They still count toward the camera far plane.");
        add_entry(Property_row_id::settings_culling_classification, "Culling Classification", [&settings](){
            // The render settings snapshot carries the value to the draw
            // lists' publish (doc/plans/culling.md phase 5).
            static_cast<void>(imgui_enum_combo("##", settings.culling_classification));
        }, "Where the draw lists' culling classification runs: the CPU, or also a compute pass on the GPU (devices with native multi-draw indirect and first-instance record indexing; others use the CPU). The CPU result drives the draws in both modes.");
        add_entry(Property_row_id::settings_headset_culling, "Headset Culling", [this](){
            // Session only; the render settings snapshot carries it to the
            // headset's pre-execute hook (doc/plans/culling.md "Headset passes").
            static_cast<void>(ImGui::Checkbox("##", &m_context.app_settings->headset_culling_session));
        }, "Frustum-cull the headset's color passes against the union of the eye frusta (padded). Off draws every entry, for comparison. Session only, not saved.");
        add_entry(Property_row_id::settings_occlusion_culling, "Occlusion Culling", [&settings](){
            // The render settings snapshot carries the value to the draw
            // lists' publish (doc/plans/occlusion_culling.md).
            static_cast<void>(ImGui::Checkbox("##", &settings.occlusion_culling));
        }, "Run the raster occlusion test in the viewports (gpu culling classification only): the entries' boxes are drawn against each view's opaque depth and the visible entries are marked. The next frame skips the entries found hidden (one frame of lag).");
        if (m_context.developer_mode) { // mothballed (doc/editor/pvs.md)
            add_entry(Property_row_id::settings_pvs_culling, "PVS Culling", [&settings](){
                // The render settings snapshot carries the value to the draw
                // lists' publish (doc/plans/pvs.md).
                static_cast<void>(ImGui::Checkbox("##", &settings.pvs_culling));
            }, "Cull the entries outside the potentially visible set of the cells around each viewport camera, when the scene has a ready PVS database (both culling classification paths). A stale or absent database culls nothing.");
            add_entry(Property_row_id::settings_pvs_query_margin, "PVS Query Margin", [&settings](){
                // Read by the viewports' culling views through the render
                // settings snapshot (doc/plans/pvs.md).
                static_cast<void>(ImGui::DragFloat("##", &settings.pvs_query_margin, 0.005f, 0.0f, 10.0f, "%.3f m"));
            }, "Half the size of the box around a viewport camera whose cells' potentially visible sets the PVS culling reads.");
            add_entry(Property_row_id::settings_pvs_resident_pages, "PVS Resident Pages", [this, &settings](){
                // The change site (doc/plans/pvs.md "Residency and streaming"):
                // pushed to every scene's draw lists once the edit is done; a
                // change remakes the resident set.
                static_cast<void>(ImGui::DragInt(
                    "##", &settings.pvs_resident_pages, 1.0f,
                    static_cast<int>(erhe::scene_renderer::Pvs_streaming_settings::min_resident_pages),
                    static_cast<int>(erhe::scene_renderer::Pvs_streaming_settings::max_resident_pages)
                ));
                if (ImGui::IsItemDeactivatedAfterEdit() && (m_context.app_scenes != nullptr)) {
                    m_context.app_scenes->set_pvs_streaming_settings(m_context.app_scenes->get_pvs_streaming_settings());
                }
            }, "Number of PVS database pages resident on the GPU at once. Pages without a slot read as everything visible; the pages around each viewport camera stream in from the scene file, one page per frame.");
            add_entry(Property_row_id::settings_pvs_stream_radius, "PVS Stream Radius", [this, &settings](){
                static_cast<void>(ImGui::DragInt(
                    "##", &settings.pvs_stream_radius_pages, 0.05f, 0,
                    static_cast<int>(erhe::scene_renderer::Pvs_streaming_settings::max_stream_radius_pages)
                ));
                if (ImGui::IsItemDeactivatedAfterEdit() && (m_context.app_scenes != nullptr)) {
                    m_context.app_scenes->set_pvs_streaming_settings(m_context.app_scenes->get_pvs_streaming_settings());
                }
            }, "The radius, in pages, around a viewport camera's PVS page that is requested when the camera enters another page (1: the 27 pages around it).");
        }
        add_entry(Property_row_id::settings_content_draws, "Content Draws", [this](){
            // Session only; the render settings snapshot carries it to the
            // alpha-tested and translucent composition passes
            // (renderers/content_draws.hpp).
            Content_draws& content_draws = m_context.app_settings->content_draws_session;
            int            index         = static_cast<int>(content_draws);
            if (ImGui::Combo("##", &index, c_content_draws_strings, IM_ARRAYSIZE(c_content_draws_strings))) {
                content_draws = static_cast<Content_draws>(index);
            }
        }, "Which content draws the views make: all, or opaque only, which leaves out the alpha-tested (discarding) and translucent materials, to measure what they cost. Session only, not saved.");
        add_entry(Property_row_id::settings_light_cluster_binning, "Light Cluster Binning", [&settings](){
            // The render settings snapshot carries the value to the shadow
            // render nodes' light binning (doc/plans/clustered_lights.md C4).
            static_cast<void>(imgui_enum_combo("##", settings.light_cluster_binning));
        }, "Where the light cluster lists of clustered light shading are binned: a compute pass on the GPU, or the CPU on the render thread. Both produce the same lists.");
        add_entry(Property_row_id::settings_mouse_wheel_direction, "Mouse Wheel Direction", [this, &settings](){
            if (imgui_enum_combo("##", settings.mouse_wheel_direction)) {
                apply_mouse_wheel_direction(*m_context.context_window, settings.mouse_wheel_direction);
            }
        }, "Which way a mouse wheel step counts, for the tools and the user interface alike. The platform default inverts it on macOS.");
        // "(new scenes)": the defaults a scene starts with or is reset to; what a scene uses is in its Properties
        // (doc/editor/settings_codegen_scene_reference.md "Scene settings and their defaults").
        add_config_section(settings.camera_controls, "Camera Controls (new scenes)");
        // Default Visual Style for new viewports - shown near the top since it
        // is one of the more commonly edited sections.
        add_config_section(settings.viewport);
        // Editor-global render-style appearance (colors / widths / point size /
        // color sources), shared by all scene views. The per-view render styles
        // (Visual Style popup) keep only the visibility toggles. Two sets, one
        // per render style; both are the same struct type, so a label override
        // gives each a distinct group header.
        add_config_section(settings.render_style_appearance,          "Default Style Appearance");
        add_config_section(settings.selected_render_style_appearance, "Selection Style Appearance");
        // Editor-global selection outline appearance (moved out of the per-view
        // Visual Style popup).
        add_config_section(settings.selection_outline);
        // Editor-global mesh-component (vertex / edge / face) selection style.
        add_config_section(settings.mesh_component_style, nullptr, [this]() { m_context.mesh_component_selection_tool->on_frame_vectors_changed(); });
        // Editor-global viewport clear color (moved out of the per-view
        // Visual Style popup). Gizmo Scale lives in the Transform Tool
        // section (Transform_tool_config).
        push_group(Property_row_id::settings_viewport, "Viewport", ImGuiTreeNodeFlags_Framed);
        add_entry(
            Property_row_id::settings_clear_color,
            "Clear Color (new scenes)",
            [&settings](){
                ImGui::ColorEdit4("##", &settings.clear_color.x, ImGuiColorEditFlags_Float | ImGuiColorEditFlags_AlphaBar);
            },
            "Viewport background where the Sky is off. With alpha below 1 and window transparency on, the desktop shows through."
        );
        pop_group();
        // Edge-line overlay for the preview thumbnails (same struct shown
        // twice; the label override gives each a distinct group header).
        add_config_section(settings.graph_node_preview_edge_lines, "Graph Node Preview Edge Lines");
        add_config_section(settings.brush_preview_edge_lines,      "Brush Preview Edge Lines");
        // Editor-global geometry graph node preview thumbnails (also toggled
        // from the graph editor's palette panel).
        add_config_section(settings.graph_node_previews);
        // Note: the per-view debug-visualization enable toggles / modes
        // (Debug_visualizations_settings) are intentionally NOT shown here -
        // they live only per scene view (edited in the scene-view Debug
        // Visualization popup). Only the editor-global style is global.
        // Editor-global debug-visualization appearance (colors, line widths,
        // label geometry), shared by all scene views. The per-view enable
        // toggles stay in the scene-view Debug Visualization popup. Rendered
        // with the hand-grouped layout (Shadow Fit / Selection / Annotations)
        // rather than the flat reflection list.
        Debug_visualizations::style_imgui(*this, m_context, settings.debug_visualizations_style);
        // The indirect diffuse producer (doc/editor/radiance_cascades.md
        // "Source selection"), then each producer's settings.
        push_group(Property_row_id::settings_indirect_diffuse, "Indirect Diffuse", ImGuiTreeNodeFlags_Framed);
        add_entry(Property_row_id::settings_source, "Source", [&settings, this](){
            Indirect_diffuse_source source = settings.indirect_diffuse_source;
            if (imgui_enum_combo("##", source)) {
                set_indirect_diffuse_source(m_context, source);
            }
        }, "Producer of the indirect diffuse light for non-lightmapped draws: the flat scene ambient term, DDGI, or radiance cascades (both need GPU ray query support).");
        pop_group();
        add_config_section(settings.ddgi);
        add_config_section(settings.radiance_cascades);
        add_config_section(settings.developer);
        add_config_section(settings.grid, "Grid (new scenes)");
        add_config_section(settings.headset);
        add_config_section(settings.hotbar);
        add_config_section(settings.hud);
        add_config_section(settings.selection);
        add_config_section(settings.item_placement);
        add_config_section(m_context.app_settings->user_state().inventory);
        add_config_section(settings.load);
        add_config_section(settings.id_renderer);
        add_config_section(settings.network);
        add_config_section(settings.physics, "Physics (new scenes)");
        add_config_section(settings.scene);
        add_config_section(settings.shadow_frustum_fit, "Shadow Frustum Fit (new scenes)");
        add_config_section(settings.sky, "Sky (new scenes)");
        add_config_section(settings.wind, "Wind (new scenes)");
        add_config_section(settings.thumbnails);
        add_config_section(settings.transform_tool);

        add_entry(Property_row_id::settings_button_row_3, "", [this, button_size, &settings](){
            if (ImGui::Button("Save Settings", button_size)) {
                if (m_context.app_settings != nullptr) {
                    m_context.app_settings->settings_store().save();
                }
            }
        });
        pop_group();

        // Per-scene setting overrides (issues #239 / #240) moved to the
        // Properties window: they are shown there when a Scene is selected
        // (Properties::scene_properties), keyed on the selected scene rather
        // than only the single registered scene root.
    }

    show_entries("Settings", ImVec2{1.0f, 1.0f});

    // See the sample at the top of this function. Covers every autosaved
    // widget in this window without per-widget notification; the graphics
    // preset widgets above notified precisely already (extra touch is
    // harmless). Startup Configuration edits also land here - they are not
    // part of editor_settings.json, so the store's compare finds no change.
    if (!item_edited_before_window && erhe::imgui::any_item_edited_this_frame()) {
        m_context.app_settings->settings_store().touch();
    }
}

}
