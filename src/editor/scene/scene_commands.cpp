#include "scene/scene_commands.hpp"
#include "editor_item_bits.hpp"

#include "config/generated/make_mesh_args.hpp"
#include "config/generated/graphics_preset_entry.hpp"

#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "app_windows.hpp"
#include "assets/asset_manager.hpp"
#include "content_library/content_library.hpp"
#include "content_library/material_library.hpp"
#include "content_library/style.hpp"
#include "editor_log.hpp"
#include "game/character_properties.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "windows/item_tree_window.hpp"
#include "items.hpp"
#include "operations/compound_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "operations/operation_stack.hpp"
#include "mesh_rendertarget_view.hpp"
#include "rendertarget_mesh.hpp"
#include "rendertarget_imgui_host.hpp"
#include "scene/collision_shape_from_mesh.hpp"
#include "scene/joint.hpp"
#include "scene/item_lookup.hpp"
#include "scene/node_physics.hpp"
#include "scene/rig_properties.hpp"
#include "scene/scene_builder.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "texture_graph/bake_compression.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "tools/selection_tool.hpp"
#include "windows/viewport_window.hpp"
#include "windows/window_placement.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <unordered_map>
#include <unordered_set>


namespace editor {

using erhe::Item_flags;

#pragma region Command

Create_new_scene_command::Create_new_scene_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_scene"}
    , m_context{context}
{
}

auto Create_new_scene_command::try_call() -> bool
{
    // Menu commands run inside ImGui window iteration, where the new scene's
    // ImGui windows (browser, viewport) must not be registered. Queue the
    // creation; the message bus pump dispatches it outside ImGui iteration.
    m_context.app_message_bus->create_scene.queue_message(Create_scene_message{});
    return true;
}

Add_default_scene_command::Add_default_scene_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_default_scene"}
    , m_context{context}
{
}

auto Add_default_scene_command::try_call() -> bool
{
    if (m_context.operation_stack->refuse_during_play("Add default scene")) {
        return false;
    }
    m_context.app_message_bus->add_default_scene.queue_message(Add_default_scene_message{});
    return true;
}

Create_new_camera_command::Create_new_camera_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_camera"}
    , m_context{context}
{
}

auto Create_new_camera_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_camera().operator bool();
}

Create_new_xform_command::Create_new_xform_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_xform"}
    , m_context{context}
{
}

auto Create_new_xform_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_xform().operator bool();
}

Create_new_scope_command::Create_new_scope_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_scope"}
    , m_context{context}
{
}

auto Create_new_scope_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_scope().operator bool();
}

Create_new_curve_command::Create_new_curve_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_curve"}
    , m_context{context}
{
}

auto Create_new_curve_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_curve().operator bool();
}

Create_new_light_command::Create_new_light_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_light"}
    , m_context{context}
{
}

auto Create_new_light_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_light().operator bool();
}

Create_new_rendertarget_command::Create_new_rendertarget_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_rendertarget"}
    , m_context{context}
{
}

auto Create_new_rendertarget_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_rendertarget().operator bool();
}

Create_new_joint_command::Create_new_joint_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.create_new_joint"}
    , m_context{context}
{
}

auto Create_new_joint_command::try_call() -> bool
{
    return m_context.scene_commands->create_new_joint().operator bool();
}

Add_cameras_command::Add_cameras_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_cameras"}
    , m_context{context}
{
}

auto Add_cameras_command::try_call() -> bool
{
    return m_context.scene_builder->add_cameras(m_args);
}

void Add_cameras_command::apply_args(const Add_cameras_args& args)
{
    m_args = args;
}

Add_room_command::Add_room_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_room"}
    , m_context{context}
{
}

auto Add_room_command::try_call() -> bool
{
    return m_context.scene_builder->add_room(m_args);
}

void Add_room_command::apply_args(const Add_room_args& args)
{
    m_args = args;
}

Add_lights_command::Add_lights_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_lights"}
    , m_context{context}
{
}

auto Add_lights_command::try_call() -> bool
{
    return m_context.scene_builder->add_lights(m_args);
}

void Add_lights_command::apply_args(const Add_lights_args& args)
{
    // The shadow-light clamp lives in Scene_builder::add_lights so
    // callers that bypass apply_args (key bindings, MCP, UI buttons)
    // see the same clamp. apply_args used to clamp here too; that
    // duplicate path was removed to keep a single source of truth.
    m_args = args;
}

Add_platonic_solids_command::Add_platonic_solids_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_platonic_solids"}
    , m_context{context}
{
}

auto Add_platonic_solids_command::try_call() -> bool
{
    return m_context.scene_builder->add_platonic_solids(m_make_mesh_config);
}

void Add_platonic_solids_command::set_make_mesh_config(const Make_mesh_config& config)
{
    m_make_mesh_config = config;
}

void Add_platonic_solids_command::apply_args(const Make_mesh_args& args)
{
    m_make_mesh_config = Make_mesh_config{};
    m_make_mesh_config.instance_count = args.instance_count;
    m_make_mesh_config.instance_gap   = args.instance_gap;
    m_make_mesh_config.object_scale   = args.object_scale;
    m_make_mesh_config.detail         = args.detail;
    m_make_mesh_config.mass_scale     = args.mass_scale;
}

Add_johnson_solids_command::Add_johnson_solids_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_johnson_solids"}
    , m_context{context}
{
}

auto Add_johnson_solids_command::try_call() -> bool
{
    return m_context.scene_builder->add_johnson_solids(m_make_mesh_config);
}

void Add_johnson_solids_command::set_make_mesh_config(const Make_mesh_config& config)
{
    m_make_mesh_config = config;
}

