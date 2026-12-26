#include "app_settings.hpp"
#include "app_message_bus.hpp"
#include "editor_item_bits.hpp"
#include "editor_log.hpp"

#include "config/generated/editor_settings_config.hpp"
#include "config/generated/graphics_preset_entry.hpp"
#include "config/generated/graphics_preset_entry_serialization.hpp"
#include "config/generated/graphics_presets_config.hpp"
#include "config/generated/graphics_presets_config_serialization.hpp"

#include "erhe_codegen/config_io.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"

#include <fmt/format.h>

#include <algorithm>

namespace editor {

App_settings::App_settings(const erhe::window::Window_mode window_mode)
    : m_store{window_mode}
{
    // Live state owned here persists through the store's autosave like any
    // other collect-callback client. App_settings is an app-lifetime member
    // of Editor, so the callback is never unregistered.
    m_store.register_collect_callback(
        [this](Editor_settings_config& editor_settings, User_state_config&) {
            if (!m_openxr) {
                // editor_settings.graphics_preset_name only references the
                // desktop preset list; do not write the XR preset name to it.
                editor_settings.graphics_preset_name = graphics.current_graphics_preset.name;
            }

            editor_settings.imgui.primary_font              = imgui.primary_font;
            editor_settings.imgui.mono_font                 = imgui.mono_font;
            editor_settings.imgui.font_size                 = imgui.font_size;
            editor_settings.imgui.vr_font_size              = imgui.vr_font_size;
            editor_settings.imgui.material_design_font_size = imgui.material_design_font_size;
            editor_settings.imgui.icon_font_size            = imgui.icon_font_size;

            editor_settings.icons = icon_settings;
        }
    );
}

void App_settings::apply_limits(erhe::graphics::Device& instance, App_message_bus& app_message_bus, const float window_scale_factor, const int max_light_count)
{
    imgui.scale_factor = window_scale_factor;
    graphics.get_limits(instance, erhe::dataformat::Format::format_d32_sfloat, max_light_count); // TODO Do not hard code depth format
    graphics.select_active_graphics_preset(app_message_bus);
}

auto App_settings::settings_store() -> Editor_settings_store&
{
    return m_store;
}

auto App_settings::config() -> Editor_settings_config&
{
    return m_store.get_settings();
}

auto App_settings::config() const -> const Editor_settings_config&
{
    return m_store.get_settings();
}

auto App_settings::user_state() -> User_state_config&
{
    return m_store.get_user_state();
}

auto App_settings::user_state() const -> const User_state_config&
{
    return m_store.get_user_state();
}

auto App_settings::get_ui_scale() const -> float
{
    return imgui.scale_factor * imgui.font_size / c_default_font_size;
}

// The preset's Specular_anti_aliasing_mode values are the
// SPECULAR_ANTI_ALIASING axis values (erhe::scene_renderer::
// Specular_anti_aliasing); the renderers' callers cast one to the other.
static_assert(static_cast<uint32_t>(Specular_anti_aliasing_mode::off)               == static_cast<uint32_t>(erhe::scene_renderer::Specular_anti_aliasing::off));
static_assert(static_cast<uint32_t>(Specular_anti_aliasing_mode::normal_kernel)     == static_cast<uint32_t>(erhe::scene_renderer::Specular_anti_aliasing::normal_kernel));
static_assert(static_cast<uint32_t>(Specular_anti_aliasing_mode::finite_difference) == static_cast<uint32_t>(erhe::scene_renderer::Specular_anti_aliasing::finite_difference));

// The preset's Light_shading_mode values are the erhe::scene_renderer::
// Light_shading values.
static_assert(static_cast<uint32_t>(Light_shading_mode::loops)     == static_cast<uint32_t>(erhe::scene_renderer::Light_shading::loops));
static_assert(static_cast<uint32_t>(Light_shading_mode::clustered) == static_cast<uint32_t>(erhe::scene_renderer::Light_shading::clustered));
static_assert(static_cast<uint32_t>(Light_shading_mode::automatic) == static_cast<uint32_t>(erhe::scene_renderer::Light_shading::automatic));

auto get_light_count_limits(const Graphics_preset_entry& graphics_preset, const int max_light_count) -> erhe::scene_renderer::Light_count_limits
{
    auto count = [](const int value) -> std::size_t { return static_cast<std::size_t>(std::max(0, value)); };
    erhe::scene_renderer::Light_count_limits limits{
        .per_type_shadow = {
            count(graphics_preset.directional_shadow_light_count),
            count(graphics_preset.spot_shadow_light_count),
            count(graphics_preset.point_shadow_light_count),
            0
        },
        .per_type_unshadowed = {
            count(graphics_preset.directional_unshadowed_light_count),
            count(graphics_preset.spot_unshadowed_light_count),
            count(graphics_preset.point_unshadowed_light_count),
            0
        }
    };
    limits.max_light_count = count(max_light_count);
    // Clustered (and automatic, when it resolves to clustered) shades every
    // active light up to the light array capacity; the partition then ignores
    // the unshadowed counts, and the shadow counts still pick the
    // shadow-mapped lights (compute_light_layer_partition).
    limits.light_shading = static_cast<erhe::scene_renderer::Light_shading>(graphics_preset.light_shading);
    // Light Mixer mute / solo (doc/editor/light_mixer.md).
    limits.filter = erhe::scene_renderer::Light_filter{
        .muted_flag_bits = Editor_item_flags::light_muted,
        .solo_flag_bits  = Editor_item_flags::light_solo
    };
    if (!graphics_preset.shadow_enable) {
        // Shadows off: no light is shadow-mapped, the unshadowed limits still
        // decide how many lights of each type are shaded.
        limits = limits.without_shadows();
    }
    return limits;
}

void Graphics_settings::get_limits(const erhe::graphics::Device& instance, erhe::dataformat::Format format, const int in_max_light_count)
{
    max_light_count = std::max(0, in_max_light_count);
    msaa_sample_count_entry_s_strings.clear();
    msaa_sample_count_entry_strings.clear();
    msaa_sample_count_entry_values.clear();
    max_shadow_resolution = 4;
    max_depth_layers = 1;
    const erhe::graphics::Format_properties format_properties = instance.get_format_properties(format);
    if (format_properties.supported == false) {
        return;
    }
    const std::size_t num_sample_counts = format_properties.texture_2d_sample_counts.size();
    msaa_sample_count_entry_s_strings.resize(num_sample_counts);
    msaa_sample_count_entry_strings  .resize(num_sample_counts);
    msaa_sample_count_entry_values   .resize(num_sample_counts);
    for (std::size_t i = 0; i < num_sample_counts; ++i) {
        const int sample_count = format_properties.texture_2d_sample_counts.at(i);
        msaa_sample_count_entry_strings  [i] = fmt::format("{}", sample_count);
        msaa_sample_count_entry_s_strings[i] = msaa_sample_count_entry_strings.at(i).c_str();
        msaa_sample_count_entry_values   [i] = sample_count;
    }
    max_shadow_resolution = std::min(
        format_properties.texture_2d_array_max_width,
        format_properties.texture_2d_array_max_height
    );
    max_depth_layers = std::min(32, format_properties.texture_2d_array_max_layers);
}

void Graphics_settings::read_presets(const bool openxr)
{
    const char* const path = openxr
        ? c_graphics_presets_openxr_file_path
        : c_graphics_presets_file_path;
    log_startup->info("Loading graphics presets from {} (openxr = {})", path, openxr);
    Graphics_presets_config presets_config = erhe::codegen::load_and_repair_config<Graphics_presets_config>(path);
    graphics_presets = std::move(presets_config.presets);
    if (graphics_presets.empty()) {
        log_startup->warn("Could not read graphics presets from {}", path);
    } else {
        log_startup->info("Loaded {} graphics preset(s):", graphics_presets.size());
        for (const Graphics_preset_entry& entry : graphics_presets) {
            log_startup->info(
                "  '{}': shadow_enable={} shadow lights dir/spot/point={}/{}/{} unshadowed lights dir/spot/point={}/{}/{} shadow_resolution={}",
                entry.name, entry.shadow_enable,
                entry.directional_shadow_light_count,     entry.spot_shadow_light_count,     entry.point_shadow_light_count,
                entry.directional_unshadowed_light_count, entry.spot_unshadowed_light_count, entry.point_unshadowed_light_count,
                entry.shadow_resolution
            );
        }
    }
}

auto Graphics_settings::write_presets(const bool openxr) -> bool
{
    log_startup->debug("Graphics_settings::write_presets()");
    const char* const path = openxr
        ? c_graphics_presets_openxr_file_path
        : c_graphics_presets_file_path;
    Graphics_presets_config presets_config;
    presets_config.presets = graphics_presets;
    return erhe::codegen::save_config(presets_config, path);
}

void Graphics_settings::apply_limits(Graphics_preset_entry& graphics_preset)
{
    graphics_preset.shadow_resolution = std::min(graphics_preset.shadow_resolution, max_shadow_resolution);
    graphics_preset.shadow_resolution = std::min(graphics_preset.shadow_resolution, 8192);

    // Per light type light counts: their sum is bounded by the light array
    // capacity (max_light_count; shadow lights keep priority, then unshadowed,
    // directional / spot / point within each), and the directional + spot
    // shadow lights share the 2D shadow map array, so their sum is bounded by
    // the array layer limit (spot yields first).
    {
        int* const counts[] = {
            &graphics_preset.directional_shadow_light_count,
            &graphics_preset.spot_shadow_light_count,
            &graphics_preset.point_shadow_light_count,
            &graphics_preset.directional_unshadowed_light_count,
            &graphics_preset.spot_unshadowed_light_count,
            &graphics_preset.point_unshadowed_light_count
        };
        int remaining = max_light_count;
        for (int* const count : counts) {
            *count     = std::clamp(*count, 0, remaining);
            remaining -= *count;
        }
    }
    graphics_preset.directional_shadow_light_count = std::min(graphics_preset.directional_shadow_light_count, max_depth_layers);
    graphics_preset.spot_shadow_light_count        = std::min(graphics_preset.spot_shadow_light_count, max_depth_layers - graphics_preset.directional_shadow_light_count);

    // Point shadow cube array (R32F) is allocated separately and is memory-heavy
    // (a 512^2 cube is ~6 MB, x 6 faces x count). Clamp resolution to the array
    // limit and keep the cube count small so the array stays bounded.
    graphics_preset.point_shadow_resolution  = std::min(graphics_preset.point_shadow_resolution, max_shadow_resolution);
    graphics_preset.point_shadow_resolution  = std::min(graphics_preset.point_shadow_resolution, 4096);
    graphics_preset.point_shadow_light_count = std::min(graphics_preset.point_shadow_light_count, 8);
    graphics_preset.point_shadow_resolution  = std::max(graphics_preset.point_shadow_resolution, erhe::scene_renderer::c_min_point_shadow_resolution);
}

auto differ_in_color_pass_environment(const Graphics_preset_entry& a, const Graphics_preset_entry& b) -> bool
{
    // The preset reads of get_color_pass_preset_axes(), get_light_count_limits() and the shadow node's map format and tint.
    return
        (a.shadow_enable                      != b.shadow_enable                     ) ||
        (a.shadow_depth_bits                  != b.shadow_depth_bits                 ) ||
        (a.shadow_filter                      != b.shadow_filter                     ) ||
        (a.shadow_bias                        != b.shadow_bias                       ) ||
        (a.shadow_technique                   != b.shadow_technique                  ) ||
        (a.shadow_tint                        != b.shadow_tint                       ) ||
        (a.directional_shadow_light_count     != b.directional_shadow_light_count    ) ||
        (a.directional_unshadowed_light_count != b.directional_unshadowed_light_count) ||
        (a.spot_shadow_light_count            != b.spot_shadow_light_count           ) ||
        (a.spot_unshadowed_light_count        != b.spot_unshadowed_light_count       ) ||
        (a.point_shadow_light_count           != b.point_shadow_light_count          ) ||
        (a.point_unshadowed_light_count       != b.point_unshadowed_light_count      ) ||
        (a.light_shading                      != b.light_shading                     ) ||
        (a.specular_anti_aliasing             != b.specular_anti_aliasing            ) ||
        (a.flat_draw_color                    != b.flat_draw_color                   ) ||
        (a.shader_fp16_paths                  != b.shader_fp16_paths                 );
}

void Graphics_settings::select_active_graphics_preset(App_message_bus& app_message_bus)
{
    log_startup->debug("Graphics_settings::select_active_graphics_preset()");

    for (auto& graphics_preset : graphics_presets) {
        apply_limits(graphics_preset);
    }

    // Override configuration
    bool matched = false;
    for (std::size_t i = 0, end = graphics_presets.size(); i < end; ++i) {
        const Graphics_preset_entry& graphics_preset = graphics_presets.at(i);
        if (graphics_preset.name == current_graphics_preset.name) {
            current_graphics_preset = graphics_preset;
            log_startup->info(
                "Using graphics preset '{}': shadow_enable={} shadow lights dir/spot={}/{} shadow_resolution={} msaa_sample_count={}",
                current_graphics_preset.name,
                current_graphics_preset.shadow_enable,
                current_graphics_preset.directional_shadow_light_count,
                current_graphics_preset.spot_shadow_light_count,
                current_graphics_preset.shadow_resolution,
                current_graphics_preset.msaa_sample_count
            );
            // Queue instead of instant send
            app_message_bus.graphics_settings.queue_message(
                Graphics_settings_message{
                    .graphics_preset = &current_graphics_preset,
                    .change          = Graphics_preset_change::startup_selection
                }
            );
            matched = true;
            break;
        }
    }
    if (!matched) {
        log_startup->warn(
            "Graphics preset '{}' not found in loaded preset list (active settings unchanged)",
            current_graphics_preset.name
        );
    }
}

void Graphics_settings::apply_active_preset(App_message_bus& app_message_bus)
{
    // Sync current_graphics_preset (what the renderer reads) with the active
    // preset, matched by name. Invoked from the change site (Settings window
    // preset edits) instead of per frame.
    for (Graphics_preset_entry& graphics_preset : graphics_presets) {
        if (graphics_preset.name != current_graphics_preset.name) {
            continue;
        }
        apply_limits(graphics_preset);
        apply_preset(graphics_preset, app_message_bus);
        break;
    }
}

void Graphics_settings::apply_preset(const Graphics_preset_entry& graphics_preset, App_message_bus& app_message_bus)
{
    // Broadcast a Graphics_settings_message on change so subscribers (shadow
    // map reconfigure, MSAA, etc.) react.
    if (serialize(graphics_preset) != serialize(current_graphics_preset)) {
        const Graphics_preset_environment_change environment = differ_in_color_pass_environment(graphics_preset, current_graphics_preset)
            ? Graphics_preset_environment_change::changed
            : Graphics_preset_environment_change::unchanged;
        current_graphics_preset = graphics_preset;
        app_message_bus.graphics_settings.queue_message(
            Graphics_settings_message{
                .graphics_preset = &current_graphics_preset,
                .change          = Graphics_preset_change::edit,
                .environment     = environment
            }
        );
    }
}

auto App_settings::get_use_draw_lists() const -> bool
{
    return use_draw_lists_session_override.has_value()
        ? use_draw_lists_session_override.value()
        : config().use_draw_lists;
}

void Graphics_settings::mark_presets_dirty()
{
    m_presets_dirty = true;
}

void Graphics_settings::save_presets_if_dirty(const bool openxr, const bool allow_save)
{
    if (!m_presets_dirty || !allow_save) {
        return;
    }
    m_presets_dirty = false;
    m_presets_saved = write_presets(openxr);
}

void App_settings::update(const bool allow_save)
{
    m_store.update(allow_save);
    graphics.save_presets_if_dirty(m_openxr, allow_save);
}

void Graphics_settings::flush_presets(const bool openxr)
{
    m_presets_dirty = m_presets_dirty || !m_presets_saved;
    save_presets_if_dirty(openxr, true);
}

void App_settings::flush()
{
    m_store.flush();
    graphics.flush_presets(m_openxr);
}

void App_settings::read(const bool openxr)
{
    log_startup->debug("App_settings::read()");

    m_openxr = openxr;

    const Editor_settings_config& editor_settings = m_store.get_settings();

    graphics.read_presets(openxr);
    if (openxr && !graphics.graphics_presets.empty()) {
        // OpenXR mode uses the dedicated XR preset list. Override
        // editor_settings.graphics_preset_name -- which targets the desktop
        // preset list -- with the first entry from the XR file so the active
        // preset matches one we actually loaded.
        graphics.current_graphics_preset.name = graphics.graphics_presets.front().name;
    } else {
        graphics.current_graphics_preset.name = editor_settings.graphics_preset_name;
    }

    imgui.primary_font              = editor_settings.imgui.primary_font;
    imgui.mono_font                 = editor_settings.imgui.mono_font;
    imgui.font_size                 = editor_settings.imgui.font_size;
    imgui.vr_font_size              = editor_settings.imgui.vr_font_size;
    imgui.material_design_font_size = editor_settings.imgui.material_design_font_size;
    imgui.icon_font_size            = editor_settings.imgui.icon_font_size;

    icon_settings = editor_settings.icons;
}

}
