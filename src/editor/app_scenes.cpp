#include "app_scenes.hpp"
#include "renderers/ray_trace_scene.hpp"

#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "scene/scene_save_service.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "app_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "items.hpp"
#include "renderers/render_settings.hpp"
#include "operations/mesh_operation.hpp"
#include "tools/selection_tool.hpp"
#include "scene/draw_mode_system.hpp"
#include "scene/scene_commit_queue.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_play.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "terrain/terrain_system.hpp"
#include "time.hpp"
#include "config/generated/physics_config.hpp"

#include "content_library/content_library.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/triangle_soup.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <utility>

namespace editor {

App_scenes::App_scenes(App_context& context)
    : m_context               {context}
    , m_pvs_page_streamer_work{*context.executor_status, "pvs_page_streamer", [this]() { return get_pvs_page_streamer_counts(); }}
{
}

auto App_scenes::get_pvs_page_streamer_counts() -> Background_work_counts
{
    Background_work_counts counts{};
    for (const std::shared_ptr<Scene_root>& scene_root : get_scene_roots()) {
        const erhe::scene_renderer::Draw_list_scene* const draw_list_scene = scene_root->get_draw_list_scene();
        if (draw_list_scene == nullptr) {
            continue;
        }
        const erhe::scene_renderer::Pvs_page_streamer_counts streamer_counts = draw_list_scene->get_pvs_page_streamer_counts();
        counts.queued  += streamer_counts.queued;
        counts.running += streamer_counts.running;
        counts.ready   += streamer_counts.ready;
    }
    return counts;
}

App_scenes::~App_scenes() noexcept
{
    // ~Scene_root calls unregister_from_editor_scenes() which modifies
    // m_scene_roots. Swap to a local so the member is empty before any
    // element destructors run, avoiding mutation of m_scene_roots while it
    // is being torn down.
    std::vector<std::shared_ptr<Scene_root>> roots;
    roots.swap(m_scene_roots);
    // Detach each scene_root from this registry up front. Without this the
    // later ~Scene_root would still believe it is registered and call
    // unregister_scene_root() on the now-empty member, which fails the
    // lookup and logs a spurious "not registered in App_scenes" error.
    for (const std::shared_ptr<Scene_root>& scene_root : roots) {
        scene_root->detach_from_editor_scenes(*this);
    }
}

auto App_scenes::get_scene_payload_release() const -> Scene_payload_release*
{
    return m_context.scene_payload_release;
}

void App_scenes::register_scene_root(const std::shared_ptr<Scene_root>& scene_root)
{
    erhe::utility::Thread_roles::assert_main_thread();
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

        const auto i = std::find(m_scene_roots.begin(), m_scene_roots.end(), scene_root);
        if (i != m_scene_roots.end()) {
            log_scene->error("Scene '{}' is already in registered in App_scenes", scene_root->get_name());
            return;
        }
        m_scene_roots.push_back(scene_root);
    }

    scene_root->update_wind();

    // A root re-registered after a close (undo) keeps the Draw_list_scene it
    // had, with the setting of that time.
    erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
    if ((draw_list_scene != nullptr) && (m_context.editor_settings != nullptr)) {
        draw_list_scene->set_exclude_unlit_from_shadows(m_context.editor_settings->exclude_unlit_primitives);
        draw_list_scene->set_pvs_streaming_settings(get_pvs_streaming_settings());
    }
    if (draw_list_scene != nullptr) {
        draw_list_scene->set_shadow_tint(m_shadow_tint);
    }

    // R5.3: every registered scene gets an identity container record. The
    // manager pointer is null only outside a full editor run (App_scenes is
    // constructed before Asset_manager; scenes register at runtime, when
    // App_context is populated).
    if (m_context.asset_manager != nullptr) {
        m_context.asset_manager->on_scene_registered(scene_root);
    }
}

void App_scenes::unregister_scene_root(Scene_root* scene_root)
{
    erhe::utility::Thread_roles::assert_main_thread();
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

        const auto i = std::remove_if(
            m_scene_roots.begin(), m_scene_roots.end(),
            [scene_root](const std::shared_ptr<Scene_root>& entry) {
                return entry.get() == scene_root;
            }
        );
        if (i == m_scene_roots.end()) {
            log_scene->error("Scene '{}' not registered in App_scenes", scene_root->get_name());
        } else {
            m_scene_roots.erase(i, m_scene_roots.end());
        }
    }

    if (m_context.asset_manager != nullptr) {
        m_context.asset_manager->on_scene_unregistered(scene_root);
    }

    // If this scene's own item (issue #240) is currently selected, drop it from
    // the selection now: a torn-down Scene_root would otherwise leave the
    // Selection holding a Scene whose get_item_host() back-pointer dangles.
    const std::shared_ptr<erhe::scene::Scene> scene_item = scene_root->get_scene_item();
    if ((m_context.selection != nullptr) && scene_item && scene_item->is_selected()) {
        m_context.selection->remove_from_selection(scene_item);
    }
}