void Add_johnson_solids_command::apply_args(const Make_mesh_args& args)
{
    m_make_mesh_config = Make_mesh_config{};
    m_make_mesh_config.instance_count = args.instance_count;
    m_make_mesh_config.instance_gap   = args.instance_gap;
    m_make_mesh_config.object_scale   = args.object_scale;
    m_make_mesh_config.detail         = args.detail;
    m_make_mesh_config.mass_scale     = args.mass_scale;
}

Add_curved_shapes_command::Add_curved_shapes_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_curved_shapes"}
    , m_context{context}
{
}

auto Add_curved_shapes_command::try_call() -> bool
{
    return m_context.scene_builder->add_curved_shapes(m_make_mesh_config);
}

void Add_curved_shapes_command::set_make_mesh_config(const Make_mesh_config& config)
{
    m_make_mesh_config = config;
}

void Add_curved_shapes_command::apply_args(const Make_mesh_args& args)
{
    m_make_mesh_config = Make_mesh_config{};
    m_make_mesh_config.instance_count = args.instance_count;
    m_make_mesh_config.instance_gap   = args.instance_gap;
    m_make_mesh_config.object_scale   = args.object_scale;
    m_make_mesh_config.detail         = args.detail;
    m_make_mesh_config.mass_scale     = args.mass_scale;
}

Add_chain_command::Add_chain_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_chain"}
    , m_context{context}
{
}

auto Add_chain_command::try_call() -> bool
{
    return m_context.scene_builder->add_torus_chain(m_make_mesh_config, true);
}

void Add_chain_command::set_make_mesh_config(const Make_mesh_config& config)
{
    m_make_mesh_config = config;
}

void Add_chain_command::apply_args(const Make_mesh_args& args)
{
    m_make_mesh_config = Make_mesh_config{};
    m_make_mesh_config.instance_count = args.instance_count;
    m_make_mesh_config.instance_gap   = args.instance_gap;
    m_make_mesh_config.object_scale   = args.object_scale;
    m_make_mesh_config.detail         = args.detail;
    m_make_mesh_config.mass_scale     = args.mass_scale;
}

Add_toruses_command::Add_toruses_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "scene.add_toruses"}
    , m_context{context}
{
}

auto Add_toruses_command::try_call() -> bool
{
    return m_context.scene_builder->add_torus_chain(m_make_mesh_config, false);
}

void Add_toruses_command::set_make_mesh_config(const Make_mesh_config& config)
{
    m_make_mesh_config = config;
}

void Add_toruses_command::apply_args(const Make_mesh_args& args)
{
    m_make_mesh_config = Make_mesh_config{};
    m_make_mesh_config.instance_count = args.instance_count;
    m_make_mesh_config.instance_gap   = args.instance_gap;
    m_make_mesh_config.object_scale   = args.object_scale;
    m_make_mesh_config.detail         = args.detail;
    m_make_mesh_config.mass_scale     = args.mass_scale;
}

Compress_graph_texture_command::Compress_graph_texture_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "texture_graph.compress"}
    , m_context{context}
{
}

auto Compress_graph_texture_command::try_call() -> bool
{
    const std::shared_ptr<Graph_texture> graph_texture = m_context.selection->get_last_selected<Graph_texture>();
    if (!graph_texture || (m_context.texture_graph_baker == nullptr) || (m_context.imgui_windows == nullptr)) {
        log_textures->warn("Compress Graph Texture: select a Graph Texture first");
        return false;
    }
    // Encoding records GPU work, which a menu (ImGui iteration) defers to the next frame start.
    const std::weak_ptr<Graph_texture> weak_graph_texture = graph_texture;
    m_context.imgui_windows->queue(
        [this, weak_graph_texture]() {
            const std::shared_ptr<Graph_texture> target = weak_graph_texture.lock();
            if (!target || !m_context.app_scenes->is_host_registered(target->get_item_host())) {
                return;
            }
            Bake_compression_report report{};
            m_context.texture_graph_baker->compress_graph_texture(*target, report);
            if (!report.error.empty()) {
                log_textures->warn("Compress Graph Texture '{}': {}", target->get_name(), report.error);
            }
        }
    );
    return true;
}
#pragma endregion Command

