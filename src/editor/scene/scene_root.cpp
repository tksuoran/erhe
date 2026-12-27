#include "scene/scene_root.hpp"
#include "assets/prepared_keys.hpp"
#include "assets/asset_paths.hpp"
#include "renderers/render_context.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "scene/scene_navigation.hpp"
#endif
#include "scene/world_space_form.hpp"
#include "renderers/ray_trace_scene.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "editor_item_bits.hpp"
#include "physics/physics_drag_constraint.hpp"
#include "animation/scene_animation.hpp"
#include "scene/item_lookup.hpp"

#include "config/generated/physics_config.hpp"
#include "editor_log.hpp"
#include "erhe_graphics/device.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "rendertarget_mesh.hpp"

#include "app_context.hpp"
#include "asset_browser/asset_browser.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_workflow.hpp"
#include "assets/prepared_asset.hpp"
#include "graphics/texture_file_loader.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "content_library/style.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/item_set_flag_bits_operation.hpp"
#include "operations/property_set_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/operations_window.hpp"
#include "operations/variant_select_operation.hpp"
#include "level/kit_layout.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "level/level_kit_create_menu.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "prefabs/instance_structure.hpp"
#include "rig/bone_commands.hpp"
#include "rig/bone_structure.hpp"
#include "scene/child_prim_types.hpp"
#include "scene/joint.hpp"
#include "scene/joint_system.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_system.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "scene/draw_mode_system.hpp"
#include "rig/rig_system.hpp"
#include "rig/rigid_skin.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "game/scene_characters.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_play.hpp"
#include "level/foliage_system.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_window.hpp"
#include "schematic/schematic_properties.hpp"
#include "schematic/schematic_piece_rows.hpp"
#include "schematic/schematic_shown_system.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_payload_release.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "scene/node_raytrace.hpp"
#include "scene/node_raytrace_mask.hpp"
#include "tools/selection_tool.hpp"
#include "windows/editor_windows.hpp"
#include "windows/item_tree_window.hpp"

#include "erhe_file/file.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_item/composition_arc.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/wind_spectrum.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <chrono>
#include <ctime>
#include <functional>
#include <random>
#include <unordered_set>

namespace editor {

using erhe::scene::Light;
using erhe::scene::Light_layer;
using erhe::scene::Mesh;
using erhe::scene::Mesh_layer;
using erhe::scene::Scene;

Scene_layers::Scene_layers()
{
    m_brush        = std::make_shared<Mesh_layer>("brush",        editor::Editor_item_flags::brush,        Mesh_layer_id::brush);
    m_content      = std::make_shared<Mesh_layer>("content",      erhe::Item_flags::content,      Mesh_layer_id::content);
    m_controller   = std::make_shared<Mesh_layer>("controller",   editor::Editor_item_flags::controller,   Mesh_layer_id::controller);
    m_rendertarget = std::make_shared<Mesh_layer>("rendertarget", editor::Editor_item_flags::rendertarget, Mesh_layer_id::rendertarget);
    m_tool         = std::make_shared<Mesh_layer>("tool",         editor::Editor_item_flags::tool,         Mesh_layer_id::tool);
    m_bone         = std::make_shared<Mesh_layer>("bone",         editor::Editor_item_flags::bone_proxy,   Mesh_layer_id::bone);
    m_navigation   = std::make_shared<Mesh_layer>("navigation",   editor::Editor_item_flags::navigation_mesh, Mesh_layer_id::navigation);
    m_navigation_steep = std::make_shared<Mesh_layer>("navigation steep", editor::Editor_item_flags::navigation_mesh, Mesh_layer_id::navigation_steep);
    m_navigation_blocked = std::make_shared<Mesh_layer>("navigation blocked", editor::Editor_item_flags::navigation_mesh, Mesh_layer_id::navigation_blocked);
    m_navigation_span_tops = std::make_shared<Mesh_layer>("navigation span tops", editor::Editor_item_flags::navigation_mesh, Mesh_layer_id::navigation_span_tops);

    m_light        = std::make_shared<Light_layer>("lights", 0);
}

void Scene_layers::add_layers_to_scene(erhe::scene::Scene& scene)
{
    scene.add_mesh_layer(m_brush);
    scene.add_mesh_layer(m_content);
    scene.add_mesh_layer(m_controller);
    scene.add_mesh_layer(m_rendertarget);
    scene.add_mesh_layer(m_tool);
    scene.add_mesh_layer(m_bone);
    scene.add_mesh_layer(m_navigation);
    scene.add_mesh_layer(m_navigation_steep);
    scene.add_mesh_layer(m_navigation_blocked);
    scene.add_mesh_layer(m_navigation_span_tops);

    scene.add_light_layer(m_light);
}

auto Scene_layers::brush() const -> erhe::scene::Mesh_layer*
{
    return m_brush.get();
}

auto Scene_layers::content() const -> erhe::scene::Mesh_layer*
{
    return m_content.get();
}

auto Scene_layers::controller() const -> erhe::scene::Mesh_layer*
{
    return m_controller.get();
}

auto Scene_layers::tool() const -> erhe::scene::Mesh_layer*
{
    return m_tool.get();
}

auto Scene_layers::rendertarget() const -> erhe::scene::Mesh_layer*
{
    return m_rendertarget.get();
}

auto Scene_layers::bone() const -> erhe::scene::Mesh_layer*
{
    return m_bone.get();
}

auto Scene_layers::navigation() const -> erhe::scene::Mesh_layer*
{
    return m_navigation.get();
}

auto Scene_layers::light() const -> erhe::scene::Light_layer*
{
    return m_light.get();
}

auto Scene_layers::mesh_layers() const -> std::array<erhe::scene::Mesh_layer*, 6>
{
    return std::array<erhe::scene::Mesh_layer*, 6>{
        content(),
        controller(),
        tool(),
        brush(),
        rendertarget(),
        bone()
    };
};

namespace {

// Calls f(Scene_navigation&) in a build with ERHE_USE_DETOUR; f is a generic lambda, so a build without it never instantiates the call.
template <typename F>
void with_navigation(Scene_root& scene_root, F&& f)
{
#if defined(ERHE_USE_DETOUR)
    f(scene_root.get_navigation());
#else
    static_cast<void>(scene_root);
    static_cast<void>(f);
#endif
}

} // anonymous namespace

Scene_root::Scene_root(
    App_message_bus*                                     app_message_bus,
    const std::shared_ptr<Content_library>&              content_library,
    const std::string_view                               name,
    bool                                                 enable_physics,
    const Draw_list_scene_dependencies*                  draw_list_dependencies,
    const erhe::scene_renderer::Material_set_create_info& material_set_create_info
)
    : m_app_message_bus{app_message_bus}
    , m_content_library{content_library}
    , m_world_space_form{std::make_unique<World_space_form>()}
#if defined(ERHE_USE_DETOUR)
    , m_navigation         {std::make_unique<Scene_navigation>(*this)}
#endif
    , m_material_set{material_set_create_info}
    , m_prepared_keys{std::make_unique<Prepared_keys>()}
{
    ERHE_PROFILE_FUNCTION();

    if ((draw_list_dependencies != nullptr) && draw_list_dependencies->is_valid()) {
        m_draw_list_scene = std::make_unique<erhe::scene_renderer::Draw_list_scene>(
            erhe::scene_renderer::Draw_list_scene_create_info{
                .mesh_memory              = draw_list_dependencies->mesh_memory,
                .shader_variant_cache     = draw_list_dependencies->shader_variant_cache,
                .primitive_interface      = draw_list_dependencies->primitive_interface,
                .multiview_view_counts    = std::span<const uint32_t>{draw_list_dependencies->multiview_view_counts},
                .material_set_create_info   = draw_list_dependencies->material_set_create_info,
                .exclude_unlit_from_shadows = draw_list_dependencies->exclude_unlit_from_shadows,
                .shadow_tint                = draw_list_dependencies->shadow_tint
                    ? erhe::scene_renderer::Shadow_tint::enabled
                    : erhe::scene_renderer::Shadow_tint::disabled,
                .gpu_cull_classifier        = draw_list_dependencies->gpu_cull_classifier,
                .cull_frame_registry        = draw_list_dependencies->cull_frame_registry,
                .pvs_read_executor          = draw_list_dependencies->pvs_read_executor,
                .pipeline_executor          = draw_list_dependencies->pipeline_executor,
                .content_pipelines_callback = draw_list_dependencies->content_pipelines_callback
            }
        );
        // The staleness rule of the PVS database (doc/plans/pvs.md D4): the
        // draw lists detect a moved or removed baked entry, the scene root
        // owns the database's state. The draw list scene is owned by this
        // scene root, so the callback never outlives it.
        m_draw_list_scene->set_pvs_stale_callback(
            [this]() {
                mark_pvs_stale();
            }
        );
        m_draw_list_scene->set_pvs_identity_function(
            [this](const erhe::scene::Mesh& mesh) -> std::string_view {
                return get_pvs_identity(mesh);
            }
        );
    }

    // The ray-query consumers' view of the content layer (doc/editor/raytrace.md
    // "Ray_trace_scene"), fed by the mesh hooks below.
    if (
        (draw_list_dependencies != nullptr) &&
        (draw_list_dependencies->mesh_memory != nullptr) &&
        (draw_list_dependencies->graphics_device != nullptr) &&
        draw_list_dependencies->graphics_device->get_info().use_ray_query
    ) {
        m_ray_trace_scene = std::make_unique<Ray_trace_scene>(*draw_list_dependencies->graphics_device, *draw_list_dependencies->mesh_memory);
    }

    m_scene = std::make_shared<Scene>(name, this);
    m_scene->enable_flag_bits(Editor_item_flags::expand); // the item tree shows the scene unfolded

    // The node systems of this scene's value groups are added before the
    // scene holds any node, so every node that enters reaches them
    // (doc/erhe/scene.md "Node systems").
    m_draw_mode_system = std::make_unique<Draw_mode_system>();
    m_scene->add_node_system(*m_draw_mode_system.get());
    m_geometry_graph_mesh_system = std::make_unique<Geometry_graph_mesh_system>(m_app_message_bus, m_material_set);
    m_scene->add_node_system(*m_geometry_graph_mesh_system.get());
    m_node_physics_system = std::make_unique<Node_physics_system>(*this);
    m_scene->add_node_system(*m_node_physics_system.get());
    m_scene_play = std::make_unique<Scene_play>(*this);
    m_scene_animation = std::make_unique<Scene_animation>(m_app_message_bus, *m_scene.get());
    m_scene_characters = std::make_unique<Scene_characters>(*this);
    m_scene->add_node_system(*m_scene_characters.get());
    m_rig_system = std::make_unique<Rig_system>(m_app_message_bus);
    m_scene->add_node_system(*m_rig_system.get());
    m_scene_exclusivity = std::make_unique<Scene_exclusivity>(*this, m_app_message_bus);
    m_scene->add_node_system(*m_scene_exclusivity.get());
    m_foliage_system = std::make_unique<Foliage_system>();
    m_scene->add_node_system(*m_foliage_system.get());
    m_schematic_shown_system = std::make_unique<Schematic_shown_system>();
    m_scene->add_node_system(*m_schematic_shown_system.get());
    // Not a node system: a joint prim is no node, so it is reported through
    // the prim registration hook rather than the node hooks (D3).
    m_joint_system = std::make_unique<Joint_system>(*this);
    m_terrain_system = std::make_unique<Terrain_system>(*this);

    // The scene owns its content library: its resources are prims of this
    // scene's tree, under the kind scopes the library keeps below the root
    // node, and report this Scene_root as their Item_host. Resources added
    // before this point (e.g. the default materials created ahead of
    // Scene_root construction) move into the tree here
    // (doc/erhe/usd_compatibility_design.md U4).
    if (m_content_library) {
        m_content_library->set_owner(this, m_scene->get_root_node());
    }
    m_layers.add_layers_to_scene(*m_scene.get());

    // The Scene item is selectable and shown as the top row of the Hierarchy
    // window (issue #240); make it pass the window's show_in_ui filter.
    m_scene->enable_flag_bits(erhe::Item_flags::show_in_ui);
    m_scene->get_root_node()->enable_flag_bits(editor::Editor_item_flags::invisible_parent);
    if (enable_physics) {
        m_physics_world = erhe::physics::IWorld::create_unique();
        // The node flag edits run in Node_physics_system, queued while
        // the simulation steps (M1) and applied in M2.
        m_physics_world->set_on_body_activated(
            [this](erhe::physics::IRigid_body* rigid_body) {
                ERHE_VERIFY(rigid_body != nullptr);
                m_node_physics_system->on_body_activation(*rigid_body, Body_activation::activated);
            }
        );
        m_physics_world->set_on_body_deactivated(
            [this](erhe::physics::IRigid_body* rigid_body) {
                ERHE_VERIFY(rigid_body != nullptr);
                m_node_physics_system->on_body_activation(*rigid_body, Body_activation::deactivated);
            }
        );
        m_physics_world->set_on_trigger_enter(
            [this](const erhe::physics::Trigger_event& event) {
                add_trigger_event(true, event);
                // The game's round reads the enters after the world step (doc/editor/game.md "Rules").
                m_scene_characters->on_trigger_enter(event);
            }
        );
        m_physics_world->set_on_trigger_exit(
            [this](const erhe::physics::Trigger_event& event) {
                add_trigger_event(false, event);
            }
        );
    }

    m_raytrace_scene = erhe::raytrace::IScene::create_unique("rt_root_scene");

    // NOTE: register_to_editor_scenes() must be called by the caller after
    // make_shared<Scene_root>() returns, because shared_from_this() cannot
    // be used during construction.

    if (app_message_bus != nullptr) {
        // Content taken out of the editor without a scene closing - an undo of
        // the import that brought a variant set in - takes the set out of the
        // table, so a dead set is never offered (doc/editor/coding_rules.md "Scene-hosted
        // references in editor parts").
        m_items_removed_subscription = app_message_bus->items_removed.subscribe(
            [this](Items_removed_message& message) {
                m_variant_table.on_items_removed(*message.removed.get());
                on_items_removed(*message.removed.get());
            }
        );
    }
}

void Scene_root::on_items_removed(const Removed_items& removed)
{
    m_scene_animation->on_items_removed(removed);

    // A brush keeps the material a placed instance gets; when that material
    // leaves the editor (undo of the import or of the create that brought it
    // in) the brush lets go, or the dead material lives on in the library
    // and is handed to the next placement. One set lookup per brush of this
    // scene's library - bounded by the library, not by the message.
    if (!m_content_library) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_content_library->mutex};
    for (const std::shared_ptr<Brush>& brush : m_content_library->get_all<Brush>()) {
        const std::shared_ptr<erhe::primitive::Material>& material = brush->get_material();
        if (material && removed.lookup.contains(material.get())) {
            brush->set_material({});
        }
    }
}

Scene_root::~Scene_root() noexcept
{
    ERHE_PROFILE_FUNCTION();
    if (m_is_registered) {
        unregister_from_editor_scenes(*m_app_scenes);
    }

    // Draw lists keep registered meshes alive; drop them (and any queued,
    // never-flushed changes) while m_raytrace_scene is still alive so a Mesh
    // released here can still detach its raytrace instances.
    m_draw_list_scene.reset();
    m_ray_trace_scene.reset();

    // The Scene and its content (nodes, meshes, node_physics) hold non-owning
    // back-pointers into this Scene_root and the resources it owns (the raytrace
    // scene m_raytrace_scene and physics world m_physics_world). The Scene may be
    // co-owned elsewhere (selection, undo stack, clipboard, ...) and outlive this
    // host: closing a still-selected scene destroys the Scene_root while the
    // Selection keeps a shared_ptr to the Scene, whose deferred ~Scene then runs
    // after this host and its resources are gone. Detach all content now, while
    // m_raytrace_scene and m_physics_world are still alive, so the later teardown
    // does not dereference freed state (see node_sanity_check,
    // Mesh::detach_rt_from_scene, Node_physics world removal).
    //
    // The primitives of the scene's meshes are collected first: the meshes
    // the sever releases then only drop references, and the payload whose
    // last reference this host held (Geometry, triangle soup, raytrace,
    // Buffer_mesh) is destroyed by one worker task instead of here
    // (scene/scene_payload_release.hpp).
    // The sever below unregisters every mesh and node: no staleness is kept for a scene going away.
    with_navigation(*this, [](auto& navigation) { navigation.clear(); });
    std::vector<std::shared_ptr<erhe::primitive::Primitive>> released_primitives;
    if (m_scene && (m_payload_release != nullptr)) {
        collect_mesh_primitives(released_primitives);
    }
    // Editor exit destroys a playing scene without a close; the sever below must not write its nodes.
    if (m_scene_characters) {
        m_scene_play->abandon();
    }
    if (m_scene) {
        m_scene->sever_host();
        // The Scene may outlive this host, so the node systems this host owns
        // leave its list before they are destroyed. sever_host() has already
        // unregistered every node, so each system has released its records.
        if (m_draw_mode_system) {
            m_scene->remove_node_system(*m_draw_mode_system.get());
        }
        if (m_rig_system) {
            m_scene->remove_node_system(*m_rig_system.get());
        }
        if (m_scene_exclusivity) {
            m_scene->remove_node_system(*m_scene_exclusivity.get());
        }
        if (m_node_physics_system) {
            m_scene->remove_node_system(*m_node_physics_system.get());
        }
        if (m_scene_characters) {
            m_scene->remove_node_system(*m_scene_characters.get());
        }
        if (m_geometry_graph_mesh_system) {
            m_scene->remove_node_system(*m_geometry_graph_mesh_system.get());
        }
        if (m_foliage_system) {
            m_scene->remove_node_system(*m_foliage_system.get());
        }
        if (m_schematic_shown_system) {
            m_scene->remove_node_system(*m_schematic_shown_system.get());
        }
    }
    m_draw_mode_system.reset();
    m_foliage_system.reset();
    if (m_schematic) {
        m_schematic->detach();
        m_schematic.reset();
    }
    m_schematic_shown_system.reset();
    m_rig_system.reset();
    m_geometry_graph_mesh_system.reset();
    // The characters' controllers live in the physics world.
    m_scene_characters.reset();
    // The physics system tears its bodies down through the joint system, so
    // the joint system outlives it.
    m_node_physics_system.reset();
    m_joint_system.reset();
    m_terrain_system.reset();

    // Library items (and possibly the library itself, via browser windows or
    // clipboard/selection references) can outlive this host; detach them now
    // so no item keeps a dangling Item_host pointer.
    if (m_content_library) {
        m_content_library->set_owner(nullptr, {});
    }

    if (m_payload_release != nullptr) {
        m_payload_release->release(std::move(released_primitives), get_name());
    }
}

