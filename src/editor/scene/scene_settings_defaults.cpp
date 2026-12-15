#include "scene/scene_settings_defaults.hpp"

#include "scene/scene_root.hpp"

#include "config/generated/editor_settings_config.hpp"

#include <nlohmann/json.hpp>

namespace editor {

void reset_scene_settings_group(Scene_settings& settings, const Editor_settings_config& defaults, const Scene_settings_group group)
{
    switch (group) {
        case Scene_settings_group::sky:                settings.sky                = defaults.sky;                break;
        case Scene_settings_group::wind:               settings.wind               = defaults.wind;               break;
        case Scene_settings_group::grid:               settings.grid               = defaults.grid;               break;
        case Scene_settings_group::physics:            settings.physics            = defaults.physics;            break;
        case Scene_settings_group::shadow_frustum_fit: settings.shadow_frustum_fit = defaults.shadow_frustum_fit; break;
        case Scene_settings_group::camera_controls:    settings.camera_controls    = defaults.camera_controls;    break;
        case Scene_settings_group::clear_color:        settings.clear_color        = defaults.clear_color;        break;
    }
}

void reset_scene_settings_groups(Scene_settings& settings, const Editor_settings_config& defaults)
{
    for (const Scene_settings_group group : {
        Scene_settings_group::sky,
        Scene_settings_group::wind,
        Scene_settings_group::grid,
        Scene_settings_group::physics,
        Scene_settings_group::shadow_frustum_fit,
        Scene_settings_group::camera_controls,
        Scene_settings_group::clear_color
    }) {
        reset_scene_settings_group(settings, defaults, group);
    }
}

auto is_static_physics_enabled(const erhe::Item_host* const item_host) -> bool
{
    const Scene_root* const scene_root = dynamic_cast<const Scene_root*>(item_host);
    return (scene_root != nullptr) && scene_root->get_scene_settings().physics.static_enable;
}

void migrate_scene_settings_json(nlohmann::json& settings)
{
    if (!settings.is_object()) {
        return;
    }
    const int version = settings.value("_version", 1);
    if (version >= 3) {
        return;
    }
    if (version < 2) {
        // A v1 object without the PVS grid keys has no export settings.
        nlohmann::json export_settings = nlohmann::json::object();
        for (const char* key : {"pvs_region_min", "pvs_region_max", "pvs_cell_size"}) {
            const nlohmann::json::iterator i = settings.find(key);
            if (i != settings.end()) {
                export_settings[key] = std::move(*i);
                settings.erase(i);
            }
        }
        if (!export_settings.empty()) {
            export_settings["_version"] = 1;
            settings["export_settings"] = std::move(export_settings);
        }
    }
    // Scene_export_settings v1: a null lod (the editor-global lod) reads as the Lod_config defaults.
    const nlohmann::json::iterator export_settings = settings.find("export_settings");
    if ((export_settings != settings.end()) && export_settings->is_object() && (export_settings->value("_version", 1) < 2)) {
        const nlohmann::json::iterator lod = export_settings->find("lod");
        if ((lod != export_settings->end()) && lod->is_null()) {
            export_settings->erase(lod);
        }
    }
    settings["_version"] = 3;
}

} // namespace editor
