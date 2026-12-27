#pragma once

#include "app_message.hpp"
#include "erhe_message_bus/message_bus.hpp"

namespace editor {

class App_message_bus
{
public:
    App_message_bus();

    void update();

    // At exit, while what the messages hold can still be destroyed.
    void discard_messages();

    static constexpr auto sync  = erhe::message_bus::Dispatch_policy::sync_only;
    static constexpr auto queue = erhe::message_bus::Dispatch_policy::queue_only;
    static constexpr auto both  = erhe::message_bus::Dispatch_policy::both;

    erhe::message_bus::Message_bus<Hover_scene_view_message,      sync>  hover_scene_view;
    erhe::message_bus::Message_bus<Hover_mesh_message,            both>  hover_mesh;
    erhe::message_bus::Message_bus<Hover_tree_node_message,       queue> hover_tree_node;
    erhe::message_bus::Message_bus<Hover_scene_item_tree_message, sync>  hover_scene_item_tree;
    erhe::message_bus::Message_bus<Selection_message,             sync>  selection;
    erhe::message_bus::Message_bus<Active_scene_changed_message,  sync>  active_scene;
    erhe::message_bus::Message_bus<Active_item_changed_message,   sync>  active_item;
    erhe::message_bus::Message_bus<Graphics_settings_message,     queue> graphics_settings;
    erhe::message_bus::Message_bus<Node_touched_message,          sync>  node_touched;
    erhe::message_bus::Message_bus<Mesh_geometry_changed_message, sync>  mesh_geometry_changed;
    erhe::message_bus::Message_bus<Corner_frames_edited_message, sync>   corner_frames_edited;
    erhe::message_bus::Message_bus<Mesh_materials_changed_message, sync> mesh_materials_changed;
    erhe::message_bus::Message_bus<Kit_values_changed_message,    sync>  kit_values_changed;
    erhe::message_bus::Message_bus<Kit_shape_changed_message,     sync>  kit_shape_changed;
    erhe::message_bus::Message_bus<Kit_shape_problems_changed_message, sync> kit_shape_problems_changed;
    erhe::message_bus::Message_bus<Kit_layout_changed_message,    queue> kit_layout_changed;
    erhe::message_bus::Message_bus<Kit_piece_connectors_changed_message, queue> kit_piece_connectors_changed;
    erhe::message_bus::Message_bus<Curve_changed_message,         sync>  curve_changed;
    erhe::message_bus::Message_bus<Terrain_regions_changed_message, sync> terrain_regions_changed;
    erhe::message_bus::Message_bus<Scene_created_message,         sync>  scene_created;
    erhe::message_bus::Message_bus<Scene_content_ready_message,   sync>  scene_content_ready;
    erhe::message_bus::Message_bus<Library_prewarm_collect_message, queue> library_prewarm_collect;
    erhe::message_bus::Message_bus<Load_scene_file_message,       queue> load_scene_file;
    erhe::message_bus::Message_bus<Scene_saved_message,           sync>  scene_saved;
    erhe::message_bus::Message_bus<Asset_load_failed_message,     sync>  asset_load_failed;
    erhe::message_bus::Message_bus<Create_scene_message,           queue> create_scene;
    erhe::message_bus::Message_bus<Add_default_scene_message,      queue> add_default_scene;
    erhe::message_bus::Message_bus<Close_scene_message,            queue> close_scene;
    erhe::message_bus::Message_bus<Scene_play_message,             sync>  scene_play;
    erhe::message_bus::Message_bus<Scene_exclusivity_message,      queue> scene_exclusivity;
    erhe::message_bus::Message_bus<Home_tools_message,             queue> home_tools;
    erhe::message_bus::Message_bus<Release_tools_message,          queue> release_tools;
    erhe::message_bus::Message_bus<Tool_select_message,           sync>  tool_select;
    erhe::message_bus::Message_bus<Skin_registered_message,       queue> skin_registered;
    erhe::message_bus::Message_bus<Bone_changed_message,          queue> bone_changed;
    erhe::message_bus::Message_bus<Foliage_animation_changed_message, queue> foliage_animation_changed;
    erhe::message_bus::Message_bus<Lightmap_partition_released_message, queue> lightmap_partition_released;
    erhe::message_bus::Message_bus<Mesh_component_mode_changed_message, sync> mesh_component_mode_changed;
    erhe::message_bus::Message_bus<Mesh_component_selection_changed_message, queue> mesh_component_selection_changed;
    erhe::message_bus::Message_bus<Render_scene_view_message,     sync>  render_scene_view;
    erhe::message_bus::Message_bus<Animation_update_message,      sync>  animation_update;
    // Subscribers only mark what they cached of the sequence stale: an edit sends it at every step of a drag.
    erhe::message_bus::Message_bus<Animation_sequence_edited_message, sync> animation_sequence_edited;
    // Sent only from Asset_manager::flush_pending_removals(), which Editor::tick
    // calls just before the bus pump - i.e. outside ImGui iteration and outside
    // every lock the producing operations hold. Subscribers only null out
    // cached references, so synchronous dispatch is safe and gives them the
    // drop before the frame that removed the content renders again.
    erhe::message_bus::Message_bus<Items_removed_message,         sync>  items_removed;
    erhe::message_bus::Message_bus<Scene_lighting_changed_message, queue> scene_lighting_changed;
    erhe::message_bus::Message_bus<Pvs_state_changed_message,      queue> pvs_state_changed;
    erhe::message_bus::Message_bus<Graph_mesh_binding_changed_message, queue> graph_mesh_binding_changed;
    erhe::message_bus::Message_bus<Sdf_raymarch_draw_failed_message, queue> sdf_raymarch_draw_failed;
    erhe::message_bus::Message_bus<Graph_mesh_sdf_function_message, queue> graph_mesh_sdf_function;
    erhe::message_bus::Message_bus<Texture_group_file_chosen_message, queue> texture_group_file_chosen;
    erhe::message_bus::Message_bus<Geometry_group_file_chosen_message, queue> geometry_group_file_chosen;
    erhe::message_bus::Message_bus<Material_maker_import_message, queue> material_maker_import;
};

}