Scene_commands::Scene_commands(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus)
    : m_context                        {context}
    , m_create_new_scene_command       {commands, context}
    , m_add_default_scene_command      {commands, context}
    , m_create_new_camera_command      {commands, context}
    , m_create_new_xform_command  {commands, context}
    , m_create_new_scope_command       {commands, context}
    , m_create_new_curve_command       {commands, context}
    , m_create_new_light_command       {commands, context}
    , m_create_new_rendertarget_command{commands, context}
    , m_create_new_joint_command       {commands, context}
    , m_add_cameras_command            {commands, context}
    , m_add_room_command               {commands, context}
    , m_add_lights_command             {commands, context}
    , m_add_platonic_solids_command    {commands, context}
    , m_add_johnson_solids_command     {commands, context}
    , m_add_curved_shapes_command      {commands, context}
    , m_add_chain_command              {commands, context}
    , m_add_toruses_command            {commands, context}
    , m_compress_graph_texture_command {commands, context}
{
    commands.register_command   (&m_create_new_scene_command);
    commands.register_command   (&m_add_default_scene_command);
    commands.register_command   (&m_create_new_camera_command);
    commands.register_command   (&m_create_new_xform_command);
    commands.register_command   (&m_create_new_scope_command);
    commands.register_command   (&m_create_new_curve_command);
    commands.register_command   (&m_create_new_light_command);
    commands.register_command   (&m_create_new_rendertarget_command);
    commands.register_command   (&m_create_new_joint_command);
    commands.register_command   (&m_add_cameras_command);
    commands.register_command   (&m_add_room_command);
    commands.register_command   (&m_add_lights_command);
    commands.register_command   (&m_add_platonic_solids_command);
    commands.register_command   (&m_add_johnson_solids_command);
    commands.register_command   (&m_add_curved_shapes_command);
    commands.register_command   (&m_add_chain_command);
    commands.register_command   (&m_add_toruses_command);
    commands.register_command   (&m_compress_graph_texture_command);
    commands.bind_command_to_key(&m_create_new_xform_command,        erhe::window::Key_f3);
    commands.bind_command_to_key(&m_create_new_light_command,        erhe::window::Key_f4);
    commands.bind_command_to_key(&m_create_new_rendertarget_command, erhe::window::Key_f5);
    commands.bind_command_to_menu(&m_create_new_scene_command,        "Create.Scene");
    commands.bind_command_to_menu(&m_create_new_camera_command,       "Create.Camera");
    commands.bind_command_to_menu(&m_create_new_xform_command,   "Create.Xform");
    commands.bind_command_to_menu(&m_create_new_scope_command,        "Create.Scope");
    commands.bind_command_to_menu(&m_create_new_curve_command,        "Create.Curve");
    commands.bind_command_to_menu(&m_create_new_light_command,        "Create.Light");
    commands.bind_command_to_menu(&m_create_new_rendertarget_command, "Create.Rendertarget");
    commands.bind_command_to_menu(&m_create_new_joint_command,        "Create.Joint");
    commands.bind_command_to_menu(&m_compress_graph_texture_command,  "Edit.Compress Graph Texture");

    m_create_scene_subscription = app_message_bus.create_scene.subscribe(
        [this](Create_scene_message&) {
            if (!m_context.operation_stack->refuse_during_play("Create scene")) {
                create_new_scene();
            }
        }
    );
}

auto Scene_commands::get_add_default_scene_command() -> Add_default_scene_command&
{
    return m_add_default_scene_command;
}

auto Scene_commands::get_add_cameras_command() -> Add_cameras_command&
{
    return m_add_cameras_command;
}

auto Scene_commands::get_add_room_command() -> Add_room_command&
{
    return m_add_room_command;
}

auto Scene_commands::get_add_lights_command() -> Add_lights_command&
{
    return m_add_lights_command;
}

auto Scene_commands::get_add_platonic_solids_command() -> Add_platonic_solids_command&
{
    return m_add_platonic_solids_command;
}

auto Scene_commands::get_add_johnson_solids_command() -> Add_johnson_solids_command&
{
    return m_add_johnson_solids_command;
}

auto Scene_commands::get_add_curved_shapes_command() -> Add_curved_shapes_command&
{
    return m_add_curved_shapes_command;
}

auto Scene_commands::get_add_chain_command() -> Add_chain_command&
{
    return m_add_chain_command;
}

auto Scene_commands::get_add_toruses_command() -> Add_toruses_command&
{
    return m_add_toruses_command;
}

auto Scene_commands::get_scene_root(erhe::Hierarchy* parent) const -> Scene_root*
{
    if (parent != nullptr) {
        return static_cast<Scene_root*>(parent->get_item_host());
    }

    // The active scene replaces the old first-selected-item scan: it is the
    // deterministic, user-visible target scene (its getter already falls back
    // to the last hovered scene view's scene, then the single open scene).
    return m_context.selection->get_active_scene_root().get();
}

auto Scene_commands::get_scene_root(erhe::primitive::Material* material) const -> Scene_root*
{
    // The common path: a material in a scene's content library belongs to
    // that scene's container record (R5.6: materials are not hosted; the
    // manager records the defining scene). The active-scene fallback
    // remains for materials without a defining record (not yet inserted,
    // loaded containers' assets, shared prefab template resources).
    if ((material != nullptr) && (m_context.asset_manager != nullptr)) {
        const std::shared_ptr<Scene_root> defining_scene_root = m_context.asset_manager->get_defining_scene_root(*material);
        if (defining_scene_root) {
            return defining_scene_root.get();
        }
    }

    // See the Node* overload above.
    return m_context.selection->get_active_scene_root().get();
}

