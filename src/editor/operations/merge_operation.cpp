#include "operations/merge_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "app_settings.hpp"
#include "tools/selection_tool.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/mesh_operation.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "scene/scene_root.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_verify/verify.hpp"

#include <iterator>
#include <memory>
#include <sstream>

using erhe::geometry::to_geo_mat4f;

namespace editor {

Merge_operation::Merge_operation(Parameters&& parameters)
    : m_parameters{std::move(parameters)}
{
    // Items come from Operations::resolve_operation_items: the active scene's
    // selection only (one host, so the reference frame is composed within one
    // world space and no node is detached from another scene into this one),
    // in target-first order - the first mesh-carrying node is the survivor,
    // which is the active mesh when there is one (doc/editor/active_item.md D6).
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_parameters.items;
    if (selected_items.size() < 2) {
        return;
    }

    using erhe::primitive::Normal_style;
    using glm::mat4;

    erhe::physics::Compound_shape_create_info  compound_shape_create_info;
    std::shared_ptr<erhe::geometry::Geometry>  combined_geometry = std::make_shared<erhe::geometry::Geometry>();
    std::shared_ptr<erhe::primitive::Material> material;
    Scene_root* scene_root                = nullptr;
    bool        first_mesh                = true;
    mat4        reference_node_from_world = mat4{1};
    auto        normal_style              = Normal_style::none;

    m_selection_before = selected_items;

    // The survivor is the first mesh-carrying node of the item list, which the
    // resolver already placed there. No depth sort: the user names the survivor
    // by making it the active item, and reordering by hierarchy depth would
    // silently overrule that choice.
    // TODO Re-parent children of nodes that will be detached to
    //      the remaining (first) node.

    std::vector<std::shared_ptr<erhe::geometry::Geometry>> geometries;
    std::vector<mat4> transforms;

    for (const auto& item : m_selection_before) {
        auto shared_node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!shared_node) {
            continue;
        }
        erhe::scene::Node* node = shared_node.get();

        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node);
        if (!mesh) {
            continue;
        }

        mat4 transform;
        const Mesh_operation::Entry::Version physics_state = Mesh_operation::capture_physics(*node);

        Entry source_entry{};
        source_entry.mesh            = mesh;
        source_entry.node            = std::static_pointer_cast<erhe::scene::Node>(node->shared_from_this());
        source_entry.before_parent   = node->get_parent_node();
        source_entry.collision_shape       = physics_state.collision_shape;
        source_entry.collision_shape_scale = physics_state.collision_shape_scale;
        source_entry.motion_mode     = physics_state.motion_mode;

        ERHE_VERIFY(source_entry.before_parent);

        if (first_mesh) {
            scene_root                = static_cast<Scene_root*>(node->node_data.host);
            reference_node_from_world = node->node_from_world();
            transform                 = mat4{1};
            first_mesh                = false;
            m_selection_after.push_back(shared_node);
            m_first_mesh_primitives_before = mesh->get_primitives();
        } else {
            transform = reference_node_from_world * node->world_from_node();
        }

        if (physics_state.collision_shape) {
            // In the first node's space, as the merged geometry: the child takes its scale relative to that node.
            const erhe::scene::Trs_transform relative{transform};
            const glm::vec3 relative_scale = glm::abs(relative.get_scale()) / physics_state.collision_shape_scale;
            const std::shared_ptr<erhe::physics::ICollision_shape> child_shape = make_node_scaled_collision_shape(physics_state.collision_shape, relative_scale);
            if (child_shape) {
                compound_shape_create_info.children.push_back(
                    erhe::physics::Compound_child{
                        .shape     = child_shape,
                        .transform = erhe::physics::Transform{glm::mat3_cast(relative.get_rotation()), relative.get_translation()}
                    }
                );
            }
        }

        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
            const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
            const auto& shape = primitive.render_shape;
            if (!shape) {
                continue;
            }
            const std::shared_ptr<erhe::geometry::Geometry>& geometry = shape->get_geometry();
            if (!geometry) {
                // Merged without it, the mesh would be lost with its node.
                m_refusal = fmt::format("Merge refused: the triangle data of mesh '{}' cannot be read", mesh->get_name());
                return;
            }
            geometries.push_back(geometry);
            transforms.push_back(transform);
            if (!m_parameters.operation) {
                combined_geometry->merge_with_transform(*geometry.get(), to_geo_mat4f(transform));
            }
            if (normal_style == Normal_style::none) {
                normal_style = shape->get_normal_style();
            }
            if (!material) {
                material = mesh_primitive.material;
            }
        }

        m_sources.emplace_back(source_entry);
    }

    if (m_sources.size() < 2) {
        m_sources.clear();
        return;
    }

    if (!compound_shape_create_info.children.empty()) {
        ERHE_VERIFY(scene_root != nullptr);
        const std::shared_ptr<erhe::physics::ICollision_shape> combined_collision_shape = erhe::physics::ICollision_shape::create_compound_shape_shared(
            compound_shape_create_info
        );

        if (scene_root->has_physics_world()) {
            m_combined_collision_shape = combined_collision_shape;
        }
    }

    const uint64_t flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;
    combined_geometry->process({.flags = flags});

    std::shared_ptr<erhe::primitive::Primitive> new_primitive = std::make_shared<erhe::primitive::Primitive>(combined_geometry);
    const bool renderable_ok = new_primitive->make_renderable_mesh(m_parameters.build_info, normal_style);
    const bool raytrace_ok   = new_primitive->make_raytrace();
    ERHE_VERIFY(renderable_ok && raytrace_ok);
    m_first_mesh_primitives_after.emplace_back(new_primitive, material);

    std::stringstream ss;
    ss << fmt::format("[{}] Merge ", get_serial());
    bool first = true;
    for (const auto& entry : m_sources) {
        if (first) {
            first = false;
        } else {
            ss << ", ";
        }
        ss << entry.mesh->get_name();
    }
    set_description(ss.str());
}

