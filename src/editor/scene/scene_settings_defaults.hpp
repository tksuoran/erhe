#pragma once

#include <nlohmann/json_fwd.hpp>

struct Editor_settings_config; // generated into the global namespace by erhe_codegen
struct Scene_settings;

namespace erhe { class Item_host; }

namespace editor {

// The groups of Scene_settings that have a default in the editor settings
// (doc/editor/settings_codegen_scene_reference.md "Scene settings and their defaults").
enum class Scene_settings_group : unsigned int
{
    sky = 0,
    wind,
    grid,
    physics,
    shadow_frustum_fit,
    camera_controls,
    clear_color
};

void reset_scene_settings_group(Scene_settings& settings, const Editor_settings_config& defaults, Scene_settings_group group);

// Every group: what a new scene starts with, and what a file that states no settings gets.
void reset_scene_settings_groups(Scene_settings& settings, const Editor_settings_config& defaults);

// Physics_config::static_enable of the scene; false for an item in no scene.
[[nodiscard]] auto is_static_physics_enabled(const erhe::Item_host* item_host) -> bool;

// Rewrites a serialized Scene_settings object of an older schema in place
// before it is deserialized: v1 kept the PVS bake grid at the top level (v2
// keeps it in export_settings), v2 had export settings always and v3 has
// them or not (doc/editor/prepared_assets.md "Export settings").
void migrate_scene_settings_json(nlohmann::json& settings);

} // namespace editor