void App_scenes::notify_scene_source_path_changed(Scene_root& scene_root)
{
    if (m_context.asset_manager != nullptr) {
        m_context.asset_manager->on_scene_source_path_changed(scene_root);
    }
}

auto App_scenes::is_saving(const Scene_root& scene_root) const -> bool
{
    // A scene save reads the scene on a worker: its simulation pauses.
    return (m_context.scene_save_service != nullptr) && m_context.scene_save_service->is_read_only(scene_root);
}

void App_scenes::update_physics_simulation_fixed_step(const Time_context& time_context)
{
    ERHE_PROFILE_FUNCTION();

    // A scene simulates exactly while it plays (doc/editor/physics.md "Play").
    for (const auto& scene_root : m_scene_roots) {
        if (!scene_root->get_scene_play().is_playing() || is_saving(*scene_root)) {
            continue;
        }
        scene_root->update_physics_simulation_fixed_step(time_context.simulation_dt_s, scene_root->get_scene_settings().physics);
    }
}

void App_scenes::before_physics_simulation_steps()
{
    ERHE_PROFILE_FUNCTION();

    // Overlap phase (M1): reads node transforms into the bodies. The node
    // flag edits are M2 (after_physics_simulation_steps()).
    for (const auto& scene_root : m_scene_roots) {
        if (!scene_root->has_physics_world() || is_saving(*scene_root)) {
            continue;
        }
        // Shapes and bodies follow their nodes in a stopped scene too (doc/editor/physics.md).
        scene_root->apply_pending_shape_scales();
        if (scene_root->get_scene_play().is_playing()) {
            scene_root->before_physics_simulation_steps();
        } else {
            scene_root->place_pending_bodies();
        }
    }
}

void App_scenes::flush_draw_lists()
{
    ERHE_PROFILE_FUNCTION();

    // Copy under m_mutex, flush outside it: flush_draw_lists() takes the
    // scene root's item_host_mutex, and m_mutex must never be held while
    // waiting on that (is_host_registered() is called from item-host code).
    std::vector<std::shared_ptr<Scene_root>> scene_roots;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        scene_roots = m_scene_roots;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : scene_roots) {
        scene_root->flush_draw_lists();
    }
}

namespace {

// The rebuilt primitive's color stream carries an authored color, whichever
// build it came from: the constant is the mesh's own displayColor. Both builds
// are marked - the optimized variant is a copy of the same vertices.
void mark_vertex_colored(erhe::primitive::Primitive& primitive)
{
    static constexpr erhe::primitive::Mesh_variant variants[2] = {
        erhe::primitive::Mesh_variant::original,
        erhe::primitive::Mesh_variant::optimized
    };
    for (const erhe::primitive::Mesh_variant variant : variants) {
        const std::shared_ptr<erhe::primitive::Primitive_render_shape>& shape = primitive.get_render_shape(variant);
        if (shape) {
            shape->get_mutable_renderable_mesh().has_vertex_colors = true;
        }
    }
}

} // anonymous namespace

// The one color of a surface is vertex data, so a display color change is a
// rebuild of the mesh's primitives. Driven by the change (Scene_root's queue),
// never by a scan: a frame in which nothing was written does nothing here.
//
// This is the kickoff only: the builds run on executor workers and swap in
// through Scene_commit_queue, so an import that recolors hundreds of meshes
// costs this tick the grouping walk, not the builds.
void App_scenes::rebuild_display_colors()
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_display_color_roots = m_scene_roots;
    }
    const bool defer = can_defer_display_color_rebuild();
    for (const std::shared_ptr<Scene_root>& scene_root : m_display_color_roots) {
        scene_root->take_display_color_meshes(m_display_color_meshes);
        for (const std::shared_ptr<erhe::scene::Mesh>& mesh : m_display_color_meshes) {
            if (!mesh) {
                continue;
            }
            if (defer && queue_display_color_build(*scene_root.get(), mesh)) {
                continue;
            }
            rebuild_display_color(*scene_root.get(), mesh);
        }
        dispatch_display_color_builds(scene_root);
        m_display_color_meshes.clear();
    }
    m_display_color_roots.clear();
}

void App_scenes::apply_terrain_surfaces()
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_terrain_surface_roots = m_scene_roots;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_terrain_surface_roots) {
        if (!is_saving(*scene_root)) {
            scene_root->get_terrain_system().apply_written_surfaces(m_context);
        }
    }
    m_terrain_surface_roots.clear();
}