void Scene_root::collect_mesh_primitives(std::vector<std::shared_ptr<erhe::primitive::Primitive>>& out_primitives)
{
    ERHE_PROFILE_FUNCTION();

    // Deferred finalize commits swap mesh primitives under item_host_mutex.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    std::size_t count = 0;
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : m_scene->get_mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            count += mesh->get_primitives().size();
        }
    }
    out_primitives.reserve(out_primitives.size() + count);
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : m_scene->get_mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                if (mesh_primitive.primitive) {
                    out_primitives.push_back(mesh_primitive.primitive);
                }
            }
        }
    }
}

namespace {

// Early-exit depth-first check used to gate the Add Bone Tip Nodes context
// menu entry; only runs while the popup is open.
[[nodiscard]] auto subtree_contains_bone(const erhe::scene::Node& node) -> bool
{
    if (erhe::scene::is_bone(&node)) {
        return true;
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : node.get_children()) {
        const erhe::scene::Node* const child_node = dynamic_cast<const erhe::scene::Node*>(child.get());
        if ((child_node != nullptr) && subtree_contains_bone(*child_node)) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto Scene_root::make_browser_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 context,
    App_settings&                app_settings
) -> std::shared_ptr<Item_tree_window>
{
    // Scene-independent, slot-based window identity (issue #265): both the
    // window title ("Scene Hierarchy [N]") and the ini label
    // ("Hierarchy_window N") carry the lowest free slot (1, 2, ...) among the
    // live Hierarchy windows, so the imgui.ini dock layout and the
    // windows.json open state persist across sessions regardless of scene
    // names or the order scenes were opened in.
    int window_slot = 1;
    for (;;) {
        bool slot_in_use = false;
        for (erhe::imgui::Imgui_window* window : imgui_windows.get_windows()) {
            Item_tree_window* tree_window = dynamic_cast<Item_tree_window*>(window);
            if ((tree_window != nullptr) && (tree_window->get_scene_hierarchy_slot() == window_slot)) {
                slot_in_use = true;
                break;
            }
        }
        if (!slot_in_use) {
            break;
        }
        ++window_slot;
    }
    m_node_tree_window = std::make_shared<Item_tree_window>(
        imgui_renderer,
        imgui_windows,
        context,
        fmt::format("Scene Hierarchy [{}]", window_slot),
        fmt::format("Hierarchy_window {}", window_slot)
    );
    m_node_tree_window->set_scene_hierarchy(true);
    m_node_tree_window->set_scene_hierarchy_slot(window_slot);
    m_node_tree_window->set_root(m_scene->get_root_node());
    // Show a selectable Scene item at the top of the Hierarchy window, with the
    // Content Library nested under it (issue #240). The scene root node's child
    // nodes continue to render at top level via set_root above.
    m_node_tree_window->set_header_item(get_scene_item());
    m_node_tree_window->set_item_filter(
        app_settings.node_tree_show_all
            ? erhe::Item_filter{
                .require_all_bits_set           = 0,
                .require_at_least_one_bit_set   = 0,
                .require_all_bits_clear         = 0,//editor::Editor_item_flags::tool | editor::Editor_item_flags::brush,
                .require_at_least_one_bit_clear = 0
            }
            : erhe::Item_filter{
                .require_all_bits_set           = 0,
                .require_at_least_one_bit_set   = erhe::Item_flags::show_in_ui,
                .require_all_bits_clear         = 0, //editor::Editor_item_flags::tool | editor::Editor_item_flags::brush,
                .require_at_least_one_bit_clear = 0
            }
    );
    m_node_tree_window->set_item_callback(
        [this, &context](const std::shared_ptr<erhe::Item_base>& item) -> bool {
            if (!ImGui::IsDragDropActive()) {
                // Texture preview on hover, the same preview the asset browser
                // shows for the source file. The texture is already resident,
                // so nothing is loaded here.
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
                    const std::shared_ptr<erhe::graphics::Texture> hovered_texture =
                        std::dynamic_pointer_cast<erhe::graphics::Texture>(item);
                    if (hovered_texture) {
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(hovered_texture->get_name().c_str());
                        draw_texture_preview(context, hovered_texture, 256.0f);
                        ImGui::EndTooltip();
                    }
                }
                return false;
            }
            const std::shared_ptr<Content_library> library = get_content_library();
            if (!library) {
                return m_node_tree_window->drag_and_drop_target(item);
            }
            // Texture file drop from the asset browser: dropping an image file
            // onto any row of this scene imports it into this scene's content
            // library, the same verb the asset browser's context menu offers.
            // The texture lands as a child of the hovered prim, or in the
            // Textures scope when the row is not a prim (the Scene header).
            {
                const ImGuiPayload* payload_peek = ImGui::GetDragDropPayload();
                if ((payload_peek != nullptr) && payload_peek->IsDataType(Asset_file_texture::static_type_name.data())) {
                    const std::shared_ptr<erhe::Hierarchy> parent = (std::dynamic_pointer_cast<erhe::Typed>(item) != nullptr)
                        ? std::dynamic_pointer_cast<erhe::Hierarchy>(item)
                        : std::shared_ptr<erhe::Hierarchy>{};
                    if (parent && refuses_instance_child(*parent)) {
                        return false;
                    }
                    if (ImGui::BeginDragDropTarget()) {
                        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(Asset_file_texture::static_type_name.data());
                        if (payload != nullptr) {
                            erhe::Item_base* payload_item_base = *(static_cast<erhe::Item_base**>(payload->Data));
                            const std::filesystem::path* source_path = (payload_item_base != nullptr)
                                ? payload_item_base->get_source_path()
                                : nullptr;
                            if (source_path != nullptr) {
                                import_texture_into_scene(
                                    context,
                                    std::dynamic_pointer_cast<Scene_root>(shared_from_this()),
                                    *source_path,
                                    parent
                                );
                            }
                        }
                        ImGui::EndDragDropTarget();
                        return true;
                    }
                    return false;
                }
                // A .ptex imports into this scene with a Material, unassigned (doc/editor/texture_graph.md).
                if ((payload_peek != nullptr) && payload_peek->IsDataType(Asset_file_material_maker::static_type_name.data())) {
                    if (ImGui::BeginDragDropTarget()) {
                        const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(Asset_file_material_maker::static_type_name.data());
                        if (payload != nullptr) {
                            erhe::Item_base* payload_item_base = *(static_cast<erhe::Item_base**>(payload->Data)); // pinned by the source Item_tree
                            const std::filesystem::path* source_path = (payload_item_base != nullptr)
                                ? payload_item_base->get_source_path()
                                : nullptr;
                            if (source_path != nullptr) {
                                context.app_message_bus->material_maker_import.queue_message(
                                    Material_maker_import_message{
                                        .path       = *source_path,
                                        .scene_root = std::dynamic_pointer_cast<Scene_root>(shared_from_this()),
                                        .material   = Material_maker_import_material::create
                                    }
                                );
                            }
                        }
                        ImGui::EndDragDropTarget();
                        return true;
                    }
                    return false;
                }
            }
            return m_node_tree_window->drag_and_drop_target(item);
        }
    );
    m_node_tree_window->set_hover_callback(
        [this, &context]() {
            context.app_message_bus->hover_scene_item_tree.send_message(
                Hover_scene_item_tree_message{
                    .scene_root = dynamic_pointer_cast<Scene_root>(shared_from_this())
                }
            );
        }
    );
    // "Create": every creatable kind, on every prim row and on the Scene
    // header row (which creates under the scene root node). Any prim parents
    // any prim (doc/erhe/usd_compatibility_design.md C5), so each entry inserts the
    // new item, undoably, as the last child of the clicked prim - a Camera
    // under a Material as readily as a Material under an Xform. The empty
    // area offers it too, creating under the scene root node.
    const Item_tree::Context_menu_callback create_menu =
        [this, &context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&     deferred_operations,
            bool&                                   close
        ) {
            std::shared_ptr<erhe::Hierarchy> parent{};
            if (item.get() == get_scene_item().get()) {
                parent = get_scene().get_root_node();
            } else if (std::dynamic_pointer_cast<erhe::Typed>(item)) {
                parent = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
            }
            if (!parent) {
                return;
            }
            // Structure protection (doc/erhe/usd_compatibility_design.md X2):
            // nothing is created under a reference instance carrier or
            // inside one; the whole menu is greyed with the reason.
            const std::optional<std::string> child_refusal = instance_child_refusal(*parent);
            if (child_refusal.has_value()) {
                ImGui::BeginDisabled();
            }
            if (ImGui::BeginMenu("Create")) {
                // A menu opened in a viewport places the new item at the point it was opened at.
                const std::optional<Hover_placement> placement = m_node_tree_window->get_context_menu_placement();
                using Create_function = std::shared_ptr<erhe::Hierarchy> (*)(Scene_commands& scene_commands, erhe::Hierarchy& parent);
                const auto entry = [&context, &parent, &deferred_operations, &close, &placement](const char* const label, const Create_function create) {
                    if (ImGui::MenuItem(label)) {
                        deferred_operations.push_back(
                            [&context, parent, create, placement]() {
                                const std::shared_ptr<erhe::Hierarchy> created = create(*context.scene_commands, *parent);
                                if (created && placement.has_value()) {
                                    place_new_item_at(*created, *parent, placement.value(), context.editor_settings->item_placement.mode);
                                }
                            }
                        );
                        close = true;
                    }
                };
                entry("Xform", [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { return sc.create_new_xform(&p); });
                // A Scope: children and nothing else (C5).
                entry("Scope", [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { return sc.create_new_scope(&p); });
                // Skeleton editing R5 (doc/plans/rigging/skeleton_editing.md):
                // a bone under any node, the scene root included; refused
                // under a bone a skin lists (R9), so the entry is greyed there.
                // A bone's head is where its parent puts it, also from a viewport menu.
                const std::shared_ptr<erhe::scene::Node> parent_node = std::dynamic_pointer_cast<erhe::scene::Node>(parent);
                if (parent_node) {
                    const std::optional<std::string> bone_refusal = erhe::scene::is_bone(parent_node.get())
                        ? get_bound_bone_refusal(*parent_node)
                        : std::optional<std::string>{};
                    if (ImGui::MenuItem("Bone", nullptr, false, !bone_refusal.has_value())) {
                        deferred_operations.push_back(
                            [&context, parent_node]() {
                                static_cast<void>(create_bone(context, parent_node, ""));
                            }
                        );
                        close = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip(
                            "%s",
                            bone_refusal.has_value()
                                ? bone_refusal.value().c_str()
                                : "A new bone: head on this bone's tail (at this node's origin under a non-bone),\n"
                                  "one unit long along this bone's axis (+Y under a non-bone); selected; one undo step"
                        );
                    }
                }
                for (const Child_prim_type_info& type_info : get_child_prim_types()) {
                    entry(std::string{type_info.display_name}.c_str(), type_info.make);
                }
                entry("Rendertarget", [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { return sc.create_new_rendertarget(&p); });
                ImGui::Separator();
                // Resources have no transform: nothing to place.
                entry("Material",               [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_material        (&p)); return {}; });
                entry("Physics Material",       [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_physics_material(&p)); return {}; });
                entry("Collision Filter",       [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_collision_filter(&p)); return {}; });
                entry("Physics Joint Settings", [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_joint_settings  (&p)); return {}; });
                entry("Style",                  [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_style           (&p)); return {}; });
                entry("Animation",              [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_animation       (&p)); return {}; });
                entry("Sequence",               [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_sequence        (&p)); return {}; });
                entry("Graph Texture",          [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_graph_texture   (&p)); return {}; });
                entry("Graph Mesh",             [](Scene_commands& sc, erhe::Hierarchy& p) -> std::shared_ptr<erhe::Hierarchy> { static_cast<void>(sc.create_new_graph_mesh      (&p)); return {}; });
                ImGui::Separator();
                // U47: kit pieces and layouts, the same submenu as the main menu's Commands > Create.
                if (level_kit_create_menu(context, shared_from_this(), parent, placement.has_value() ? std::optional<glm::vec3>{placement->position} : std::nullopt)) {
                    close = true;
                }
                ImGui::EndMenu();
            }
            if (child_refusal.has_value()) {
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", child_refusal.value().c_str());
                }
            }
        };
    m_node_tree_window->add_item_context_menu_callback(create_menu);
    m_node_tree_window->add_root_context_menu_callback(create_menu);
    m_node_tree_window->add_item_context_menu_callback(
        [this, &context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&     deferred_operations,
            bool&                                   close
        ) {
            const auto& node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (!node) {
                return;
            }
            // A read-only part (a locked kit layout's child, a terrain part) offers none of the node edits below.
            if (const std::optional<std::string> refusal = read_only_part_refusal(*node); refusal.has_value()) {
                ImGui::MenuItem(terrain_part_refusal(*node).has_value() ? "Part of a terrain" : "Locked by its kit layout", nullptr, false, false);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", refusal.value().c_str());
                }
                return;
            }
            // Wrap with Path (U45): the selected nodes when the clicked one is selected, else the clicked one, and the
            // refusal, read when the menu opens; wrap_with_path() checks them again when it runs.
            if (context.level_kits != nullptr) {
                if (ImGui::IsWindowAppearing()) {
                    m_wrap_menu_scratch.clear();
                    if (node->is_selected() && (context.selection != nullptr)) {
                        for (const std::shared_ptr<erhe::Item_base>& selected_item : context.selection->get_selected_items()) {
                            std::shared_ptr<erhe::scene::Node> selected_node = std::dynamic_pointer_cast<erhe::scene::Node>(selected_item);
                            if (selected_node && (selected_node->get_item_host() == this)) {
                                m_wrap_menu_scratch.push_back(std::move(selected_node));
                            }
                        }
                    } else {
                        m_wrap_menu_scratch.push_back(node);
                    }
                    m_wrap_menu_nodes.assign(m_wrap_menu_scratch.begin(), m_wrap_menu_scratch.end());
                    const std::optional<std::string> refusal = context.level_kits->find_wrap_with_path_refusal(*this, m_wrap_menu_scratch);
                    m_wrap_menu_refusal = refusal.value_or(std::string{});
                    m_wrap_menu_scratch.clear();
                }
                const bool refused = !m_wrap_menu_refusal.empty();
                if (ImGui::MenuItem("Wrap with Path", nullptr, false, !refused)) {
                    deferred_operations.push_back(
                        [&context, weak_scene_root = weak_from_this(), weak_nodes = m_wrap_menu_nodes]() {
                            const std::shared_ptr<Scene_root> scene_root = weak_scene_root.lock();
                            if (!scene_root || !context.app_scenes->is_host_registered(scene_root.get())) {
                                return;
                            }
                            std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
                            for (const std::weak_ptr<erhe::scene::Node>& weak_node : weak_nodes) {
                                std::shared_ptr<erhe::scene::Node> wrap_node = weak_node.lock();
                                if (!wrap_node) {
                                    log_scene->warn("Wrap with Path refused: a node of the menu is gone");
                                    return;
                                }
                                nodes.push_back(std::move(wrap_node));
                            }
                            const Kit_layout_result result = context.level_kits->wrap_with_path(*scene_root, nodes);
                            if (!result.error.empty()) {
                                log_scene->warn("Wrap with Path refused: {}", result.error);
                            }
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip(
                        "%s",
                        refused
                            ? m_wrap_menu_refusal.c_str()
                            : "A path layout in the place of the first piece, the pieces its items repeated along a\n"
                              "straight curve from the piece's origin; edit the curve's points to shape the path; one undo step"
                    );
                }
                // C9.2: Detach removes every connection of the menu's kit pieces and floor layouts (one undo step).
                if (ImGui::MenuItem("Detach Connections")) {
                    deferred_operations.push_back(
                        [&context, weak_scene_root = weak_from_this(), weak_nodes = m_wrap_menu_nodes]() {
                            const std::shared_ptr<Scene_root> scene_root = weak_scene_root.lock();
                            if (!scene_root || !context.app_scenes->is_host_registered(scene_root.get())) {
                                return;
                            }
                            std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
                            for (const std::weak_ptr<erhe::scene::Node>& weak_node : weak_nodes) {
                                std::shared_ptr<erhe::scene::Node> detach_node = weak_node.lock();
                                if (detach_node && (carries_kit_piece(*detach_node) || is_floor_layout(*detach_node))) {
                                    nodes.push_back(std::move(detach_node));
                                }
                            }
                            if (nodes.empty()) {
                                return;
                            }
                            const Kit_detach_result result = context.level_kits->detach_pieces(*scene_root, nodes);
                            if (!result.error.empty()) {
                                log_scene->warn("Detach Connections refused: {}", result.error);
                            }
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", "Removes every connection of the kit pieces (the selection when this node is selected); they stay where they are.");
                }
            }
            // Rigging: offered only when the clicked subtree contains a bone
            // (early-exit walk; runs only while the popup is open).
            if (subtree_contains_bone(*node)) {
                if (ImGui::MenuItem("Add Bone Tip Nodes")) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            context.scene_commands->add_bone_tip_nodes(node);
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Add an empty child node at the tip of every leaf bone in the\n"
                        "selected subtrees (this subtree when nothing relevant is selected)"
                    );
                }
                if (ImGui::MenuItem("Reset Bones to Bind Pose")) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            context.scene_commands->reset_bones_to_bind_pose(node);
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Put every bone in the selected subtrees (this subtree when nothing\n"
                        "relevant is selected) on the pose its skin was bound in; stops an\n"
                        "animation playing on them"
                    );
                }
            }
            // Bind (rigid), skeleton_editing.md R18: on a mesh row, binds the
            // mesh to the selected bones. Greyed with the reason (already
            // skinned, no bone selected, a selected bone already bound).
            const std::shared_ptr<erhe::scene::Mesh> bind_mesh = get_skinnable_mesh(node);
            if (bind_mesh && !erhe::scene::is_bone(node.get())) {
                const auto selected_bones = [&context]() -> std::vector<std::shared_ptr<erhe::scene::Node>> {
                    std::vector<std::shared_ptr<erhe::scene::Node>> bones;
                    if (context.selection == nullptr) {
                        return bones;
                    }
                    for (const std::shared_ptr<erhe::Item_base>& selected_item : context.selection->get_selected_items()) {
                        std::shared_ptr<erhe::scene::Node> bone = std::dynamic_pointer_cast<erhe::scene::Node>(selected_item);
                        if (bone && erhe::scene::is_bone(bone.get())) {
                            bones.push_back(std::move(bone));
                        }
                    }
                    return bones;
                };
                const std::optional<std::string> bind_refusal = get_bind_refusal(bind_mesh, selected_bones());
                if (ImGui::MenuItem("Bind to Selected Bones (Rigid)", nullptr, false, !bind_refusal.has_value())) {
                    deferred_operations.push_back(
                        [&context, bind_mesh, selected_bones]() {
                            static_cast<void>(bind_mesh_to_bones_rigid(context, bind_mesh, selected_bones()));
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip(
                        "%s",
                        bind_refusal.has_value()
                            ? bind_refusal.value().c_str()
                            : "Skin this mesh to the selected bones: each vertex follows the bone whose rest\n"
                              "head-tail segment is nearest; the bones' rest pose is the bind pose; one undo step"
                    );
                }
            }
            // Skeleton editing, slice A (doc/plans/rigging/skeleton_editing.md
            // R10, R13): offered on a bone. Targets: the selected bones when
            // the clicked bone is selected, otherwise the clicked bone
            // (get_bone_command_targets, resolved when the entry runs).
            if (erhe::scene::is_bone(node.get())) {
                ImGui::Separator();
                class Bone_select_entry
                {
                public:
                    Bone_select_mode mode;
                    const char*      tooltip;
                };
                static constexpr Bone_select_entry bone_select_entries[] = {
                    {Bone_select_mode::parent,             "Select the parent bone of the target bones"},
                    {Bone_select_mode::children,           "Select the immediate child bones of the target bones"},
                    {Bone_select_mode::children_recursive, "Select every bone below the target bones"},
                    {Bone_select_mode::chain,              "Select the chain of linked bones the target bones are on,\nup to a branching parent or the root and down to a branching bone or a leaf"},
                    {Bone_select_mode::mirror,             "Select the bones of the same skeleton with the side-flipped names\n(arm.L <-> arm.R, hand_l <-> hand_r, HandLeft <-> HandRight)"}
                };
                for (const Bone_select_entry& entry : bone_select_entries) {
                    if (ImGui::MenuItem(get_bone_select_mode_label(entry.mode))) {
                        const Bone_select_mode mode = entry.mode;
                        deferred_operations.push_back(
                            [&context, node, mode]() {
                                static_cast<void>(select_bones(context, get_bone_command_targets(context, node), mode));
                            }
                        );
                        close = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", entry.tooltip);
                    }
                }
                if (ImGui::MenuItem("Flip Names")) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            static_cast<void>(flip_bone_names(context, get_bone_command_targets(context, node)));
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip(
                        "Rename the target bones to their side-flipped names\n"
                        "(arm.L -> arm.R, leg_joint_R_1 -> leg_joint_L_1); one undo step"
                    );
                }

                // Slice B (R14, R15): posing verbs. Clear and Copy Pose act on
                // the targets as above; Paste writes onto the clicked bone's
                // skeleton.
                ImGui::Separator();
                static constexpr Pose_channels clear_entries[] = {
                    Pose_channels{.location = true,  .rotation = false, .scale = false},
                    Pose_channels{.location = false, .rotation = true,  .scale = false},
                    Pose_channels{.location = false, .rotation = false, .scale = true },
                    Pose_channels{.location = true,  .rotation = true,  .scale = true }
                };
                for (const Pose_channels& channels : clear_entries) {
                    if (ImGui::MenuItem(get_clear_pose_label(channels))) {
                        deferred_operations.push_back(
                            [&context, node, channels]() {
                                static_cast<void>(clear_bone_pose(context, get_bone_command_targets(context, node), channels));
                            }
                        );
                        close = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip(
                            "Set these channels of the target bones back to their rest transform\n"
                            "(Rig Rest Translation / Rotation / Scale); locked channels and\n"
                            "lock_edit bones are kept; one undo step"
                        );
                    }
                }
                if (ImGui::MenuItem("Copy Pose")) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            const std::vector<std::shared_ptr<erhe::scene::Node>> targets = get_bone_command_targets(context, node);
                            context.scene_commands->set_pose_buffer(copy_bone_pose(targets));
                            log_operations->info("Copy Pose: {} bone(s) copied to the pose buffer", targets.size());
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Record the target bones' names and local transforms in the pose buffer");
                }
                const bool has_pose = !context.scene_commands->get_pose_buffer().bones.empty();
                if (!has_pose) {
                    ImGui::BeginDisabled();
                }
                class Paste_entry
                {
                public:
                    const char*     label;
                    Paste_pose_mode mode;
                    const char*     tooltip;
                };
                static constexpr Paste_entry paste_entries[] = {
                    {"Paste Pose",         Paste_pose_mode::normal,  "Write the pose buffer onto the bones of the same names in this bone's skeleton;\nlocked channels and lock_edit bones are kept; one undo step"},
                    {"Paste Pose Flipped", Paste_pose_mode::flipped, "Write the pose buffer mirrored onto the side-flipped bones (arm_L -> arm_R)\nof this bone's skeleton, across the skeleton root's X = 0 plane; one undo step"}
                };
                for (const Paste_entry& entry : paste_entries) {
                    if (ImGui::MenuItem(entry.label)) {
                        const Paste_pose_mode mode = entry.mode;
                        deferred_operations.push_back(
                            [&context, node, mode]() {
                                static_cast<void>(paste_bone_pose(context, node, context.scene_commands->get_pose_buffer(), mode));
                            }
                        );
                        close = true;
                    }
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", has_pose ? entry.tooltip : "The pose buffer is empty: Copy Pose first");
                    }
                }
                if (!has_pose) {
                    ImGui::EndDisabled();
                }

                // Slice C (R6-R9): structure verbs on the targets as above;
                // greyed with the reason when a target is a bone a skin lists.
                ImGui::Separator();
                const std::optional<std::string> structure_refusal = get_bound_bones_refusal(get_bone_command_targets(context, node));
                const bool structure_enabled = !structure_refusal.has_value();
                const auto structure_tooltip = [&structure_refusal](const char* const tooltip) {
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                        ImGui::SetTooltip("%s", structure_refusal.has_value() ? structure_refusal.value().c_str() : tooltip);
                    }
                };
                if (ImGui::MenuItem("Extrude", nullptr, false, structure_enabled)) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            static_cast<void>(extrude_bones(context, get_bone_command_targets(context, node)));
                        }
                    );
                    close = true;
                }
                structure_tooltip("A new connected child bone from the tail of each target bone, same direction\nand length; the new bones become the selection; one undo step");
                if (ImGui::BeginMenu("Subdivide", structure_enabled)) {
                    for (const std::size_t count : {std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
                        const std::string label = fmt::format("{} Bones", count);
                        if (ImGui::MenuItem(label.c_str())) {
                            deferred_operations.push_back(
                                [&context, node, count]() {
                                    static_cast<void>(subdivide_bones(context, get_bone_command_targets(context, node), count));
                                }
                            );
                            close = true;
                        }
                    }
                    ImGui::EndMenu();
                }
                structure_tooltip("Split each target bone into connected bones along its head-to-tail segment;\nits children move to the last piece; one undo step");
                class Delete_entry
                {
                public:
                    Bone_delete_mode mode;
                    const char*      tooltip;
                };
                static constexpr Delete_entry delete_entries[] = {
                    {Bone_delete_mode::delete_bones, "Remove the target bones; their children move to the removed bone's parent,\nkeeping their world transforms; one undo step"},
                    {Bone_delete_mode::dissolve,     "Remove the target bones as Delete Bone does; a parent bone whose only connected\nchild was removed extends its tail to the removed bone's tail; one undo step"}
                };
                for (const Delete_entry& entry : delete_entries) {
                    if (ImGui::MenuItem(get_bone_delete_mode_label(entry.mode), nullptr, false, structure_enabled)) {
                        const Bone_delete_mode mode = entry.mode;
                        deferred_operations.push_back(
                            [&context, node, mode]() {
                                static_cast<void>(delete_bones(context, get_bone_command_targets(context, node), mode));
                            }
                        );
                        close = true;
                    }
                    structure_tooltip(entry.tooltip);
                }

                // R13 Symmetrize and R16 roll verbs on the targets as above;
                // greyed with the reason as the structure verbs are.
                if (ImGui::MenuItem("Symmetrize", nullptr, false, structure_enabled)) {
                    deferred_operations.push_back(
                        [&context, node]() {
                            static_cast<void>(symmetrize_bones(context, get_bone_command_targets(context, node)));
                        }
                    );
                    close = true;
                }
                structure_tooltip("Create the mirror bone (arm.L -> arm.R) of each target bone that has a side\nand no counterpart, across the X = 0 plane of the skeleton root's parent;\nthe new bones become the selection; one undo step");
                if (ImGui::BeginMenu("Recalculate Roll", structure_enabled)) {
                    // The view direction: toward the viewer of the last
                    // viewport, when it shows this bone's scene.
                    std::optional<glm::vec3> view_direction;
                    if (context.scene_views != nullptr) {
                        const std::shared_ptr<Viewport_scene_view> scene_view = context.scene_views->last_scene_view();
                        const std::shared_ptr<erhe::scene::Camera> camera     = scene_view ? scene_view->get_camera() : std::shared_ptr<erhe::scene::Camera>{};
                        if (camera && (static_cast<erhe::Item_host*>(scene_view->get_scene_root().get()) == node->get_item_host())) {
                            view_direction = glm::normalize(glm::vec3{camera->world_from_node()[2]});
                        }
                    }
                    class Roll_reference_entry
                    {
                    public:
                        const char*              label;
                        std::optional<glm::vec3> direction;
                    };
                    const Roll_reference_entry roll_references[] = {
                        {"World X", glm::vec3{1.0f, 0.0f, 0.0f}},
                        {"World Y", glm::vec3{0.0f, 1.0f, 0.0f}},
                        {"World Z", glm::vec3{0.0f, 0.0f, 1.0f}},
                        {"View",    view_direction}
                    };
                    for (const Roll_axis axis : {Roll_axis::x, Roll_axis::z}) {
                        for (const Roll_reference_entry& reference : roll_references) {
                            const std::string label = fmt::format("{} to {}", get_roll_axis_label(axis), reference.label);
                            if (ImGui::MenuItem(label.c_str(), nullptr, false, reference.direction.has_value())) {
                                const glm::vec3 direction = reference.direction.value();
                                deferred_operations.push_back(
                                    [&context, node, axis, direction]() {
                                        static_cast<void>(recalculate_bone_roll(context, get_bone_command_targets(context, node), axis, direction));
                                    }
                                );
                                close = true;
                            }
                            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                                ImGui::SetTooltip(
                                    "%s",
                                    reference.direction.has_value()
                                        ? "Turn each target bone about its head-to-tail axis so this local axis points\nas close as possible to the direction; the tail and the children stay; one undo step"
                                        : "No viewport shows this scene yet"
                                );
                            }
                        }
                        if (axis == Roll_axis::x) {
                            ImGui::Separator();
                        }
                    }
                    ImGui::EndMenu();
                }
                structure_tooltip("Turn the target bones about their head-to-tail axis so their local X or Z axis\npoints to a world axis or toward the viewer; one undo step");
                // Align to Active: the targets other than the active bone.
                const std::shared_ptr<erhe::scene::Node> active_bone = (context.selection != nullptr)
                    ? std::dynamic_pointer_cast<erhe::scene::Node>(context.selection->get_active_item())
                    : std::shared_ptr<erhe::scene::Node>{};
                const bool has_active_bone = active_bone && erhe::scene::is_bone(active_bone.get());
                bool has_align_target = false;
                if (has_active_bone) {
                    for (const std::shared_ptr<erhe::scene::Node>& target : get_bone_command_targets(context, node)) {
                        has_align_target = has_align_target || (target != active_bone);
                    }
                }
                if (ImGui::MenuItem("Align to Active", nullptr, false, structure_enabled && has_align_target)) {
                    deferred_operations.push_back(
                        [&context, node, active_bone]() {
                            static_cast<void>(align_bones_to_active(context, get_bone_command_targets(context, node), active_bone));
                        }
                    );
                    close = true;
                }
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip(
                        "%s",
                        structure_refusal.has_value()
                            ? structure_refusal.value().c_str()
                            : has_align_target
                                ? "Give each target bone the active bone's head-to-tail direction and roll;\nthe heads stay, the children keep their world transforms; one undo step"
                                : "Needs an active bone and another target bone"
                    );
                }
            }
            // Lightmapped (undoable): the lightmapped property is inherited
            // down the node tree (D23), so the recursive command writes the
            // local value on the clicked node - or on every selected node
            // when the clicked node is selected (the Cut / Delete convention
            // above) - and clears the local values of every node and mesh
            // below it, so the subtree follows the root afterward. The
            // items are collected in the deferred operation (selection can
            // change between the click and the deferred run); items whose
            // local state already matches are skipped, so undo is an exact
            // inverse.
            {
                const auto queue_lightmap_flag = [&context, node, &deferred_operations](const bool enable) {
                    deferred_operations.push_back(
                        [&context, node, enable]() {
                            std::vector<std::shared_ptr<erhe::scene::Node>> roots;
                            if (node->is_selected()) {
                                for (const std::shared_ptr<erhe::Item_base>& selected_item : context.selection->get_selected_items()) {
                                    const std::shared_ptr<erhe::scene::Node> selected_node = std::dynamic_pointer_cast<erhe::scene::Node>(selected_item);
                                    if (selected_node) {
                                        roots.push_back(selected_node);
                                    }
                                }
                            }
                            if (roots.empty()) {
                                roots.push_back(node);
                            }
                            const erhe::property::Dependency_property& property = erhe::scene::Mesh::lightmapped_property.get();
                            // Guard against double-collect when the selection
                            // holds both an ancestor and its descendant.
                            std::unordered_set<const erhe::Item_base*> seen;
                            Compound_operation::Parameters             parameters;
                            const auto queue_state = [&](const std::shared_ptr<erhe::Item_base>& item, const std::optional<erhe::property::Local_state>& after) {
                                if (!seen.insert(item.get()).second) {
                                    return;
                                }
                                const std::optional<erhe::property::Local_state> before = item->read_local_state(property);
                                if (before == after) {
                                    return;
                                }
                                parameters.operations.push_back(std::make_shared<Property_set_operation>(item, property, before, after));
                            };
                            const std::function<void(erhe::scene::Node&)> clear_below = [&](erhe::scene::Node& visited_node) {
                                for (const std::shared_ptr<erhe::Hierarchy>& child : visited_node.get_children()) {
                                    const std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
                                    if (child_node) {
                                        queue_state(child_node, std::nullopt);
                                        clear_below(*child_node);
                                    }
                                }
                            };
                            for (const std::shared_ptr<erhe::scene::Node>& root : roots) {
                                queue_state(root, erhe::property::Local_state{erhe::property::Property_value{enable}});
                                clear_below(*root);
                            }
                            if (parameters.operations.empty()) {
                                return;
                            }
                            context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(parameters)));
                        }
                    );
                };
                if (ImGui::MenuItem("Enable Lightmap (Recursive)")) {
                    queue_lightmap_flag(true);
                    close = true;
                }
                if (ImGui::MenuItem("Disable Lightmap (Recursive)")) {
                    queue_lightmap_flag(false);
                    close = true;
                }
            }

            // No-transform-update flag (undoable): set / clear
            // Item_flags::no_transform_update on every node in the clicked
            // node's subtree - or under every selected node when the clicked
            // node is selected (the Cut / Delete convention above). Same
            // deferred-collect + pre-filter scheme as the lightmap flag
            // above, but targeting the nodes themselves; the flag change
            // re-buckets each node in the Scene's transform-update split.
            {
                const auto queue_no_transform_update_flag = [&context, node, &deferred_operations](const bool enable) {
                    deferred_operations.push_back(
                        [&context, node, enable]() {
                            std::vector<std::shared_ptr<erhe::scene::Node>> roots;
                            if (node->is_selected()) {
                                for (const std::shared_ptr<erhe::Item_base>& selected_item : context.selection->get_selected_items()) {
                                    const std::shared_ptr<erhe::scene::Node> selected_node = std::dynamic_pointer_cast<erhe::scene::Node>(selected_item);
                                    if (selected_node) {
                                        roots.push_back(selected_node);
                                    }
                                }
                            }
                            if (roots.empty()) {
                                roots.push_back(node);
                            }
                            // Guard against double-collect when the selection
                            // holds both an ancestor and its descendant.
                            std::unordered_set<const erhe::Item_base*>    seen;
                            std::vector<std::shared_ptr<erhe::Item_base>> nodes;
                            const std::function<void(const std::shared_ptr<erhe::scene::Node>&)> visit = [&](const std::shared_ptr<erhe::scene::Node>& visited_node) {
                                if (seen.insert(visited_node.get()).second && (visited_node->is_no_transform_update() != enable)) {
                                    nodes.push_back(visited_node);
                                }
                                for (const std::shared_ptr<erhe::Hierarchy>& child : visited_node->get_children()) {
                                    const std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
                                    if (child_node) {
                                        visit(child_node);
                                    }
                                }
                            };
                            for (const std::shared_ptr<erhe::scene::Node>& root : roots) {
                                visit(root);
                            }
                            if (nodes.empty()) {
                                return;
                            }
                            auto op = std::make_shared<Item_set_flag_bits_operation>(
                                std::move(nodes),
                                erhe::Item_flags::no_transform_update,
                                enable,
                                enable ? "Set No Transform Update" : "Clear No Transform Update"
                            );
                            context.operation_stack->queue(op);
                        }
                    );
                };
                if (ImGui::MenuItem("Set No Transform Update (Recursive)")) {
                    queue_no_transform_update_flag(true);
                    close = true;
                }
                if (ImGui::MenuItem("Clear No Transform Update (Recursive)")) {
                    queue_no_transform_update_flag(false);
                    close = true;
                }
            }
        }
    );
    // Content-library context menu (migrated from the removed Content Library
    // window, #241 follow-up): the resource verbs on a resource prim this
    // scene's library lists, wherever the prim sits in the tree
    // (doc/erhe/usd_compatibility_design.md U4). Creation is the "Create" menu above.
    m_node_tree_window->add_item_context_menu_callback(
        [this, &context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&     deferred_operations,
            bool&                                   close
        ) {
            const std::shared_ptr<Content_library> library = get_content_library();
            if (!library) {
                return;
            }
            App_context* const context_ptr = &context;

            if (!library->has_item(*item)) {
                return; // not a resource this library lists
            }
            // R7 asset workflow verbs on materials: "Make External" moves a
            // definition into a fresh asset container file (the listing flips
            // to a reference; the next scene save writes an R6 proxy); "Make
            // Internal" copies a referenced material's data into a scene-owned
            // definition and de-links. Neither is undoable (they alter
            // container files / manager state).
            {
                const std::shared_ptr<erhe::primitive::Material> leaf_material =
                    std::dynamic_pointer_cast<erhe::primitive::Material>(item);
                if (leaf_material && (context.asset_manager != nullptr)) {
                    const bool is_external = library->has_item(*leaf_material) && !is_asset_definition(*leaf_material);
                    if (!is_external && is_asset_definition(*leaf_material)) {
                        if (ImGui::MenuItem("Make External")) {
                            deferred_operations.push_back(
                                [this, context_ptr, leaf_material]() {
                                    // Default location; a name collision on disk
                                    // gets a numeric suffix instead of
                                    // overwriting.
                                    const std::filesystem::path directory = std::filesystem::path{c_asset_directory} / "materials";
                                    std::filesystem::path path = directory / (leaf_material->get_name() + ".glb");
                                    std::error_code error_code;
                                    for (int suffix = 2; std::filesystem::exists(path, error_code) && (suffix < 100); ++suffix) {
                                        path = directory / fmt::format("{} ({}).glb", leaf_material->get_name(), suffix);
                                    }
                                    std::string error;
                                    if (!make_material_external(*context_ptr, *this, leaf_material, path, error)) {
                                        log_scene->warn("Make External failed: {}", error);
                                    } else {
                                        m_saved_point.note_change_beyond_history();
                                    }
                                }
                            );
                            close = true;
                        }
                    }
                    if (is_external) {
                        if (ImGui::MenuItem("Make Internal")) {
                            deferred_operations.push_back(
                                [this, context_ptr, leaf_material]() {
                                    std::string error;
                                    if (!make_material_internal(*context_ptr, *this, leaf_material, error)) {
                                        log_scene->warn("Make Internal failed: {}", error);
                                    } else {
                                        m_saved_point.note_change_beyond_history();
                                    }
                                }
                            );
                            close = true;
                        }
                    }
                }
            }
            // "Place in Scene": instance a brush at the world origin with the
            // library's default material. The placement shares the brush's
            // primitive (one GPU allocation for every instance of the brush)
            // and inserts undoably.
            {
                const std::shared_ptr<Brush> leaf_brush = std::dynamic_pointer_cast<Brush>(item);
                if (leaf_brush && ImGui::MenuItem("Place in Scene")) {
                    deferred_operations.push_back(
                        [this, context_ptr, leaf_brush]() {
                            std::shared_ptr<erhe::primitive::Material> material;
                            const std::shared_ptr<Content_library>& library_shared = get_content_library();
                            if (library_shared) {
                                material = library_shared->get_default_material();
                            }
                            if (!material) {
                                log_scene->warn("Place in Scene: scene has no material");
                                return;
                            }
                            place_brush_in_scene(
                                *context_ptr, *leaf_brush, *this,
                                glm::mat4{1.0f}, material, 1.0,
                                erhe::physics::Motion_mode::e_static
                            );
                        }
                    );
                    close = true;
                }
            }
            // "Copy to Scene": copy a library resource into another open
            // scene's library. Copies never alias - each library owns its
            // resources; shown only for copyable kinds
            // (copy_library_item_to_library rejects textures and graph assets,
            // which are shared GPU / graph resources).
            const uint64_t copyable_types =
                editor::Editor_item_types::brush |
                erhe::Item_type::material |
                erhe::Item_type::physics_material |
                erhe::Item_type::collision_filter |
                erhe::Item_type::physics_joint_settings;
            if (((item->get_type() & copyable_types) != 0) && (context.app_scenes != nullptr)) {
                const std::vector<std::shared_ptr<Scene_root>>& scene_roots = context.app_scenes->get_scene_roots();
                bool has_other_scene = false;
                for (const std::shared_ptr<Scene_root>& other : scene_roots) {
                    if (other && (other.get() != this)) {
                        has_other_scene = true;
                        break;
                    }
                }
                if (has_other_scene && ImGui::BeginMenu("Copy to Scene")) {
                    for (const std::shared_ptr<Scene_root>& other : scene_roots) {
                        if (!other || (other.get() == this)) {
                            continue;
                        }
                        if (ImGui::MenuItem(other->get_name().c_str())) {
                            const std::shared_ptr<erhe::Item_base> library_item = item;
                            deferred_operations.push_back(
                                [library_item, other]() {
                                    const std::shared_ptr<Content_library> target_library = other->get_content_library();
                                    if (!target_library) {
                                        return;
                                    }
                                    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{target_library->mutex};
                                    const std::shared_ptr<erhe::Item_base> copy = copy_library_item_to_library(library_item, *target_library.get());
                                    if (!copy) {
                                        log_scene->warn("Copy to Scene: {} '{}' is not copyable", library_item->get_type_name(), library_item->get_name());
                                    } else {
                                        other->get_saved_point().note_change_beyond_history();
                                    }
                                }
                            );
                            close = true;
                        }
                    }
                    ImGui::EndMenu();
                }
            }
        }
    );
    // Scene row context menu (#240): "Close" tears down this scene. The actual
    // close is queued to the message bus because it destroys ImGui windows
    // (viewports, this browser), which must not happen inside ImGui iteration.
    m_node_tree_window->add_item_context_menu_callback(
        [this, &context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&,
            bool&                                   close
        ) {
            if (item.get() != get_scene_item().get()) {
                return;
            }
            if (ImGui::MenuItem("Close")) {
                context.operations->close_scene(shared_from_this());
                close = true;
            }
        },
        Item_tree::Context_menu_effect::reads
    );
    // Prefab instance root context menu: "Load '<source>'" opens the
    // instance's source glTF file as its own scene -- the same entry (and
    // the same File > Load Scene message path) the Asset browser offers on
    // the file itself.
    m_node_tree_window->add_item_context_menu_callback(
        [&context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&,
            bool&                                   close
        ) {
            // One arc is what one menu entry can open, so the carrier's
            // first arc is the one offered.
            const erhe::Composition_arc* const arc = get_first_instance_arc(*item.get());
            if ((arc == nullptr) || arc->source_path.empty()) {
                return;
            }
            const std::filesystem::path& source_path = arc->source_path;
            const std::string label = fmt::format("Load '{}'", erhe::file::to_string(source_path));
            if (ImGui::MenuItem(label.c_str())) {
                context.app_message_bus->load_scene_file.queue_message(
                    Load_scene_file_message{ .path = source_path }
                );
                close = true;
            }
        },
        Item_tree::Context_menu_effect::reads
    );
    // Issue #252: "Open Editor" (graph assets -> their graph editor; a scene ->
    // a new viewport) and "Open Properties" (any item -> a new pinned
    // Properties window), each targeting the item explicitly, decoupled from
    // the global selection. Window creation is deferred (Editor_windows queues
    // it) so it is safe from inside the popup.
    m_node_tree_window->add_item_context_menu_callback(
        [&context](
            const std::shared_ptr<erhe::Item_base>& item,
            std::vector<std::function<void()>>&     deferred_operations,
            bool&                                   close
        ) {
            if (context.editor_windows == nullptr) {
                return;
            }
            if (Editor_windows::item_has_editor(item)) {
                if (ImGui::MenuItem("Open Editor")) {
                    deferred_operations.push_back(
                        [&context, item]() { context.editor_windows->open_editor_for_item(item); }
                    );
                    close = true;
                }
            }
            const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (node && (context.schematic_window != nullptr)) {
                // A node the schematic does not show gets Schematic.shown, an edit that a part of a layout or a play refuses.
                std::string refusal;
                if (!node->get_value(Schematic::shown_property)) {
                    refusal = read_only_part_refusal(*node).value_or(context.operation_stack->get_execute_now_refusal());
                }
                if (ImGui::MenuItem("Show in Schematic", nullptr, false, refusal.empty())) {
                    deferred_operations.push_back([&context, node]() { context.schematic_window->show_node(node); });
                    close = true;
                }
                if (!refusal.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    ImGui::SetTooltip("%s", refusal.c_str());
                }
            }
            if (ImGui::MenuItem("Open Properties")) {
                deferred_operations.push_back(
                    [&context, item]() { context.editor_windows->open_properties_for_item(item); }
                );
                close = true;
            }
        },
        Item_tree::Context_menu_effect::reads
    );
    return m_node_tree_window;
}