auto Scene_commands::create_new_scene() -> std::shared_ptr<Scene_root>
{
    // Name new scenes uniquely so they stay distinguishable in the Hierarchy
    // window and to the name-based MCP tools. Scenes can be closed in any
    // order, so probe for the lowest unused number instead of using the count.
    std::string scene_name;
    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = m_context.app_scenes->get_scene_roots();
    for (std::size_t number = 1; ; ++number) {
        scene_name = fmt::format("Scene {}", number);
        const bool name_in_use = std::any_of(
            scene_roots.begin(),
            scene_roots.end(),
            [&scene_name](const std::shared_ptr<Scene_root>& entry) {
                return entry->get_name() == scene_name;
            }
        );
        if (!name_in_use) {
            break;
        }
    }

    // The new scene gets its own content library. It starts empty, but is then
    // populated with the standard brushes copied from the Scene_builder
    // template library (where Scene_builder builds them at editor init) so the
    // scene can immediately be used to place content. Without this the Content
    // Library under the new scene has no brushes (#259). Each scene owns its
    // own Brush items (item host = the scene), while the expensive payload
    // (geometry, GPU buffers) is shared by reference -- see
    // copy_content_library_folder / Brush::make_shared_payload_copy.
    std::shared_ptr<Content_library> content_library = std::make_shared<Content_library>();
    if (m_context.scene_builder != nullptr) {
        const std::shared_ptr<Content_library> brush_source = m_context.scene_builder->get_content_library();
        if (brush_source) {
            std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{brush_source->mutex};
            copy_content_library(*brush_source, *content_library);
        }
    }
    // The default scene starts with a set of default materials (added at editor
    // init alongside the brushes). A brush cannot be placed without a material
    // in the scene's own content library -- the interactive Brush_tool and the
    // MCP place_brush both pick a material from it -- so give the new scene the
    // same default materials. These are fresh per-scene objects (unlike the
    // shared, read-only brushes) so material edits stay scene-local.
    add_default_materials(*content_library);
    add_default_physics_materials(*content_library);
    const bool enable_physics = m_context.editor_settings->scene.enable_physics;
    const Draw_list_scene_dependencies draw_list_dependencies = make_draw_list_scene_dependencies(m_context);
    std::shared_ptr<Scene_root> scene_root = std::make_shared<Scene_root>(
        m_context.app_message_bus,
        content_library,
        scene_name,
        enable_physics,
        &draw_list_dependencies,
        make_scene_root_material_set_create_info(m_context, "Scene forward material set")
    );
    reset_scene_settings_groups(scene_root->get_scene_settings(), *m_context.editor_settings);

    // The only scene content: a default camera matching the default scene's
    // "Camera A" (Scene_builder::make_camera with the Add_cameras_args
    // defaults). Added before the scene is registered / has a viewport, so no
    // other part can observe the scene camera-less; not routed through the
    // Operation_stack because the scene creation itself is not undoable.
    std::shared_ptr<erhe::scene::Camera> camera = std::make_shared<erhe::scene::Camera>("Camera");
    camera->set_fov_y             (glm::radians(35.0f));
    camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
    camera->set_perspective_z_near(0.03f);
    camera->set_perspective_z_far (64.0f);
    camera->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui | editor::Editor_item_flags::show_debug_visualizations);
    camera->set_exposure(1.0f);
    camera->set_shadow_range(22.0f);
    camera->set_parent_from_node(
        erhe::math::create_look_at(
            glm::vec3{0.0f, 1.6f,  3.0f}, // eye
            glm::vec3{0.0f, 0.25f, 0.0f}, // center
            glm::vec3{0.0f, 1.0f,  0.0f}  // up
        )
    );
    camera->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    camera->set_parent(scene_root->get_hosted_scene()->get_root_node());

    scene_root->register_to_editor_scenes(*m_context.app_scenes);

    // The content library browser is shown nested under the Scene row in the
    // Hierarchy window (#240).
    std::shared_ptr<Item_tree_window> browser_window = scene_root->make_browser_window(
        *m_context.imgui_renderer,
        *m_context.imgui_windows,
        m_context,
        *m_context.app_settings
    );
    browser_window->show_window();
    // Dock (tab) the new scene's Hierarchy window with the existing one instead
    // of leaving it floating at ImGui's default cascade position (#258).
    apply_hierarchy_window_placement(*m_context.imgui_windows, *browser_window);

    // A viewport window looking through the new camera. Repurposes an
    // existing viewport window that shows no scene when one exists (#265
    // follow-up); otherwise creates a new one. create_viewport_scene_view is
    // called directly (rather than open_new_viewport_scene_view) so the new
    // scene's own camera is used even when a camera of another scene is
    // selected -- the explicit camera argument to
    // try_repurpose_empty_viewport_window serves the same purpose. On OpenXR
    // the headset path renders the scene and there is no desktop window host
    // for a viewport window to feed, so no viewport is opened (same rule as
    // Scene_builder and Scene_open_operation).
    if (!m_context.OpenXR) {
        std::shared_ptr<Viewport_window> viewport_window = m_context.scene_views->try_repurpose_empty_viewport_window(scene_root, camera);
        if (!viewport_window) {
            std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node;
            std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_context.scene_views->create_viewport_scene_view(
                m_context.scene_views->get_viewport_config_data(),
                *m_context.graphics_device,
                *m_context.rendergraph,
                *m_context.imgui_windows,
                *m_context.app_settings,
                *m_context.post_processing,
                scene_name,
                scene_root,
                camera,
                m_context.app_settings->graphics.current_graphics_preset.msaa_sample_count,
                rendergraph_output_node
            );
            viewport_window = m_context.scene_views->create_viewport_window(
                *m_context.imgui_renderer,
                *m_context.imgui_windows,
                viewport_scene_view,
                rendergraph_output_node,
                scene_name
            );
            // Dock (tab) the new scene's viewport with the existing viewport instead of
            // leaving it floating at ImGui's default cascade position (#258).
            apply_editor_window_placement(*m_context.imgui_windows, *viewport_window);
            // Bring it to the front, as Scene_views::open_new_viewport_scene_view_node
            // does (a repurposed window is brought forward by the repurpose itself).
            viewport_window->request_window_focus();
        }
    }

    // Attach the global tools (Hud / Hotbar / OpenXR Headset_view) to this
    // scene if none existed yet (e.g. a --no-scene startup). on_scene_created()
    // ignores this once the tools are already homed in an earlier scene.
    m_context.app_message_bus->scene_created.send_message(Scene_created_message{scene_root});

    log_scene->info("Created new scene '{}'", scene_name);
    return scene_root;
}

auto Scene_commands::get_insert_parent(Scene_root& scene_root, erhe::Hierarchy* parent) const -> std::shared_ptr<erhe::Hierarchy>
{
    if (parent != nullptr) {
        return std::static_pointer_cast<erhe::Hierarchy>(parent->shared_from_this());
    }
    return std::static_pointer_cast<erhe::Hierarchy>(scene_root.get_hosted_scene()->get_root_node());
}