void App_scenes::flush_curve_changes()
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_curve_change_roots = m_scene_roots;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_curve_change_roots) {
        scene_root->take_changed_curves(m_changed_curves, m_changed_curve_shapes);
        for (std::size_t i = 0, end = m_changed_curves.size(); i < end; ++i) {
            const std::shared_ptr<erhe::scene::Curve>& curve = m_changed_curves[i];
            // A curve that left the scene in the same frame has no users here to tell.
            if (!curve || (curve->get_item_host() != scene_root.get())) {
                continue;
            }
            scene_root->count_curve_change_message();
            if (m_context.app_message_bus != nullptr) {
                m_context.app_message_bus->curve_changed.send_message(
                    Curve_changed_message{
                        .scene_root = scene_root,
                        .curve      = curve,
                        .revision   = curve->get_revision(),
                        .shape      = m_changed_curve_shapes[i]
                    }
                );
            }
        }
        m_changed_curves.clear();
        m_changed_curve_shapes.clear();
    }
    m_curve_change_roots.clear();
}

auto App_scenes::can_defer_display_color_rebuild() const -> bool
{
    return
        (m_context.mesh_memory         != nullptr) &&
        (m_context.foreground_executor != nullptr) &&
        (m_context.scene_commit_queue  != nullptr) &&
        (m_context.graphics_device     != nullptr) &&
        m_context.graphics_device->supports_worker_contexts();
}

auto App_scenes::queue_display_color_build(Scene_root& scene_root, const std::shared_ptr<erhe::scene::Mesh>& mesh_shared) -> bool
{
    erhe::scene::Mesh& mesh = *mesh_shared.get();

    // async_for_nodes_with_mesh dispatches content nodes of one item host.
    // Anything else - a mesh of a palette, a mesh that left this root between
    // the write and this tick - is the caller's synchronous case.
    if (!erhe::utility::test_bit_set(mesh.get_flag_bits(), erhe::Item_flags::content)) {
        return false;
    }
    if (mesh.get_item_host() != static_cast<erhe::Item_host*>(&scene_root)) {
        return false;
    }

    const glm::vec3 display_color = mesh.get_display_color();
    const glm::vec4 color{display_color.x, display_color.y, display_color.z, 1.0f};
    // Skinned meshes must rebuild into the skinned vertex format or the GPU
    // streams silently lose their joints, so the format is part of the key.
    const bool skinned = static_cast<bool>(mesh.skin);

    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh.get_primitives();
    for (std::size_t index = 0, end = primitives.size(); index < end; ++index) {
        const erhe::primitive::Primitive* const source = primitives[index].primitive.get();
        if ((source == nullptr) || !source->render_shape) {
            continue;
        }
        const erhe::primitive::Primitive_render_shape&        render_shape  = *source->render_shape.get();
        const erhe::primitive::Normal_style                   normal_style  = render_shape.get_normal_style();
        const std::shared_ptr<erhe::geometry::Geometry>       geometry      = render_shape.get_geometry_const();
        std::shared_ptr<erhe::primitive::Primitive_render_shape> soup_shape{};
        const void*                                           source_key    {nullptr};
        if (geometry) {
            source_key = static_cast<const void*>(geometry.get());
        } else {
            // The soup is read in the build task (get_triangle_soup() reads a
            // soup released after upload back from its source file there, not
            // here on the main thread); the shape that owns it is the key.
            if (!render_shape.has_triangle_soup()) {
                continue;
            }
            soup_shape = source->render_shape;
            source_key = static_cast<const void*>(soup_shape.get());
        }

        Display_color_build* build = nullptr;
        for (Display_color_build& candidate : m_display_color_builds) {
            if (
                (candidate.source_key   == source_key  ) &&
                (candidate.color        == color       ) &&
                (candidate.normal_style == normal_style) &&
                (candidate.skinned      == skinned     )
            ) {
                build = &candidate;
                break;
            }
        }
        if (build == nullptr) {
            Display_color_build new_build;
            new_build.source_key       = source_key;
            new_build.color            = color;
            new_build.normal_style     = normal_style;
            new_build.skinned          = skinned;
            new_build.geometry         = geometry;
            new_build.content_revision = geometry ? geometry->get_content_revision() : 0;
            new_build.soup_shape       = soup_shape;
            m_display_color_builds.push_back(std::move(new_build));
            build = &m_display_color_builds.back();
        }
        Display_color_target target;
        target.mesh            = mesh_shared;
        target.primitive_index = index;
        build->targets.push_back(std::move(target));
    }
    return true;
}