void Scene_root::remove_browser_window()
{
    m_node_tree_window.reset();
}

auto Scene_root::get_browser_window() const -> Item_tree_window*
{
    return m_node_tree_window.get();
}

void Scene_root::register_to_editor_scenes(App_scenes& app_scenes)
{
    ERHE_VERIFY(m_is_registered == false);
    ERHE_VERIFY(!m_closed);
    ERHE_VERIFY(m_app_scenes == nullptr);
    m_app_scenes = &app_scenes;
    m_payload_release = app_scenes.get_scene_payload_release();
    app_scenes.register_scene_root(shared_from_this());
    m_is_registered = true;
    m_scene_exclusivity->request_update();
}

Scene_task_lock::Scene_task_lock(Scene_root& scene_root)
    : m_lock      {scene_root.item_host_mutex}
    , m_scene_open{!scene_root.is_closed()}
{
}

Scene_task_lock::Scene_task_lock(erhe::Item_host& item_host)
    : Scene_task_lock{static_cast<Scene_root&>(item_host)}
{
}

auto Scene_task_lock::is_scene_open() const -> bool
{
    return m_scene_open;
}

void Scene_root::set_closed()
{
    m_closed = true;
}

auto Scene_root::request_close(App_message_bus& app_message_bus) -> bool
{
    if (!m_is_registered) {
        log_scene->warn("Close of scene '{}' refused: the scene is not registered", get_name());
        return false;
    }
    if (m_close_requested) {
        log_scene->warn("Close of scene '{}' refused: a close is already pending", get_name());
        return false;
    }
    if (m_save_in_progress) {
        log_scene->warn("Close of scene '{}' refused: the scene is being saved", get_name());
        return false;
    }
    m_close_requested = true;
    app_message_bus.close_scene.queue_message(
        Close_scene_message{
            .scene_root = std::dynamic_pointer_cast<Scene_root>(shared_from_this())
        }
    );
    return true;
}