void place_new_item_at(erhe::Hierarchy& new_item, const erhe::Hierarchy& parent, const Hover_placement& placement, const Item_placement_mode mode)
{
    erhe::Hierarchy* root = &new_item;
    for (;;) {
        const std::shared_ptr<erhe::Hierarchy> up = root->get_parent().lock();
        if (!up || (up.get() == &parent)) {
            break;
        }
        root = up.get();
    }
    erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(root);
    if (node == nullptr) {
        return;
    }
    // The first insert keeps the world transform the item has (Item_insert_remove_operation).
    erhe::scene::Node* const nodes[1] = {node};
    place_nodes_at(nodes, placement, mode);
}

auto Scene_commands::create_new_camera(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Camera>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    // A Camera is a prim (doc/erhe/usd_compatibility_design.md C5): it enters the
    // scene as a child of `parent`, carrying its own transform.
    auto new_camera = std::make_shared<erhe::scene::Camera>("new camera");
    new_camera->enable_flag_bits(erhe::Item_flags::content | Item_flags::show_in_ui);
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_camera,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_camera;
}

auto Scene_commands::create_new_xform(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Node>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    // visible: inert while the node is empty, but prims added below it later
    // (Mesh, Light, ...) inherit their visibility from the node - without it
    // anything placed under an "empty" node would be invisibly stuck.
    auto new_xform = std::make_shared<erhe::scene::Xform>("new xform");
    new_xform->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_xform,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_xform;
}

auto Scene_commands::create_new_character(erhe::Hierarchy* parent, const Character_kind kind) -> std::shared_ptr<erhe::scene::Node>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Node> node = make_character_node((kind == Character_kind::bot) ? "Bot" : "Player", kind);
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = node,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );
    return node;
}

auto Scene_commands::create_new_mesh(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Mesh>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    // An empty mesh (no primitives) renders nothing until the user adds
    // geometry. A Mesh is a prim (doc/erhe/usd_compatibility_design.md C5), so it
    // enters the scene as a child of `parent`, carrying its own transform.
    auto new_mesh = std::make_shared<erhe::scene::Mesh>("new mesh");
    new_mesh->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    new_mesh->layer_id = scene_root->layers().content()->id;
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_mesh,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_mesh;
}

auto Scene_commands::create_new_scope(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::Scope>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    std::shared_ptr<erhe::Scope> new_scope = std::make_shared<erhe::Scope>("new scope");
    new_scope->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_scope,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_scope;
}

auto Scene_commands::create_new_curve(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Curve>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    std::shared_ptr<erhe::scene::Curve> new_curve = std::make_shared<erhe::scene::Curve>("new curve");
    new_curve->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    new_curve->set_path(erhe::scene::make_default_curve_path());
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_curve,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_curve;
}

auto Scene_commands::add_bone_tip_nodes(const std::shared_ptr<erhe::scene::Node>& clicked_node) -> std::size_t
{
    if (!clicked_node) {
        return 0;
    }

    // Roots: when the clicked node is part of the selection the operation
    // covers every selected node's subtree (the same convention as the tree
    // context menu clipboard entries); otherwise just the clicked subtree.
    std::vector<std::shared_ptr<erhe::scene::Node>> roots;
    if (clicked_node->is_selected() && (m_context.selection != nullptr)) {
        for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
            std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (node) {
                roots.push_back(std::move(node));
            }
        }
    }
    if (roots.empty()) {
        roots.push_back(clicked_node);
    }

    // Leaf bones of the subtrees: bones with no bone child. Non-bone children
    // (bone proxies, meshes, previously added tip nodes) do not make a bone an
    // interior one. Deduplicated: selected roots can overlap.
    std::vector<std::shared_ptr<erhe::scene::Node>> leaf_bones;
    std::unordered_set<const erhe::scene::Node*> visited;
    const std::function<void(const std::shared_ptr<erhe::scene::Node>&)> visit =
        [&](const std::shared_ptr<erhe::scene::Node>& node)
        {
            if (!visited.insert(node.get()).second) {
                return;
            }
            bool has_bone_child = false;
            for (const std::shared_ptr<erhe::Hierarchy>& child : node->get_children()) {
                const std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
                if (!child_node) {
                    continue;
                }
                if (erhe::scene::is_bone(child_node.get())) {
                    has_bone_child = true;
                }
                visit(child_node);
            }
            if (erhe::scene::is_bone(node.get()) && !has_bone_child) {
                leaf_bones.push_back(node);
            }
        };
    for (const std::shared_ptr<erhe::scene::Node>& root : roots) {
        visit(root);
    }
    if (leaf_bones.empty()) {
        return 0;
    }

    // One tip node per leaf bone, placed at the bone tail: the bone's Rig.tail
    // (doc/plans/rigging/skeleton_editing.md R3), the same value the bone
    // visualizations draw - an authored tail, else the computed default
    // (rig/bone_tail.hpp: the skinned inference for a joint, including the
    // skinned-vertex-bounds method for leaves).
    Compound_operation::Parameters compound_parameters;
    std::size_t created_count = 0;
    for (const std::shared_ptr<erhe::scene::Node>& bone : leaf_bones) {
        const glm::vec3 tail_local = bone->get_value(Rig::tail_property());

        auto tip_node = std::make_shared<erhe::scene::Xform>(fmt::format("{} tip", bone->get_name()));
        tip_node->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
        compound_parameters.operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = m_context,
                    .item    = tip_node,
                    .parent  = bone,
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
        // The local placement must come AFTER the insert: Node::set_parent
        // preserves the node's WORLD transform, so a local translation set on
        // the unparented node would be reinterpreted as a world position at
        // parenting time. A follow-up transform operation in the same
        // compound pins the local offset instead (before == after: undo of
        // the transform is a no-op; the insert undo removes the node).
        const erhe::scene::Trs_transform tip_transform{tail_local};
        compound_parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = tip_node,
                    .parent_from_node_before = tip_transform,
                    .parent_from_node_after  = tip_transform,
                    .xform_op_stack_before   = tip_node->copy_xform_op_stack()
                }
            )
        );
        ++created_count;
    }
    if (compound_parameters.operations.empty()) {
        return 0;
    }
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_parameters))
    );
    return created_count;
}

