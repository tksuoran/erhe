#pragma once

#include "erhe_property/dependency_property.hpp"

enum class Graph_bake_block_family : unsigned int;
enum class Graph_bake_encoder      : unsigned int;
enum class Graph_bake_format       : unsigned int;
enum class Graph_evaluation        : unsigned int;

namespace editor {

class App_context;
class Scene_root;

// The single values of Scene_settings as properties of the Scene item
// (doc/editor/scene.md "Undo of scene settings").
class Scene_setting_properties
{
public:
    static const erhe::property::Property<Graph_bake_format>       graph_bake_format_property;
    static const erhe::property::Property<Graph_bake_block_family> graph_bake_block_family_property;
    static const erhe::property::Property<Graph_bake_encoder>      graph_bake_encoder_property;
    static const erhe::property::Property<Graph_evaluation>        graph_evaluation_property;
    static const erhe::property::Property<int>                     cache_limit_pc_property;
    static const erhe::property::Property<int>                     cache_limit_quest_property;
};

// What follows from a change of one of them; nothing for another property.
void on_scene_setting_changed(App_context& context, Scene_root& scene_root, const erhe::property::Dependency_property& property);

}