void Scene_root::unregister_from_editor_scenes(App_scenes& app_scenes)
{
    ERHE_VERIFY(m_is_registered == true);
    ERHE_VERIFY(m_app_scenes == &app_scenes);
    m_prepared_keys->cancel_check();
    m_app_scenes = nullptr;
    app_scenes.unregister_scene_root(this);
    m_is_registered = false;
}

void Scene_root::detach_from_editor_scenes(App_scenes& app_scenes)
{
    ERHE_VERIFY(m_is_registered == true);
    ERHE_VERIFY(m_app_scenes == &app_scenes);
    m_app_scenes    = nullptr;
    m_is_registered = false;
}

auto Scene_root::find_hosted_item(const std::string_view name_or_path) -> erhe::Item_base*
{
    return find_item_in_scene_by_reference(*this, name_or_path).get();
}

auto Scene_root::get_host_name() const -> const char*
{
    return "Scene_root";
}

auto Scene_root::get_hosted_scene() -> Scene*
{
    return m_scene.get();
}

void Scene_root::register_node(const std::shared_ptr<erhe::scene::Node>& node)
{
    if (m_scene) {
        m_scene->register_node(node);
    }
    // After the host update: a pending joint naming this node as a frame
    // node tests the node's host.
    if (node && m_joint_system) {
        m_joint_system->handle_node_registered(*node);
    }
    if (node) {
        on_navigation_seed_changed(node);
    }
    if (erhe::is<erhe::scene::Curve>(node.get())) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
        m_curves.push_back(std::static_pointer_cast<erhe::scene::Curve>(node));
    }
    if (erhe::is<Terrain>(node.get()) && m_terrain_system) {
        m_terrain_system->register_terrain(static_cast<Terrain&>(*node));
        with_navigation(*this, [&node](auto& navigation) { navigation.on_terrain_registered(static_cast<const Terrain&>(*node)); });
    }
}

void Scene_root::unregister_node(const std::shared_ptr<erhe::scene::Node>& node)
{
    if (m_scene) {
        m_scene->unregister_node(node);
    }
    if (node) {
        std::size_t erased = 0;
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_navigation_seed_mutex};
            erased = std::erase(m_navigation_seed_nodes, node);
        }
        if (erased > 0) {
            with_navigation(*this, [](auto& navigation) { navigation.on_seeds_changed(); });
        }
    }
    if (erhe::is<erhe::scene::Curve>(node.get())) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
        std::erase(m_curves, node);
    }
    if (erhe::is<Terrain>(node.get()) && m_terrain_system) {
        m_terrain_system->unregister_terrain(static_cast<Terrain&>(*node));
        with_navigation(*this, [&node](auto& navigation) { navigation.on_terrain_unregistered(static_cast<const Terrain&>(*node)); });
    }
}

void Scene_root::get_curves(std::vector<std::shared_ptr<erhe::scene::Curve>>& out_curves) const
{
    out_curves.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
    out_curves.insert(out_curves.end(), m_curves.begin(), m_curves.end());
}

auto Scene_root::get_curve_write_refusal(const erhe::scene::Curve& curve) const -> std::string
{
    if (!is_instance_structure_protected(curve)) {
        return {};
    }
    return fmt::format("curve '{}' is inside a reference instance; its path is not an override", curve.get_name());
}

void Scene_root::on_curve_changed(const std::shared_ptr<erhe::scene::Curve>& curve, const erhe::scene::Curve_change change)
{
    if (!curve) {
        return;
    }
    const bool shape = (change == erhe::scene::Curve_change::shape);
    if (shape && m_schematic_shown_system) {
        m_schematic_shown_system->note_connections_changed(*curve);
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
    for (std::size_t i = 0, end = m_changed_curves.size(); i < end; ++i) {
        if (m_changed_curves[i] == curve) {
            if (shape) {
                m_changed_curve_shapes[i] = true;
            }
            return;
        }
    }
    m_changed_curves.push_back(curve);
    m_changed_curve_shapes.push_back(shape);
}

void Scene_root::take_changed_curves(std::vector<std::shared_ptr<erhe::scene::Curve>>& out_curves, std::vector<bool>& out_shape_changed)
{
    out_curves.clear();
    out_shape_changed.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
    std::swap(out_curves, m_changed_curves);
    std::swap(out_shape_changed, m_changed_curve_shapes);
}

void Scene_root::count_curve_change_message()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
    ++m_curve_change_message_count;
}

auto Scene_root::get_curve_change_message_count() const -> uint64_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_curves_mutex};
    return m_curve_change_message_count;
}

void Scene_root::get_navigation_seed_nodes(std::vector<std::shared_ptr<erhe::scene::Node>>& out_nodes) const
{
    out_nodes.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_navigation_seed_mutex};
    out_nodes.insert(out_nodes.end(), m_navigation_seed_nodes.begin(), m_navigation_seed_nodes.end());
}

auto Scene_root::get_navigation_seed_count() const -> std::size_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_navigation_seed_mutex};
    return m_navigation_seed_nodes.size();
}

void Scene_root::on_terrain_content_changed(const Terrain& terrain)
{
    with_navigation(*this, [&terrain](auto& navigation) { navigation.on_terrain_content_changed(terrain); });
}

void Scene_root::on_navigation_seed_changed(const std::shared_ptr<erhe::scene::Node>& node)
{
    // A node outside this scene (removed, kept for undo) re-enters through register_node.
    const bool is_seed =
        (node->get_item_host() == static_cast<erhe::Item_host*>(this)) &&
        ((node->get_flag_bits() & Editor_item_flags::navigation_seed) != 0u);
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_navigation_seed_mutex};
        const std::vector<std::shared_ptr<erhe::scene::Node>>::iterator i = std::find(m_navigation_seed_nodes.begin(), m_navigation_seed_nodes.end(), node);
        const bool is_listed = (i != m_navigation_seed_nodes.end());
        if (is_seed && !is_listed) {
            m_navigation_seed_nodes.push_back(node);
        } else if (!is_seed && is_listed) {
            m_navigation_seed_nodes.erase(i);
        } else {
            return;
        }
    }
    with_navigation(*this, [](auto& navigation) { navigation.on_seeds_changed(); });
}

void Scene_root::register_camera(const std::shared_ptr<erhe::scene::Camera>& camera)
{
    if (m_scene) {
        m_scene->register_camera(camera);
    }
}
void Scene_root::unregister_camera(const std::shared_ptr<erhe::scene::Camera>& camera)
{
    if (m_scene) {
        m_scene->unregister_camera(camera);
    }
}

void Scene_root::begin_mesh_rt_update(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    mesh->detach_rt_from_scene();
}

void Scene_root::end_mesh_rt_update(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    mesh->set_rt_mask(raytrace_mesh_mask(*mesh));
    mesh->attach_rt_to_scene(m_raytrace_scene.get());
}

