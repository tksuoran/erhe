#include "game/character_navigation_defaults.hpp"

#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"
#include "scene/scene_root.hpp"

#include "erhe_scene/node.hpp"

namespace editor {

auto get_character_navigation_defaults(const erhe::property::Dependency_object& object) -> Character_settings
{
    const erhe::scene::Node* const node       = dynamic_cast<const erhe::scene::Node*>(&object);
    const Scene_root* const        scene_root = (node != nullptr) ? dynamic_cast<const Scene_root*>(node->get_item_host()) : nullptr;
    Navigation_settings            navigation{};
    if ((scene_root != nullptr) && scene_root->get_scene_settings().export_settings.has_value()) {
        navigation = scene_root->get_scene_settings().export_settings->navigation;
    }
    return Character_settings{
        .radius    = navigation.agent_radius,
        .height    = navigation.agent_height,
        .max_slope = navigation.agent_max_slope,
        .max_climb = navigation.agent_max_climb
    };
}

} // namespace editor