void App_scenes::dispatch_display_color_builds(const std::shared_ptr<Scene_root>& scene_root)
{
    for (Display_color_build& build : m_display_color_builds) {
        // The task's items are the record's target meshes, so
        // async_for_nodes_with_mesh chains it after any task still pending for
        // one of them: a mesh recolored again while this build is in flight
        // gets a task that runs - and so commits - after this one, and the
        // later color is the one that stays.
        m_display_color_items.clear();
        for (const Display_color_target& target : build.targets) {
            m_display_color_items.push_back(target.mesh);
        }
        const erhe::primitive::Build_info build_info{
            .primitive_types = {
                .fill_triangles          = true,
                .fill_triangles_expanded = true,
                .edge_lines              = true,
                .corner_points           = true,
                .centroid_points         = true
            },
            .buffer_info = build.skinned
                ? m_context.mesh_memory->make_skinned_primitive_buffer_info()
                : m_context.mesh_memory->make_primitive_buffer_info(),
            .constant_color = build.color
        };
        async_for_nodes_with_mesh(
            m_context,
            m_display_color_items,
            [scene_root, build = std::move(build), build_info](Mesh_operation_parameters&& parameters)
            {
                build_display_color_primitive(parameters.context, scene_root, build, build_info);
            },
            // The build manages its own NARROW worker-context scope around the
            // GPU buffer build only, so the raytrace build below it does not
            // hold a pool context.
            /*op_builds_gpu_meshes=*/false
        );
    }
    m_display_color_builds.clear();
    m_display_color_items.clear();
}

// Executor worker. Builds the record's Primitive once - the geometry and the
// triangle soup a primitive was built from are shared with every other mesh
// built from them, so neither is edited: a geometry build takes the color as
// Build_info::constant_color (the value the builder writes wherever the
// geometry authors no color of its own), and a soup build gets a recolored
// copy of the soup.
void App_scenes::build_display_color_primitive(
    App_context&                       context,
    const std::shared_ptr<Scene_root>& scene_root,
    const Display_color_build&         build,
    const erhe::primitive::Build_info& build_info
)
{
    ERHE_PROFILE_FUNCTION();

    std::shared_ptr<erhe::primitive::Primitive> new_primitive;
    if (build.geometry) {
        new_primitive = std::make_shared<erhe::primitive::Primitive>(build.geometry);
    } else {
        const std::shared_ptr<erhe::primitive::Triangle_soup> soup = build.soup_shape->get_triangle_soup();
        if (!soup) {
            log_scene->warn("display color rebuild: the triangle soup could not be read");
            return;
        }
        const std::shared_ptr<erhe::primitive::Triangle_soup> colored_soup =
            erhe::primitive::make_triangle_soup_with_constant_color(*soup.get(), build.color);
        if (!colored_soup) {
            return;
        }
        new_primitive = std::make_shared<erhe::primitive::Primitive>(colored_soup);
    }
    {
        // On GL a worker needs a share context for the GPU buffer allocation
        // inside the build. Scope is deliberately NARROW - around the GPU
        // build only, not the raytrace BVH build below - so the fixed context
        // pool does not cap the CPU-heavy part.
        const erhe::graphics::Scoped_worker_context worker_context{*context.graphics_device};
        if (!new_primitive->make_renderable_mesh(build_info, build.normal_style)) {
            log_scene->warn("display color rebuild failed to build a renderable mesh");
            return;
        }
    }
    static_cast<void>(new_primitive->make_raytrace());
    // The constant is the mesh's authored color, so the renderable mesh says
    // so: an unbound mesh with vertex colors renders with the vertex-colored
    // default material (Material_set).
    mark_vertex_colored(*new_primitive.get());

    context.scene_commit_queue->enqueue(
        [scene_root, build, new_primitive]()
        {
            ERHE_PROFILE_SCOPE("display color commit");
            // A soup build has no Geometry when it is queued; one made and edited since starts at revision 0 too.
            const std::shared_ptr<erhe::geometry::Geometry>& geometry = build.geometry ? build.geometry : build.soup_shape->get_geometry_const();
            const bool is_geometry_edited = geometry && (geometry->get_content_revision() != build.content_revision);
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};
            for (const Display_color_target& target : build.targets) {
                const std::shared_ptr<erhe::scene::Mesh>& mesh_shared = target.mesh;
                // The mesh's item host is re-read here: a mesh that left this
                // scene since the task was created (scene closed, import
                // undone, re-hosted) is skipped and its build dropped.
                if (mesh_shared->get_item_host() != static_cast<erhe::Item_host*>(scene_root.get())) {
                    continue;
                }
                std::vector<erhe::scene::Mesh_primitive> new_primitives = mesh_shared->get_primitives();
                if (target.primitive_index >= new_primitives.size()) {
                    continue;
                }
                // The mesh got other content since the build was queued: that content is built instead.
                const std::shared_ptr<erhe::primitive::Primitive>&             shown       = new_primitives[target.primitive_index].primitive;
                const std::shared_ptr<erhe::primitive::Primitive_render_shape> shown_shape = shown ? shown->render_shape : nullptr;
                const bool is_same_source = build.geometry
                    ? (shown_shape && (shown_shape->get_geometry_const() == build.geometry))
                    : (shown_shape == build.soup_shape);
                if (is_geometry_edited || !is_same_source) {
                    scene_root->on_mesh_display_color_changed(mesh_shared);
                    continue;
                }
                new_primitives[target.primitive_index].primitive = new_primitive;
                // The raytrace instances follow the primitives, so the swap
                // happens between the root's rt update brackets. The mesh stays
                // in its host throughout: entering a host is itself one of the
                // writes that queue this rebuild (Mesh::handle_item_host_update),
                // so a rebuild that left and re-entered the host would queue
                // itself again every frame.
                scene_root->begin_mesh_rt_update(mesh_shared);
                mesh_shared->set_primitives(new_primitives);
                scene_root->end_mesh_rt_update(mesh_shared);
            }
        }
    );
}

