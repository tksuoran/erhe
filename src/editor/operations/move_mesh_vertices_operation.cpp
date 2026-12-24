#include "operations/move_mesh_vertices_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "editor_log.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "operations/mesh_operation.hpp"
#include "scene/scene_root.hpp"

#include "erhe_graphics/device.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <string>

using erhe::geometry::get_pointf;
using erhe::geometry::set_pointf;
using erhe::geometry::make_convex_hull;

namespace editor {

Move_mesh_vertices_operation::Move_mesh_vertices_operation(Parameters&& parameters)
    : m_parameters{std::move(parameters)}
{
    set_description(
        m_parameters.description.empty()
            ? ("Move " + std::to_string(m_parameters.vertices.size()) + " mesh vertices")
            : m_parameters.description
    );
}

auto Move_mesh_vertices_operation::capture() -> bool
{
    erhe::geometry::Geometry& geometry = *m_parameters.geometry.get();
    const GEO::Mesh&          geo_mesh = geometry.get_mesh();
    m_before_positions.clear();
    m_before_positions.reserve(m_parameters.vertices.size());
    for (const GEO::index_t vertex : m_parameters.vertices) {
        if (vertex >= geo_mesh.vertices.nb()) {
            set_refused(fmt::format("vertex {} out of range", vertex));
            return false;
        }
        m_before_positions.push_back(get_pointf(geo_mesh.vertices, vertex));
    }
    m_before_texcoords.clear();
    m_before_texcoords.reserve(m_parameters.corner_texcoords.size());
    for (const Corner_texcoord_change& change : m_parameters.corner_texcoords) {
        if (change.corner >= geo_mesh.facet_corners.nb()) {
            set_refused(fmt::format("corner {} out of range", change.corner));
            return false;
        }
        m_before_texcoords.push_back(geometry.get_attributes().corner_texcoord(change.set).try_get(change.corner));
    }
    if (!geometry.has_connectivity()) {
        geometry.update_connectivity();
    }
    return true;
}

void Move_mesh_vertices_operation::apply_move()
{
    erhe::geometry::Geometry&        geometry   = *m_parameters.geometry.get();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    erhe::geometry::Frame_carry      frames; // large, so it does not stay on the undo stack
    frames.capture(geometry, m_parameters.vertices);
    for (std::size_t i = 0, end = m_parameters.vertices.size(); i < end; ++i) {
        const glm::vec3& after = m_parameters.after_positions[i];
        set_pointf(geometry.get_mesh().vertices, m_parameters.vertices[i], GEO::vec3f{after.x, after.y, after.z});
    }
    for (const Corner_texcoord_change& change : m_parameters.corner_texcoords) {
        attributes.corner_texcoord(change.set).set(change.corner, GEO::vec2f{change.after.x, change.after.y});
    }
    frames.update(geometry.get_mesh());
    frames.write(attributes, erhe::geometry::Frame_carry_state::after);
    frames.get_changed_before_values(m_before_frames);
}

void Move_mesh_vertices_operation::restore_geometry()
{
    erhe::geometry::Geometry&        geometry   = *m_parameters.geometry.get();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (std::size_t i = 0, end = m_parameters.vertices.size(); i < end; ++i) {
        set_pointf(geometry.get_mesh().vertices, m_parameters.vertices[i], m_before_positions[i]);
    }
    for (std::size_t i = 0, end = m_parameters.corner_texcoords.size(); i < end; ++i) {
        const Corner_texcoord_change&                  change   = m_parameters.corner_texcoords[i];
        erhe::geometry::Attribute_present<GEO::vec2f>& texcoord = attributes.corner_texcoord(change.set);
        if (m_before_texcoords[i].has_value()) {
            texcoord.set(change.corner, m_before_texcoords[i].value());
        } else {
            texcoord.unset(change.corner);
        }
    }
    m_before_frames.restore(attributes);
    m_before_frames.clear();
    m_before_positions = {};
    m_before_texcoords = {};
}

void Move_mesh_vertices_operation::execute(App_context& context)
{
    if (!m_parameters.mesh || !m_parameters.geometry) {
        set_error("Move_mesh_vertices_operation: mesh or geometry is null");
        return;
    }
    if (m_parameters.after_positions.size() != m_parameters.vertices.size()) {
        set_error("Move_mesh_vertices_operation: position count mismatch");
        return;
    }
    erhe::Item_host* item_host = m_parameters.mesh->get_item_host();
    if (item_host == nullptr) {
        set_error("Move_mesh_vertices_operation: item host is null");
        return;
    }
    // unique_lock, not lock_guard: the background-optimize kickoff at the end
    // dispatches through async_for_nodes_with_mesh, which takes this same
    // mutex itself - it must run after an explicit unlock or std::mutex
    // throws "resource deadlock would occur".
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};

    const std::vector<erhe::scene::Mesh_primitive>& primitives = m_parameters.mesh->get_primitives();
    const std::size_t                               index      = m_parameters.primitive_index;
    if (
        (index >= primitives.size()) || !primitives[index].primitive || !primitives[index].primitive->render_shape ||
        (primitives[index].primitive->render_shape->get_geometry_const() != m_parameters.geometry)
    ) {
        set_refused(fmt::format("mesh '{}' primitive {} has another geometry than the move was made for", m_parameters.mesh->get_name(), index));
        return;
    }
    // Of the primitive this execute replaces: an earlier queued frame edit may have changed it.
    const erhe::primitive::Normal_style normal_style = primitives[index].primitive->render_shape->get_normal_style();
    if (!capture()) {
        return;
    }