void Merge_operation::execute(App_context& context)
{
    ERHE_PROFILE_FUNCTION();

    log_operations->trace("begin Op Execute {}", describe());

    if (!m_refusal.empty()) {
        set_refused(m_refusal);
        return;
    }
    if (m_sources.empty()) {
        return;
    }

    auto* const scene_root = static_cast<Scene_root*>(m_sources.front().node->node_data.host);
    if (scene_root == nullptr) {
        return;
    }

    // The merged node takes the sources' bodies as one.
    std::string refusal = m_combined_collision_shape
        ? get_new_binding_refusal(context, *m_sources.front().node, Physics_binding::rigid_body)
        : std::string{};
    if (!refusal.empty()) {
        set_refused(std::move(refusal));
        return;
    }

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};

#if !defined(NDEBUG)
    auto& scene = scene_root->get_scene();
    scene.sanity_check();
#endif

    // First node should have a mesh
    ERHE_VERIFY(m_sources.front().mesh);

    bool first_entry = true;
    for (Entry& entry : m_sources) {
        ERHE_VERIFY(entry.node != nullptr);
        erhe::scene::Node* node = entry.node.get();

        if (first_entry) {
            // For first mesh: Replace mesh primitives
            swap_mesh_primitives(entry.mesh, m_first_mesh_primitives_after);

            first_entry = false;

            Mesh_operation::Entry::Version combined_version{};
            combined_version.collision_shape = m_combined_collision_shape;
            combined_version.motion_mode     = m_combined_collision_shape
                ? erhe::physics::Motion_mode::e_dynamic
                : erhe::physics::Motion_mode::e_none;
            Mesh_operation::restore_physics(*node, combined_version);
        } else {
            // Recorded at removal, so undo (which re-attaches in reverse
            // removal order) restores the exact sibling order.
            entry.before_index_in_parent = node->get_index_in_parent();
            node->set_parent(std::shared_ptr<erhe::Hierarchy>{});
        }
    }
    // Announce the survivor's geometry swap (eager housekeeping for the
    // component-selection store; any entry for the old geometry goes dormant).
    context.app_message_bus->mesh_geometry_changed.send_message(
        Mesh_geometry_changed_message{.mesh = m_sources.front().mesh}
    );
    context.selection->set_selection(m_selection_after);

#if !defined(NDEBUG)
    scene.sanity_check();
#endif
}

void Merge_operation::undo(App_context& context)
{
    ERHE_PROFILE_FUNCTION();

    if (m_sources.empty()) {
        return;
    }

    auto* const scene_root = static_cast<Scene_root*>(m_sources.front().node->node_data.host);
    if (scene_root == nullptr) {
        return;
    }

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};

#if !defined(NDEBUG)
    auto& scene = scene_root->get_scene();
    scene.sanity_check();
#endif

    // Reverse of the execute order: each removed source goes back at the
    // sibling position it had when it was removed.
    for (auto i = m_sources.rbegin(), end = m_sources.rend(); i != end; ++i) {
        const Entry&       entry = *i;
        erhe::scene::Node* node  = entry.node.get();

        if (i == std::prev(end)) {
            swap_mesh_primitives(entry.mesh, m_first_mesh_primitives_before);

            Mesh_operation::Entry::Version before_version{};
            before_version.collision_shape       = entry.collision_shape;
            before_version.collision_shape_scale = entry.collision_shape_scale;
            before_version.motion_mode     = entry.motion_mode;
            Mesh_operation::restore_physics(*node, before_version);
        } else {
            node->set_parent(entry.before_parent, entry.before_index_in_parent);
        }
    }
    // Announce the geometry restore. The component-selection store re-binds the
    // original survivor geometry, so any dormant entry for it becomes live again
    // automatically via is_live().
    context.app_message_bus->mesh_geometry_changed.send_message(
        Mesh_geometry_changed_message{.mesh = m_sources.front().mesh}
    );
    context.selection->set_selection(m_selection_before);

#if !defined(NDEBUG)
    scene.sanity_check();
#endif
}

}