void Scene_root::remove_mesh_from_primitive_index(const erhe::scene::Mesh* mesh)
{
    const auto i = m_primitives_by_mesh.find(mesh);
    if (i == m_primitives_by_mesh.end()) {
        return;
    }
    for (const erhe::primitive::Primitive* const primitive : i->second) {
        const auto j = m_meshes_by_primitive.find(primitive);
        if (j == m_meshes_by_primitive.end()) {
            continue;
        }
        std::vector<Mesh_sharer>& sharers = j->second;
        const auto dead = std::remove_if(
            sharers.begin(),
            sharers.end(),
            [mesh](const Mesh_sharer& sharer) -> bool
            {
                return (sharer.mesh == mesh) || sharer.weak_mesh.expired();
            }
        );
        sharers.erase(dead, sharers.end());
        if (sharers.empty()) {
            m_meshes_by_primitive.erase(j);
        }
    }
    m_primitives_by_mesh.erase(i);
}

void Scene_root::index_mesh_primitives(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    if (!mesh) {
        return;
    }
    const erhe::scene::Mesh* const key = mesh.get();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mesh_primitive_index_mutex};
    m_index_scratch.clear();
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
        const erhe::primitive::Primitive* const primitive = mesh_primitive.primitive.get();
        if (primitive == nullptr) {
            continue;
        }
        // A mesh naming the same Primitive twice is one sharer of it.
        if (std::find(m_index_scratch.begin(), m_index_scratch.end(), primitive) != m_index_scratch.end()) {
            continue;
        }
        m_index_scratch.push_back(primitive);
    }
    // The primitives-changed hook also fires for a swap that leaves the list
    // alone - the raytrace commit refreshes every sharer of a swapped shape,
    // and each refresh reports its mesh - so the list the mesh already
    // contributes is compared first: an unchanged list costs one pass over
    // the mesh's own primitives, never a walk of the sharer entries.
    const auto i = m_primitives_by_mesh.find(key);
    const bool unchanged = (i != m_primitives_by_mesh.end())
        ? (i->second == m_index_scratch)
        : m_index_scratch.empty();
    if (unchanged) {
        m_index_scratch.clear();
        return;
    }
    remove_mesh_from_primitive_index(key);
    if (!m_index_scratch.empty()) {
        for (const erhe::primitive::Primitive* const primitive : m_index_scratch) {
            m_meshes_by_primitive[primitive].push_back(Mesh_sharer{key, mesh});
        }
        m_primitives_by_mesh[key] = m_index_scratch;
    }
    m_index_scratch.clear();
}

void Scene_root::unindex_mesh_primitives(const erhe::scene::Mesh* mesh)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mesh_primitive_index_mutex};
    remove_mesh_from_primitive_index(mesh);
}

void Scene_root::collect_meshes_sharing_primitives(
    const std::shared_ptr<erhe::scene::Mesh>&        mesh,
    const std::vector<erhe::scene::Mesh_primitive>&  mesh_primitives,
    std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes
)
{
    ERHE_PROFILE_FUNCTION();

    out_meshes.clear();
    if (mesh) {
        out_meshes.push_back(mesh);
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mesh_primitive_index_mutex};
    // Sharers of one primitive are unique by construction, so only a mesh
    // naming more than one primitive of this snapshot can arrive twice: the
    // linear check is needed from the second primitive on.
    bool check_duplicates = false;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh_primitives) {
        const erhe::primitive::Primitive* const primitive = mesh_primitive.primitive.get();
        if (primitive == nullptr) {
            continue;
        }
        const auto i = m_meshes_by_primitive.find(primitive);
        if (i == m_meshes_by_primitive.end()) {
            continue;
        }
        for (const Mesh_sharer& entry : i->second) {
            if (entry.mesh == mesh.get()) {
                continue;
            }
            std::shared_ptr<erhe::scene::Mesh> sharer = entry.weak_mesh.lock();
            if (!sharer) {
                continue;
            }
            if (check_duplicates && (std::find(out_meshes.begin(), out_meshes.end(), sharer) != out_meshes.end())) {
                continue;
            }
            out_meshes.push_back(std::move(sharer));
        }
        check_duplicates = true;
    }
}

namespace {

// The meshes whose primitives the keys of a scene are computed from (derived meshes, such as the world-space form's proxies, are not).
[[nodiscard]] auto is_prepared_key_input(const erhe::scene::Mesh& mesh) -> bool
{
    const uint64_t flags = mesh.get_flag_bits();
    return ((flags & erhe::Item_flags::content) != 0) && ((flags & erhe::Item_flags::render_proxy) == 0);
}

} // anonymous namespace

void Scene_root::register_mesh(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    ERHE_VERIFY(mesh);

    log_scene->debug("Registering Mesh '{}' into scene", mesh->get_name());

    index_mesh_primitives(mesh);
    m_world_space_form->get_validity().on_mesh_registered(*mesh);
    with_navigation(*this, [&mesh](auto& navigation) { navigation.on_mesh_registered(*mesh); });
    if (is_prepared_key_input(*mesh)) {
        m_prepared_keys->on_change(Prepared_key_change::mesh_set);
    }

    mesh->attach_rt_to_scene(m_raytrace_scene.get());
    mesh->set_rt_mask(raytrace_mesh_mask(*mesh)); // TODO If scene changes, the mesh/node masks need to be updated somehow

    if (m_scene) {
        m_scene->register_mesh(mesh);
    }

    enqueue_mesh_materials(mesh);

    // May run on a worker thread (item attach during async load): enqueue
    // only; flush_draw_lists() applies on the main thread.
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_register(
            erhe::scene_renderer::Draw_list_object_create_info{
                .mesh     = mesh,
                .mobility = erhe::scene_renderer::Draw_mobility::dynamic // no static source yet (R10a)
            }
        );
    }

    if (mesh->skin) {
        register_skin(mesh->skin);
    }

    if (erhe::is<Rendertarget_mesh>(mesh)) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_rendertarget_meshes_mutex};
        m_rendertarget_meshes.push_back(std::dynamic_pointer_cast<Rendertarget_mesh>(mesh));
    }

    // Content meshes are what the indirect diffuse producers trace.
    if (mesh->layer_id == layers().content()->id) {
        if (m_ray_trace_scene) {
            m_ray_trace_scene->on_structure_changed();
        }
        notify_lighting_changed();
    }

    // Make sure the materials this scene DEFINES are listed. A material this
    // scene defines (is_asset_definition: this scene's container record is
    // its defining container) is placed under the Materials scope; any other
    // material - a mesh migrating between scenes (e.g. the Hotbar
    // rendertarget following the active scene), a prefab template resource,
    // another scene's definition, a loaded container's asset - is listed by
    // nobody here: it renders because the mesh binding gives it a slot in
    // this scene's Material_set (enqueue_mesh_materials below), and its
    // membership stays with its owner (doc/erhe/usd_compatibility_design.md U4). A
    // material has a live home when this scene defines it, when the asset
    // manager knows it, when it sits in a prim tree (U4: a resource is a prim
    // where it sits, and the tree that holds it is what owns it - this
    // scene's own tree for a material a USD file placed, another scene's for
    // a mesh that migrated), when the prefab library's templates supply it,
    // or when this library lists it. A material with NO live home at all -
    // placed nowhere and known to nobody - means a missing explicit
    // registration at its creation site (R5.2b removed the implicit
    // adoption): warn loudly; rendering keeps working, but nothing claims
    // ownership (a definition must never appear as a side effect of mesh
    // registration).
    Asset_manager* const asset_manager = get_content_library()->get_asset_manager();
    Content_library& material_library = *get_content_library().get();
    for (const auto& primitive : mesh->get_primitives()) {
        if (!primitive.material) {
            continue;
        }
        if (is_asset_definition(*primitive.material)) {
            material_library.add(primitive.material);
        } else {
            const bool sits_in_a_tree = primitive.material->get_parent().lock().operator bool();
            const bool has_live_home =
                sits_in_a_tree ||
                (
                    (asset_manager != nullptr) &&
                    (
                        asset_manager->is_managed(*primitive.material) ||
                        asset_manager->is_prefab_template_material(*primitive.material)
                    )
                );
            if (!has_live_home && !material_library.has_item(*primitive.material)) {
                log_scene->warn(
                    "Material '{}' on mesh '{}' entered scene '{}' unowned and unregistered;"
                    " listing it as a reference without ownership. Register the material explicitly"
                    " at its creation site (R5.2b: ownership never comes from mesh registration).",
                    primitive.material->get_name(),
                    mesh->get_name(),
                    get_name()
                );
            }

        }
    }
}

auto Scene_root::is_asset_definition(const erhe::Item_base& item) const -> bool
{
    // R5.6 classification (asset-manager plan, R5 sub-plan resolution 2):
    // a definition is an asset whose defining container is this scene's
    // record - recorded manager state, never derived from hosting. Hosting
    // says which scene's tree HOLDS a resource, which is not the same
    // question: a scene holds a resource another container defines. Scenes
    // without a record (previews, the tool scene; the manager hook is only
    // armed for registered scenes) define nothing. Keep every
    // definition-vs-reference decision routed through here.
    Asset_manager* const asset_manager = m_content_library ? m_content_library->get_asset_manager() : nullptr;
    if (asset_manager == nullptr) {
        return false;
    }
    return asset_manager->is_defined_by(item, static_cast<const erhe::Item_host*>(this));
}

void Scene_root::unregister_mesh(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    ERHE_VERIFY(mesh);

    log_scene->debug("Unregistering Mesh '{}' from scene", mesh->get_name());

    unindex_mesh_primitives(mesh.get());
    m_world_space_form->get_validity().on_mesh_unregistered(*mesh);
    with_navigation(*this, [&mesh](auto& navigation) { navigation.on_mesh_unregistered(*mesh); });
    if (is_prepared_key_input(*mesh)) {
        m_prepared_keys->on_change(Prepared_key_change::mesh_set);
    }

    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_unregister(mesh);
    }

    enqueue_release_mesh_materials(mesh);

    mesh->detach_rt_from_scene();

    if (erhe::is<Rendertarget_mesh>(mesh)) {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_rendertarget_meshes_mutex};
        const auto rendertarget = std::dynamic_pointer_cast<Rendertarget_mesh>(mesh);
        const auto i = std::remove(m_rendertarget_meshes.begin(), m_rendertarget_meshes.end(), rendertarget);
        if (i == m_rendertarget_meshes.end()) {
            log_scene->error("rendertarget mesh {} not in scene root", rendertarget->get_name());
        } else {
            m_rendertarget_meshes.erase(i, m_rendertarget_meshes.end());
        }
    }

    if (mesh->skin) {
        unregister_skin(mesh->skin);
    }

    if (m_scene) {
        m_scene->unregister_mesh(mesh);
    }

    if (mesh->layer_id == layers().content()->id) {
        if (m_ray_trace_scene) {
            m_ray_trace_scene->on_structure_changed();
        }
        notify_lighting_changed();
    }

    // TODO reference count? Remove materials from material library
    // auto& material_library = get_content_library()->materials;
    // material_library.remove(m_material);
}

void Scene_root::register_skin(const std::shared_ptr<erhe::scene::Skin>& skin)
{
    // One Skin is shared by every Mesh it skins, and each of those meshes
    // registers it: the scene counts the uses and reports whether this call
    // is the first one, so the joint marking and the message below run once
    // per skin rather than once per skinned mesh.
    if (m_scene && (m_scene->register_skin(skin) == erhe::scene::Skin_registry_change::unchanged)) {
        return;
    }
    // Flag the joint nodes so a bone is identifiable without walking every skin
    // (item tree icon, bone selection mode, bone proxies).
    if (skin) {
        erhe::scene::mark_skin_joints(*skin);
    }
    // Bone_visualization creates the bone proxies for this skin's joints on
    // this message. Queued (see Skin_registered_message) so proxy nodes are
    // not attached mid node-attach traversal. weak_from_this() rather than
    // shared_from_this(): skins can (un)register from inside ~Scene_root
    // (scene close teardown), where shared_from_this() throws bad_weak_ptr.
    // A scene tearing down needs no proxies, and the handler skips a null
    // scene_root.
    if ((m_app_message_bus != nullptr) && skin) {
        m_app_message_bus->skin_registered.queue_message(
            Skin_registered_message{
                .scene_root = weak_from_this().lock(),
                .skin       = skin,
                .registered = true
            }
        );
    }
}

void Scene_root::unregister_skin(const std::shared_ptr<erhe::scene::Skin>& skin)
{
    // The skin leaves the scene with the last Mesh it skins (see
    // register_skin): until then its registration and its bone proxies stand.
    if (m_scene && (m_scene->unregister_skin(skin) == erhe::scene::Skin_registry_change::unchanged)) {
        return;
    }
    // weak_from_this(), not shared_from_this(): see register_skin. The
    // unregister handler only needs the skin.
    if ((m_app_message_bus != nullptr) && skin) {
        m_app_message_bus->skin_registered.queue_message(
            Skin_registered_message{
                .scene_root = weak_from_this().lock(),
                .skin       = skin,
                .registered = false
            }
        );
    }
}

void Scene_root::register_light(const std::shared_ptr<erhe::scene::Light>& light)
{
    if (m_scene) {
        m_scene->register_light(light);
    }
    invalidate_light_sets();
    notify_lighting_changed();
}

void Scene_root::unregister_light(const std::shared_ptr<erhe::scene::Light>& light)
{
    if (m_scene) {
        m_scene->unregister_light(light);
    }
    invalidate_light_sets();
    notify_lighting_changed();
}

// Light hook: any thread, mark stale only (Scene_host contract). Every
// property change calls it, a live slider drag too, so it is not a commit:
// committed light edits announce themselves through
// App_context::on_item_property_changed().
void Scene_root::on_light_changed(const std::shared_ptr<erhe::scene::Light>& light)
{
    static_cast<void>(light);
    invalidate_light_sets();
}

void Scene_root::set_pvs_database(std::shared_ptr<erhe::scene::Pvs_database> database, const Mesh_form form)
{
    {
        const std::lock_guard<std::mutex> lock{m_pvs_mutex};
        m_pvs_database = database;
        m_pvs_form     = form;
    }
    // The draw lists' consumer side (column lookup, staleness, the
    // classification's database), at their next flush.
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_set_pvs_database(std::move(database));
    }
    if (m_app_message_bus != nullptr) {
        m_app_message_bus->pvs_state_changed.queue_message(Pvs_state_changed_message{.scene_root = this});
    }
}

auto Scene_root::get_pvs_database() const -> std::shared_ptr<erhe::scene::Pvs_database>
{
    const std::lock_guard<std::mutex> lock{m_pvs_mutex};
    return m_pvs_database;
}

auto Scene_root::get_pvs_form() const -> Mesh_form
{
    const std::lock_guard<std::mutex> lock{m_pvs_mutex};
    return m_pvs_form;
}

auto Scene_root::get_pvs_identity(const erhe::scene::Mesh& mesh) const -> std::string_view
{
    const uint64_t flag_bits = mesh.get_flag_bits();
    if (get_pvs_form() == Mesh_form::source) {
        return ((flag_bits & Editor_item_flags::world_space_form) != 0) ? std::string_view{} : std::string_view{mesh.get_gltf_uid()};
    }
    if ((flag_bits & Editor_item_flags::world_space_source) != 0) {
        return {};
    }
    if ((flag_bits & Editor_item_flags::world_space_form) != 0) {
        const std::shared_ptr<erhe::scene::Mesh> source = m_world_space_form ? m_world_space_form->find_source(mesh) : std::shared_ptr<erhe::scene::Mesh>{};
        // The source is held by the scene while its proxy is registered.
        return source ? std::string_view{source->get_gltf_uid()} : std::string_view{};
    }
    return mesh.get_gltf_uid();
}

auto Scene_root::get_pvs_state() const -> erhe::scene::Pvs_state
{
    const std::shared_ptr<erhe::scene::Pvs_database> database = get_pvs_database();
    return database ? database->get_state() : erhe::scene::Pvs_state::absent;
}

void Scene_root::mark_pvs_stale()
{
    const std::shared_ptr<erhe::scene::Pvs_database> database = get_pvs_database();
    // The draw lists judge the database they hold: one set_pvs_database() replaced, its
    // replacement still queued for their next flush, is not this one.
    if (m_draw_list_scene && (m_draw_list_scene->get_pvs_database().get() != database.get())) {
        return;
    }
    if (!database || !database->mark_stale()) {
        return;
    }
    log_scene->warn("Scene '{}': the PVS database is stale - PVS culling is off until the next bake", get_name());
    if (m_app_message_bus != nullptr) {
        m_app_message_bus->pvs_state_changed.queue_message(Pvs_state_changed_message{.scene_root = this});
    }
}

void Scene_root::detach_pvs_consumer()
{
    if (m_draw_list_scene) {
        m_draw_list_scene->detach_pvs_database();
    }
}

void Scene_root::notify_lighting_changed()
{
    if (m_app_message_bus != nullptr) {
        m_app_message_bus->scene_lighting_changed.queue_message(Scene_lighting_changed_message{.scene_root = this});
    }
}

void Scene_root::invalidate_light_sets()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_light_invalidation_mutex};
    ++m_light_invalidation_serial;
}

auto Scene_root::get_light_set(const uint64_t frame_index) const -> const erhe::scene_renderer::Light_set&
{
    ERHE_VERIFY(!m_render_snapshot_slots.empty());
    const Render_snapshot_slot& slot = m_render_snapshot_slots[frame_index % m_render_snapshot_slots.size()];
    // The calling role's frame resolved the set, and no later frame has
    // reused the slot yet.
    ERHE_VERIFY(slot.frame_index == frame_index);
    return *slot.light_set;
}