// The generated quad geometry a `cards` draw mode supplies. Driven by the
// change (each scene's draw-mode system queue) for the same reasons the
// display colors are: the write can land on a worker thread or inside a tree
// walk, and the build inserts a prim into the tree.
void App_scenes::rebuild_draw_mode_proxies()
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_draw_mode_roots = m_scene_roots;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_draw_mode_roots) {
        scene_root->get_draw_mode_system().flush_proxy_rebuilds(m_context);
    }
    m_draw_mode_roots.clear();
}

// One mesh's rebuild, on the main thread. This is the path of a backend
// without worker contexts (GL, null window), where a worker may not build GPU
// meshes, and of a queued mesh the async dispatcher does not take. The
// geometry and the triangle soup a primitive was built
// from are shared with every other mesh built from them, so neither is edited:
// a geometry build takes the color as Build_info::constant_color (the value the
// builder writes wherever the geometry authors no color of its own), and a soup
// build gets a recolored copy of the soup.
void App_scenes::rebuild_display_color(Scene_root& scene_root, const std::shared_ptr<erhe::scene::Mesh>& mesh_shared)
{
    if (m_context.mesh_memory == nullptr) {
        return;
    }
    erhe::scene::Mesh& mesh          = *mesh_shared.get();
    const glm::vec3    display_color = mesh.get_display_color();
    const glm::vec4 color{display_color.x, display_color.y, display_color.z, 1.0f};

    erhe::primitive::Build_info build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = true,
            .corner_points           = true,
            .centroid_points         = true
        },
        // Skinned meshes must rebuild into the skinned vertex format or the
        // GPU streams silently lose their joints.
        .buffer_info = mesh.skin
            ? m_context.mesh_memory->make_skinned_primitive_buffer_info()
            : m_context.mesh_memory->make_primitive_buffer_info(),
        .constant_color = color
    };

    std::vector<erhe::scene::Mesh_primitive> new_primitives = mesh.get_primitives();
    bool                                     any_rebuilt    = false;
    for (erhe::scene::Mesh_primitive& mesh_primitive : new_primitives) {
        const erhe::primitive::Primitive* const source = mesh_primitive.primitive.get();
        if ((source == nullptr) || !source->render_shape) {
            continue;
        }
        const erhe::primitive::Primitive_render_shape& render_shape = *source->render_shape.get();
        const erhe::primitive::Normal_style            normal_style = render_shape.get_normal_style();
        const std::shared_ptr<erhe::geometry::Geometry> geometry     = render_shape.get_geometry_const();
        std::shared_ptr<erhe::primitive::Primitive>     new_primitive;
        if (geometry) {
            new_primitive = std::make_shared<erhe::primitive::Primitive>(geometry);
        } else {
            const std::shared_ptr<erhe::primitive::Triangle_soup>& soup = render_shape.get_triangle_soup();
            if (!soup) {
                continue;
            }
            const std::shared_ptr<erhe::primitive::Triangle_soup> colored_soup =
                erhe::primitive::make_triangle_soup_with_constant_color(*soup.get(), color);
            if (!colored_soup) {
                continue;
            }
            new_primitive = std::make_shared<erhe::primitive::Primitive>(colored_soup);
        }
        if (!new_primitive->make_renderable_mesh(build_info, normal_style)) {
            log_scene->warn("display color rebuild of '{}' failed to build a renderable mesh", mesh.get_name());
            continue;
        }
        static_cast<void>(new_primitive->make_raytrace());
        // The constant is the mesh's authored color, so the renderable mesh
        // says so: an unbound mesh with vertex colors renders with the
        // vertex-colored default material (Material_set).
        mark_vertex_colored(*new_primitive.get());
        mesh_primitive.primitive = std::move(new_primitive);
        any_rebuilt              = true;
    }
    if (!any_rebuilt) {
        return;
    }

    // The raytrace instances follow the primitives, so the swap happens
    // between the root's rt update brackets. The mesh stays in its host
    // throughout: entering a host is itself one of the writes that queue
    // this rebuild (Mesh::handle_item_host_update), so a rebuild that left
    // and re-entered the host would queue itself again every frame.
    scene_root.begin_mesh_rt_update(mesh_shared);
    mesh.set_primitives(new_primitives);
    scene_root.end_mesh_rt_update(mesh_shared);
}