    // Topology is unchanged: no connect, which would renumber corners and
    // invalidate the stored component indices.
    apply_move();

    // One new Primitive for the (unchanged) Geometry object, shared across
    // every mesh that references it. With worker contexts the optimized
    // variant is rebuilt in the background after the swap (kickoff below).
    erhe::primitive::Build_info build_info = m_parameters.build_info;
    const bool background_optimize =
        build_info.buffer_info.optimize_meshes &&
        (context.graphics_device != nullptr) &&
        context.graphics_device->supports_worker_contexts();
    if (background_optimize) {
        build_info.buffer_info.optimize_meshes = false;
    }
    std::shared_ptr<erhe::primitive::Primitive> new_primitive = std::make_shared<erhe::primitive::Primitive>(m_parameters.geometry);
    // The rebuilt primitive keeps the LOD request of the one it replaces.
    new_primitive->lod_settings = get_geometry_lod_settings(*m_parameters.mesh, m_parameters.geometry.get());
    const bool renderable_ok = new_primitive->make_renderable_mesh(build_info, normal_style);
    const bool raytrace_ok   = new_primitive->make_raytrace();
    ERHE_VERIFY(renderable_ok && raytrace_ok);

    // Shared convex-hull collision shape (same Geometry -> same local-space hull),
    // built lazily on the first referencing mesh that has a body in a scene with a physics world.
    std::shared_ptr<erhe::physics::ICollision_shape> shared_collision_shape;
    const GEO::Mesh&                                 geo_mesh = m_parameters.geometry->get_mesh();

    m_before_physics.clear();
    share_rebuilt_primitive(
        context,
        m_parameters.mesh,
        m_parameters.geometry.get(),
        new_primitive,
        [&](erhe::scene::Mesh& mesh) {
            const Mesh_operation::Entry::Version physics_before = Mesh_operation::capture_physics(mesh);
            m_before_physics.push_back(physics_before);
            Mesh_operation::Entry::Version       physics_after{};
            if (has_physics_world(mesh.get_item_host()) && (physics_before.motion_mode != erhe::physics::Motion_mode::e_none)) {
                if (!shared_collision_shape) {
                    GEO::Mesh convex_hull{};
                    // A moved-vertex result with no volume has no convex hull;
                    // make_convex_hull() logs the reason and the mesh is left
                    // without a rigid body.
                    const bool convex_hull_ok = make_convex_hull(geo_mesh, convex_hull);
                    if (convex_hull_ok) {
                        std::vector<float> coordinates;
                        coordinates.resize(convex_hull.vertices.nb() * 3);
                        for (GEO::index_t vertex : convex_hull.vertices) {
                            const GEO::vec3f p = get_pointf(convex_hull.vertices, vertex);
                            coordinates[3 * vertex + 0] = p.x;
                            coordinates[3 * vertex + 1] = p.y;
                            coordinates[3 * vertex + 2] = p.z;
                        }
                        shared_collision_shape = erhe::physics::ICollision_shape::create_convex_hull_shape_shared(
                            coordinates.data(),
                            static_cast<int>(convex_hull.vertices.nb()),
                            static_cast<int>(3 * sizeof(float))
                        );
                    }
                }

                if (shared_collision_shape) {
                    physics_after.collision_shape = shared_collision_shape;
                    physics_after.motion_mode     = physics_before.motion_mode;
                }
            }
            Mesh_operation::restore_physics(mesh, physics_after);
        },
        &m_before_primitives
    );

    // Background re-optimization: the finalize's snapshot sees the complete
    // base mesh missing its optimized variant, force-rebuilds it on a worker
    // and commits frame-safely; sharers are refreshed by the commit. Unlock
    // first - the dispatcher takes the item host mutex itself.
    scene_lock.unlock();
    if (background_optimize) {
        kickoff_deferred_finalize(context, m_parameters.mesh);
    }
}

void Move_mesh_vertices_operation::undo(App_context& context)
{
    if (!m_parameters.mesh || !m_parameters.geometry) {
        set_error("Move_mesh_vertices_operation: mesh or geometry is null");
        return;
    }
    erhe::Item_host* item_host = m_parameters.mesh->get_item_host();
    if (item_host == nullptr) {
        set_error("Move_mesh_vertices_operation: item host is null");
        return;
    }
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};

    restore_geometry();
    restore_mesh_primitives(
        context,
        m_before_primitives,
        [this](erhe::scene::Mesh& mesh, const std::size_t i) {
            Mesh_operation::restore_physics(mesh, m_before_physics.at(i));
        }
    );
    // A primitive a live drag edited lost its optimized variant at the drag
    // start (Mesh::begin_optimized_variant_edit()): the finalize rebuilds it.
    const bool lost_optimized_variant = std::any_of(
        m_before_primitives.begin(), m_before_primitives.end(),
        [this](const Retained_mesh_primitives& entry) {
            const std::vector<erhe::scene::Mesh_primitive>& primitives = entry.mesh->get_primitives();
            return
                (m_parameters.primitive_index < primitives.size()) &&
                primitives[m_parameters.primitive_index].primitive &&
                !primitives[m_parameters.primitive_index].primitive->optimized_render_shape;
        }
    );
    // The restored primitives are live again; redo captures them anew.
    m_before_primitives.clear();
    m_before_physics.clear();

    const bool background_optimize =
        lost_optimized_variant &&
        m_parameters.build_info.buffer_info.optimize_meshes &&
        (context.graphics_device != nullptr) &&
        context.graphics_device->supports_worker_contexts();
    scene_lock.unlock();
    if (background_optimize) {
        kickoff_deferred_finalize(context, m_parameters.mesh);
    }
}

}