// The forward Material_set's object references (D1c). These four hooks -
// register / unregister / material changed / primitives changed - are already
// where every mutation of a mesh's materials arrives, so the set needs no
// notification of its own: Mesh::set_primitive_material calls
// on_mesh_material_changed, and add_primitive / set_primitives reach
// on_mesh_primitives_changed / on_mesh_primitive_data_changed through
// notify_primitives_changed().
//
// It is a DIFF against the list the mesh last contributed, which is what keeps
// membership bounded for the previews: the material a thumbnail used is
// released as soon as its mesh stops naming it, rather than holding a slot for
// the session.
//
// Enqueued rather than applied: register_mesh may run on a worker thread
// during an async glTF load (R13). App_scenes' per-frame flush applies them on
// the main thread, before this frame's Material_set::update().
void Scene_root::enqueue_mesh_materials(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    if (!mesh) {
        return;
    }
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    materials.reserve(primitives.size());
    for (const erhe::scene::Mesh_primitive& primitive : primitives) {
        if (primitive.material) {
            materials.push_back(primitive.material);
        }
    }
    m_material_set.enqueue_object_materials(
        static_cast<uint64_t>(mesh->get_id()),
        std::span<const std::shared_ptr<erhe::primitive::Material>>{materials}
    );
}

void Scene_root::enqueue_release_mesh_materials(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    if (!mesh) {
        return;
    }
    m_material_set.enqueue_release_object(static_cast<uint64_t>(mesh->get_id()));
}

// Draw list hooks: any thread, enqueue only (Scene_host contract).
void Scene_root::on_mesh_primitives_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    // The shape-to-meshes index follows the mesh's primitive list, so it is
    // rebuilt for this one mesh here - the third and last change site.
    index_mesh_primitives(mesh);
    enqueue_mesh_materials(mesh);
    if (mesh) {
        m_world_space_form->get_validity().on_mesh_primitives_changed(*mesh);
        with_navigation(*this, [&mesh](auto& navigation) { navigation.on_mesh_primitives_changed(*mesh); });
        if (is_prepared_key_input(*mesh)) {
            m_prepared_keys->on_change(Prepared_key_change::content);
        }
    }
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_reregister(mesh);
    }
    if (m_ray_trace_scene && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_primitives_replaced(mesh);
    }
}

void Scene_root::on_mesh_material_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    enqueue_mesh_materials(mesh);
    if (m_draw_list_scene) {
        // A material swap that leaves the mesh's draw list membership alone -
        // the common case, and the one the material preview takes several
        // times per frame - only needs the slot fields of the existing records
        // rewritten. enqueue_material_update() decides that at flush time by
        // re-classifying, and falls back to a full re-register when the
        // entries would move.
        m_draw_list_scene->enqueue_material_update(mesh);
    }
    if (m_ray_trace_scene && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_materials_changed();
    }
}

void Scene_root::on_mesh_flags_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh, const uint64_t old_flag_bits, const uint64_t new_flag_bits)
{
    if (mesh) {
        with_navigation(*this, [&mesh, old_flag_bits, new_flag_bits](auto& navigation) { navigation.on_mesh_flags_changed(*mesh, old_flag_bits, new_flag_bits); });
    }
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_set_flags(mesh, new_flag_bits);
    }
    if (mesh && m_foliage_system && (((old_flag_bits ^ new_flag_bits) & Editor_item_flags::foliage) != 0)) {
        m_foliage_system->on_flags_changed(*mesh);
    }
    if (mesh && m_schematic_shown_system && (((old_flag_bits ^ new_flag_bits) & Editor_item_flags::foliage) != 0)) {
        m_schematic_shown_system->refresh(*mesh);
    }
    if (mesh && (m_app_message_bus != nullptr) && (((old_flag_bits ^ new_flag_bits) & Editor_item_flags::foliage_animation) != 0)) {
        m_app_message_bus->foliage_animation_changed.queue_message(Foliage_animation_changed_message{.mesh = mesh->weak_from_this()});
    }
    // Only visibility and activity decide what is traced (selection, hover
    // and the other flags do not).
    constexpr uint64_t traced_flags = erhe::Item_flags::visible | erhe::Item_flags::active;
    if (m_ray_trace_scene && (((old_flag_bits ^ new_flag_bits) & traced_flags) != 0) && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_structure_changed();
    }
}

void Scene_root::on_mesh_transform_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    if (mesh) {
        m_world_space_form->get_validity().on_mesh_transform_changed(*mesh);
        with_navigation(*this, [&mesh](auto& navigation) { navigation.on_mesh_transform_changed(*mesh); });
        m_prepared_keys->on_mesh_transform_changed(*mesh);
    }
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_transform_update(mesh);
    }
    if (m_ray_trace_scene && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_transform_changed(mesh);
    }
}

void Scene_root::on_mesh_primitive_data_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    enqueue_mesh_materials(mesh);
    if (m_draw_list_scene) {
        m_draw_list_scene->enqueue_refresh(mesh);
    }
    if (m_ray_trace_scene && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_structure_changed();
    }
}

// Bounds hook: raised once per edited mesh per frame of a live
// mesh-component drag, so it only enqueues the draw-list bounds rewrite -
// no material diff - for the mesh and for every other mesh naming the grown
// primitive (an in-place edit of a shared primitive moves every instance).
// The sharer list is a thread_local scratch (the hook contract is any
// thread), cleared after use so it keeps no mesh alive.
void Scene_root::on_mesh_bounds_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    // The ray trace scene refreshes every traced bound on this, so the
    // sharers need no enumeration there.
    if (m_ray_trace_scene && is_content_mesh(mesh)) {
        m_ray_trace_scene->on_bounds_changed();
    }
    if (!m_draw_list_scene || !mesh) {
        return;
    }
    static thread_local std::vector<std::shared_ptr<erhe::scene::Mesh>> s_sharers;
    collect_meshes_sharing_primitives(mesh, mesh->get_primitives(), s_sharers);
    for (const std::shared_ptr<erhe::scene::Mesh>& sharer : s_sharers) {
        m_draw_list_scene->enqueue_bounds_update(sharer);
    }
    s_sharers.clear();
}

// Lod hook (erhe::scene::Lod_system): any thread, enqueue only (Scene_host
// contract). The draw lists keep the record and re-register the mesh at the
// next flush when its forced level moved.
void Scene_root::on_mesh_lod_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh, const erhe::scene::Lod_data& lod)
{
    if (m_draw_list_scene && mesh) {
        m_draw_list_scene->enqueue_set_lod(mesh, lod);
    }
}

// Display color hook: any thread, enqueue only (Scene_host contract). The
// rebuild itself is App_scenes::rebuild_display_colors(), on the main thread.
void Scene_root::on_mesh_display_color_changed(const std::shared_ptr<erhe::scene::Mesh>& mesh)
{
    if (!mesh) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_display_color_meshes_mutex};
    for (const std::shared_ptr<erhe::scene::Mesh>& pending : m_display_color_meshes) {
        if (pending == mesh) {
            return;
        }
    }
    m_display_color_meshes.push_back(mesh);
}

void Scene_root::take_display_color_meshes(std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes)
{
    out_meshes.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_display_color_meshes_mutex};
    std::swap(out_meshes, m_display_color_meshes);
}

auto Scene_root::get_material_set() -> erhe::scene_renderer::Material_set&
{
    return m_material_set;
}

auto Scene_root::get_material_set() const -> const erhe::scene_renderer::Material_set&
{
    return m_material_set;
}

auto Scene_root::get_draw_list_scene() -> erhe::scene_renderer::Draw_list_scene*
{
    return m_draw_list_scene.get();
}

void Scene_root::flush_draw_lists()
{
    if (!m_draw_list_scene) {
        return;
    }
    // Always flush (even with an empty queue): flush_pending() also runs the
    // per-frame material identity check (R12 material-content edits).
    // item_host_mutex keeps worker-side Buffer_mesh replacement
    // (commit_geometry_buffer_mesh under this mutex) from racing the
    // registration reads. Lock order: item_host_mutex -> pending mutex.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    m_draw_list_scene->flush_pending();
}

void Scene_root::prepare_shadow_bounds(const uint64_t frame_index, const std::size_t frames_in_flight)
{
    if (!m_draw_list_scene) {
        return;
    }
    // The skinned objects' posed bounds read their primitives, which a
    // worker may be replacing (the same reason flush_draw_lists() locks).
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    // The shadow nodes draw the content layer (Shadow_render_node).
    const erhe::scene::Layer_id content_layers[] = { m_layers.content()->id };
    // The casters of each form a view may draw (Shadow_render_node: get_view_filter()).
    const bool world_space_drawable = m_world_space_form->get_status().baked;
    for (const Mesh_form form : {Mesh_form::source, Mesh_form::world_space}) {
        if ((form == Mesh_form::world_space) && !world_space_drawable) {
            continue;
        }
        m_draw_list_scene->prepare_shadow_bounds(
            erhe::scene_renderer::Shadow_bounds_selection{
                .layers        = content_layers,
                .caster_filter = get_view_filter(erhe::scene_renderer::shadow_caster_filter, form)
            },
            frame_index,
            frames_in_flight
        );
    }
}

void Scene_root::publish_draw_lists(
    const uint64_t                                frame_index,
    const std::size_t                             frames_in_flight,
    const erhe::scene_renderer::Cull_classification classification,
    const erhe::scene_renderer::Occlusion_culling   occlusion,
    const erhe::scene_renderer::Pvs_culling         pvs,
    const erhe::scene_renderer::Lod_frame_settings& lod
)
{
    if (!m_draw_list_scene) {
        return;
    }
    // The joint slot rewrite reads the skinned meshes' primitives, which a
    // worker may be replacing (the same reason flush_draw_lists() locks).
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    // The poses snapshot_render_settings() captured for this frame: the
    // shadow cache compares them with the last publish's
    // (doc/erhe/shadows.md "Shadow map cache").
    m_draw_list_scene->publish(frame_index, frames_in_flight, classification, occlusion, pvs, lod, get_render_joint_poses(frame_index));
}

auto Scene_root::is_content_mesh(const std::shared_ptr<erhe::scene::Mesh>& mesh) const -> bool
{
    return mesh && (mesh->layer_id == m_layers.content()->id);
}

auto Scene_root::get_ray_trace_scene() -> Ray_trace_scene*
{
    return m_ray_trace_scene.get();
}

auto Scene_root::get_ray_trace_scene() const -> const Ray_trace_scene*
{
    return m_ray_trace_scene.get();
}

void Scene_root::prepare_ray_trace_scene(const uint64_t frame_index, const std::size_t frames_in_flight)
{
    if (!m_ray_trace_scene) {
        return;
    }
    // The working set reads the content meshes' primitives, which a worker
    // may be replacing (the same reason flush_draw_lists() locks).
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    m_ray_trace_scene->prepare(*m_layers.content(), m_material_set, frame_index, frames_in_flight);
}

auto Scene_root::get_draw_mode_system() -> Draw_mode_system&
{
    return *m_draw_mode_system.get();
}

auto Scene_root::get_schematic(App_context& context) -> Scene_schematic&
{
    if (!m_schematic) {
        m_schematic = std::make_shared<Scene_schematic>(context, std::make_unique<Schematic_level_kits>(context), *m_schematic_shown_system);
        m_schematic->set_item_host(this);
    }
    return *m_schematic;
}

auto Scene_root::find_schematic() const -> Scene_schematic*
{
    return m_schematic.get();
}

auto Scene_root::get_geometry_graph_mesh_system() -> Geometry_graph_mesh_system&
{
    return *m_geometry_graph_mesh_system.get();
}

auto Scene_root::get_scene_play() -> Scene_play&
{
    return *m_scene_play.get();
}

auto Scene_root::get_scene_play() const -> const Scene_play&
{
    return *m_scene_play.get();
}

auto Scene_root::get_scene_animation() -> Scene_animation&
{
    return *m_scene_animation.get();
}

auto Scene_root::get_scene_animation() const -> const Scene_animation&
{
    return *m_scene_animation.get();
}

auto Scene_root::get_scene_exclusivity() -> Scene_exclusivity&
{
    return *m_scene_exclusivity.get();
}

auto Scene_root::get_scene_exclusivity() const -> const Scene_exclusivity&
{
    return *m_scene_exclusivity.get();
}

auto Scene_root::get_scene_characters() -> Scene_characters&
{
    return *m_scene_characters.get();
}

auto Scene_root::get_scene_characters() const -> const Scene_characters&
{
    return *m_scene_characters.get();
}

auto Scene_root::get_node_physics_system() -> Node_physics_system&
{
    return *m_node_physics_system.get();
}

auto Scene_root::get_foliage_system() -> Foliage_system&
{
    return *m_foliage_system.get();
}

auto Scene_root::find_card_texture(const std::string& path) const -> std::shared_ptr<erhe::graphics::Texture>
{
    const std::unordered_map<std::string, std::weak_ptr<erhe::graphics::Texture>>::const_iterator i = m_card_textures.find(path);
    if (i == m_card_textures.end()) {
        return {};
    }
    return i->second.lock();
}

void Scene_root::add_card_texture(const std::string& path, const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    m_card_textures[path] = texture;
}

auto Scene_root::get_joint_system() -> Joint_system&
{
    return *m_joint_system.get();
}

auto Scene_root::get_joint_system() const -> const Joint_system&
{
    return *m_joint_system.get();
}

auto Scene_root::get_terrain_system() -> Terrain_system&
{
    return *m_terrain_system.get();
}

auto Scene_root::get_terrain_system() const -> const Terrain_system&
{
    return *m_terrain_system.get();
}

auto Scene_root::is_jointed_rigid_body(const erhe::physics::IRigid_body* const rigid_body) const -> bool
{
    return m_joint_system && m_joint_system->is_jointed_rigid_body(rigid_body);
}

void Scene_root::register_physics_drag(Physics_drag_constraint* const drag)
{
    if (std::find(m_physics_drags.begin(), m_physics_drags.end(), drag) == m_physics_drags.end()) {
        m_physics_drags.push_back(drag);
    }
}

void Scene_root::unregister_physics_drag(Physics_drag_constraint* const drag)
{
    m_physics_drags.erase(std::remove(m_physics_drags.begin(), m_physics_drags.end(), drag), m_physics_drags.end());
}

void Scene_root::set_physics_simulation_running(const bool running)
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (running == m_physics_simulation_running) {
        return;
    }
    m_physics_simulation_running = running;
    if (running) {
        m_wind_time = 0.0; // every play meets the same gusts
    }
    if (!m_physics_world) {
        return;
    }
    for (Node_physics_entry* const entry : m_node_physics_system->get_bodies()) {
        erhe::physics::IRigid_body* rigid_body = entry->rigid_body.get();
        if (rigid_body == nullptr) {
            continue;
        }
        erhe::scene::Node* node = entry->node;
        if (node == nullptr) {
            continue;
        }
        if (running) {
            // Awake bodies stayed active across the pause; their activation
            // events were consumed long ago, so restore the flag here.
            if (rigid_body->is_active() && (rigid_body->get_motion_mode() == erhe::physics::Motion_mode::e_dynamic)) {
                node->enable_flag_bits(erhe::Item_flags::no_transform_update);
            }
        } else {
            node->disable_flag_bits(erhe::Item_flags::no_transform_update);
        }
    }
}

auto Scene_root::is_physics_simulation_running() const -> bool
{
    return m_physics_simulation_running;
}

auto Scene_root::get_physics_step_mutex() -> ERHE_PROFILE_LOCKABLE_BASE(std::mutex)&
{
    return m_physics_step_mutex;
}

void Scene_root::apply_queued_body_activations()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    m_node_physics_system->apply_queued_body_activations();
}

void Scene_root::apply_pending_shape_scales()
{
    // A hull fallback reads mesh primitives a brush geometry worker may swap. Item host, then physics step: no section
    // that holds the physics step mutex takes the item host mutex, so the order cannot invert.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> item_host_lock{item_host_mutex};
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_physics_step_mutex};
    m_node_physics_system->apply_pending_shape_scales();
}

void Scene_root::before_physics_simulation_steps()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_physics_step_mutex};
    m_node_physics_system->apply_pending_node_poses();
    m_scene_characters->apply_pending_teleports();
}

void Scene_root::place_pending_bodies()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_physics_step_mutex};
    m_node_physics_system->place_pending_bodies();
}

void Scene_root::update_stopped_bodies()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (!m_physics_world || m_physics_simulation_running) {
        return;
    }
    m_scene->update_node_transforms();
    apply_pending_shape_scales();
    place_pending_bodies();
}

void Scene_root::update_physics_simulation_fixed_step(const double dt, const Physics_config& physics)
{
    if (!m_physics_world) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> physics_step_lock{m_physics_step_mutex};
    apply_wind_forces(static_cast<float>(dt), physics);
    for (Physics_drag_constraint* const drag : m_physics_drags) {
        drag->on_fixed_step(static_cast<float>(dt));
    }
    m_scene_play->on_fixed_step();
    // The characters push dynamic bodies, which the world step integrates (doc/editor/character_controller.md "Step order").
    m_scene_characters->update_fixed_step(static_cast<float>(dt));
    // Activation events the step dispatches are queued for M2.
    m_node_physics_system->begin_simulation_steps();
    m_physics_world->update_fixed_step(dt);
    m_node_physics_system->end_simulation_steps();
    // The round's rules on this step's trigger enters, outside the world's step (doc/editor/game.md "Rules").
    m_scene_characters->after_world_step();
}

