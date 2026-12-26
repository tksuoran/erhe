#pragma once

#include "editor_settings_store.hpp"

#include "config/generated/graphics_preset_entry.hpp"
#include "config/generated/icon_settings_config.hpp"
#include "renderers/content_draws.hpp"
#include "windows/property_group_states.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <optional>
#include <string>

namespace erhe::window { class Context_window; }

namespace editor {

static const char* const c_graphics_presets_file_path        = "config/editor/graphics_presets.json";
static const char* const c_graphics_presets_openxr_file_path = "config/editor/graphics_presets_openxr.json";

class App_message_bus;

// The graphics preset's per light type light count limits: how many
// directional / spot / point lights are shadow-mapped
// (*_shadow_light_count; all zero when shadow_enable is off) and how many
// more are shaded without a shadow map (*_unshadowed_light_count). This is
// the single source for both the shadow map allocation
// (Shadow_render_node::reconfigure: shadow_map_2d_layer_count() 2D layers /
// render passes, point_shadow_cube_count() cubes) and the limits the
// renderers hand out light slots with (Light_projections::apply /
// compute_light_layer_partition).
// The light limits of a preset; max_light_count is the light array capacity
// (Graphics_settings::max_light_count), which bounds the shaded total.
[[nodiscard]] auto get_light_count_limits(const Graphics_preset_entry& graphics_preset, int max_light_count) -> erhe::scene_renderer::Light_count_limits;

// True when a and b differ in a field that enters erhe::scene_renderer::Color_pass_environment
// (the shadow axes, the light partition, specular anti-aliasing, flat draw color, fp16 paths).
[[nodiscard]] auto differ_in_color_pass_environment(const Graphics_preset_entry& a, const Graphics_preset_entry& b) -> bool;

class Graphics_settings
{
public:
    void get_limits                   (const erhe::graphics::Device& instance, erhe::dataformat::Format format, int max_light_count);
    void read_presets                 (bool openxr);
    [[nodiscard]] auto write_presets  (bool openxr) -> bool;
    void apply_limits                 (Graphics_preset_entry& graphics_preset);
    void select_active_graphics_preset(App_message_bus& app_message_bus);

    // Applies the active preset (matched by name): syncs it into
    // current_graphics_preset and broadcasts a Graphics_settings_message when
    // it actually changed, so subscribers (shadow map reconfigure, MSAA, ...)
    // react. Called from the change site (Settings window preset edits);
    // replaces the former per-frame auto-apply.
    void apply_active_preset          (App_message_bus& app_message_bus);

    // The shared core of apply_active_preset(): makes graphics_preset the
    // preset in effect (current_graphics_preset) and broadcasts a
    // Graphics_settings_message when it actually changed. Called directly
    // with a modified copy of current_graphics_preset by the session-only
    // MCP set_graphics_preset tool, which leaves the stored preset list
    // (graphics_presets.json) alone; the next Settings window preset edit
    // or selection re-applies the stored preset.
    void apply_preset                 (const Graphics_preset_entry& graphics_preset, App_message_bus& app_message_bus);

    // Marks the preset list as changed so save_presets_if_dirty() writes it.
    void mark_presets_dirty           ();

    // Per-frame: writes the preset file when marked dirty. allow_save is
    // false while a mouse button is held so a slider drag coalesces into a
    // single write. Steady-state (not dirty) cost is a bool test.
    void save_presets_if_dirty        (bool openxr, bool allow_save);

    // At exit: writes what is dirty, and tries a write that failed once more.
    void flush_presets                (bool openxr);

    Graphics_preset_entry              current_graphics_preset;
    std::vector<Graphics_preset_entry> graphics_presets;
    std::vector<const char*>           msaa_sample_count_entry_s_strings;
    std::vector<std::string>           msaa_sample_count_entry_strings;
    std::vector<int>                   msaa_sample_count_entry_values;
    int                                max_shadow_resolution{4};
    int                                max_depth_layers{1};
    // Light array capacity (Renderer_config::max_light_count): bounds the sum of
    // a preset's per light type light counts.
    int                                max_light_count{32};
    // A scene whose light layer is empty is rendered with one synthetic
    // directional light along each viewport camera's axis, the way usdview
    // lights a stage that authors no light
    // (Shadow_render_node::resolve_headlight). Off renders such a scene
    // black, which is what its file asks for.
    bool                               headlight_when_unlit{true};
    // Session-only render suppressions for automated capture flows (the USD
    // WG asset survey compares its captures against the renders each asset
    // ships, which hold neither): false hides the sky background /
    // the grid for every viewport of this run. They are ANDed with the
    // effective Sky_config::enabled / Grid_config::visible, and are no part
    // of editor_settings.json - the stored settings keep the user's values.
    bool                               sky_enabled{true};
    bool                               grid_visible{true};

private:
    // Set by Settings window preset edits; cleared when the preset file is
    // written by save_presets_if_dirty().
    bool                               m_presets_dirty{false};
    bool                               m_presets_saved{true}; // false after a write that failed
};

// The editor's settings root: owns Editor_settings_store (which owns the
// loaded Editor_settings_config, the loaded User_state_config and their
// autosave) plus live runtime state that is not a plain copy of the config --
// device-derived graphics limits, the graphics preset list (a separate file,
// graphics_presets.json), the erhe::imgui font settings (foreign type), and
// ephemeral UI state.
//
// Live state persists into editor_settings.json / user_state.json through a
// collect callback registered at construction; explicit save calls are not
// needed. The graphics preset list is written separately via Graphics_settings::
// write_presets() (Settings window "Save Presets").
class App_settings
{
public:
    explicit App_settings(erhe::window::Window_mode window_mode);