auto Scene_commands::reset_bones_to_bind_pose(const std::shared_ptr<erhe::scene::Node>& clicked_node) -> std::size_t
{
    if (!clicked_node) {
        return 0;
    }

    // Roots: the same convention as add_bone_tip_nodes().
    std::vector<std::shared_ptr<erhe::scene::Node>> roots;
    if (clicked_node->is_selected() && (m_context.selection != nullptr)) {
        for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
            std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (node) {
                roots.push_back(std::move(node));
            }
        }
    }
    if (roots.empty()) {
        roots.push_back(clicked_node);
    }

    // Every bone of the subtrees, parents before children (pre-order).
    // Deduplicated: selected roots can overlap.
    std::vector<std::shared_ptr<erhe::scene::Node>> bones;
    std::unordered_set<const erhe::scene::Node*>    visited;
    const std::function<void(const std::shared_ptr<erhe::scene::Node>&)> visit =
        [&](const std::shared_ptr<erhe::scene::Node>& node)
        {
            if (!visited.insert(node.get()).second) {
                return;
            }
            if (erhe::scene::is_bone(node.get())) {
                bones.push_back(node);
            }
            for (const std::shared_ptr<erhe::Hierarchy>& child : node->get_children()) {
                const std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
                if (child_node) {
                    visit(child_node);
                }
            }
        };
    for (const std::shared_ptr<erhe::scene::Node>& root : roots) {
        visit(root);
    }
    if (bones.empty()) {
        return 0;
    }

    // An animation playing on the bones writes their animated layer
    // (doc/erhe/property_system.md D5), which would hide the reset authored
    // transforms: stop it first, so the current worlds read below (a skin
    // root's parent, the skinned mesh) are the authored ones too.
    stop_playback_targeting(m_context, [&visited](const erhe::scene::Node& node) { return visited.contains(&node); });

    // Each bone's local transform in the bind pose, from the skin's inverse
    // bind matrices (erhe::scene::get_bind_pose_parent_from_node - the value
    // the Rig.rest_* properties default to): relative to the parent joint's
    // bind frame, a skin root anchored at the world transform of a mesh using
    // that skin, so the reset mesh stays where its mesh node is.
    Compound_operation::Parameters compound_parameters;
    for (const std::shared_ptr<erhe::scene::Node>& bone : bones) {
        const std::optional<glm::mat4> parent_from_node = erhe::scene::get_bind_pose_parent_from_node(*bone);
        if (!parent_from_node.has_value()) {
            continue; // a bone no skin lists has no bind pose
        }
        compound_parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = bone,
                    .parent_from_node_before = bone->parent_from_node_transform(),
                    .parent_from_node_after  = erhe::scene::Trs_transform{parent_from_node.value()},
                    .xform_op_stack_before   = bone->copy_xform_op_stack(),
                    .time_duration           = 0.0f
                }
            )
        );
    }
    if (compound_parameters.operations.empty()) {
        return 0;
    }
    const std::size_t reset_count = compound_parameters.operations.size();
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_parameters))
    );
    return reset_count;
}

void Scene_commands::set_pose_buffer(Bone_pose pose)
{
    m_pose_buffer = std::move(pose);
}

auto Scene_commands::get_pose_buffer() const -> const Bone_pose&
{
    return m_pose_buffer;
}

auto Scene_commands::create_new_light(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Light>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    // A Light is a prim (doc/erhe/usd_compatibility_design.md C5): it enters the
    // scene as a child of `parent`, carrying its own transform.
    auto new_light = std::make_shared<erhe::scene::Light>("new light");
    new_light->enable_flag_bits(erhe::Item_flags::content | Item_flags::show_in_ui);
    new_light->layer_id = scene_root->layers().light()->id;
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_light,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    return new_light;
}

auto Scene_commands::get_resource_scene_root(erhe::Hierarchy* parent) const -> Scene_root*
{
    if (parent != nullptr) {
        return find_scene_root_for_item(m_context, *parent);
    }
    return m_context.selection->get_active_scene_root().get();
}

void Scene_commands::queue_resource_insert(
    Scene_root&                             scene_root,
    erhe::Hierarchy* const                  parent,
    const std::shared_ptr<erhe::Hierarchy>& item
)
{
    m_context.operation_stack->queue(
        make_resource_insert_operation(
            m_context,
            scene_root.get_content_library(),
            item,
            (parent != nullptr) ? std::static_pointer_cast<erhe::Hierarchy>(parent->shared_from_this()) : std::shared_ptr<erhe::Hierarchy>{}
        )
    );
}

auto Scene_commands::create_new_material(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::primitive::Material>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if ((scene_root == nullptr) || (m_context.asset_manager == nullptr)) {
        return {};
    }
    const std::shared_ptr<erhe::primitive::Material> new_material = m_context.asset_manager->create<erhe::primitive::Material>(
        *scene_root,
        erhe::primitive::Material_create_info{
            .name = "New Material",
            .values = {
                .base_color = glm::vec3{0.5f, 0.5f, 0.5f},
                .roughness  = glm::vec2{0.5f, 0.5f},
                .metallic   = 1.0f
            }
        }
    );
    queue_resource_insert(*scene_root, parent, new_material);
    return new_material;
}