void Scene_root::apply_wind_forces(const float dt, const Physics_config& physics)
{
    if (!physics.wind_enable) {
        return;
    }
    const float direction_length = glm::length(physics.wind_direction);
    if (direction_length < 1e-6f) {
        return;
    }
    m_wind_time += static_cast<double>(dt);

    const glm::vec3 direction = physics.wind_direction / direction_length;
    // Lateral axis for the turbulence component; when the wind blows straight
    // up or down any horizontal axis serves.
    glm::vec3 lateral = glm::cross(direction, glm::vec3{0.0f, 1.0f, 0.0f});
    const float lateral_length = glm::length(lateral);
    lateral = (lateral_length > 1e-6f) ? (lateral / lateral_length) : glm::vec3{1.0f, 0.0f, 0.0f};

    const float two_pi     = glm::two_pi<float>();
    const float t          = static_cast<float>(m_wind_time);
    const float wavelength = std::max(physics.wind_wavelength, 0.01f);

    for (Node_physics_entry* const entry : m_node_physics_system->get_bodies()) {
        // The physics material carries the receptivity; a body without a
        // material is unaffected (the material default is 0).
        const std::shared_ptr<erhe::physics::Physics_material>& material = entry->create_info.physics_material;
        const float receptivity = material ? material->get_wind_receptivity() : erhe::physics::c_default_wind_receptivity;
        if (receptivity <= 0.0f) {
            continue;
        }
        erhe::physics::IRigid_body* rigid_body = entry->rigid_body.get();
        if ((rigid_body == nullptr) || (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic)) {
            continue;
        }
        const glm::vec3 position = rigid_body->get_center_of_mass();
        // Traveling gust wave: phase advances along the wind direction, so
        // plants a wavelength apart move a full cycle out of phase.
        const float phase  = two_pi * (glm::dot(position, direction) / wavelength);
        const float gust   = physics.wind_gust_amplitude * std::sin((two_pi * physics.wind_gust_frequency * t) - phase);
        // Off-frequency secondary wave drives the lateral turbulence so the
        // motion does not read as a single mechanical oscillation.
        const float wobble = std::sin((two_pi * 0.37f * physics.wind_gust_frequency * t) + (2.0f * phase));
        const float speed  = std::max(physics.wind_speed + gust, 0.0f);
        const glm::vec3 wind_velocity = (direction * speed) + (lateral * (physics.wind_turbulence * speed * wobble));
        // Relative-velocity drag: bodies already moving with the wind feel no
        // force, which both damps the response and lets gusts hand energy back.
        const glm::vec3 force = receptivity * (wind_velocity - rigid_body->get_linear_velocity());
        if (glm::dot(force, force) < 1e-8f) {
            continue; // do not wake a sleeping body for a negligible force
        }
        rigid_body->apply_force(force);
    }
}

void Scene_root::after_physics_simulation_steps()
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    if (!m_physics_world) {
        return;
    }

    {
        // Owner-write bracket: dirt recorded by these body -> node writes keeps
        // the propagation skip over no_transform_update children (the writeback
        // covers every body-driven node itself); dirt from any other writer
        // carries body-driven subtrees with their edited ancestor instead (see
        // Scene::Transform_owner_writes_scope).
        const erhe::scene::Scene::Transform_owner_writes_scope owner_writes_scope{*m_scene};
        // get_bodies() returns the entries parents-first, so a body-driven node's
        // transform is written after its ancestor's.
        for (Node_physics_entry* const entry : m_node_physics_system->get_bodies()) {
            erhe::physics::IRigid_body* rigid_body = entry->rigid_body.get();
            if ((rigid_body != nullptr) && rigid_body->is_active()) {
                m_node_physics_system->after_physics_simulation(*entry);
            }
        }
        m_scene_characters->write_node_transforms();
    }
    // Outside the owner writes: the player's observer writes a camera node.
    m_scene_characters->notify_player_moved();
    m_scene_characters->apply_pickup_visibility();
}

auto Scene_root::layers() -> Scene_layers&
{
    return m_layers;
}

auto Scene_root::layers() const -> const Scene_layers&
{
    return m_layers;
}

auto Scene_root::has_physics_world() const -> bool
{
    return static_cast<bool>(m_physics_world);
}

auto Scene_root::get_physics_world() -> erhe::physics::IWorld&
{
    ERHE_VERIFY(m_physics_world);
    return *m_physics_world.get();
}

void Scene_root::add_trigger_event(const bool enter, const erhe::physics::Trigger_event& event)
{
    auto label = [](erhe::physics::IRigid_body* rigid_body) -> const char* {
        return (rigid_body != nullptr) ? rigid_body->get_debug_label() : "<null>";
    };
    ++m_trigger_event_counter;
    if (m_trigger_event_log.size() >= s_max_trigger_event_log_entries) {
        m_trigger_event_log.pop_front();
    }
    m_trigger_event_log.push_back(
        fmt::format(
            "{} {} '{}' {} '{}'",
            m_trigger_event_counter,
            enter ? "enter" : "exit",
            label(event.sensor),
            enter ? "<-" : "->",
            label(event.other)
        )
    );
}

auto Scene_root::get_trigger_event_log() const -> const std::deque<std::string>&
{
    return m_trigger_event_log;
}

auto Scene_root::get_trigger_event_count() const -> uint64_t
{
    return m_trigger_event_counter;
}

void Scene_root::clear_trigger_event_log()
{
    m_trigger_event_log.clear();
}

auto Scene_root::get_raytrace_scene() -> erhe::raytrace::IScene&
{
    ERHE_VERIFY(m_raytrace_scene);
    return *m_raytrace_scene.get();
}

auto Scene_root::get_scene() -> erhe::scene::Scene&
{
    ERHE_VERIFY(m_scene);
    return *m_scene.get();
}

auto Scene_root::get_scene() const -> const erhe::scene::Scene&
{
    ERHE_VERIFY(m_scene);
    return *m_scene.get();
}

auto Scene_root::get_scene_item() -> std::shared_ptr<erhe::scene::Scene>
{
    return m_scene;
}

auto Scene_root::get_name() const -> const std::string&
{
    ERHE_VERIFY(m_scene);
    return m_scene->get_name();
}

auto Scene_root::get_source_path() const -> const std::filesystem::path&
{
    return m_source_path;
}

auto c_str(const Scene_source_format format) -> const char*
{
    switch (format) {
        case Scene_source_format::none: return "none";
        case Scene_source_format::gltf: return "gltf";
        case Scene_source_format::usd:  return "usd";
        default:                        return "none";
    }
}

auto Scene_root::get_source_format() const -> Scene_source_format
{
    return m_source_format;
}

auto Scene_root::get_usd_dome_lights() const -> const std::vector<Usd_dome_light_record>&
{
    return m_usd_dome_lights;
}

void Scene_root::set_usd_dome_lights(std::vector<Usd_dome_light_record>&& dome_lights)
{
    m_usd_dome_lights = std::move(dome_lights);
}

auto Scene_root::get_usd_sublayers() const -> const std::vector<std::string>&
{
    return m_usd_sublayers;
}

void Scene_root::set_usd_sublayers(std::vector<std::string>&& sublayers)
{
    m_usd_sublayers = std::move(sublayers);
}

auto Scene_root::get_usd_time_codes() const -> const Usd_time_code_record&
{
    return m_usd_time_codes;
}

void Scene_root::set_usd_time_codes(const Usd_time_code_record& time_codes)
{
    m_usd_time_codes = time_codes;
}

void Scene_root::set_source_path(const std::filesystem::path& path, const Scene_source_format format)
{
    // R2.2: the record belongs to the source file it was read from or written into.
    const std::filesystem::path path_key = make_asset_path_key(path);
    if (path_key != m_source_path) {
        m_editor_asset_record.clear();
    }
    m_source_path   = path_key;
    m_source_format = format;
    // R5.3: the scene's container record follows the source path (first
    // save binds it, save-as re-homes it). The open paths call this before
    // register_to_editor_scenes(); the record then picks the path up at
    // registration instead.
    if (m_is_registered && (m_app_scenes != nullptr)) {
        m_app_scenes->notify_scene_source_path_changed(*this);
    }
}

void Scene_root::set_prepared_asset(const std::shared_ptr<Prepared_asset>& prepared_asset)
{
    m_prepared_asset = prepared_asset;
}

auto Scene_root::get_prepared_asset() const -> const std::shared_ptr<Prepared_asset>&
{
    return m_prepared_asset;
}

auto Scene_root::is_prepared_run() const -> bool
{
    return static_cast<bool>(m_prepared_asset);
}

void Scene_root::set_editor_asset_record(const std::filesystem::path& path)
{
    m_editor_asset_record = path;
}

auto Scene_root::get_editor_asset_record() const -> const std::filesystem::path&
{
    return m_editor_asset_record;
}

void Scene_root::add_unresolved_source(const std::filesystem::path& path)
{
    if (std::find(m_unresolved_sources.begin(), m_unresolved_sources.end(), path) == m_unresolved_sources.end()) {
        m_unresolved_sources.push_back(path);
    }
}

auto Scene_root::get_unresolved_sources() const -> const std::vector<std::filesystem::path>&
{
    return m_unresolved_sources;
}

void Scene_root::set_prepared_status(const std::shared_ptr<const Prepared_status_report>& status, const std::string& error)
{
    m_prepared_keys->on_status_job_finished(status, error);
}

void Scene_root::mark_prepared_status_pending()
{
    m_prepared_keys->on_status_job_queued();
}

auto Scene_root::get_prepared_status() const -> const std::shared_ptr<const Prepared_status_report>&
{
    return m_prepared_keys->get_status();
}

auto Scene_root::get_prepared_status_error() const -> const std::string&
{
    return m_prepared_keys->get_error();
}

auto Scene_root::is_prepared_status_pending() const -> bool
{
    return m_prepared_keys->is_pending();
}

auto Scene_root::is_prepared_status_stale() const -> bool
{
    return m_prepared_keys->is_stale();
}

auto Scene_root::get_prepared_keys() -> Prepared_keys&
{
    return *m_prepared_keys;
}

auto Scene_root::get_world_space_form() -> World_space_form&
{
    return *m_world_space_form;
}

auto Scene_root::get_world_space_form() const -> const World_space_form&
{
    return *m_world_space_form;
}

#if defined(ERHE_USE_DETOUR)
auto Scene_root::get_navigation() -> Scene_navigation&
{
    return *m_navigation;
}

auto Scene_root::get_navigation() const -> const Scene_navigation&
{
    return *m_navigation;
}
#endif

void Scene_root::on_navigation_mesh_changed()
{
    // The characters live from the constructor to after the destructor's navigation clear, its last change.
    m_scene_characters->on_navigation_mesh_changed();
}

void Scene_root::on_export_settings_changed()
{
    m_world_space_form->get_validity().on_export_settings_changed(make_world_space_settings_signature(m_scene_settings.export_settings));
    with_navigation(*this, [this](auto& navigation) { navigation.on_export_settings_changed(m_scene_settings.export_settings); });
    m_prepared_keys->on_change(Prepared_key_change::settings);
    m_scene_characters->on_navigation_settings_changed();
}

auto get_scene_play_refusal(const Scene_root& scene_root, const std::string_view action) -> std::string
{
    if (!scene_root.get_scene_play().is_playing()) {
        return {};
    }
    return fmt::format(
        "{} of '{}' refused: the scene is playing; stop or revert the play first",
        action,
        scene_root.get_name()
    );
}

auto get_prepared_run_refusal(const Scene_root& scene_root, const std::string_view action) -> std::string
{
    if (!scene_root.is_prepared_run()) {
        return {};
    }
    return fmt::format(
        "{} of '{}' refused: the scene is a prepared run of '{}', which holds no source data; edits last for this session only (open the source asset to save or export)",
        action,
        scene_root.get_name(),
        erhe::file::to_string(scene_root.get_prepared_asset()->get_path())
    );
}

auto get_export_settings_refusal(const Scene_root& scene_root, const std::string_view action) -> std::string
{
    if (scene_root.get_scene_settings().export_settings.has_value()) {
        return {};
    }
    return fmt::format(
        "{} of '{}' refused: the scene has no export settings - add them (Properties > Export > Add Export Settings, or MCP set_scene_settings with an export_settings object)",
        action,
        scene_root.get_name()
    );
}

auto get_export_refusal(const Scene_root& scene_root, const std::string_view action) -> std::string
{
    const std::string prepared_run_refusal = get_prepared_run_refusal(scene_root, action);
    if (!prepared_run_refusal.empty()) {
        return prepared_run_refusal;
    }
    if (scene_root.get_source_format() == Scene_source_format::usd) {
        return fmt::format("{} of '{}' refused: the scene is USD-backed, and Export covers glTF-backed scenes only (it has no editor asset)", action, scene_root.get_name());
    }
    if (scene_root.get_source_path().empty()) {
        return fmt::format("{} of '{}' refused: the scene has no source file yet - save it first (its editor asset is made beside the file)", action, scene_root.get_name());
    }
    return get_export_settings_refusal(scene_root, action);
}

auto Scene_root::get_scene_settings() -> Scene_settings&
{
    return m_scene_settings;
}

auto Scene_root::get_scene_settings() const -> const Scene_settings&
{
    return m_scene_settings;
}

auto Scene_root::get_render_snapshot_slot(const uint64_t frame_index, const std::size_t frames_in_flight) -> Render_snapshot_slot&
{
    erhe::utility::Thread_roles::assert_main_thread();
    ERHE_VERIFY(frames_in_flight > 0);
    if (m_render_snapshot_slots.empty()) {
        m_render_snapshot_slots.resize(frames_in_flight);
        for (Render_snapshot_slot& slot : m_render_snapshot_slots) {
            slot.light_set = std::make_unique<erhe::scene_renderer::Light_set>();
        }
    }
    ERHE_VERIFY(m_render_snapshot_slots.size() == frames_in_flight);
    return m_render_snapshot_slots[frame_index % frames_in_flight];
}

void Scene_root::update_wind()
{
    erhe::utility::Thread_roles::assert_main_thread();
    const Wind_config& wind = m_scene_settings.wind;
    m_wind_parameters = erhe::scene_renderer::Wind_parameters{};
    if (wind.enabled) {
        // At most the top of the Wind_config ranges.
        const float heading    = glm::radians(wind.direction_deg);
        const float speed      = std::clamp(wind.speed,      0.0f, erhe::scene::c_wind_bound_speed);
        const float turbulence = std::clamp(wind.turbulence, 0.0f, erhe::scene::c_wind_bound_turbulence);
        const float gust_strength = std::clamp(wind.gust_strength, 0.0f, erhe::scene::c_wind_bound_gust_strength);
        const float gust_size     = std::clamp(wind.gust_size, erhe::scene_renderer::c_wind_gust_min_size, erhe::scene_renderer::c_wind_gust_max_size);
        const glm::vec2 heading_xz{std::cos(heading), std::sin(heading)};
        m_wind_parameters.wind = glm::vec4{heading_xz.x * speed, 0.0f, heading_xz.y * speed, turbulence};
        erhe::scene_renderer::set_wind_spectra(m_wind_parameters, speed);
        erhe::scene_renderer::set_wind_gusts(m_wind_parameters, gust_strength, gust_size);
        erhe::scene_renderer::set_wind_leaf_waves(m_wind_parameters, heading_xz, speed);
    }
    // The render bounds of the swaying meshes follow the wind they are drawn with, from this change on.
    const erhe::scene::Wind_bound wind_bound = erhe::scene_renderer::get_wind_bound(m_wind_parameters);
    if (wind_bound == m_scene->get_wind_bound()) {
        return;
    }
    m_scene->set_wind_bound(wind_bound);
    if (!m_draw_list_scene) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{item_host_mutex};
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : m_scene->get_mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : layer->meshes) {
            if (mesh->get_wind_response().has_value()) {
                m_draw_list_scene->enqueue_bounds_update(mesh);
            }
        }
    }
}

void Scene_root::advance_wind(const int64_t wind_time_ns)
{
    erhe::utility::Thread_roles::assert_main_thread();
    // The first frame of the scene starts the advection; paused time gives dt = 0.
    const double dt_s = m_wind_advection_time_ns.has_value()
        ? (static_cast<double>(wind_time_ns - m_wind_advection_time_ns.value()) * 1.0e-9)
        : 0.0;
    m_wind_advection_time_ns = wind_time_ns;
    erhe::scene_renderer::advance_wind_advection(m_wind_advection, m_wind_parameters, dt_s);
}

void Scene_root::capture_render_settings(const int64_t wind_time_ns, Scene_render_settings& out) const
{
    out.sky                = m_scene_settings.sky;
    out.wind_parameters    = m_wind_parameters;
    out.wind_parameters.wind_time = erhe::scene_renderer::make_wind_time(static_cast<double>(wind_time_ns) * 1.0e-9);
    erhe::scene_renderer::set_wind_advection_phases(out.wind_parameters, m_wind_advection);
    out.shadow_frustum_fit = m_scene_settings.shadow_frustum_fit;
    out.clear_color        = m_scene_settings.clear_color;
    const erhe::scene::Scene& scene = get_scene();
    const std::vector<std::shared_ptr<erhe::scene::Camera>>& cameras = scene.get_cameras();
    out.has_trace_camera = !cameras.empty();
    if (!cameras.empty()) {
        out.trace_camera.capture(*cameras.front());
    }
    out.ambient_light      = scene.get_ambient_light();
    out.has_lit_content    = !m_layers.content()->meshes.empty() || m_geometry_graph_mesh_system->has_sdf_raymarch_entries();

    // The sky's sun direction from the last directional light (erhe stores
    // a directional light's direction as world_from_node * +Z, the
    // direction from the surface toward the light, which is the toward-sun
    // direction the atmosphere wants).
    const std::vector<std::shared_ptr<erhe::scene::Light>>& lights = m_layers.light()->lights;
    out.has_lights    = !lights.empty();
    out.has_sun_light = false;
    for (const std::shared_ptr<erhe::scene::Light>& light : lights) {
        if (!light || (light->get_light_type() != erhe::scene::Light_type::directional)) {
            continue;
        }
        const glm::vec3 to_light  = glm::vec3{light->world_from_node() * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f}};
        const float     length_sq = glm::dot(to_light, to_light);
        if (length_sq > 1e-8f) {
            out.has_sun_light = true;
            out.sun_direction = glm::normalize(to_light);
        }
    }
}

void Scene_root::resolve_light_set(
    Render_snapshot_slot&                           slot,
    const erhe::scene_renderer::Light_count_limits& light_count_limits,
    const std::size_t                               light_array_capacity
)
{
    // A light hook since this slot's last resolve invalidates its layout;
    // the sets of the other frames in flight re-resolve at their own turn.
    uint64_t invalidation_serial = 0;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_light_invalidation_mutex};
        invalidation_serial = m_light_invalidation_serial;
    }
    if (slot.light_set_serial != invalidation_serial) {
        slot.light_set->invalidate();
        slot.light_set_serial = invalidation_serial;
    }
    slot.light_set->resolve(m_layers.light()->lights, light_count_limits, light_array_capacity);
}

