#include "app_message_bus.hpp"

#include "erhe_utility/thread_roles.hpp"

namespace editor {

App_message_bus::App_message_bus() = default;

void App_message_bus::update()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    // Only buses with queue_only or both policy have update()
    hover_mesh.update();
    hover_tree_node.update();
    graphics_settings.update();
    load_scene_file.update();
    library_prewarm_collect.update();
    create_scene.update();
    add_default_scene.update();
    close_scene.update();
    home_tools.update();
    release_tools.update();
    skin_registered.update();
    bone_changed.update();
    foliage_animation_changed.update();
    lightmap_partition_released.update();
    mesh_component_selection_changed.update();
    scene_lighting_changed.update();
    kit_layout_changed.update();
    kit_piece_connectors_changed.update();
    pvs_state_changed.update();
    graph_mesh_binding_changed.update();
    sdf_raymarch_draw_failed.update();
    graph_mesh_sdf_function.update();
    texture_group_file_chosen.update();
    geometry_group_file_chosen.update();
    material_maker_import.update();
    scene_exclusivity.update(); // after the loads and edits above, so that their changes are in this scan
}

void App_message_bus::discard_messages()
{
    hover_mesh.discard_messages();
    hover_tree_node.discard_messages();
    graphics_settings.discard_messages();
    load_scene_file.discard_messages();
    create_scene.discard_messages();
    add_default_scene.discard_messages();
    close_scene.discard_messages();
    home_tools.discard_messages();
    release_tools.discard_messages();
    skin_registered.discard_messages();
    bone_changed.discard_messages();
    foliage_animation_changed.discard_messages();
    lightmap_partition_released.discard_messages();
    mesh_component_selection_changed.discard_messages();
    scene_lighting_changed.discard_messages();
    kit_layout_changed.discard_messages();
    kit_piece_connectors_changed.discard_messages();
    pvs_state_changed.discard_messages();
    graph_mesh_binding_changed.discard_messages();
    sdf_raymarch_draw_failed.discard_messages();
    graph_mesh_sdf_function.discard_messages();
    texture_group_file_chosen.discard_messages();
    geometry_group_file_chosen.discard_messages();
    material_maker_import.discard_messages();
    scene_exclusivity.discard_messages();
}

}