auto Scene_commands::create_new_physics_material(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::physics::Physics_material>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    // doc/erhe/property_system.md section 4.12.
    const std::shared_ptr<erhe::physics::Physics_material> new_material = std::make_shared<erhe::physics::Physics_material>("New Physics Material");
    queue_resource_insert(*scene_root, parent, new_material);
    return new_material;
}

auto Scene_commands::create_new_collision_filter(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::physics::Collision_filter>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<erhe::physics::Collision_filter> new_filter = std::make_shared<erhe::physics::Collision_filter>("New Collision Filter");
    queue_resource_insert(*scene_root, parent, new_filter);
    return new_filter;
}

auto Scene_commands::create_new_joint_settings(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::physics::Physics_joint_settings>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<erhe::physics::Physics_joint_settings> new_settings = std::make_shared<erhe::physics::Physics_joint_settings>("New Joint Settings");
    queue_resource_insert(*scene_root, parent, new_settings);
    return new_settings;
}

auto Scene_commands::create_new_style(erhe::Hierarchy* parent) -> std::shared_ptr<Style>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<Content_library>& library = scene_root->get_content_library();
    if (!library) {
        return {};
    }
    // doc/editor/style_library.md R1: an empty style.
    const std::shared_ptr<Style> new_style = std::make_shared<Style>(make_unique_style_name(*library, "New Style"));
    queue_resource_insert(*scene_root, parent, new_style);
    return new_style;
}

auto Scene_commands::create_new_animation(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Animation>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if ((scene_root == nullptr) || (m_context.asset_manager == nullptr)) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Animation> animation = m_context.asset_manager->create<erhe::scene::Animation>(*scene_root, "New Animation");
    animation->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    queue_resource_insert(*scene_root, parent, animation);
    return animation;
}

auto Scene_commands::create_new_sequence(erhe::Hierarchy* parent) -> std::shared_ptr<erhe::scene::Animation_sequence>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<erhe::scene::Animation_sequence> new_sequence = std::make_shared<erhe::scene::Animation_sequence>("Sequence");
    static_cast<void>(
        m_context.operation_stack->queue(
            make_sequence_insert_operation(
                m_context, *scene_root, new_sequence,
                (parent != nullptr) ? std::static_pointer_cast<erhe::Hierarchy>(parent->shared_from_this()) : std::shared_ptr<erhe::Hierarchy>{}
            )
        )
    );
    return new_sequence;
}

auto Scene_commands::create_new_graph_texture(erhe::Hierarchy* parent) -> std::shared_ptr<Graph_texture>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<Graph_texture> new_graph_texture = std::make_shared<Graph_texture>("Graph Texture");
    queue_resource_insert(*scene_root, parent, new_graph_texture);
    // Issue #252: point the Texture Graph window at the new asset explicitly
    // (not via the global selection).
    if (m_context.texture_graph_window != nullptr) {
        m_context.texture_graph_window->set_target(new_graph_texture);
    }
    return new_graph_texture;
}

auto Scene_commands::create_new_graph_mesh(erhe::Hierarchy* parent) -> std::shared_ptr<Graph_mesh>
{
    Scene_root* const scene_root = get_resource_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }
    const std::shared_ptr<Graph_mesh> new_graph_mesh = std::make_shared<Graph_mesh>("Graph Mesh");
    queue_resource_insert(*scene_root, parent, new_graph_mesh);
    // Issue #252: point the Geometry Graph window at the new asset explicitly
    // (not via the global selection).
    if (m_context.geometry_graph_window != nullptr) {
        m_context.geometry_graph_window->set_target(new_graph_mesh);
    }
    return new_graph_mesh;
}

auto Scene_commands::create_new_joint(
    erhe::Hierarchy*                                              parent,
    const std::shared_ptr<erhe::scene::Node>&                     body_0,
    const std::shared_ptr<erhe::scene::Node>&                     body_1,
    const std::shared_ptr<erhe::physics::Physics_joint_settings>& settings,
    const bool                                                    enable_collision
) -> std::shared_ptr<Joint>
{
    erhe::Hierarchy* place = parent;
    if (place == nullptr) {
        // doc/editor/active_item.md D6: the joint goes below the active item.
        const std::shared_ptr<erhe::Item_base> active = m_context.selection->get_active_item();
        place = dynamic_cast<erhe::Hierarchy*>(active.get());
    }
    Scene_root* scene_root = get_scene_root(place);
    if (scene_root == nullptr) {
        return {};
    }

    // The first frame node: the one given, else the nearest node the joint is
    // placed below - a joint created on a body joins that body.
    std::shared_ptr<erhe::scene::Node> frame_0 = body_0;
    if (!frame_0) {
        erhe::Hierarchy* walk = place;
        while ((walk != nullptr) && !frame_0) {
            frame_0 = std::dynamic_pointer_cast<erhe::scene::Node>(walk->shared_from_this());
            walk = walk->get_parent().lock().get();
        }
    }
    std::shared_ptr<erhe::scene::Node> frame_1 = body_1;
    if (!body_0 && frame_0 && !frame_1) {
        // Convenience for the bare command: join another selected node in the
        // same scene, when there is one. A caller that names the first frame
        // node means the world by naming no second one.
        for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
            const std::shared_ptr<erhe::scene::Node> other = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (other && (other != frame_0) && (other->get_item_host() == frame_0->get_item_host())) {
                frame_1 = other;
                break;
            }
        }
    }

    // The same name the importers give a joint the file names none: a glTF
    // joint is a nameless entry of its node's extension, so a joint created
    // here and the one a reload makes from it have to agree.
    const std::string joint_name = frame_0
        ? fmt::format("{} joint", frame_0->get_name())
        : std::string{"new joint"};
    auto new_joint = std::make_shared<Joint>(joint_name, frame_0, frame_1, settings, enable_collision);
    new_joint->enable_flag_bits(Item_flags::content | Item_flags::show_in_ui);
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = new_joint,
                .parent          = get_insert_parent(*scene_root, place),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );
    return new_joint;
}