void App_scenes::update_material_sets(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();

    // Prepare phase: every set update()s once per frame, written or clean,
    // which publishes the buffer copy and texture heap the render phase of
    // this frame binds (doc/erhe/draw_list_material_set.md D9).
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    // Copy under m_mutex for the same documented reason flush_draw_lists()
    // does: the work below takes scene-root locks, and m_mutex must never be
    // held while waiting on those.
    std::vector<std::shared_ptr<Scene_root>> scene_roots;
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        scene_roots = m_scene_roots;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : scene_roots) {
        // A root without a content library still updates (and so publishes)
        // both sets: its passes bind them like any other root's.
        const std::shared_ptr<Content_library>& content_library = scene_root->get_content_library();
        std::span<const std::shared_ptr<erhe::primitive::Material>> material_span{};
        if (content_library) {
            material_span = std::span<const std::shared_ptr<erhe::primitive::Material>>{
                content_library->get_all<erhe::primitive::Material>()
            };
        }

        // A root with a draw list carries TWO sets, and the two reconcile the
        // same library independently: a material normally holds a different
        // slot in each, and each render path resolves through the set it
        // binds.
        erhe::scene_renderer::Material_set& forward_set = scene_root->get_material_set();
        forward_set.sync_library(material_span);
        forward_set.flush_pending();
        if (forward_set.has_gpu()) {
            forward_set.update(command_buffer);
        }

        erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
        if (draw_list_scene != nullptr) {
            erhe::scene_renderer::Material_set& draw_list_set = draw_list_scene->get_material_set();
            draw_list_set.sync_library(material_span);
            if (draw_list_set.has_gpu()) {
                draw_list_set.update(command_buffer);
            }
        }
    }
}

void App_scenes::set_exclude_unlit_from_shadows(const bool value)
{
    // Draw_list_scene::set_exclude_unlit_from_shadows takes no item-host
    // lock, so iterating under m_mutex is safe here.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        if (!scene_root) {
            continue;
        }
        erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
        if (draw_list_scene != nullptr) {
            draw_list_scene->set_exclude_unlit_from_shadows(value);
        }
    }
}

void App_scenes::set_shadow_tint(const erhe::scene_renderer::Shadow_tint value)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_shadow_tint = value;
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        if (!scene_root) {
            continue;
        }
        erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
        if (draw_list_scene != nullptr) {
            draw_list_scene->set_shadow_tint(value);
        }
    }
}

auto App_scenes::get_pvs_streaming_settings() const -> erhe::scene_renderer::Pvs_streaming_settings
{
    // Clamped here, at the one place the editor settings (loaded from JSON
    // or edited) become streaming settings.
    erhe::scene_renderer::Pvs_streaming_settings settings{};
    if (m_context.editor_settings != nullptr) {
        settings.resident_pages      = static_cast<uint32_t>(std::max(m_context.editor_settings->pvs_resident_pages, 0));
        settings.stream_radius_pages = static_cast<uint32_t>(std::max(m_context.editor_settings->pvs_stream_radius_pages, 0));
    }
    return settings.clamped();
}

void App_scenes::set_pvs_streaming_settings(const erhe::scene_renderer::Pvs_streaming_settings& settings)
{
    // Draw_list_scene::set_pvs_streaming_settings takes no item-host lock,
    // so iterating under m_mutex is safe here.
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        if (!scene_root) {
            continue;
        }
        erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
        if (draw_list_scene != nullptr) {
            draw_list_scene->set_pvs_streaming_settings(settings);
        }
    }
}