    void apply_limits(erhe::graphics::Device& instance, App_message_bus& message_bus, float window_scale_factor, int max_light_count);

    // Per-frame settings tick: autosaves editor_settings.json and the graphics
    // preset file when their dirty flags are set (touch() /
    // mark_presets_dirty(), called from the edit sites). allow_save is false
    // while a mouse button is held so drags coalesce into a single write.
    // Steady-state cost is two bool tests.
    void update(bool allow_save);

    // Shutdown flush: writes both files if changed, even without a dirty
    // mark - the safety net for change sites that failed to notify.
    void flush();

    // Hydrates live state from the loaded config and the graphics presets
    // file. Called once at startup (after the headset.openxr override
    // logic) and from the Settings window "Load Presets" button.
    void read(bool openxr);

    static constexpr float c_default_font_size = 16.0f; // sizes in pixels in the code of the windows are for this one

    // Factor for a size in pixels, with the scale of the display
    [[nodiscard]] auto get_ui_scale() const -> float;

    // Editor_settings_config::use_draw_lists, unless a session-only override
    // is set. Readers of the draw-list gate go through this.
    [[nodiscard]] auto get_use_draw_lists() const -> bool;

    [[nodiscard]] auto settings_store()       ->       Editor_settings_store&;
    [[nodiscard]] auto config        ()       ->       Editor_settings_config&;
    [[nodiscard]] auto config        () const -> const Editor_settings_config&;

    // The user state (inventory / hotbar slots, per scene view selections),
    // persisted next to the settings in user_state.json.
    [[nodiscard]] auto user_state    ()       ->       User_state_config&;
    [[nodiscard]] auto user_state    () const -> const User_state_config&;

    // Session-only override of Editor_settings_config::use_draw_lists, set by
    // the MCP set_graphics_preset / set_draw_lists_enabled tools so an
    // automated run never writes the gate into editor_settings.json. The
    // Settings window "Draw Lists" checkbox clears it when edited.
    std::optional<bool> use_draw_lists_session_override;

    // Session-only measurement switch, set by the MCP set_shadow_maps_frozen
    // tool: while true the shadow render nodes keep their maps from the last
    // rendered frame and record no shadow pass (the projections are still
    // fitted and published), so a run measures what a perfect shadow map
    // cache would save. Never persisted.
    bool shadow_maps_frozen_session{false};

    // Session-only switch of the shadow map cache (doc/erhe/shadows.md
    // "Shadow map cache"), set by the MCP set_shadow_map_cache_enabled
    // tool to compare against every pass drawn. Never persisted.
    bool shadow_map_cache_session{true};

    // Session-only switch of the shadow fit cache (doc/erhe/shadows.md
    // "Shadow fit cache"), set by the MCP set_shadow_fit_cache_enabled tool
    // to compare against every light fitted from scratch. Never persisted.
    bool shadow_fit_cache_session{true};

    // Session-only switch of the headset color passes' culling view
    // (doc/plans/culling.md "Headset passes"): false draws the headset's
    // passes unculled, for an A/B against the culled draws. Set off for the
    // session by --no-headset-culling; the Settings window toggles it.
    // Never persisted.
    bool headset_culling_session{true};

    // Session-only switch of the content draws the composition passes make
    // (renderers/content_draws.hpp): opaque_only leaves out the alpha-tested
    // and translucent content passes, set by the MCP set_content_draws tool
    // or the Settings window, to measure what those draws cost. Never
    // persisted.
    Content_draws content_draws_session{Content_draws::all};

    // Node tree (ephemeral UI state, not persisted)
    bool node_tree_show_all          {false};

    Graphics_settings           graphics;
    Icon_settings_config        icon_settings;
    erhe::imgui::Imgui_settings imgui;

private:
    Editor_settings_store m_store;
public:
    // The fold state and order of the property groups every Properties
    // window shares (user_state.json). Declared after the store it reads
    // at construction and registers its collect callback with.
    Property_group_states       property_group_states{m_store};
private:
    // Latched in read(). When running OpenXR the active preset comes from
    // the dedicated XR preset list, so its name must not be written back to
    // config().graphics_preset_name, which references the desktop list.
    bool                  m_openxr{false};
};

}