auto Scene_commands::create_new_rendertarget(erhe::Hierarchy* parent) -> std::shared_ptr<Rendertarget_mesh>
{
    Scene_root* scene_root = get_scene_root(parent);
    if (scene_root == nullptr) {
        return {};
    }

    Selection& selection = *m_context.selection;
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_selected_items();

    std::shared_ptr<erhe::scene::Camera> camera = get<erhe::scene::Camera>(selected_items);
    if (!camera) {
        return {};
    }

    ERHE_VERIFY(m_context.current_command_buffer != nullptr);
    erhe::graphics::Command_buffer& command_buffer = *m_context.current_command_buffer;

    // Rendertarget_mesh is Mesh (can be rendered in 3D scene) with textured rectangle vertex data, provides Texture
    // The target scene's tree holds the rendertarget material: this rendertarget lives in that scene only.
    auto mesh = std::make_shared<Rendertarget_mesh>(
        *m_context.graphics_device,
        command_buffer,
        *m_context.mesh_memory,
        scene_root->get_content_library(),
        2048,
        2048,
        600.0f
    );

    {
        // Clear once
        erhe::graphics::Render_command_encoder render_encoder = m_context.graphics_device->make_render_command_encoder(command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{*mesh->get_render_pass(), command_buffer};
        mesh->render_done(command_buffer, m_context);
    }

    mesh->layer_id = scene_root->layers().rendertarget()->id;
    mesh->enable_flag_bits(editor::Editor_item_flags::rendertarget | erhe::Item_flags::show_in_ui);

    // Node specifies transform for rendertarget in 3D scene
    auto node = std::make_shared<erhe::scene::Xform>("rendertarget node");
    const glm::vec3 eye_position   {0.0f, 0.0f, 0.0f};
    const glm::vec3 up_direction   {0.0f, 1.0f, 0.0f};
    const glm::vec3 target_position{0.0f, 0.0f, 1.0f};
    glm::mat4 world_from_node = erhe::math::create_look_at(eye_position, target_position, up_direction);
    node->set_world_from_node(world_from_node);
    erhe::scene::set_mesh_parent(mesh, node);
    node->enable_flag_bits(
        editor::Editor_item_flags::rendertarget |
        erhe::Item_flags::show_in_ui
    );

    // Rendertarget_imgui_host is host for ImGui windows, drawing into the mesh
    // texture (scene-mesh path). It is also a rendergraph node. The host renders
    // through a Rendertarget_view; for a standalone scene rendertarget that view
    // is a Mesh_rendertarget_view wrapping the mesh and node.
    auto rendertarget_view = std::make_shared<Mesh_rendertarget_view>(mesh, node);
    std::shared_ptr<Rendertarget_imgui_host> rendertarget_imgui_host = erhe::rendergraph::make_rendergraph_node<Rendertarget_imgui_host>(
        *m_context.imgui_renderer,
        *m_context.rendergraph,
        m_context,
        *rendertarget_view,
        "Rendertarget ImGui host",
        true
    );
    // Unless the shared_ptrs are kept somewhere, these get destroyed as soon as
    // the scope is exited. TODO This is a temp hack, figure out who should be
    // the owner.
    m_keep_alive_views.push_back(rendertarget_view);
    m_keep_alive.push_back(rendertarget_imgui_host);

    rendertarget_imgui_host->set_begin_callback(
        [this](erhe::imgui::Imgui_host& imgui_host) {
            m_context.app_windows->viewport_menu(imgui_host);
        }
    );

    // The rendertarget mesh is already a child prim of the node, so inserting
    // the node inserts the whole subtree.
    m_context.operation_stack->queue(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context         = m_context,
                .item            = node,
                .parent          = get_insert_parent(*scene_root, parent),
                .mode            = Item_insert_remove_operation::Mode::insert,
                .index_in_parent = std::numeric_limits<std::size_t>::max() // last child
            }
        )
    );

    // Viewport_scene_view is a Scene_view and rendergraph node, rendering scene view to connnected consumer node
    std::shared_ptr<erhe::rendergraph::Rendergraph_node> rendergraph_output_node;
    std::shared_ptr<Viewport_scene_view> scene_view = m_context.scene_views->create_viewport_scene_view(
        m_context.scene_views->get_viewport_config_data(),
        *m_context.graphics_device,
        *m_context.rendergraph,
        *m_context.imgui_windows,
        *m_context.app_settings,
        *m_context.post_processing,
        "rt scene view",
        scene_root->shared_from_this(),
        camera,
        4,
        rendergraph_output_node,
        false
    );

    // Viewport_window is ImGui window showing contents of scene_view rendered texture
    std::shared_ptr<Viewport_window> viewport_window = m_context.scene_views->create_viewport_window(
        *m_context.imgui_renderer,
        *m_context.imgui_windows,
        scene_view,
        rendergraph_output_node,
        "Viewport "
    );

    // Make imgui window show in rendertarget imgui host 
    viewport_window->set_imgui_host(rendertarget_imgui_host.get());

    return mesh;
}

}