void App_scenes::update_node_transforms()
{
    ERHE_PROFILE_FUNCTION();

    // Scene::update_node_transforms() locks the scene's Item_host mutex
    // itself, synchronizing against async workers.
    for (const auto& scene_root : m_scene_roots) {
        scene_root->get_scene().update_node_transforms();
    }
}

void App_scenes::snapshot_render_settings()
{
    ERHE_PROFILE_FUNCTION();
    // The frame being prepared: its frame-in-flight slot is the one the
    // render phase of this frame reads (Scene_root::get_render_joint_poses,
    // Draw_list_scene::get_shadow_bounds, the published draw lists).
    const uint64_t    frame_index      = m_context.graphics_device->get_frame_index();
    const std::size_t frames_in_flight = m_context.graphics_device->get_number_of_frames_in_flight();
    // The frame's culling classification setting (doc/plans/culling.md
    // phase 5): each Draw_list_scene records it in the slot it publishes,
    // for the render phase of this frame.
    // The editor's codegen enum mirrors the library enum value for value.
    static_assert(static_cast<unsigned int>(Culling_classification::cpu) == static_cast<unsigned int>(erhe::scene_renderer::Cull_classification::cpu));
    static_assert(static_cast<unsigned int>(Culling_classification::gpu) == static_cast<unsigned int>(erhe::scene_renderer::Cull_classification::gpu));
    static_assert(static_cast<unsigned int>(erhe::scene_renderer::Cull_classification::count) == 2u);
    static_assert(static_cast<unsigned int>(Lod_cpu_selection::every_frame) == static_cast<unsigned int>(erhe::scene_renderer::Lod_cpu_selection::every_frame));
    static_assert(static_cast<unsigned int>(Lod_cpu_selection::on_demand) == static_cast<unsigned int>(erhe::scene_renderer::Lod_cpu_selection::on_demand));
    static_assert(static_cast<unsigned int>(erhe::scene_renderer::Lod_cpu_selection::count) == 2u);
    const unsigned int cull_classification_value = static_cast<unsigned int>(m_context.render_settings->culling_classification);
    ERHE_VERIFY(cull_classification_value < static_cast<unsigned int>(erhe::scene_renderer::Cull_classification::count));
    const erhe::scene_renderer::Cull_classification cull_classification = static_cast<erhe::scene_renderer::Cull_classification>(cull_classification_value);
    // The frame's occlusion culling setting (doc/plans/occlusion_culling.md),
    // recorded in the slot with the classification.
    const erhe::scene_renderer::Occlusion_culling occlusion_culling = m_context.render_settings->occlusion_culling
        ? erhe::scene_renderer::Occlusion_culling::on
        : erhe::scene_renderer::Occlusion_culling::off;
    // The frame's PVS culling setting (doc/plans/pvs.md), recorded in the
    // slot with the scene's database.
    const erhe::scene_renderer::Pvs_culling pvs_culling = m_context.render_settings->pvs_culling
        ? erhe::scene_renderer::Pvs_culling::on
        : erhe::scene_renderer::Pvs_culling::off;
    // The frame's level of detail settings (graphics preset;
    // doc/plans/lod_gpu_selection.md), recorded in the slot for the
    // frame's lod_header.
    const Graphics_preset_entry& graphics_preset = m_context.render_settings->graphics_preset;
    const erhe::scene_renderer::Lod_frame_settings lod_settings{
        .selection        = graphics_preset.lod_enabled ? erhe::scene_renderer::Lod_selection::on : erhe::scene_renderer::Lod_selection::off,
        .threshold_pixels = graphics_preset.lod_threshold_pixels,
        .bias             = graphics_preset.lod_bias,
        // [0, 1) by definition (Lod_frame_settings); a hand-edited preset
        // file may hold anything.
        .hysteresis_band  = std::clamp(graphics_preset.lod_hysteresis_band, 0.0f, erhe::scene_renderer::max_lod_hysteresis_band),
        .cpu_selection    = static_cast<erhe::scene_renderer::Lod_cpu_selection>(static_cast<unsigned int>(graphics_preset.lod_cpu_selection))
    };
    const int64_t wind_time_ns = m_context.time->get_smooth_simulation_time_ns();
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        // Order: the joint pose capture assigns the skins' joint slots, the
        // publish bakes them into the draw list records and copies the
        // changed lists (doc/editor/editor.md "Frame phases").
        scene_root->snapshot_render_settings(*m_context.render_settings, wind_time_ns, frame_index, frames_in_flight);
        scene_root->prepare_shadow_bounds(frame_index, frames_in_flight);
        scene_root->publish_draw_lists(frame_index, frames_in_flight, cull_classification, occlusion_culling, pvs_culling, lod_settings);
    }
}

