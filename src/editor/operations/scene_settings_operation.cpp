#include "operations/scene_settings_operation.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "config/generated/camera_controls_config_serialization.hpp"
#include "config/generated/scene_export_settings_serialization.hpp"
#include "config/generated/wind_config_serialization.hpp"
#include "level/level_kits.hpp"
#include "scene/generated/level_settings_serialization.hpp"
#include "scene/generated/lightmap_tile_override_serialization.hpp"
#include "scene/generated/scene_settings_serialization.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_setting_properties.hpp"
#include "terrain/terrain_system.hpp"
#include "tools/fly_camera_tool.hpp"
#include "windows/lightmap_window.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <optional>
#include <string>
#include <utility>

namespace editor {

namespace {

// The generated structs have no comparison: their file form tells them apart.
template <typename T>
[[nodiscard]] auto is_same(const std::optional<T>& lhs, const std::optional<T>& rhs) -> bool
{
    if (lhs.has_value() != rhs.has_value()) {
        return false;
    }
    return !lhs.has_value() || (serialize(lhs.value(), 0) == serialize(rhs.value(), 0));
}

template <typename T>
[[nodiscard]] auto is_same(const T& lhs, const T& rhs) -> bool
{
    return serialize(lhs, 0) == serialize(rhs, 0);
}

[[nodiscard]] auto is_same_tile_overrides(const Scene_settings& lhs, const Scene_settings& rhs) -> bool
{
    if (lhs.lightmap_tile_overrides.size() != rhs.lightmap_tile_overrides.size()) {
        return false;
    }
    for (std::size_t i = 0, end = lhs.lightmap_tile_overrides.size(); i < end; ++i) {
        if (serialize(lhs.lightmap_tile_overrides[i], 0) != serialize(rhs.lightmap_tile_overrides[i], 0)) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto is_same_scene_settings(const Scene_settings& lhs, const Scene_settings& rhs) -> bool
{
    Scene_settings rhs_with_id = rhs;
    rhs_with_id.scene_id = lhs.scene_id;
    return serialize(lhs, 0) == serialize(rhs_with_id, 0);
}

Scene_settings_operation::Scene_settings_operation(
    const std::shared_ptr<Scene_root>& scene_root,
    Scene_settings                     before,
    Scene_settings                     after,
    const std::string_view             what
)
    : m_scene_root{scene_root}
    , m_before    {std::move(before)}
    , m_after     {std::move(after)}
{
    ERHE_VERIFY(m_scene_root);
    set_description(fmt::format("[{}] {} of scene '{}'", get_serial(), what, m_scene_root->get_name()));
}

void Scene_settings_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    apply(context, m_before, m_after);
}

void Scene_settings_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    apply(context, m_after, m_before);
}

void Scene_settings_operation::apply(App_context& context, const Scene_settings& from, const Scene_settings& to)
{
    // `from` and not the scene tells what changed: a widget has written `to` already when its edit is recorded.
    Scene_root&     scene_root = *m_scene_root;
    Scene_settings& settings   = scene_root.get_scene_settings();
    std::string     scene_id   = std::move(settings.scene_id); // a save may have assigned it since
    settings          = to;
    settings.scene_id = std::move(scene_id);

    if (from.graph_bake_format != to.graph_bake_format) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::graph_bake_format_property.get());
    }
    if (from.graph_bake_block_family != to.graph_bake_block_family) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::graph_bake_block_family_property.get());
    }
    if (from.graph_bake_encoder != to.graph_bake_encoder) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::graph_bake_encoder_property.get());
    }
    if (from.graph_evaluation != to.graph_evaluation) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::graph_evaluation_property.get());
    }
    if (from.cache_limit_pc_mib != to.cache_limit_pc_mib) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::cache_limit_pc_property.get());
    }
    if (from.cache_limit_quest_mib != to.cache_limit_quest_mib) {
        on_scene_setting_changed(context, scene_root, Scene_setting_properties::cache_limit_quest_property.get());
    }
    if (!is_same(from.wind, to.wind)) {
        scene_root.update_wind();
    }
    if (!is_same(from.export_settings, to.export_settings)) {
        scene_root.on_export_settings_changed();
        static_cast<void>(scene_root.get_terrain_system().on_export_settings_changed(context));
    }
    if (!is_same(from.level, to.level) && (context.level_kits != nullptr)) {
        context.level_kits->on_level_lengths_changed();
    }
    if (!is_same(from.camera_controls, to.camera_controls) && (context.fly_camera_tool != nullptr)) {
        context.fly_camera_tool->on_camera_controls_changed();
    }
    if (!is_same_tile_overrides(from, to) && (context.lightmap_window != nullptr)) {
        context.lightmap_window->on_tile_overrides_changed(scene_root);
    }
}

}