void Scene_root::snapshot_render_settings(
    const Render_settings& render_settings,
    const int64_t          wind_time_ns,
    const uint64_t         frame_index,
    const std::size_t      frames_in_flight
)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    // The frame's slot: the render phase of another frame in flight reads
    // its own.
    Render_snapshot_slot& slot = get_render_snapshot_slot(frame_index, frames_in_flight);
    advance_wind(wind_time_ns);
    capture_render_settings(wind_time_ns, slot.render_settings);

    // The lights: the resolved set under the active graphics preset's per
    // light type limits (the shadow limits are also what the shadow node
    // sized its maps from), with every slot's copy refreshed.
    // render_settings.max_light_count is the renderer configuration's light
    // array capacity, the one Light_interface was created with.
    const std::size_t light_array_capacity = static_cast<std::size_t>(std::max(0, render_settings.max_light_count));
    resolve_light_set(slot, get_light_count_limits(render_settings.graphics_preset, render_settings.max_light_count), light_array_capacity);
    slot.frame_index = frame_index;

    // The skins' joints as posed by this frame's transforms, into the
    // frame's slot: the render phase of another frame in flight reads its
    // own. capture() also assigns each skin's joint slot, which
    // publish_draw_lists() bakes into the draw list records next.
    if (m_render_joint_poses_slots.empty()) {
        m_render_joint_poses_slots.resize(frames_in_flight);
    }
    ERHE_VERIFY(m_render_joint_poses_slots.size() == frames_in_flight);
    Joint_poses_slot& joint_poses_slot = m_render_joint_poses_slots[frame_index % frames_in_flight];
    joint_poses_slot.poses.capture(get_scene().get_skins());
    joint_poses_slot.frame_index = frame_index;
    joint_poses_slot.captured    = true;
}

auto Scene_root::snapshot_preview_render_settings(
    const Editor_settings_config&                   editor_settings,
    const erhe::scene_renderer::Light_count_limits& light_count_limits,
    const std::size_t                               light_array_capacity,
    const uint64_t                                  frame_index,
    const std::size_t                               frames_in_flight
) -> const erhe::scene_renderer::Light_set&
{
    ERHE_PROFILE_FUNCTION();
    Render_snapshot_slot& slot = get_render_snapshot_slot(frame_index, frames_in_flight);
    // A preview root is never registered, so its wind stays zero (rest pose).
    capture_render_settings(0, slot.render_settings);
    // A preview is no scene of the user's: it follows the editor settings.
    slot.render_settings.sky                = editor_settings.sky;
    slot.render_settings.shadow_frustum_fit = editor_settings.shadow_frustum_fit;
    slot.render_settings.clear_color        = editor_settings.clear_color;
    resolve_light_set(slot, light_count_limits, light_array_capacity);
    slot.frame_index = frame_index;
    return *slot.light_set;
}

auto Scene_root::get_render_joint_poses(const uint64_t frame_index) const -> std::span<const erhe::scene_renderer::Joint_pose>
{
    if (m_render_joint_poses_slots.empty()) {
        // Never prepared by the frame loop: a preview root (no skins).
        return {};
    }
    const Joint_poses_slot& slot = m_render_joint_poses_slots[frame_index % m_render_joint_poses_slots.size()];
    // The prepare phase of this frame captured the slot (and the prepare
    // phase of no later frame has reused it yet).
    ERHE_VERIFY(slot.captured && (slot.frame_index == frame_index));
    return slot.poses.get_poses();
}

auto Scene_root::get_render_settings(const uint64_t frame_index) const -> const Scene_render_settings&
{
    ERHE_VERIFY(!m_render_snapshot_slots.empty());
    const Render_snapshot_slot& slot = m_render_snapshot_slots[frame_index % m_render_snapshot_slots.size()];
    // The calling role's frame made the copy, and no later frame has
    // reused the slot yet.
    ERHE_VERIFY(slot.frame_index == frame_index);
    return slot.render_settings;
}

auto Scene_root::get_variant_table() -> Variant_table&
{
    return m_variant_table;
}

auto Scene_root::get_variant_table() const -> const Variant_table&
{
    return m_variant_table;
}

auto Scene_root::select_variant(
    App_context&              context,
    const Variant_set_key&    key,
    const std::string&        variant_name,
    const Variant_switch_mode mode
) -> std::string
{
    const std::shared_ptr<Operation> operation = make_select_variant_operation(
        shared_from_this(), key, variant_name
    );
    if (!operation) {
        return fmt::format(
            "scene '{}' has no variant '{}' in set '{}' on '{}'",
            get_name(), variant_name, key.set_name, key.prim_path
        );
    }
    if (mode == Variant_switch_mode::undoable) {
        if (context.operation_stack == nullptr) {
            return "no operation stack";
        }
        context.operation_stack->queue(operation);
    } else {
        operation->execute(context);
    }
    return std::string{};
}

void Scene_root::apply_variant_selections(App_context& context)
{
    // The file's own selection is already applied by the importer; only an
    // entry that names a different variant has anything to do.
    // A COPY: applying a selection rewrites m_scene_settings.variant_selections.
    std::vector<Variant_selection> selections = m_scene_settings.variant_selections;
    // Outer before inner: a switch of a set applies what the block it selects
    // declares, so an entry naming a nested set has to be applied after the
    // entry naming the set that carries its block - otherwise the outer switch
    // applies the nested set's file selection over the entry's.
    const auto nesting_depth = [this](const Variant_selection& selection) -> std::size_t {
        const Variant_set* set = m_variant_table.find(
            Variant_set_key{
                .prim_path              = selection.prim_path,
                .set_name               = selection.set_name,
                .enclosing_set_name     = selection.enclosing_set_name,
                .enclosing_variant_name = selection.enclosing_variant_name
            }
        );
        std::size_t depth = 0;
        while ((set != nullptr) && !set->enclosing_set_name.empty() && (depth <= m_variant_table.get_sets().size())) {
            set = m_variant_table.find_enclosing_set(*set);
            ++depth;
        }
        return depth;
    };
    std::stable_sort(
        selections.begin(),
        selections.end(),
        [&nesting_depth](const Variant_selection& lhs, const Variant_selection& rhs) {
            return nesting_depth(lhs) < nesting_depth(rhs);
        }
    );
    for (const Variant_selection& selection : selections) {
        const Variant_set_key key{
            .prim_path              = selection.prim_path,
            .set_name               = selection.set_name,
            .enclosing_set_name     = selection.enclosing_set_name,
            .enclosing_variant_name = selection.enclosing_variant_name
        };
        const Variant_set* const set = m_variant_table.find(key);
        if (set == nullptr) {
            log_scene->warn(
                "scene '{}': variant selection '{}' names set '{}' on '{}', which the scene does not carry",
                get_name(), selection.variant_name, selection.set_name, selection.prim_path
            );
            continue;
        }
        if (set->selected == selection.variant_name) {
            continue;
        }
        const std::string error = select_variant(context, key, selection.variant_name, Variant_switch_mode::immediate);
        if (!error.empty()) {
            log_scene->warn("scene '{}': {}", get_name(), error);
        }
    }
}

auto Scene_root::get_scene_id() -> const std::string&
{
    if (m_scene_settings.scene_id.empty()) {
        // Creation timestamp (UTC, second granularity - human-readable
        // provenance) + 64 random bits (uniqueness).
        const auto now = std::chrono::system_clock::now();
        const std::time_t now_time = std::chrono::system_clock::to_time_t(now);
        std::tm utc{};
#if defined(_WIN32)
        gmtime_s(&utc, &now_time);
#else
        gmtime_r(&now_time, &utc);
#endif
        std::random_device device;
        const uint64_t random_bits = (static_cast<uint64_t>(device()) << 32) ^ static_cast<uint64_t>(device());
        m_scene_settings.scene_id = fmt::format(
            "{:04}{:02}{:02}-{:02}{:02}{:02}-{:016x}",
            utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
            utc.tm_hour, utc.tm_min, utc.tm_sec,
            random_bits
        );
        log_scene->info("Scene '{}' assigned scene_id {}", get_name(), m_scene_settings.scene_id);
    }
    return m_scene_settings.scene_id;
}

namespace {

// True when the camera reached the scene as the interior of a prefab
// instance rather than being scene content of its own. A camera under a
// glTF import wrapper is scene content: the import placed it in this
// scene, where it is edited, saved and undone like any other node.
auto is_content_embedded_camera(const erhe::scene::Camera& camera) -> bool
{
    for (const erhe::scene::Node* node = &camera; node != nullptr; node = node->get_parent_node().get()) {
        if (is_instance_carrier(*node)) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

auto get_selectable_cameras(const erhe::scene::Scene& scene) -> std::vector<std::shared_ptr<erhe::scene::Camera>>
{
    std::vector<std::shared_ptr<erhe::scene::Camera>> cameras;
    for (const std::shared_ptr<erhe::scene::Camera>& camera : scene.get_cameras()) {
        if (!is_content_embedded_camera(*camera)) {
            cameras.push_back(camera);
        }
    }
    if (cameras.empty()) {
        cameras = scene.get_cameras();
    }
    return cameras;
}

auto get_hosting_scene_root(const erhe::Item_base* const item) -> std::shared_ptr<Scene_root>
{
    if (item == nullptr) {
        return {};
    }
    erhe::Item_host* const host       = item->get_item_host();
    Scene_root* const      scene_root = dynamic_cast<Scene_root*>(host);
    if (scene_root == nullptr) {
        return {};
    }
    return scene_root->shared_from_this();
}

auto has_physics_world(const erhe::Item_host* const item_host) -> bool
{
    const Scene_root* const scene_root = dynamic_cast<const Scene_root*>(item_host);
    return (scene_root != nullptr) && scene_root->has_physics_world();
}

auto get_navigation_seed_point(const Scene_root& scene_root, const erhe::scene::Node& node) -> glm::vec3
{
    const std::shared_ptr<erhe::scene::Node> root = scene_root.get_scene().get_root_node();
    const glm::mat4 root_from_world = root ? glm::inverse(root->world_from_node()) : glm::mat4{1.0f};
    return glm::vec3{root_from_world * node.world_from_node() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
}

void get_navigation_seed_points(const Scene_root& scene_root, std::vector<glm::vec3>& out_points)
{
    out_points.clear();
    static thread_local std::vector<std::shared_ptr<erhe::scene::Node>> seed_nodes;
    scene_root.get_navigation_seed_nodes(seed_nodes);
    for (const std::shared_ptr<erhe::scene::Node>& node : seed_nodes) {
        out_points.push_back(get_navigation_seed_point(scene_root, *node));
    }
    seed_nodes.clear();
}

void notify_navigation_seed_changed(const std::shared_ptr<erhe::Item_base>& item)
{
    const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
    if (!node) {
        return;
    }
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(node->get_item_host());
    if (scene_root != nullptr) {
        scene_root->on_navigation_seed_changed(node);
    }
}

auto Scene_root::camera_combo(
    const char*           label,
    erhe::scene::Camera*& selected_camera,
    const bool            nullptr_option
) const -> bool
{
    int selected_camera_index = 0;
    int index = 0;
    std::vector<const char*>          names;
    std::vector<erhe::scene::Camera*> cameras;
    if (nullptr_option || (selected_camera == nullptr)) {
        names.push_back("(none)");
        cameras.push_back(nullptr);
        ++index; // keep index in sync with the names / cameras entries
    }
    bool selected_present = (selected_camera == nullptr);
    const std::vector<std::shared_ptr<erhe::scene::Camera>> scene_cameras = get_selectable_cameras(get_scene());
    for (const auto& camera : scene_cameras) {
        names.push_back(camera->get_name().c_str());
        cameras.push_back(camera.get());
        if (selected_camera == camera.get()) {
            selected_camera_index = index;
            selected_present = true;
        }
        ++index;
    }
    // The current selection can be a content-embedded camera (not offered
    // above, e.g. set programmatically); keep it listed so the combo
    // reflects the actual selection.
    if (!selected_present) {
        names.push_back(selected_camera->get_name().c_str());
        cameras.push_back(selected_camera);
        selected_camera_index = index;
        ++index;
    }

    const bool camera_changed =
        ImGui::Combo(
            label,
            &selected_camera_index,
            names.data(),
            static_cast<int>(names.size()),
            static_cast<int>(names.size())
        ) &&
        (selected_camera != cameras[selected_camera_index]);
    if (camera_changed) {
        selected_camera = cameras[selected_camera_index];
    }
    return camera_changed;
}

auto Scene_root::camera_combo(
    const char*                           label,
    std::shared_ptr<erhe::scene::Camera>& selected_camera,
    const bool                            nullptr_option
) const -> bool
{
    int selected_camera_index = 0;
    int index = 0;
    std::vector<const char*> names;
    std::vector<std::shared_ptr<erhe::scene::Camera>> cameras;
    if (nullptr_option || (selected_camera == nullptr)) {
        names.push_back("(none)");
        cameras.push_back(nullptr);
        ++index; // keep index in sync with the names / cameras entries
    }
    bool selected_present = (selected_camera == nullptr);
    const std::vector<std::shared_ptr<erhe::scene::Camera>> scene_cameras = get_selectable_cameras(get_scene());
    for (const auto& camera : scene_cameras) {
        names.push_back(camera->get_name().c_str());
        cameras.push_back(camera);
        if (selected_camera == camera) {
            selected_camera_index = index;
            selected_present = true;
        }
        ++index;
    }
    // The current selection can be a content-embedded camera (not offered
    // above, e.g. set programmatically); keep it listed so the combo
    // reflects the actual selection.
    if (!selected_present) {
        names.push_back(selected_camera->get_name().c_str());
        cameras.push_back(selected_camera);
        selected_camera_index = index;
        ++index;
    }

    const bool camera_changed =
        ImGui::Combo(
            label,
            &selected_camera_index,
            names.data(),
            static_cast<int>(names.size()),
            static_cast<int>(names.size())
        ) &&
        (selected_camera != cameras[selected_camera_index]);
    if (camera_changed) {
        selected_camera = cameras[selected_camera_index];
    }
    return camera_changed;
}

auto Scene_root::camera_combo(
    const char*                         label,
    std::weak_ptr<erhe::scene::Camera>& selected_camera,
    const bool                          nullptr_option
) const -> bool
{
    int selected_camera_index = 0;
    int index = 0;
    std::vector<const char*> names;
    std::vector<std::weak_ptr<erhe::scene::Camera>> cameras;
    const std::shared_ptr<erhe::scene::Camera> selected = selected_camera.lock();
    if (nullptr_option || !selected) {
        names.push_back("(none)");
        cameras.push_back({});
        ++index; // keep index in sync with the names / cameras entries
    }
    bool selected_present = !selected;
    const std::vector<std::shared_ptr<erhe::scene::Camera>> scene_cameras = get_selectable_cameras(get_scene());
    for (const auto& camera : scene_cameras) {
        names.push_back(camera->get_name().c_str());
        cameras.push_back(camera);
        if (selected == camera) {
            selected_camera_index = index;
            selected_present = true;
        }
        ++index;
    }
    // The current selection can be a content-embedded camera (not offered
    // above, e.g. set programmatically); keep it listed so the combo
    // reflects the actual selection.
    if (!selected_present) {
        names.push_back(selected->get_name().c_str());
        cameras.push_back(selected);
        selected_camera_index = index;
        ++index;
    }

    const bool camera_changed =
        ImGui::Combo(
            label,
            &selected_camera_index,
            names.data(),
            static_cast<int>(names.size()),
            static_cast<int>(names.size())
        ) &&
        (selected_camera.lock() != cameras[selected_camera_index].lock());
    if (camera_changed) {
        selected_camera = cameras[selected_camera_index];
    }
    return camera_changed;
}

void Scene_root::update_pointer_for_rendertarget_meshes(Scene_view* scene_view)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock(m_rendertarget_meshes_mutex);

    for (const auto& rendertarget_mesh : m_rendertarget_meshes) {
        rendertarget_mesh->update_pointer(scene_view);
    }
}

void Scene_root::sync_library_materials()
{
    if (!m_library_materials_changed) {
        return;
    }
    m_library_materials_changed = false;
    if (!m_content_library) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = m_content_library->get_all<erhe::primitive::Material>();
    m_material_set.sync_library(materials);
    // The two sets are independent: a material normally holds a different slot in each.
    if (m_draw_list_scene) {
        m_draw_list_scene->get_material_set().sync_library(materials);
    }
}

auto Scene_root::get_content_library() const -> std::shared_ptr<Content_library>
{
    return m_content_library;
}

void Scene_root::register_prim(const std::shared_ptr<erhe::Typed>& prim)
{
    if (m_content_library) {
        m_content_library->register_prim(prim);
    }
    if (erhe::is<erhe::primitive::Material>(prim.get())) {
        m_library_materials_changed = true;
    }
    const std::shared_ptr<Joint> joint = std::dynamic_pointer_cast<Joint>(prim);
    if (joint && m_joint_system) {
        m_joint_system->register_joint(joint);
    }
    if (m_scene_exclusivity && erhe::is<erhe::scene::Animation>(prim.get())) {
        m_scene_exclusivity->mark_stale();
    }
}

void Scene_root::unregister_prim(const std::shared_ptr<erhe::Typed>& prim)
{
    if (m_content_library) {
        m_content_library->unregister_prim(prim);
    }
    if (erhe::is<erhe::primitive::Material>(prim.get())) {
        m_library_materials_changed = true;
    }
    const std::shared_ptr<Joint> joint = std::dynamic_pointer_cast<Joint>(prim);
    if (joint && m_joint_system) {
        m_joint_system->unregister_joint(joint);
    }
    if (m_scene_exclusivity && erhe::is<erhe::scene::Animation>(prim.get())) {
        m_scene_exclusivity->mark_stale();
    }
}

void Scene_root::on_prim_moved(erhe::Typed& prim)
{
    // Only a physics-bound node meets the channels above it, so no other move changes a conflict.
    if (m_scene_exclusivity && (find_physics_bound_node(prim) != nullptr)) {
        m_scene_exclusivity->mark_stale();
    }
    erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(&prim);
    if (m_schematic_shown_system && (node != nullptr)) {
        m_schematic_shown_system->refresh(*node);
    }
}

void Scene_root::sanity_check()
{
    m_scene->sanity_check();
}

}