void App_scenes::prepare_ray_trace_scenes()
{
    ERHE_PROFILE_FUNCTION();
    // The frame being prepared: Ray_trace_renderer::render, Ddgi_renderer::
    // tick and Radiance_cascades_renderer::tick of this frame read its slot.
    const uint64_t    frame_index      = m_context.graphics_device->get_frame_index();
    const std::size_t frames_in_flight = m_context.graphics_device->get_number_of_frames_in_flight();
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        scene_root->prepare_ray_trace_scene(frame_index, frames_in_flight);
    }
}

auto App_scenes::get_ray_trace_geometry_count() -> std::size_t
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    std::size_t count = 0;
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        const Ray_trace_scene* ray_trace_scene = scene_root->get_ray_trace_scene();
        if (ray_trace_scene != nullptr) {
            count += ray_trace_scene->get_geometry_count();
        }
    }
    return count;
}

void App_scenes::update_scene_animations(const int64_t advance_ns)
{
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        scene_root->get_scene_animation().update(advance_ns);
    }
}

void App_scenes::release_scene_animations(const Scene_root& closing_scene)
{
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        Scene_animation&                               playback  = scene_root->get_scene_animation();
        const std::shared_ptr<erhe::scene::Animation>& animation = playback.get_animation();
        if (scene_root.get() == &closing_scene) {
            playback.release();
        } else if (animation && is_item_of_scene(m_context, *animation, closing_scene)) {
            playback.set_animation({});
        }
    }
}

void App_scenes::update_layout_nodes()
{
    ERHE_PROFILE_FUNCTION();

    // Each Scene keeps its layout nodes in its own Layout_system (the node
    // system of the Layout value group), so this touches only the layout
    // nodes - no per-frame hierarchy scan.
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        scene_root->get_scene().update_layouts();
    }
}

void App_scenes::after_physics_simulation_steps()
{
    ERHE_PROFILE_FUNCTION();

    // Prepare phase (M2): the node-side effects of the steps M1 ran.
    for (const auto& scene_root : m_scene_roots) {
        if (is_saving(*scene_root)) {
            continue;
        }
        // The node flag edits of the activation changes the steps reported.
        scene_root->apply_queued_body_activations();
        if (!scene_root->get_scene_play().is_playing()) {
            continue;
        }
        scene_root->after_physics_simulation_steps();
    }
}

auto App_scenes::get_scene_roots() -> const std::vector<std::shared_ptr<Scene_root>>&
{
    erhe::utility::Thread_roles::assert_main_thread();
    return m_scene_roots;
}

void App_scenes::copy_scene_roots(std::vector<std::shared_ptr<Scene_root>>& out_scene_roots)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    out_scene_roots.clear();
    out_scene_roots.insert(out_scene_roots.end(), m_scene_roots.begin(), m_scene_roots.end());
}

auto App_scenes::is_host_registered(const erhe::Item_host* item_host) -> bool
{
    if (item_host == nullptr) {
        return false;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::shared_ptr<Scene_root>& scene_root : m_scene_roots) {
        if (static_cast<const erhe::Item_host*>(scene_root.get()) == item_host) {
            return true;
        }
    }
    return false;
}

auto App_scenes::get_single_scene_root() -> std::shared_ptr<Scene_root>
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    if (m_scene_roots.size() == 1) {
        return m_scene_roots.front();
    }
    return {};
}

void App_scenes::sanity_check()
{
#if !defined(NDEBUG)
    for (const auto& scene_root : m_scene_roots) {
        scene_root->sanity_check();
    }
#endif
}

auto App_scenes::scene_combo(const char* label, std::shared_ptr<Scene_root>& in_out_selected_entry, const bool empty_option) const -> bool
{
    int selection_index = 0;
    int index = 0;
    std::vector<const char*> names;
    std::vector<std::shared_ptr<Scene_root>> entries;
    const bool empty_entry = empty_option || (!in_out_selected_entry);
    if (empty_entry) {
        names.push_back("(none)");
        entries.push_back({});
        ++index;
    }
    for (const auto& entry : m_scene_roots) {
        names.push_back(entry->get_name().c_str());
        entries.push_back(entry);
        if (in_out_selected_entry == entry) {
            selection_index = index;
        }
        ++index;
    }

    // TODO Move to begin / end combo
    const bool selection_changed =
        ImGui::Combo(
            label,
            &selection_index,
            names.data(),
            static_cast<int>(names.size())
        ) &&
        (in_out_selected_entry != entries.at(selection_index));
    if (selection_changed) {
        in_out_selected_entry = entries.at(selection_index);
    }
    return selection_changed;
}

} // namespace editor
