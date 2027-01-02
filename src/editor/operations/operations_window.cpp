#include "operations/operations_window.hpp"
#include "operations/normal_weld.hpp"
#include "geometry_graph/decimate_mesh.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "prefabs/instance_structure.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"
#include "editor_item_bits.hpp"

#include "app_context.hpp"
#include "scene/scene_save_service.hpp"
#if defined(ERHE_USE_RECAST)
#   include "scene/navigation_build_job.hpp"
#endif
#include "config/generated/editor_settings_config.hpp"
#include "app_scenes.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_load_task.hpp"
#include "assets/asset_manager.hpp"
#include "brushes/brush.hpp"
#include "app_settings.hpp"
#include "content_library/content_library.hpp"
#include "items.hpp"
#include "operations/center_transform.hpp"
#include "operations/compound_operation.hpp"
#include "operations/flip_joint_operation.hpp"
#include "operations/geometry_operations.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/item_parent_change_operation.hpp"
#include "operations/merge_operation.hpp"
#include "operations/mesh_operation.hpp"
#include "operations/move_mesh_vertices_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "operations/scene_open_operation.hpp"
#include "operations/separate_operation.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "parsers/gltf.hpp"
#include "parsers/gltf_extensions_export.hpp"
#include "parsers/usd.hpp"
#include "parsers/physics_export.hpp"
#include "prefabs/prefab_library.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "scene/joint.hpp"
#include "scene/joint_system.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_builder.hpp"
#include "scene/scene_commands.hpp"
#include "scene/scene_commit_queue.hpp"
#include "scene/scene_root.hpp"

#include <algorithm>
#include <exception>
#include "scene/viewport_scene_views.hpp"
#include "brushes/reference_frame.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/selection_tool.hpp"
#include "transform/channel_locks.hpp"
#include "windows/item_tree_window.hpp"
#include "windows/window_placement.hpp"

#include "erhe_rendergraph/rendergraph_node.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_window/window_event_handler.hpp"
#include "config/generated/scene_config.hpp"
#include "config/generated/operation_params.hpp"
#include "operations/operation_drag_payload.hpp"
#include "erhe_defer/defer.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"

#include <geogram/mesh/mesh.h>

#include <cmath>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <imgui/imgui.h>

#if defined(ERHE_WINDOW_LIBRARY_SDL)
# include <SDL3/SDL_dialog.h>
#endif

#include <taskflow/taskflow.hpp>  // Taskflow is header-only

namespace editor {

namespace {

using erhe::geometry::get_pointf;
using erhe::geometry::mesh_facet_centerf;
using erhe::geometry::to_geo_mat4f;
using erhe::geometry::to_glm_mat4;

// One selected mesh component (vertex / edge / face) resolved to world space,
// plus the owning node and enough source identity to build a face frame.
class Selected_component
{
public:
    std::shared_ptr<erhe::scene::Node>        node;
    std::shared_ptr<erhe::geometry::Geometry> geometry;                  // face only (to build the TNB frame)
    glm::vec3                                 world_position {0.0f};      // vertex pos / edge midpoint / facet centroid
    glm::vec3                                 world_direction{0.0f};      // edge only: unit tangent (zero if degenerate)
    float                                     world_size{0.0f};          // edge only: edge length in world (for Align with Scale)
    GEO::index_t                              facet{GEO::NO_INDEX};       // face only
};

// A facet's world-space frame for Align: an orthonormal (unit-axis) TNB basis
// plus the centroid translation, and a characteristic facet size used to derive
// a uniform scale factor in Align with Scale.
class Face_frame
{
public:
    glm::mat4 basis{1.0f};
    float     scale{0.0f};
};

// Shortest-arc rotation taking unit vector `from` onto unit vector `to`. Callers
// pass `to` chosen as the nearer of +-target, so the two are never antiparallel
// and the cross product is well defined; returns identity when already aligned.
[[nodiscard]] auto shortest_arc(const glm::vec3& from, const glm::vec3& to) -> glm::quat
{
    const float d = glm::dot(from, to);
    if (d >= 1.0f - 1e-6f) {
        return glm::quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    const glm::vec3 axis = glm::cross(from, to);
    const float     s    = std::sqrt((1.0f + d) * 2.0f);
    const float     inv  = 1.0f / s;
    return glm::normalize(glm::quat{s * 0.5f, axis.x * inv, axis.y * inv, axis.z * inv});
}

// Append every selected component of `mode` (across all live entries, in entry
// then sorted-component order) resolved to world space. Allocating: call only on
// invocation, never per frame.
void gather_components(Mesh_component_selection& selection, const Mesh_component_mode mode, std::vector<Selected_component>& out)
{
    out.clear();
    for (const Mesh_component_entry& entry : selection.get_entries()) {
        if (!selection.is_live(entry)) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!mesh || !geometry) {
            continue;
        }
        erhe::scene::Node* const node = mesh.get();
        if (node == nullptr) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node_shared = std::dynamic_pointer_cast<erhe::scene::Node>(node->shared_from_this());
        if (!node_shared) {
            continue;
        }
        const glm::mat4  world_from_node = node->world_from_node();
        const GEO::Mesh& geo_mesh        = geometry->get_mesh();
        const auto to_world = [&](const GEO::vec3f& p) -> glm::vec3 {
            return glm::vec3{world_from_node * glm::vec4{p.x, p.y, p.z, 1.0f}};
        };

        switch (mode) {
            case Mesh_component_mode::vertex: {
                for (const GEO::index_t vertex : entry.vertices) {
                    Selected_component& component = out.emplace_back();
                    component.node           = node_shared;
                    component.world_position = to_world(get_pointf(geo_mesh.vertices, vertex));
                }
                break;
            }
            case Mesh_component_mode::edge: {
                for (const Mesh_edge_key& edge : entry.edges) {
                    const glm::vec3 world_p0 = to_world(get_pointf(geo_mesh.vertices, edge.first));
                    const glm::vec3 world_p1 = to_world(get_pointf(geo_mesh.vertices, edge.second));
                    const glm::vec3 delta    = world_p1 - world_p0;
                    const float     len      = glm::length(delta);

                    Selected_component& component = out.emplace_back();
                    component.node            = node_shared;
                    component.world_position  = 0.5f * (world_p0 + world_p1);
                    component.world_direction = (len > 1e-8f) ? (delta / len) : glm::vec3{0.0f};
                    component.world_size      = len;
                }
                break;
            }
            case Mesh_component_mode::face: {
                for (const GEO::index_t facet : entry.facets) {
                    Selected_component& component = out.emplace_back();
                    component.node           = node_shared;
                    component.geometry       = geometry;
                    component.facet          = facet;
                    component.world_position = to_world(mesh_facet_centerf(geo_mesh, facet));
                }
                break;
            }
            case Mesh_component_mode::object:
            default: {
                break;
            }
        }
    }
}

// World-space TNB basis (axes in columns, centroid in translation) for a facet,
// with the given normal orientation. Reuses the brush-placement Reference_frame:
// build it in geometry-local space, then push it through world_from_node.
[[nodiscard]] auto facet_world_frame(const Selected_component& component, const Frame_orientation orientation) -> Face_frame
{
    Reference_frame frame{component.geometry->get_mesh(), component.facet, 0, 0, orientation};
    frame.transform_by(to_geo_mat4f(component.node->world_from_node()));
    return Face_frame{
        .basis = to_glm_mat4(frame.transform(0.0f)),
        .scale = frame.scale()
    };
}

// Build an undoable node transform that left-multiplies `world_delta` onto the
// moved node's current world matrix (rigid delta -> the node's own scale/shear is
// preserved), converting back to a parent-relative transform.
[[nodiscard]] auto make_align_operation(const std::shared_ptr<erhe::scene::Node>& moved_node, const glm::mat4& world_delta) -> std::shared_ptr<Node_transform_operation>
{
    erhe::scene::Node* const node                   = moved_node.get();
    const glm::mat4          new_world_from_node    = world_delta * node->world_from_node();
    const glm::mat4          parent_from_node_after = node->parent_from_world() * new_world_from_node;

    return std::make_shared<Node_transform_operation>(
        Node_transform_operation::Parameters{
            .node                    = moved_node,
            .parent_from_node_before = node->parent_from_node_transform(),
            .parent_from_node_after  = erhe::scene::Trs_transform{parent_from_node_after},
            .xform_op_stack_before   = node->copy_xform_op_stack(),
            .time_duration           = 0.0f
        }
    );
}

// Step 41: the attachment follow operation of the nodes moved by the entry's earlier operations, appended last.
void append_attachment_follow_ups(App_context& context, const std::vector<std::shared_ptr<erhe::scene::Node>>& moved_nodes, std::vector<std::shared_ptr<Operation>>& out_operations)
{
    if (context.level_kits != nullptr) {
        context.level_kits->append_attachment_follow_ups(moved_nodes, out_operations);
    }
}

[[nodiscard]] auto queue_align(App_context& context, const std::shared_ptr<erhe::scene::Node>& moved_node, const glm::mat4& world_delta) -> bool
{
    Compound_operation::Parameters compound{};
    compound.operations.push_back(make_align_operation(moved_node, world_delta));
    append_attachment_follow_ups(context, {moved_node}, compound.operations);
    context.operation_stack->queue(
        (compound.operations.size() == 1) ? compound.operations.front() : std::make_shared<Compound_operation>(std::move(compound))
    );
    return true;
}

// Result of resolving the current two-component selection into the rigid delta
// that aligns the moved node onto the anchor, plus the contact-feature geometry
// the Add Joint operation needs (the world feature point, and the world hinge
// axis: the alignment edge direction for edges, the surface normal for faces).
class Alignment
{
public:
    bool                               valid           {false};
    Mesh_component_mode                mode            {Mesh_component_mode::object};
    std::shared_ptr<erhe::scene::Node> anchor_node;                       // stays put
    std::shared_ptr<erhe::scene::Node> moved_node;                        // transformed by world_delta
    glm::mat4                          world_delta     {1.0f};
    glm::vec3                          world_position  {0.0f};            // contact feature point (anchor)
    glm::vec3                          world_hinge_axis{0.0f};            // edge dir / face normal; zero for vertex
};

// Shared by Align and Add Joint: gather the two selected components, validate,
// and compute the rigid delta (and feature geometry). apply_scale enables the
// optional uniform match-size used by "Align with Scale" (never by Add Joint, so
// joined bodies are not resized).
[[nodiscard]] auto compute_alignment(Mesh_component_selection& selection, const bool apply_scale) -> Alignment
{
    Alignment result{};
    const Mesh_component_mode mode = selection.get_mode();
    if (!is_topology_edit_mode(mode)) {
        log_operations->info("Align needs Point, Edge or Face mode");
        return result;
    }

    std::vector<Selected_component> components;
    gather_components(selection, mode, components);
    if (components.size() != 2) {
        log_operations->info("Align: requires exactly two selected {} components (have {})", c_str(mode), components.size());
        return result;
    }

    const Selected_component& anchor = components[0]; // first-selected component stays put
    const Selected_component& moved  = components[1]; // its node is transformed to align onto the anchor
    if (!anchor.node || !moved.node) {
        return result;
    }
    if (anchor.node == moved.node) {
        log_operations->info("Align: both components are on the same node; nothing to align");
        return result;
    }

    result.mode           = mode;
    result.anchor_node    = anchor.node;
    result.moved_node     = moved.node;
    result.world_position = anchor.world_position;

    switch (mode) {
        case Mesh_component_mode::vertex: {
            // Translate-only: colocate the two vertex positions (a vertex has no
            // inherent size or direction, so apply_scale has no effect here).
            result.world_delta = glm::translate(glm::mat4{1.0f}, anchor.world_position - moved.world_position);
            result.valid       = true;
            return result;
        }

        case Mesh_component_mode::edge: {
            if ((glm::length(anchor.world_direction) < 0.5f) || (glm::length(moved.world_direction) < 0.5f)) {
                return result; // degenerate (zero-length) edge
            }
            // Choose same vs opposite edge direction by least rotation (nearer of
            // +-dir_a). Roll about the edge axis is left free (shortest-arc).
            const glm::vec3 dir_a    = anchor.world_direction;
            const glm::vec3 dir_b    = moved.world_direction;
            const glm::vec3 target   = (glm::dot(dir_b, dir_a) >= 0.0f) ? dir_a : -dir_a;
            const glm::quat rotation = shortest_arc(dir_b, target);

            const float     scale     = (apply_scale && (moved.world_size > 1e-6f)) ? (anchor.world_size / moved.world_size) : 1.0f;
            const glm::mat4 scale_mat = glm::scale(glm::mat4{1.0f}, glm::vec3{scale});

            const glm::mat4 to_pivot    = glm::translate(glm::mat4{1.0f}, -moved.world_position);
            const glm::mat4 rotate      = glm::mat4_cast(rotation);
            const glm::mat4 from_anchor = glm::translate(glm::mat4{1.0f}, anchor.world_position);
            result.world_delta      = from_anchor * rotate * scale_mat * to_pivot;
            result.world_hinge_axis = dir_a; // hinge about the (now collinear) alignment edge
            result.valid            = true;
            return result;
        }

        case Mesh_component_mode::face: {
            // Align the moved face's frame (normal flipped via Frame_orientation::in)
            // onto the anchor face's frame (Frame_orientation::out), gluing the faces.
            const Face_frame anchor_frame = facet_world_frame(anchor, Frame_orientation::out);
            const Face_frame moved_frame  = facet_world_frame(moved,  Frame_orientation::in);

            const float     scale     = (apply_scale && (moved_frame.scale > 1e-6f)) ? (anchor_frame.scale / moved_frame.scale) : 1.0f;
            const glm::mat4 scale_mat = glm::scale(glm::mat4{1.0f}, glm::vec3{scale});
            result.world_delta      = anchor_frame.basis * scale_mat * glm::inverse(moved_frame.basis);
            // Reference_frame::transform() columns are [T | N | B | O]; column 1 is
            // the surface normal -> hinge about the common normal axis.
            result.world_hinge_axis = glm::normalize(glm::vec3{anchor_frame.basis[1]});
            result.valid            = true;
            return result;
        }

        case Mesh_component_mode::object:
        default: {
            return result;
        }
    }
}

// Nearest self-or-ancestor live rigid body (the body a node "belongs" to).
// Mirrors Joint_system's find_nearest_body.
[[nodiscard]] auto nearest_rigid_body(erhe::scene::Node* node) -> erhe::physics::IRigid_body*
{
    while (node != nullptr) {
        erhe::physics::IRigid_body* const rigid_body = get_node_rigid_body(*node);
        if (rigid_body != nullptr) {
            return rigid_body;
        }
        node = node->get_parent_node().get();
    }
    return nullptr;
}

// Nearest self-or-ancestor node carrying rigid-body values (the body node a
// node "belongs" to), whether or not its body is live.
[[nodiscard]] auto nearest_body_node(erhe::scene::Node* node) -> erhe::scene::Node*
{
    while (node != nullptr) {
        if (carries_node_physics(*node)) {
            return node;
        }
        node = node->get_parent_node().get();
    }
    return nullptr;
}

// Rigid (rotation + translation, scale dropped) world transform of a node, the
// same convention Node_physics uses to drive its rigid body.
[[nodiscard]] auto node_rigid_world(const erhe::scene::Node& node) -> glm::mat4
{
    const erhe::scene::Trs_transform& world_from_node = node.world_from_node_transform();
    return glm::translate(glm::mat4{1.0f}, world_from_node.get_translation()) * glm::mat4_cast(world_from_node.get_rotation());
}

[[nodiscard]] auto to_physics_transform(const glm::mat4& rigid) -> erhe::physics::Transform
{
    return erhe::physics::Transform{glm::mat3{rigid}, glm::vec3{rigid[3]}};
}

// True when the joint settings describe a hinge: the three translation axes are
// fixed, the two angular axes other than X are fixed, and the X angular axis is
// not. Matches how Add Joint builds a hinge (two off-axis angular locks) versus
// a ball joint (no angular locks); a ranged (min != max) limit does not count as
// fixed, so a limited hinge still reads as a hinge.
[[nodiscard]] auto is_hinge_settings(const erhe::physics::Physics_joint_settings* settings) -> bool
{
    if (settings == nullptr) {
        return false;
    }
    return
        settings->is_axis_fixed(0) &&
        settings->is_axis_fixed(1) &&
        settings->is_axis_fixed(2) &&
        !settings->is_axis_fixed(3) &&
        settings->is_axis_fixed(4) &&
        settings->is_axis_fixed(5);
}

// One hinge joint the selected node is a rigid-body party of, resolved for Flip
// Joint: which body to flip (moved_node), that body's joint frame node to re-pin
// (frame_node), the other party body left untouched (other_node), the live joint,
// and the unmoved side's rigid world hinge frame F (column 0 = hinge axis,
// translation = pivot) that the flip pivots about and the frame node is re-pinned to.
class Flip_joint_target
{
public:
    bool                               valid{false};
    std::shared_ptr<Joint>             joint;
    std::shared_ptr<erhe::scene::Node> moved_node;
    std::shared_ptr<erhe::scene::Node> frame_node;
    std::shared_ptr<erhe::scene::Node> other_node;
    glm::mat4                          hinge_frame{1.0f};
};

// Scan the scene for the first hinge joint that the selected node is a rigid-body
// party of (both parties must be live rigid bodies). The selected node resolves to
// its nearest rigid-body node, so selecting the body, a child mesh, or the joint
// frame node all pick the same party.
[[nodiscard]] auto find_flip_joint_target(Scene_root& scene_root, const std::shared_ptr<erhe::scene::Node>& selected_node) -> Flip_joint_target
{
    Flip_joint_target result{};
    if (!selected_node) {
        return result;
    }
    erhe::scene::Node* const selected_body_node = nearest_body_node(selected_node.get());
    if ((selected_body_node == nullptr) || (get_node_rigid_body(*selected_body_node) == nullptr)) {
        return result;
    }

    const auto as_shared = [](erhe::scene::Node* node) -> std::shared_ptr<erhe::scene::Node> {
        return std::dynamic_pointer_cast<erhe::scene::Node>(node->shared_from_this());
    };

    for (const std::unique_ptr<Joint_entry>& entry : scene_root.get_joint_system().get_entries()) {
        Joint& joint = *entry->joint;
        if (!is_hinge_settings(joint.get_settings().get())) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> frame_0 = joint.get_body_0();
        const std::shared_ptr<erhe::scene::Node> frame_1 = joint.get_body_1();
        if (!frame_0 || !frame_1) {
            continue; // Flip needs two body parties (body-to-world joints are skipped)
        }
        erhe::scene::Node* const body_a_node = nearest_body_node(frame_0.get());
        erhe::scene::Node* const body_b_node = nearest_body_node(frame_1.get());
        if ((body_a_node == nullptr) || (body_b_node == nullptr) || (body_a_node == body_b_node)) {
            continue;
        }
        if ((get_node_rigid_body(*body_a_node) == nullptr) || (get_node_rigid_body(*body_b_node) == nullptr)) {
            continue;
        }

        if (selected_body_node == body_a_node) {
            // Flip side A; the unmoved hinge frame is side B's frame node.
            result.valid       = true;
            result.joint       = entry->joint_weak.lock();
            result.moved_node  = as_shared(body_a_node);
            result.frame_node  = frame_0;
            result.other_node  = as_shared(body_b_node);
            result.hinge_frame = node_rigid_world(*frame_1.get());
            return result;
        }
        if (selected_body_node == body_b_node) {
            // Flip side B; the unmoved hinge frame is side A's frame node.
            result.valid       = true;
            result.joint       = entry->joint_weak.lock();
            result.moved_node  = as_shared(body_b_node);
            result.frame_node  = frame_1;
            result.other_node  = as_shared(body_a_node);
            result.hinge_frame = node_rigid_world(*frame_0.get());
            return result;
        }
    }
    return result;
}

// Searches the joint's free rotational DOF for an orientation of the moved body
// that does not interpenetrate. The free DOF are exactly the joint's free axes:
// roll about the hinge axis (edge / face), or any rotation (vertex ball joint).
// Candidates are tried in increasing-perturbation order, so the result is the
// least change from the base alignment that removes the overlap. The bodies are
// never moved: each candidate is tested by querying the moved body's shape at the
// trial transform (would_bodies_intersect / would_body_intersect_world), so the
// physics world is left untouched. avoid_whole_world selects whether the search
// avoids only the anchor body or every other body in the world. Returns the
// chosen world delta, or nullopt when every tried orientation still
// interpenetrates.
//
// anchor_world / moved_world are the node-derived rigid world transforms (so the
// test matches the rendered poses even when the simulation has not synced the
// bodies); every composed delta is rigid, so the trial transform stays a clean
// rotation + translation.
[[nodiscard]] auto find_non_intersecting_delta(
    const erhe::physics::IWorld&      world,
    const erhe::physics::IRigid_body& moved_body,
    const erhe::physics::IRigid_body& anchor_body,
    const glm::mat4&                  anchor_world,
    const glm::mat4&                  moved_world,
    const Alignment&                  alignment,
    const float                       penetration_tolerance,
    const bool                        avoid_whole_world
) -> std::optional<glm::mat4>
{
    const glm::mat4 to_pivot   = glm::translate(glm::mat4{1.0f}, -alignment.world_position);
    const glm::mat4 from_pivot = glm::translate(glm::mat4{1.0f},  alignment.world_position);

    std::vector<glm::quat> candidates;
    candidates.push_back(glm::quat{1.0f, 0.0f, 0.0f, 0.0f}); // identity = base alignment
    if (alignment.mode == Mesh_component_mode::vertex) {
        // Ball joint: all rotations free. Best-effort sweep about the principal axes.
        const glm::vec3 axes[3] = { glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 0.0f, 1.0f} };
        for (int step = 1; step <= 11; ++step) {
            const float angle = glm::two_pi<float>() * static_cast<float>(step) / 12.0f;
            for (const glm::vec3& axis : axes) {
                candidates.push_back(glm::angleAxis(angle, axis));
            }
        }
    } else {
        // Hinge: roll about the hinge axis, sweeping +- away from the base so the
        // nearest non-intersecting roll is found first.
        const glm::vec3 axis  = glm::normalize(alignment.world_hinge_axis);
        const int       steps = 180; // 1 degree resolution over a half turn
        for (int i = 1; i <= steps; ++i) {
            const float angle = glm::pi<float>() * static_cast<float>(i) / static_cast<float>(steps);
            candidates.push_back(glm::angleAxis( angle, axis));
            candidates.push_back(glm::angleAxis(-angle, axis));
        }
    }

    const erhe::physics::Transform anchor_transform = to_physics_transform(anchor_world);
    for (const glm::quat& q : candidates) {
        const glm::mat4                extra           = from_pivot * glm::mat4_cast(q) * to_pivot;
        const glm::mat4                delta           = extra * alignment.world_delta;
        const erhe::physics::Transform moved_transform = to_physics_transform(delta * moved_world);
        const bool intersects = avoid_whole_world
            ? world.would_body_intersect_world(moved_body, moved_transform, penetration_tolerance)
            : world.would_bodies_intersect(moved_body, moved_transform, anchor_body, anchor_transform, penetration_tolerance);
        if (!intersects) {
            return delta;
        }
    }
    return std::nullopt;
}

} // anonymous namespace

auto Operations::is_component_selection_active() const -> bool
{
    const Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
    return (mesh_component_selection != nullptr) &&
           is_mesh_component_mode(mesh_component_selection->get_mode()) &&
           !mesh_component_selection->is_empty();
}

void Operations::grow_component_selection()
{
    if (m_context.mesh_component_selection != nullptr) {
        m_context.mesh_component_selection->grow();
    }
}

void Operations::shrink_component_selection()
{
    if (m_context.mesh_component_selection != nullptr) {
        m_context.mesh_component_selection->shrink();
    }
}

namespace {

// A geometry operation edits the meshes of its items: a locked kit layout node's children are not edited directly.
[[nodiscard]] auto get_items_refusal(const std::vector<std::shared_ptr<erhe::Item_base>>& items) -> std::optional<std::string>
{
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(item.get());
        if ((node != nullptr) && is_locked_kit_layout(*node)) {
            return fmt::format("'{}' is a locked kit layout node; its children are made from its values", node->get_name());
        }
        if (std::optional<std::string> refusal = read_only_part_refusal(*item); refusal.has_value()) {
            return refusal;
        }
    }
    return {};
}

} // anonymous namespace

auto Operations::refuse(std::string reason) -> bool
{
    log_operations->info("Operation refused: {}", reason);
    m_operation_refusal = std::move(reason);
    return false;
}

auto Operations::run_reporting_refusal(const std::function<void()>& operation) -> std::string
{
    m_operation_refusal.clear();
    operation();
    return std::exchange(m_operation_refusal, std::string{});
}

auto Operations::resolve_operation_items(
    const bool                                     selection_aware,
    const Operation_reference                      reference,
    std::vector<std::shared_ptr<erhe::Item_base>>& out_items
) -> bool
{
    const auto accept_items = [this, &out_items]() -> bool {
        std::optional<std::string> refusal = get_items_refusal(out_items);
        return refusal.has_value() ? refuse(std::move(refusal.value())) : true;
    };
    out_items.clear();
    if (is_component_selection_active()) {
        if (!selection_aware) {
            return refuse("the operation is not available while a mesh component selection is active");
        }
        if (!is_topology_edit_mode(m_context.mesh_component_selection->get_mode()) && m_context.mesh_component_selection->has_live_mode_selection()) {
            return refuse("the operation is not available in Corner mode: it needs Point, Edge or Face mode");
        }
        // Gather the distinct nodes carrying a live component selection.
        Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
        std::set<erhe::scene::Node*> seen;
        for (const Mesh_component_entry& entry : mesh_component_selection->get_entries()) {
            if (!mesh_component_selection->is_live(entry)) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
            if (!mesh) {
                continue;
            }
            erhe::scene::Node* node = mesh.get();
            if (node == nullptr) {
                continue;
            }
            if (!seen.insert(node).second) {
                continue;
            }
            std::shared_ptr<erhe::Item_base> item = std::dynamic_pointer_cast<erhe::Item_base>(node->shared_from_this());
            if (item) {
                out_items.push_back(std::move(item));
            }
        }
        if (!out_items.empty()) {
            return accept_items();
        }
        // A component mode is active but nothing is live (e.g. all entries dormant):
        // fall through to the object selection rather than silently doing nothing.
    }
    // Commands targeting scene-hosted items act on the ACTIVE scene's
    // selection only (selection in other scenes persists but is never an
    // invisible participant in an operation).
    const std::shared_ptr<Scene_root> active_scene_root = m_context.selection->get_active_scene_root();
    if (!active_scene_root) {
        return refuse("no active scene");
    }
    out_items = m_context.selection->get_hosted_selection(static_cast<erhe::Item_host*>(active_scene_root.get()));

    // The active item is the operation's reference (doc/editor/active_item.md D6):
    // when it is a node carrying a mesh it becomes the FIRST item, which is the
    // target of Merge_operation and of the CSG booleans. This is the one place
    // the target rule is implemented; every consumer reads out_items.front().
    // An active mesh that is NOT selected joins the items only for an operation
    // that has a target (Blender join); an operation with operands only acts on
    // what the user selected.
    const std::shared_ptr<erhe::scene::Node> active_node = m_context.selection->get_active_item_as<erhe::scene::Node>();
    if (active_node && erhe::scene::get_mesh(active_node.get())) {
        const auto i = std::find_if(
            out_items.begin(),
            out_items.end(),
            [&active_node](const std::shared_ptr<erhe::Item_base>& item) {
                return item.get() == static_cast<erhe::Item_base*>(active_node.get());
            }
        );
        if (i != out_items.end()) {
            std::rotate(out_items.begin(), i, i + 1);
        } else if (reference == Operation_reference::active_is_target) {
            out_items.insert(out_items.begin(), active_node);
        }
    }
    return accept_items();
}

template<typename T>
void Operations::async_mesh_operation(const bool selection_aware, const Operation_reference reference)
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(selection_aware, reference, items)) {
        return;
    }
    async_for_nodes_with_mesh(
        m_context,
        items,
        [this](Mesh_operation_parameters&& mesh_operation_parameters)
        {
            // Runs on a tf::Executor worker: queue() is main-thread-only.
            m_context.operation_stack->queue_from_thread(
                std::make_shared<T>(std::move(mesh_operation_parameters))
            );
        }
    );
}

void Operations::on_scene_opened(const std::shared_ptr<Scene_root>& scene_root)
{
    log_operations->info("Scene loaded: {}", scene_root->get_name());
    // The content library is shown nested under the Scene row in the
    // Hierarchy (browser) window (#240); the standalone Content
    // Library window was removed (#241).
    auto browser_window = scene_root->make_browser_window(
        *m_context.imgui_renderer,
        *m_context.imgui_windows,
        m_context,
        *m_context.app_settings
    );
    browser_window->show_window();
    // Dock (tab) the new scene's Hierarchy window with the existing one
    // instead of leaving it floating at ImGui's default cascade position
    // (#258).
    apply_hierarchy_window_placement(*m_context.imgui_windows, *browser_window);

    // Show the loaded scene in a viewport window: repurposes an existing
    // viewport that shows no scene when one exists (#265 follow-up), else
    // creates a new one docked (tabbed) with the existing viewport (#258)
    // and brings its tab to the front. On OpenXR the headset path renders the
    // scene and there is no desktop window host for a viewport window to
    // feed, so no viewport is opened (same rule as Scene_builder).
    if (!m_context.OpenXR) {
        m_context.scene_views->open_new_viewport_scene_view_node(scene_root);
    }

    // Attach the global tools (Hud / Hotbar / OpenXR Headset_view) to this
    // scene if none existed yet -- e.g. a load-only commands.json with no
    // scene.create. on_scene_created() ignores this once the tools are
    // already homed in an earlier (created) scene.
    m_context.app_message_bus->scene_created.send_message(
        Scene_created_message{ scene_root }
    );
    // After the tools are homed: their meshes are content of the scene too.
    m_context.app_message_bus->scene_content_ready.send_message(Scene_content_ready_message{scene_root});
}

void Operations::async_for_selected_nodes_with_mesh(std::function<void(Mesh_operation_parameters&&)> op, const bool selection_aware)
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(selection_aware, Operation_reference::operands_only, items)) {
        return;
    }
    async_for_nodes_with_mesh(m_context, items, op);
}

Scene_focus_key_command::Scene_focus_key_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const std::string_view    name,
    const Action              action,
    std::function<bool()>     callback
)
    : Lambda_command{commands, name, std::move(callback)}
    , m_context     {context}
    , m_action      {action}
{
}

auto Scene_focus_key_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    const bool scene_target = (m_action == Action::delete_selection)
        ? m_context.selection->is_scene_delete_key_target()
        : m_context.selection->is_scene_edit_focus();
    return scene_target && try_call();
}

Operations::Operations(
    const Scene_config&          scene_config,
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus
)
    : Imgui_window                {imgui_renderer, imgui_windows, "Operations", "operations"}
    , m_context                   {app_context}
    , m_merge_command             {commands, "Geometry.Merge",                 [this]() -> bool { merge           (); return true; } }
    , m_align_command             {commands, "Geometry.Align",                 [this]() -> bool { return align_selection(false); } }
    , m_align_with_scale_command  {commands, "Geometry.AlignWithScale",        [this]() -> bool { return align_selection(true ); } }
    , m_add_joint_command         {commands, "Geometry.AddJoint",              [this]() -> bool { return add_joint  (); } }
    , m_flip_joint_command        {commands, "Geometry.FlipJoint",             [this]() -> bool { return flip_joint (); } }
    , m_triangulate_command       {commands, "Geometry.Triangulate",           [this]() -> bool { triangulate       (); return true; } }
    , m_normalize_command         {commands, "Geometry.Normalize",             [this]() -> bool { normalize         (); return true; } }
    , m_bake_transform_command    {commands, "Geometry.BakeTransform",         [this]() -> bool { bake_transform    (); return true; } }
    , m_center_transform_command  {commands, "Geometry.CenterTransform",       [this]() -> bool { center_transform  (); return true; } }
    , m_reset_transform_command   {commands, "Geometry.ResetTransform",        [this]() -> bool { reset_transform   (); return true; } }
    , m_reverse_command           {commands, "Geometry.Reverse",               [this]() -> bool { reverse           (); return true; } }
    , m_repair_command            {commands, "Geometry.Repair",                [this]() -> bool { repair            (); return true; } }
    , m_weld_command              {commands, "Geometry.Weld",                  [this]() -> bool { weld              (); return true; } }
    , m_remesh_command            {commands, "Geometry.Remesh.Isotropic",      [this]() -> bool { remesh            (); return true; } }
    , m_anisotropic_remesh_command{commands, "Geometry.Remesh.Anisotropic",    [this]() -> bool { anisotropic_remesh(); return true; } }
    , m_decimate_command          {commands, "Geometry.Remesh.Decimate",       [this]() -> bool { decimate          (); return true; } }
    , m_smooth_command            {commands, "Geometry.Remesh.Smooth",         [this]() -> bool { smooth            (); return true; } }
    , m_make_atlas_command        {commands, "Geometry.MakeAtlas",             [this]() -> bool { make_atlas        (); return true; } }

    , m_difference_command        {commands, "Geometry.Difference",                [this]() -> bool { difference    (); return true; } }
    , m_intersection_command      {commands, "Geometry.Intersection",              [this]() -> bool { intersection  (); return true; } }
    , m_union_command             {commands, "Geometry.Union",                     [this]() -> bool { union_        (); return true; } }

    , m_catmull_clark_command     {commands, "Geometry.Subdivision.Catmull-Clark", [this]() -> bool { catmull_clark (); return true; } }
    , m_sqrt3_command             {commands, "Geometry.Subdivision.Sqrt3",         [this]() -> bool { sqrt3         (); return true; } }

    , m_dual_command              {commands, "Geometry.Conway.Dual",               [this]() -> bool { dual          (); return true; } }
    , m_join_command              {commands, "Geometry.Conway.Join",               [this]() -> bool { join          (); return true; } }
    , m_kis_command               {commands, "Geometry.Conway.Kis",                [this]() -> bool { kis           (); return true; } }
    , m_meta_command              {commands, "Geometry.Conway.Meta",               [this]() -> bool { meta          (); return true; } }
    , m_ortho_command             {commands, "Geometry.Conway.Ortho",              [this]() -> bool { ortho         (); return true; } }
    , m_ambo_command              {commands, "Geometry.Conway.Ambo",               [this]() -> bool { ambo          (); return true; } }
    , m_truncate_command          {commands, "Geometry.Conway.Truncate",           [this]() -> bool { truncate      (); return true; } }
    , m_gyro_command              {commands, "Geometry.Conway.Gyro",               [this]() -> bool { gyro          (); return true; } }
    , m_chamfer3_command          {commands, "Geometry.Conway.Chamfer3",           [this]() -> bool { chamfer3      (); return true; } }

    , m_delete_vertices_command            {commands, "Geometry.Delete.Vertices",          [this]() -> bool { return delete_components(erhe::geometry::Delete_context::vertices); } }
    , m_delete_edges_command               {commands, "Geometry.Delete.Edges",             [this]() -> bool { return delete_components(erhe::geometry::Delete_context::edges); } }
    , m_delete_faces_command               {commands, "Geometry.Delete.Faces",             [this]() -> bool { return delete_components(erhe::geometry::Delete_context::faces); } }
    , m_delete_only_edges_and_faces_command{commands, "Geometry.Delete.OnlyEdgesAndFaces", [this]() -> bool { return delete_components(erhe::geometry::Delete_context::only_edges_and_faces); } }
    , m_delete_only_faces_command          {commands, "Geometry.Delete.OnlyFaces",         [this]() -> bool { return delete_components(erhe::geometry::Delete_context::only_faces); } }
    , m_delete_selected_command            {commands, app_context, "Geometry.Delete.Selected",          Scene_focus_key_command::Action::delete_selection, [this]() -> bool { return delete_selected_components(); } }
    , m_dissolve_faces_command             {commands, "Geometry.Dissolve.Faces",           [this]() -> bool { return dissolve_faces   (m_dissolve_faces_options); } }
    , m_dissolve_edges_command             {commands, "Geometry.Dissolve.Edges",           [this]() -> bool { return dissolve_edges   (m_dissolve_edges_options); } }
    , m_dissolve_vertices_command          {commands, "Geometry.Dissolve.Vertices",        [this]() -> bool { return dissolve_vertices(m_dissolve_vertices_options); } }
    , m_dissolve_limited_command           {commands, "Geometry.Dissolve.Limited",         [this]() -> bool { return dissolve_limited (m_dissolve_limited_options); } }
    , m_dissolve_selected_command          {commands, app_context, "Geometry.Dissolve.Selected",        Scene_focus_key_command::Action::dissolve_selection, [this]() -> bool { return dissolve_selected_components(); } }
    , m_merge_at_center_command            {commands, "Geometry.Merge.AtCenter",           [this]() -> bool { return merge_vertices(erhe::geometry::operation::Merge_type::at_center); } }
    , m_merge_at_cursor_command            {commands, "Geometry.Merge.AtCursor",           [this]() -> bool { return merge_vertices(erhe::geometry::operation::Merge_type::at_position); } }
    , m_merge_at_first_command             {commands, "Geometry.Merge.AtFirst",            [this]() -> bool { return merge_vertices(erhe::geometry::operation::Merge_type::at_first); } }
    , m_merge_at_last_command              {commands, "Geometry.Merge.AtLast",             [this]() -> bool { return merge_vertices(erhe::geometry::operation::Merge_type::at_last); } }
    , m_merge_collapse_command             {commands, "Geometry.Merge.Collapse",           [this]() -> bool { return merge_vertices(erhe::geometry::operation::Merge_type::collapse); } }
    , m_merge_by_distance_command          {commands, "Geometry.Merge.ByDistance",         [this]() -> bool { return merge_by_distance(); } }
    , m_subdivide_edges_command            {commands, "Geometry.Subdivide.Edges",          [this]() -> bool { return subdivide_edges(); } }
    , m_split_selected_command             {commands, "Geometry.Split.Selected",           [this]() -> bool { return split_components(); } }
    , m_rip_selected_command               {commands, "Geometry.Rip.Selected",             [this]() -> bool { return rip_vertices(); } }
    , m_separate_selection_command         {commands, "Geometry.Separate.Selection",       [this]() -> bool { return static_cast<bool>(separate_selection()); } }
    , m_fill_selected_command              {commands, "Geometry.Fill.Selected",            [this]() -> bool { return fill_selection(); } }
    , m_connect_selected_command           {commands, "Geometry.Connect.Selected",         [this]() -> bool { return connect_vertex_path(); } }
    , m_bridge_loops_command               {commands, "Geometry.Bridge.Loops",             [this]() -> bool { return bridge_loops(); } }
    , m_flip_normals_command               {commands, "Geometry.Normals.Flip",               [this]() -> bool { return flip_normals(); } }
    , m_recalculate_normals_outside_command{commands, "Geometry.Normals.RecalculateOutside", [this]() -> bool { return recalculate_normals(erhe::geometry::operation::Normal_side::outside); } }
    , m_recalculate_normals_inside_command {commands, "Geometry.Normals.RecalculateInside",  [this]() -> bool { return recalculate_normals(erhe::geometry::operation::Normal_side::inside); } }
    , m_weld_normals_command               {commands, "Geometry.Normals.Weld",               [this]() -> bool { return weld_normals(erhe::geometry::Weld_action::weld  ).is_queued(); } }
    , m_unweld_normals_command             {commands, "Geometry.Normals.Unweld",             [this]() -> bool { return weld_normals(erhe::geometry::Weld_action::unweld).is_queued(); } }
    , m_normals_reset_smooth_command         {commands, "Geometry.Normals.ResetSmooth",         [this]() -> bool { return try_normal_command(Normal_command::reset_smooth); } }
    , m_normals_reset_flat_command           {commands, "Geometry.Normals.ResetFlat",           [this]() -> bool { return try_normal_command(Normal_command::reset_flat); } }
    , m_normals_reset_by_angle_command       {commands, "Geometry.Normals.ResetByAngle",        [this]() -> bool { return try_normal_command(Normal_command::reset_by_angle); } }
    , m_normals_flatten_command              {commands, "Geometry.Normals.Flatten",             [this]() -> bool { return try_normal_command(Normal_command::flatten); } }
    , m_normals_align_command                {commands, "Geometry.Normals.Align",               [this]() -> bool { return try_normal_command(Normal_command::align); } }
    , m_normals_copy_command                 {commands, "Geometry.Normals.CopyFrame",           [this]() -> bool { return try_normal_command(Normal_command::copy); } }
    , m_normals_paste_normal_command         {commands, "Geometry.Normals.PasteNormal",         [this]() -> bool { return try_normal_command(Normal_command::paste_normal); } }
    , m_normals_paste_frame_command          {commands, "Geometry.Normals.PasteFrame",          [this]() -> bool { return try_normal_command(Normal_command::paste_frame); } }
    , m_normals_flip_handedness_command      {commands, "Geometry.Normals.FlipHandedness",      [this]() -> bool { return try_normal_command(Normal_command::flip_handedness); } }
    , m_normals_regenerate_tangents_command  {commands, "Geometry.Normals.RegenerateTangents",  [this]() -> bool { return try_normal_command(Normal_command::regenerate_tangents); } }
    , m_smooth_vertices_command            {commands, "Geometry.Smooth.Vertices",            [this]() -> bool { return smooth_vertices(); } }

    , m_generate_tangents_command {commands, "Geometry.GenerateTangents",          [this]() -> bool { generate_tangents(); return true; } }
    , m_generate_frame_field_tangents_command{commands, "Geometry.GenerateFrameFieldTangents", [this]() -> bool { generate_frame_field_tangents(); return true; } }
    , m_make_geometry_command     {commands, "Mesh.MakeGeometry",                  [this]() -> bool { make_geometry    (); return true; } }
    , m_make_raytrace_command     {commands, "Mesh.MakeRaytrace",                  [this]() -> bool { make_raytrace    (); return true; } }

    , m_export_gltf_command       {commands, "File.SaveGltfStandard",              [this]() -> bool { export_gltf            (); return true; } }
    , m_save_scene_command        {commands, "File.SaveGltfErhe",                  [this]() -> bool { save_scene             (); return true; } }
    , m_export_scene_quest_command  {commands, "File.ExportQuest",                 [this]() -> bool { export_scene(Prepare_target::quest);  return true; } }
    , m_export_scene_pc_command     {commands, "File.ExportPc",                    [this]() -> bool { export_scene(Prepare_target::pc);     return true; } }
    , m_bake_world_space_meshes_command{commands, "Mesh.BakeWorldSpaceMeshes", [this]() -> bool { bake_world_space_meshes(); return true; } }
#if defined(ERHE_USE_RECAST)
    , m_build_navigation_mesh_command{commands, "Mesh.BuildNavigationMesh", [this]() -> bool { build_navigation_mesh(); return true; } }
#endif
    , m_load_scene_command        {commands, "File.LoadScene",                     [this]() -> bool { load_scene             (); return true; } }
    , m_create_material           {commands, "Create.Material",                    [this]() -> bool { create_material        (); return true; } }
    , m_create_brush              {commands, "Create.Brush",                       [this]() -> bool { create_brush           (); return true; } }
    , m_create_physics_material   {commands, "Create.PhysicsMaterial",             [this]() -> bool { create_physics_material(); return true; } }
    , m_create_collision_filter   {commands, "Create.CollisionFilter",             [this]() -> bool { create_collision_filter(); return true; } }
    , m_create_joint_settings     {commands, "Create.JointSettings",               [this]() -> bool { create_joint_settings  (); return true; } }
{
    commands.register_command(&m_merge_command         );
    commands.register_command(&m_align_command         );
    commands.register_command(&m_align_with_scale_command);
    commands.register_command(&m_add_joint_command      );
    commands.register_command(&m_flip_joint_command     );
    commands.register_command(&m_triangulate_command   );
    commands.register_command(&m_normalize_command     );
    commands.register_command(&m_bake_transform_command);
    commands.register_command(&m_center_transform_command);
    commands.register_command(&m_reset_transform_command);
    commands.register_command(&m_reverse_command       );
    commands.register_command(&m_repair_command        );
    commands.register_command(&m_weld_command          );

    commands.register_command(&m_remesh_command            );
    commands.register_command(&m_anisotropic_remesh_command);
    commands.register_command(&m_decimate_command          );
    commands.register_command(&m_smooth_command            );
    commands.register_command(&m_make_atlas_command        );

    commands.register_command(&m_difference_command  );
    commands.register_command(&m_intersection_command);
    commands.register_command(&m_union_command       );

    commands.register_command(&m_catmull_clark_command);
    commands.register_command(&m_sqrt3_command        );

    commands.register_command(&m_ortho_command   );
    commands.register_command(&m_dual_command    );
    commands.register_command(&m_join_command    );
    commands.register_command(&m_kis_command     );
    commands.register_command(&m_meta_command    );
    commands.register_command(&m_ambo_command    );
    commands.register_command(&m_truncate_command);
    commands.register_command(&m_gyro_command    );
    commands.register_command(&m_delete_vertices_command);
    commands.register_command(&m_delete_edges_command);
    commands.register_command(&m_delete_faces_command);
    commands.register_command(&m_delete_only_edges_and_faces_command);
    commands.register_command(&m_delete_only_faces_command);
    commands.register_command(&m_delete_selected_command);
    commands.register_command(&m_dissolve_faces_command);
    commands.register_command(&m_dissolve_edges_command);
    commands.register_command(&m_dissolve_vertices_command);
    commands.register_command(&m_dissolve_limited_command);
    commands.register_command(&m_dissolve_selected_command);
    commands.register_command(&m_merge_at_center_command);
    commands.register_command(&m_merge_at_cursor_command);
    commands.register_command(&m_merge_at_first_command);
    commands.register_command(&m_merge_at_last_command);
    commands.register_command(&m_merge_collapse_command);
    commands.register_command(&m_merge_by_distance_command);
    commands.register_command(&m_subdivide_edges_command);
    commands.register_command(&m_split_selected_command);
    commands.register_command(&m_rip_selected_command);
    commands.register_command(&m_separate_selection_command);
    commands.register_command(&m_fill_selected_command);
    commands.register_command(&m_connect_selected_command);
    commands.register_command(&m_bridge_loops_command);
    commands.register_command(&m_flip_normals_command);
    commands.register_command(&m_recalculate_normals_outside_command);
    commands.register_command(&m_recalculate_normals_inside_command);
    commands.register_command(&m_weld_normals_command);
    commands.register_command(&m_unweld_normals_command);
    commands.register_command(&m_normals_reset_smooth_command);
    commands.register_command(&m_normals_reset_flat_command);
    commands.register_command(&m_normals_reset_by_angle_command);
    commands.register_command(&m_normals_flatten_command);
    commands.register_command(&m_normals_align_command);
    commands.register_command(&m_normals_copy_command);
    commands.register_command(&m_normals_paste_normal_command);
    commands.register_command(&m_normals_paste_frame_command);
    commands.register_command(&m_normals_flip_handedness_command);
    commands.register_command(&m_normals_regenerate_tangents_command);
    commands.register_command(&m_smooth_vertices_command);
    commands.register_command(&m_generate_tangents_command );
    commands.register_command(&m_generate_frame_field_tangents_command );
    commands.register_command(&m_make_geometry_command );
    commands.register_command(&m_make_raytrace_command );

    commands.register_command(&m_export_gltf_command);
    commands.register_command(&m_save_scene_command);
    commands.register_command(&m_export_scene_quest_command);
    commands.register_command(&m_export_scene_pc_command);
    commands.register_command(&m_bake_world_space_meshes_command);
#if defined(ERHE_USE_RECAST)
    commands.register_command(&m_build_navigation_mesh_command);
#endif
    commands.register_command(&m_load_scene_command);
    commands.register_command(&m_create_material);
    commands.register_command(&m_create_brush);
    commands.register_command(&m_create_physics_material);
    commands.register_command(&m_create_collision_filter);
    commands.register_command(&m_create_joint_settings);

    commands.bind_command_to_menu(&m_merge_command,            "Geometry.Merge");
    commands.bind_command_to_menu(&m_align_command,            "Geometry.Align");
    commands.bind_command_to_menu(&m_align_with_scale_command, "Geometry.Align with Scale");
    commands.bind_command_to_menu(&m_add_joint_command,        "Geometry.Add Joint");
    commands.bind_command_to_menu(&m_flip_joint_command,       "Geometry.Flip Joint");
    commands.bind_command_to_menu(&m_triangulate_command,      "Geometry.Triangulate");
    commands.bind_command_to_menu(&m_normalize_command,        "Geometry.Normalize");
    commands.bind_command_to_menu(&m_bake_transform_command,   "Geometry.Bake-Transform");
    commands.bind_command_to_menu(&m_center_transform_command, "Geometry.Center-Transform");
    commands.bind_command_to_menu(&m_reset_transform_command,  "Geometry.Reset-Transform");
    commands.bind_command_to_menu(&m_reverse_command,          "Geometry.Reverse");
    commands.bind_command_to_menu(&m_repair_command,           "Geometry.Repair");
    commands.bind_command_to_menu(&m_weld_command,             "Geometry.Weld");

    commands.bind_command_to_menu(&m_remesh_command,             "Geometry.Remesh.Isotropic");
    commands.bind_command_to_menu(&m_anisotropic_remesh_command, "Geometry.Remesh.Anisotropic");
    commands.bind_command_to_menu(&m_decimate_command,           "Geometry.Remesh.Decimate");
    commands.bind_command_to_menu(&m_smooth_command,             "Geometry.Remesh.Smooth");
    commands.bind_command_to_menu(&m_make_atlas_command,         "Geometry.Generate Texture Coordinates");

    commands.bind_command_to_menu(&m_difference_command,     "Geometry.CSG.Difference");
    commands.bind_command_to_menu(&m_intersection_command,   "Geometry.CSG.Intersection");
    commands.bind_command_to_menu(&m_union_command,          "Geometry.CSG.Union");

    commands.bind_command_to_menu(&m_catmull_clark_command, "Geometry.Subdivision.Catmull-Clark");
    commands.bind_command_to_menu(&m_sqrt3_command,         "Geometry.Subdivision.Sqrt(3)");

    commands.bind_command_to_menu(&m_dual_command    , "Geometry.Conway Operations.Dual");
    commands.bind_command_to_menu(&m_join_command    , "Geometry.Conway Operations.Join");
    commands.bind_command_to_menu(&m_kis_command     , "Geometry.Conway Operations.Kis");
    commands.bind_command_to_menu(&m_meta_command    , "Geometry.Conway Operations.Meta");
    commands.bind_command_to_menu(&m_ortho_command   , "Geometry.Conway Operations.Ortho");
    commands.bind_command_to_menu(&m_ambo_command    , "Geometry.Conway Operations.Ambo");
    commands.bind_command_to_menu(&m_truncate_command, "Geometry.Conway Operations.Truncate");
    commands.bind_command_to_menu(&m_gyro_command    , "Geometry.Conway Operations.Gyro");
    commands.bind_command_to_menu(&m_chamfer3_command, "Geometry.Conway Operations.Chamfer3");

    commands.bind_command_to_menu(&m_delete_selected_command,             "Geometry.Delete.Selected");
    commands.bind_command_to_menu(&m_delete_vertices_command,             "Geometry.Delete.Vertices");
    commands.bind_command_to_menu(&m_delete_edges_command,                "Geometry.Delete.Edges");
    commands.bind_command_to_menu(&m_delete_faces_command,                "Geometry.Delete.Faces");
    commands.bind_command_to_menu(&m_delete_only_edges_and_faces_command, "Geometry.Delete.Only Edges and Faces");
    commands.bind_command_to_menu(&m_delete_only_faces_command,           "Geometry.Delete.Only Faces");
    commands.bind_command_to_menu(&m_dissolve_selected_command,           "Geometry.Dissolve.Selected");
    commands.bind_command_to_menu(&m_merge_at_center_command,             "Geometry.Merge Vertices.At Center");
    commands.bind_command_to_menu(&m_merge_at_cursor_command,             "Geometry.Merge Vertices.At Cursor");
    commands.bind_command_to_menu(&m_merge_at_first_command,              "Geometry.Merge Vertices.At First");
    commands.bind_command_to_menu(&m_merge_at_last_command,               "Geometry.Merge Vertices.At Last");
    commands.bind_command_to_menu(&m_merge_collapse_command,              "Geometry.Merge Vertices.Collapse");
    commands.bind_command_to_menu(&m_merge_by_distance_command,           "Geometry.Merge Vertices.By Distance");
    commands.bind_command_to_menu(&m_subdivide_edges_command,             "Geometry.Subdivide Edges");
    commands.bind_command_to_menu(&m_split_selected_command,              "Geometry.Split");
    commands.bind_command_to_menu(&m_rip_selected_command,                "Geometry.Rip");
    commands.bind_command_to_menu(&m_separate_selection_command,          "Geometry.Separate Selection");
    commands.bind_command_to_menu(&m_fill_selected_command,               "Geometry.Fill");
    commands.bind_command_to_menu(&m_connect_selected_command,            "Geometry.Connect Vertex Path");
    commands.bind_command_to_menu(&m_bridge_loops_command,                "Geometry.Bridge Edge Loops");
    commands.bind_command_to_menu(&m_flip_normals_command,                "Geometry.Normals.Flip");
    commands.bind_command_to_menu(&m_recalculate_normals_outside_command, "Geometry.Normals.Recalculate Outside");
    commands.bind_command_to_menu(&m_recalculate_normals_inside_command,  "Geometry.Normals.Recalculate Inside");
    commands.bind_command_to_menu(&m_weld_normals_command,                "Geometry.Normals.Weld");
    commands.bind_command_to_menu(&m_unweld_normals_command,              "Geometry.Normals.Unweld");
    commands.bind_command_to_menu(&m_normals_reset_smooth_command,       "Geometry.Normals.Reset Smooth");
    commands.bind_command_to_menu(&m_normals_reset_flat_command,         "Geometry.Normals.Reset Flat");
    commands.bind_command_to_menu(&m_normals_reset_by_angle_command,     "Geometry.Normals.Reset By Angle");
    commands.bind_command_to_menu(&m_normals_flatten_command,            "Geometry.Normals.Flatten");
    commands.bind_command_to_menu(&m_normals_align_command,              "Geometry.Normals.Align");
    commands.bind_command_to_menu(&m_normals_copy_command,               "Geometry.Normals.Copy Frame");
    commands.bind_command_to_menu(&m_normals_paste_normal_command,       "Geometry.Normals.Paste Normal");
    commands.bind_command_to_menu(&m_normals_paste_frame_command,        "Geometry.Normals.Paste Frame");
    commands.bind_command_to_menu(&m_normals_flip_handedness_command,    "Geometry.Normals.Flip Handedness");
    commands.bind_command_to_menu(&m_normals_regenerate_tangents_command, "Geometry.Normals.Regenerate Tangents");
    commands.bind_command_to_menu(&m_smooth_vertices_command,             "Geometry.Smooth Vertices");
    commands.bind_command_to_menu(&m_dissolve_faces_command,              "Geometry.Dissolve.Faces");
    commands.bind_command_to_menu(&m_dissolve_edges_command,              "Geometry.Dissolve.Edges");
    commands.bind_command_to_menu(&m_dissolve_vertices_command,           "Geometry.Dissolve.Vertices");
    commands.bind_command_to_menu(&m_dissolve_limited_command,            "Geometry.Dissolve.Limited");

    commands.bind_command_to_menu(&m_generate_tangents_command, "Geometry.Generate Tangents");
    commands.bind_command_to_menu(&m_generate_frame_field_tangents_command, "Geometry.Generate Frame Field Tangents");
    commands.bind_command_to_menu(&m_make_geometry_command,     "Mesh.Make Geometry");
    commands.bind_command_to_menu(&m_make_raytrace_command,     "Mesh.Make Raytrace");
    commands.bind_command_to_menu(&m_bake_world_space_meshes_command, "Mesh.Bake World-Space Meshes");
#if defined(ERHE_USE_RECAST)
    commands.bind_command_to_menu(&m_build_navigation_mesh_command, "Mesh.Build Navigation Mesh");
#endif

    commands.bind_command_to_menu(&m_export_gltf_command,     "File.Save glTF (standard)");
    commands.bind_command_to_menu(&m_save_scene_command,      "File.Save glTF (erhe)");
    commands.bind_command_to_menu(&m_export_scene_quest_command,  "File.Export (Quest)");
    commands.bind_command_to_menu(&m_export_scene_pc_command,     "File.Export (PC)");
    commands.bind_command_to_menu(&m_load_scene_command,      "File.Load Scene");
    commands.bind_command_to_menu(&m_create_material,         "Create.Material");
    commands.bind_command_to_menu(&m_create_brush,            "Create.Brush from Selection");
    commands.bind_command_to_menu(&m_create_physics_material, "Create.Physics Material");
    commands.bind_command_to_menu(&m_create_collision_filter, "Create.Collision Filter");
    commands.bind_command_to_menu(&m_create_joint_settings,   "Create.Joint Settings");

    // Default keys for Align / Align with Scale (F7/F8 are otherwise unbound).
    commands.bind_command_to_key(&m_align_command,            erhe::window::Key_f8);
    commands.bind_command_to_key(&m_align_with_scale_command, erhe::window::Key_f7);

    // Delete and Ctrl+X in a mesh component mode (doc/plans/mesh_modeling.md D7).
    // The object Selection binds the same keys (Selection.delete, Selection.cut);
    // both sides test Mesh_component_selection::has_live_mode_selection(), so
    // exactly one of them consumes the key.
    commands.bind_command_to_key(&m_delete_selected_command,   erhe::window::Key_delete);
    commands.bind_command_to_key(&m_dissolve_selected_command, erhe::window::Key_x, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    // M: Blender opens the merge menu; the editor has no popup menu, so M is
    // merge at center and the Components section offers the other types.
    // Declines (falls through) without a live component selection.
    commands.bind_command_to_key(&m_merge_at_center_command, erhe::window::Key_m, erhe::commands::Button_trigger::Button_pressed);
    // Y split, V rip, P separate (doc/plans/mesh_modeling.md D7), without
    // modifiers (Ctrl+Y is redo, Ctrl+V paste). Each declines (falls through)
    // without a live component selection in a mode it reads.
    commands.bind_command_to_key(&m_split_selected_command,     erhe::window::Key_y, erhe::commands::Button_trigger::Button_pressed, 0u);
    commands.bind_command_to_key(&m_rip_selected_command,       erhe::window::Key_v, erhe::commands::Button_trigger::Button_pressed, 0u);
    commands.bind_command_to_key(&m_separate_selection_command, erhe::window::Key_p, erhe::commands::Button_trigger::Button_pressed, 0u);
    // F fill and J connect vertex path (D7), without modifiers. F is also the
    // fly camera's frame-selection key (bound without a modifier mask) and a
    // slide's flip key (mask 0, declared later on the component tool): fill
    // declines (falls through) without a live component selection and while
    // a modal component edit runs, so F frames in object mode and flips in a
    // slide. J has no other binding.
    commands.bind_command_to_key(&m_fill_selected_command,      erhe::window::Key_f, erhe::commands::Button_trigger::Button_pressed, 0u);
    commands.bind_command_to_key(&m_connect_selected_command,   erhe::window::Key_j, erhe::commands::Button_trigger::Button_pressed, 0u);
    // Shift+N recalculates normals outside (D7). The plain N (create frame
    // node, Transform_tool) is bound without a mask; a masked binding
    // dispatches before every mask-less one, so Shift+N reaches this command
    // first, and N alone never matches the shift mask. Declining (no live
    // component selection, or no selected mesh in object mode) lets Shift+N
    // fall through to N.
    commands.bind_command_to_key(&m_recalculate_normals_outside_command, erhe::window::Key_n, erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_shift);

    // Parameterized invokers for operations that can be dragged into / invoked from
    // an inventory slot. Each thunk runs its operation with the explicit snapshot
    // params (parameterless operations ignore the argument). The key set is exactly
    // the set of operation buttons that expose a drag source (operation_drag_source).
    m_param_invokers[&m_merge_command]                         = [this](const Operation_params&  ){ merge(); };
    m_param_invokers[&m_align_command]                         = [this](const Operation_params&  ){ align_selection(false); };
    m_param_invokers[&m_align_with_scale_command]              = [this](const Operation_params&  ){ align_selection(true); };
    m_param_invokers[&m_add_joint_command]                     = [this](const Operation_params& p){ add_joint (static_cast<Add_joint_avoidance>(p.add_joint_avoidance)); };
    m_param_invokers[&m_flip_joint_command]                    = [this](const Operation_params& p){ flip_joint(static_cast<Add_joint_avoidance>(p.add_joint_avoidance)); };
    m_param_invokers[&m_bake_transform_command]                = [this](const Operation_params&  ){ bake_transform(); };
    m_param_invokers[&m_center_transform_command]              = [this](const Operation_params&  ){ center_transform(); };
    m_param_invokers[&m_reset_transform_command]               = [this](const Operation_params&  ){ reset_transform(); };
    m_param_invokers[&m_triangulate_command]                   = [this](const Operation_params&  ){ triangulate(); };
    m_param_invokers[&m_normalize_command]                     = [this](const Operation_params&  ){ normalize(); };
    m_param_invokers[&m_reverse_command]                       = [this](const Operation_params&  ){ reverse(); };
    m_param_invokers[&m_repair_command]                        = [this](const Operation_params&  ){ repair(); };
    m_param_invokers[&m_weld_command]                          = [this](const Operation_params&  ){ weld(); };
    m_param_invokers[&m_remesh_command]                        = [this](const Operation_params& p){ remesh(static_cast<unsigned int>(p.remesh_target_vertex_count), p.remesh_regenerate_attributes); };
    m_param_invokers[&m_anisotropic_remesh_command]            = [this](const Operation_params& p){ anisotropic_remesh(static_cast<unsigned int>(p.remesh_target_vertex_count), p.anisotropy, p.remesh_regenerate_attributes); };
    m_param_invokers[&m_decimate_command]                      = [this](const Operation_params& p){ decimate(p.decimate_ratio); };
    m_param_invokers[&m_smooth_command]                        = [this](const Operation_params& p){ smooth(static_cast<unsigned int>(p.smooth_iterations), p.smooth_strength, p.remesh_regenerate_attributes); };
    m_param_invokers[&m_make_atlas_command]                    = [this](const Operation_params& p){ make_atlas(static_cast<std::size_t>(p.atlas_texcoord_slot), p.atlas_hard_angles_deg, p.atlas_parameterizer, p.atlas_packer); };
    m_param_invokers[&m_catmull_clark_command]                 = [this](const Operation_params& p){ catmull_clark(p.subdivision_generate_texcoords); };
    m_param_invokers[&m_sqrt3_command]                         = [this](const Operation_params& p){ sqrt3(p.subdivision_generate_texcoords); };
    m_param_invokers[&m_dual_command]                          = [this](const Operation_params&  ){ dual(); };
    m_param_invokers[&m_join_command]                          = [this](const Operation_params&  ){ join(); };
    m_param_invokers[&m_kis_command]                           = [this](const Operation_params& p){ kis(p.kis_height); };
    m_param_invokers[&m_meta_command]                          = [this](const Operation_params&  ){ meta(); };
    m_param_invokers[&m_ortho_command]                         = [this](const Operation_params&  ){ ortho(); };
    m_param_invokers[&m_ambo_command]                          = [this](const Operation_params&  ){ ambo(); };
    m_param_invokers[&m_truncate_command]                      = [this](const Operation_params& p){ truncate(p.truncate_ratio); };
    m_param_invokers[&m_gyro_command]                          = [this](const Operation_params& p){ gyro(p.gyro_ratio); };
    m_param_invokers[&m_chamfer3_command]                      = [this](const Operation_params& p){ chamfer3(p.bevel_ratio); };
    m_param_invokers[&m_generate_tangents_command]             = [this](const Operation_params&  ){ generate_tangents(); };
    m_param_invokers[&m_generate_frame_field_tangents_command] = [this](const Operation_params& p){ generate_frame_field_tangents(p.frame_field_sharp_angle_deg); };
    m_param_invokers[&m_make_geometry_command]                 = [this](const Operation_params&  ){ make_geometry(); };
    m_param_invokers[&m_make_raytrace_command]                 = [this](const Operation_params&  ){ make_raytrace(); };
    m_param_invokers[&m_export_gltf_command]                   = [this](const Operation_params&  ){ export_gltf(); };
    m_param_invokers[&m_create_brush]                          = [this](const Operation_params&  ){ create_brush(); };

    m_make_mesh_config.instance_count = scene_config.instance_count;
    m_make_mesh_config.instance_gap   = scene_config.instance_gap;
    m_make_mesh_config.object_scale   = scene_config.object_scale;
    // detail and mass_scale moved to per-command args in commands.json;
    // the Operations UI uses Make_mesh_config defaults for them.

    m_load_scene_file_subscription = app_message_bus.load_scene_file.subscribe(
        [&](Load_scene_file_message& message) {
            if (m_context.operation_stack->refuse_during_play("Open scene")) {
                return;
            }
            try {
                // A USD file opens as a USD-backed scene: the file's prims
                // become the scene's nodes and Save Scene writes USDA back
                // (doc/erhe/usd_compatibility_design.md E1). No conversion between
                // the formats happens in either direction (G3).
                if (is_usd_file_extension(message.path)) {
                    std::shared_ptr<Scene_root> usd_scene_root = editor::open_scene_usd(m_context, message.path);
                    if (usd_scene_root) {
                        on_scene_opened(usd_scene_root);
                    }
                    return;
                }
                // glTF file: an erhe-authored scene (ERHE_scene in
                // extensionsUsed) opens as a full scene with its saved
                // editor state; any other glTF opens as a foreign scene
                // (Scene_open_operation: undoable, own new viewport).
                queue_open_scene_gltf(
                    m_context,
                    message.path,
                    Erhe_scene_open::full_scene,
                    [this](const std::shared_ptr<Scene_root>& scene_root) {
                        on_scene_opened(scene_root);
                    },
                    std::move(message.prepared_open)
                );
            } catch (const std::exception& e) {
                log_operations->error("Cannot open the scene '{}': {}", erhe::file::to_string(message.path), e.what());
            }
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(message.scene_root);
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
}


auto Operations::mesh_context() -> Mesh_operation_parameters
{
    return Mesh_operation_parameters{
        .context = m_context,
        .build_info{
            .primitive_types = {
                .fill_triangles  = true,
                .fill_triangles_expanded = true,
                .edge_lines      = true,
                .corner_points   = true,
                .centroid_points = true
            },
            .buffer_info     = m_context.mesh_memory->make_primitive_buffer_info()
        }
    };
}

// Special rule to count meshes as selected even when the parent prim that
// holds the mesh is selected and the mesh itself is not.
auto Operations::count_selected_meshes() const -> size_t
{
    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_context.selection->get_selected_items();
    std::size_t count = 0;
    for (const auto& item : selected_items) {
        if (erhe::is<erhe::scene::Mesh>(item)) {
            ++count;
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (node) {
            erhe::scene::for_each_mesh_child(
                *node.get(),
                [&count](const std::shared_ptr<erhe::scene::Mesh>&) { ++count; }
            );
        }
    }
    return count;
}

void Operations::imgui_asset_loads()
{
    if (m_context.asset_manager == nullptr) {
        return;
    }
    const std::vector<std::shared_ptr<Asset_load_handle>> handles = m_context.asset_manager->get_load_handles();
    const std::vector<Asset_load_failure>&                failures = m_context.asset_manager->get_failed_loads();
    if (handles.empty() && failures.empty()) {
        return;
    }
    if (!ImGui::CollapsingHeader("Loading", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    ImGui::Indent(10.0f);
    ERHE_DEFER( ImGui::Unindent(10.0f); );
    for (const std::shared_ptr<Asset_load_handle>& handle : handles) {
        ImGui::PushID(handle.get());
        ERHE_DEFER( ImGui::PopID(); );
        const std::string name  = erhe::file::to_string(handle->get_path().filename());
        const std::string state = handle->is_cancel_requested() ? "cancelling" : c_str(handle->get_state());
        ImGui::ProgressBar(handle->get_progress(), ImVec2{-1.0f, 0.0f}, fmt::format("{} - {}", name, state).c_str());
        // An in-flight load has no operation to undo yet (plan 4), so
        // cancelling is the only thing the user can do to it.
        if (!handle->is_settled() && !handle->is_cancel_requested()) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Cancel")) {
                handle->request_cancel();
            }
        }
        const std::string error = handle->get_error();
        if (!error.empty()) {
            ImGui::TextUnformatted(error.c_str());
        }
    }
    // A failed load's task is reaped the tick it fails; its outcome stays here.
    for (const Asset_load_failure& failure : failures) {
        ImGui::TextUnformatted(fmt::format("{} - failed: {}", erhe::file::to_string(failure.path.filename()), failure.error).c_str());
    }
    if (!failures.empty() && ImGui::SmallButton("Clear failed loads")) {
        m_context.asset_manager->clear_failed_loads();
    }
}

void Operations::imgui()
{
    ERHE_PROFILE_FUNCTION();

    imgui_asset_loads();

    {
        const Play_gate_scope play_gate{*m_context.operation_stack, m_context.operation_stack->get_play_hold(), "Add to scene", Play_gate_extent::group};
        const ImVec2          add_default_scene_size{ImGui::GetContentRegionAvail().x, 0.0f};
        if (erhe::imgui::make_button("Add Default Scene", erhe::imgui::Item_mode::normal, add_default_scene_size)) {
            static_cast<void>(m_context.scene_commands->get_add_default_scene_command().try_call());
        }
        ImGui::SetItemTooltip("Adds the floor and the platonic solids of the default scene to the active scene, and its lights when the scene has none or only the light that the editor starts with");
    }

    Property_editor& p = m_property_editor;
    p.reset();

    bool scenes_open{false};
    p.push_group(Property_row_id::operations_scenes, "Scenes", ImGuiTreeNodeFlags_DefaultOpen, 0.0f, &scenes_open);

    std::shared_ptr<erhe::primitive::Material> material = m_context.selection->get_last_selected<erhe::primitive::Material>();
    if (material) {
        p.add_entry(Property_row_id::operations_material, "Material", [material](){ ImGui::TextUnformatted(material->get_name().c_str()); });
    }
    m_make_mesh_config.material = material;
   
    p.add_entry(Property_row_id::operations_count, "Count", [this](){ ImGui::SliderInt  ("##", &m_make_mesh_config.instance_count, 1, 32); });
    p.add_entry(Property_row_id::operations_scale, "Scale", [this](){ ImGui::SliderFloat("##", &m_make_mesh_config.object_scale,   0.2f, 2.0f, "%.2f"); });
    p.add_entry(Property_row_id::operations_gap, "Gap",   [this](){ ImGui::SliderFloat("##", &m_make_mesh_config.instance_gap,   0.0f, 1.0f, "%.2f"); });
    p.add_entry(Property_row_id::operations_sphere_uv_scale, "Sphere UV Scale", [this](){ ImGui::DragFloat2("##", &m_make_mesh_config.sphere_uv_scale.x, 0.05f, 0.0f, 64.0f, "%.2f"); });
    p.pop_group();
    p.show_entries("operations");

    if (scenes_open) {
        ImGui::Indent(20.0f);
        ERHE_DEFER( ImGui::Unindent(20.0f); );
        const auto button_size = ImVec2{ImGui::GetContentRegionAvail().x, 0.0f};
        {
            const Play_gate_scope play_gate{*m_context.operation_stack, m_context.operation_stack->get_play_hold(), "Add to scene", Play_gate_extent::group};
#if 0
            if (erhe::imgui::make_button("Cubes", erhe::imgui::Item_mode::normal, button_size)) {
                m_context.scene_builder->add_cubes(
                    glm::ivec3{m_make_mesh_config.instance_count, m_make_mesh_config.instance_count, m_make_mesh_config.instance_count},
                    m_make_mesh_config.object_scale,
                    m_make_mesh_config.instance_gap
                );
            }
#endif
            if (erhe::imgui::make_button("Platonic Solids", erhe::imgui::Item_mode::normal, button_size)) {
                Add_platonic_solids_command& cmd = m_context.scene_commands->get_add_platonic_solids_command();
                cmd.set_make_mesh_config(m_make_mesh_config);
                m_context.imgui_windows->queue([&cmd]() { static_cast<void>(cmd.try_call()); }); // out of the ImGui iteration: records GPU work
            }
            if (erhe::imgui::make_button("Johnson Solids", erhe::imgui::Item_mode::normal, button_size)) {
                Add_johnson_solids_command& cmd = m_context.scene_commands->get_add_johnson_solids_command();
                cmd.set_make_mesh_config(m_make_mesh_config);
                m_context.imgui_windows->queue([&cmd]() { static_cast<void>(cmd.try_call()); }); // out of the ImGui iteration: records GPU work
            }
            if (erhe::imgui::make_button("Curved Shapes", erhe::imgui::Item_mode::normal, button_size)) {
                Add_curved_shapes_command& cmd = m_context.scene_commands->get_add_curved_shapes_command();
                cmd.set_make_mesh_config(m_make_mesh_config);
                m_context.imgui_windows->queue([&cmd]() { static_cast<void>(cmd.try_call()); }); // out of the ImGui iteration: records GPU work
            }
            if (erhe::imgui::make_button("Chain", erhe::imgui::Item_mode::normal, button_size)) {
                Add_chain_command& cmd = m_context.scene_commands->get_add_chain_command();
                cmd.set_make_mesh_config(m_make_mesh_config);
                m_context.imgui_windows->queue([&cmd]() { static_cast<void>(cmd.try_call()); }); // out of the ImGui iteration: records GPU work
            }
            if (erhe::imgui::make_button("Toruses", erhe::imgui::Item_mode::normal, button_size)) {
                Add_toruses_command& cmd = m_context.scene_commands->get_add_toruses_command();
                cmd.set_make_mesh_config(m_make_mesh_config);
                m_context.imgui_windows->queue([&cmd]() { static_cast<void>(cmd.try_call()); }); // out of the ImGui iteration: records GPU work
            }
        }
        if (m_context.asset_fetch != nullptr) {
            m_context.asset_fetch->imgui(m_bistro_fetch_source, button_size.x);
            m_context.asset_fetch->imgui(m_intel_sponza_fetch_source, button_size.x);
            m_context.asset_fetch->imgui(m_khronos_sponza_fetch_source, button_size.x);
        }
    }

    ImGui::Separator();

    Operation_stack& operation_stack = *m_context.operation_stack;
    Selection&       selection       = *m_context.selection;

    const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = selection.get_selected_items();

    const auto button_size = ImVec2{ImGui::GetContentRegionAvail().x, 0.0f};
    const Play_hold play_hold = operation_stack.get_play_hold(); // asked once per frame

    // Per-frame button enable/disable modes, computed once up front so every
    // collapsing section below can use them. All are cheap and allocation-free.
    const auto undo_mode = operation_stack.can_undo() ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const auto redo_mode = operation_stack.can_redo() ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    const auto selected_mesh_count = count_selected_meshes();
    const auto selected_node_count = count<erhe::scene::Node>(selected_items);
    const auto multi_select_meshes = (selected_mesh_count >= 2) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const auto delete_mode         = (selected_mesh_count + selected_node_count) > 0 ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    // While a mesh-component selection is active, only selection-aware geometry
    // operations are available. has_selection_mode (used by every generic geometry
    // button) is therefore disabled in component mode. Selection-aware operations
    // (Catmull-Clark, Sqrt3, Join, Kis, Meta, Ortho, Gyro, Truncate, Chamfer - those
    // passing selection_aware=true to their async runner) use selection_aware_mode instead
    // and stay enabled, operating on just the selected facets.
    const bool component_active     = is_component_selection_active();
    const auto has_selection_mode   = ((selected_mesh_count >= 1) && !component_active) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const bool corner_mode_active   = component_active && !is_topology_edit_mode(m_context.mesh_component_selection->get_mode()) && m_context.mesh_component_selection->has_live_mode_selection();
    const auto selection_aware_mode = (!corner_mode_active && (component_active || (selected_mesh_count >= 1))) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    // Blender Select More / Select Less. Enabled only with a non-empty component
    // selection (component_active), since they grow/shrink that selection by one
    // border ring. Same effect as the Ctrl+Numpad +/- (or Ctrl += / -) hotkeys.
    const auto component_select_mode = component_active ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    // Merge Faces dissolves the selected facets into one polygon per edge-connected
    // group, so it requires a non-empty FACE-mode component selection.
    const bool face_component_active =
        (m_context.mesh_component_selection != nullptr) &&
        (m_context.mesh_component_selection->get_mode() == Mesh_component_mode::face) &&
        !m_context.mesh_component_selection->is_empty();
    const auto face_component_mode = face_component_active ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    // Component delete / dissolve buttons read the set of one component mode
    // (doc/plans/mesh_modeling.md section 4.3), so each is enabled in that mode
    // with a non-empty selection.
    const Mesh_component_mode current_component_mode =
        (m_context.mesh_component_selection != nullptr) ? m_context.mesh_component_selection->get_mode() : Mesh_component_mode::object;
    const bool component_selection_non_empty = (m_context.mesh_component_selection != nullptr) && !m_context.mesh_component_selection->is_empty();
    const auto vertex_component_mode =
        (component_selection_non_empty && (current_component_mode == Mesh_component_mode::vertex)) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const auto edge_component_mode =
        (component_selection_non_empty && (current_component_mode == Mesh_component_mode::edge)) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    // Merge reads the vertices of a point, edge or face selection.
    const auto merge_component_mode =
        (component_selection_non_empty && is_topology_edit_mode(current_component_mode)) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    const auto attach_mode     = can_attach_to_active() ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const auto align_mode      = can_align()      ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;
    const auto flip_joint_mode = can_flip_joint() ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled;

    // Operation search box. When it is active (non-empty), the collapsing section
    // headers are bypassed and operations whose label passes the filter are shown
    // as a flat list; otherwise each section is a normal collapsing header.
    m_filter.Draw("Filter");
    const bool filtering = m_filter.IsActive();
    const auto visible = [&](const char* label) -> bool {
        return !filtering || m_filter.PassFilter(label);
    };
    const auto section = [&](const char* label) -> bool {
        return filtering ? true : ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen);
    };

    if (section("Edit")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Edit", Play_gate_extent::group};
        if (visible("Undo")   && make_button("Undo",   undo_mode,   button_size)) {
            operation_stack.queue_undo(); // served by Operation_stack::update (M2)
        }
        if (visible("Redo")   && make_button("Redo",   redo_mode,   button_size)) {
            operation_stack.queue_redo();
        }
        if (visible("Delete") && make_button("Delete", delete_mode, button_size)) {
            m_context.selection->delete_selection();
        }
    }

    if (section("Selection")) {
        if (visible("Attach")) {
            const Play_gate_scope play_gate{operation_stack, play_hold, "Attach"};
            if (make_button("Attach", attach_mode, button_size)) {
                attach_selection_to_active();
            }
        }
        if (visible("Grow Selection") && make_button("Grow Selection", component_select_mode, button_size)) {
            grow_component_selection();
        }
        if (visible("Shrink Selection") && make_button("Shrink Selection", component_select_mode, button_size)) {
            shrink_component_selection();
        }
        if (visible("Merge Faces")) {
            const Play_gate_scope play_gate{operation_stack, play_hold, "Merge Faces"};
            if (make_button("Merge Faces", face_component_mode, button_size)) {
                merge_faces();
            }
        }
    }

    if (section("Components")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Components", Play_gate_extent::group};
        if (visible("Delete Vertices") && make_button("Delete Vertices", vertex_component_mode, button_size)) {
            delete_components(erhe::geometry::Delete_context::vertices);
        }
        if (visible("Delete Edges") && make_button("Delete Edges", edge_component_mode, button_size)) {
            delete_components(erhe::geometry::Delete_context::edges);
        }
        if (visible("Delete Only Edges and Faces") && make_button("Delete Only Edges and Faces", edge_component_mode, button_size)) {
            delete_components(erhe::geometry::Delete_context::only_edges_and_faces);
        }
        if (visible("Delete Faces") && make_button("Delete Faces", face_component_mode, button_size)) {
            delete_components(erhe::geometry::Delete_context::faces);
        }
        if (visible("Delete Only Faces") && make_button("Delete Only Faces", face_component_mode, button_size)) {
            delete_components(erhe::geometry::Delete_context::only_faces);
        }
        if (visible("Dissolve Faces")) {
            if (make_button("Dissolve Faces", face_component_mode, button_size)) {
                dissolve_faces(m_dissolve_faces_options);
            }
            ImGui::PushID("dissolve_faces");
            ImGui::Checkbox("Dissolve Vertices", &m_dissolve_faces_options.dissolve_vertices);
            ImGui::PopID();
        }
        if (visible("Dissolve Edges")) {
            if (make_button("Dissolve Edges", edge_component_mode, button_size)) {
                dissolve_edges(m_dissolve_edges_options);
            }
            ImGui::PushID("dissolve_edges");
            ImGui::Checkbox("Dissolve Vertices", &m_dissolve_edges_options.dissolve_vertices);
            ImGui::Checkbox("Preserve Quads",    &m_dissolve_edges_options.preserve_quads);
            ImGui::Checkbox("Face Split",        &m_dissolve_edges_options.face_split);
            ImGui::DragFloat("Angle Threshold", &m_dissolve_edges_options.angle_threshold_degrees, 0.5f, 0.0f, 180.0f, "%.1f deg");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("A two-valent end vertex collapses only when the angle between its two remaining edges is below this");
            }
            ImGui::PopID();
        }
        if (visible("Dissolve Vertices")) {
            if (make_button("Dissolve Vertices", vertex_component_mode, button_size)) {
                dissolve_vertices(m_dissolve_vertices_options);
            }
            ImGui::PushID("dissolve_vertices");
            ImGui::Checkbox("Face Split",    &m_dissolve_vertices_options.face_split);
            ImGui::Checkbox("Boundary Tear", &m_dissolve_vertices_options.boundary_tear);
            ImGui::PopID();
        }
        if (visible("Limited Dissolve")) {
            if (make_button("Limited Dissolve", selection_aware_mode, button_size)) {
                dissolve_limited(m_dissolve_limited_options);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("On the component selection when one is active, else on the whole of the selected meshes");
            }
            ImGui::PushID("dissolve_limited");
            ImGui::DragFloat("Angle Limit", &m_dissolve_limited_options.angle_limit_degrees, 0.1f, 0.0f, 180.0f, "%.1f deg");
            ImGui::Checkbox("Dissolve Boundaries", &m_dissolve_limited_options.dissolve_boundaries);
            ImGui::Checkbox("Delimit Winding",     &m_dissolve_limited_options.delimit_winding);
            ImGui::Checkbox("Delimit Crease",      &m_dissolve_limited_options.delimit_crease);
            ImGui::PopID();
        }
        if (visible("Merge at Center") && make_button("Merge at Center", merge_component_mode, button_size)) {
            merge_vertices(erhe::geometry::operation::Merge_type::at_center);
        }
        if (visible("Merge at Cursor")) {
            if (make_button("Merge at Cursor", merge_component_mode, button_size)) {
                merge_vertices(erhe::geometry::operation::Merge_type::at_position);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Merges at the last hovered point on the scene content");
            }
        }
        if (visible("Merge at First")) {
            if (make_button("Merge at First", merge_component_mode, button_size)) {
                merge_vertices(erhe::geometry::operation::Merge_type::at_first);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("The lowest-index selected vertex survives in place");
            }
        }
        if (visible("Merge at Last")) {
            if (make_button("Merge at Last", merge_component_mode, button_size)) {
                merge_vertices(erhe::geometry::operation::Merge_type::at_last);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("The highest-index selected vertex survives in place");
            }
        }
        if (visible("Merge Collapse")) {
            if (make_button("Merge Collapse", merge_component_mode, button_size)) {
                merge_vertices(erhe::geometry::operation::Merge_type::collapse);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Each connected island of selected edges collapses to its mean");
            }
        }
        if (visible("Merge at Center") || visible("Merge at Cursor") || visible("Merge Collapse")) {
            ImGui::PushID("merge_vertices");
            ImGui::Checkbox("UVs", &m_merge_uvs);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Merge the corner texture coordinates to the midpoint of their extent (at center, at cursor, collapse)");
            }
            ImGui::PopID();
        }
        if (visible("Merge by Distance")) {
            if (make_button("Merge by Distance", selection_aware_mode, button_size)) {
                merge_by_distance();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("On the component selection when one is active, else on the whole of the selected meshes");
            }
            ImGui::PushID("merge_by_distance");
            ImGui::DragFloat("Threshold", &m_merge_by_distance_options.threshold, 0.0001f, 0.0f, 100.0f, "%.5f");
            ImGui::Checkbox("Centroid",           &m_merge_by_distance_options.use_centroid);
            ImGui::Checkbox("Include Unselected", &m_merge_by_distance_options.include_unselected);
            ImGui::PopID();
        }
        if (visible("Subdivide Edges")) {
            if (make_button("Subdivide Edges", merge_component_mode, button_size)) {
                subdivide_edges();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Splits the selected edges (face mode: the facets' edges; point mode: the edges between selected points) and fills the facets");
            }
            ImGui::PushID("subdivide_edges");
            ImGui::SliderInt  ("Cuts",       &m_subdivide_edges_options.cuts, 1, 100);
            ImGui::SliderFloat("Smoothness", &m_subdivide_edges_options.smoothness, 0.0f, 1.0f);
            ImGui::Checkbox   ("Only Quads", &m_subdivide_edges_options.only_quads);
            ImGui::PopID();
        }
        if (visible("Inset")) {
            if (make_button("Inset", face_component_mode, button_size)) {
                inset_faces();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Insets the selected faces by the thickness and depth below (I in a viewport runs it interactively)");
            }
            ImGui::PushID("inset");
            ImGui::DragFloat("Thickness", &m_inset_options.thickness, 0.001f, 0.0f, 1000.0f, "%.4f");
            ImGui::DragFloat("Depth",     &m_inset_options.depth,     0.001f, -1000.0f, 1000.0f, "%.4f");
            ImGui::Checkbox ("Boundary",        &m_inset_options.boundary);
            ImGui::Checkbox ("Even Offset",     &m_inset_options.even_offset);
            ImGui::Checkbox ("Relative Offset", &m_inset_options.relative_offset);
            ImGui::Checkbox ("Edge Rail",       &m_inset_options.edge_rail);
            ImGui::Checkbox ("Outset",          &m_inset_options.outset);
            ImGui::Checkbox ("Individual",      &m_inset_options.individual);
            ImGui::Checkbox ("Interpolate",     &m_inset_options.interpolate);
            ImGui::PopID();
        }
        if (visible("Bevel")) {
            const auto bevel_component_mode =
                (component_selection_non_empty && is_topology_edit_mode(current_component_mode))
                    ? erhe::imgui::Item_mode::normal
                    : erhe::imgui::Item_mode::disabled;
            if (make_button("Bevel", bevel_component_mode, button_size)) {
                bevel_edges();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Bevels the selected edges (point mode: the edges between selected points; face mode: the edges around the selected faces) by the amount below, with the segments and profile below (Ctrl+B in a viewport runs it interactively)");
            }
            ImGui::PushID("bevel");
            ImGui::DragFloat("Amount", &m_bevel_options.amount, 0.001f, 0.0f, 1000.0f, "%.4f");
            int offset_type = (m_bevel_options.offset_type == erhe::geometry::operation::Bevel_offset_type::width) ? 1 : 0;
            if (ImGui::Combo("Offset Type", &offset_type, "Offset\0Width\0")) {
                m_bevel_options.offset_type = (offset_type == 1)
                    ? erhe::geometry::operation::Bevel_offset_type::width
                    : erhe::geometry::operation::Bevel_offset_type::offset;
            }
            ImGui::Checkbox("Loop Slide", &m_bevel_options.loop_slide);
            ImGui::SliderInt("Segments", &m_bevel_options.segments, 1, 32);
            ImGui::SliderFloat("Profile", &m_bevel_options.profile, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("0: straight chamfer, 0.5: quarter circle, 1: square corner (segments > 1)");
            }
            bool is_smooth = (m_bevel_options.shading == erhe::geometry::operation::Bevel_shading::smooth);
            if (ImGui::Checkbox("Smooth", &is_smooth)) {
                m_bevel_options.shading = is_smooth ? erhe::geometry::operation::Bevel_shading::smooth : erhe::geometry::operation::Bevel_shading::flat;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("On: the bevel looks round, without hard edges, and the faces beside it stay as they are. Off: every new face is flat");
            }
            bool is_round = (m_bevel_options.corner == erhe::geometry::operation::Bevel_corner::round);
            if (ImGui::Checkbox("Round Corners", &is_round)) {
                m_bevel_options.corner = is_round ? erhe::geometry::operation::Bevel_corner::round : erhe::geometry::operation::Bevel_corner::sharp;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("On: two bevels that meet at a corner join round. Off: they meet in a crease");
            }
            ImGui::BeginDisabled(!is_round);
            ImGui::DragFloat("Spread", &m_bevel_options.spread, 0.01f, 0.05f, c_bevel_max_spread, "%.2f", ImGuiSliderFlags_AlwaysClamp);
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("How wide a round corner is: 1 begins it as far along the edges as the bevel is wide");
            }
            ImGui::PopID();
        }
        if (visible("Split")) {
            if (make_button("Split", merge_component_mode, button_size)) {
                split_components();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Disconnects the selected faces from the rest (edge mode without a complete face: tears along the edges) (Y)");
            }
        }
        if (visible("Rip")) {
            const erhe::imgui::Item_mode rip_mode =
                ((vertex_component_mode == erhe::imgui::Item_mode::normal) || (edge_component_mode == erhe::imgui::Item_mode::normal))
                    ? erhe::imgui::Item_mode::normal
                    : erhe::imgui::Item_mode::disabled;
            if (make_button("Rip", rip_mode, button_size)) {
                rip_vertices();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Tears the selected vertices / edges apart, ripping the side toward the last hovered point (V)");
            }
        }
        if (visible("Separate")) {
            if (make_button("Separate", merge_component_mode, button_size)) {
                separate_selection();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Moves the selected faces into a new mesh beside the original (P)");
            }
        }
        if (visible("Fill")) {
            if (make_button("Fill", merge_component_mode, button_size)) {
                fill_selection();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Creates faces from the selection: edge loops / chains, a free vertex and a chain, selected faces joined, or vertices sorted around their centre (F)");
            }
        }
        if (visible("Connect")) {
            const erhe::imgui::Item_mode connect_mode =
                ((vertex_component_mode == erhe::imgui::Item_mode::normal) || (edge_component_mode == erhe::imgui::Item_mode::normal))
                    ? erhe::imgui::Item_mode::normal
                    : erhe::imgui::Item_mode::disabled;
            if (make_button("Connect", connect_mode, button_size)) {
                connect_vertex_path();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Splits faces between the selected vertices; two vertices without a shared face are joined along a cutting plane path (J)");
            }
        }
        if (visible("Bridge Edge Loops")) {
            if (make_button("Bridge Edge Loops", merge_component_mode, button_size)) {
                bridge_loops();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Bridges the selected edge loops with faces (face mode: deletes the selected faces and bridges their boundaries)");
            }
            ImGui::PushID("bridge_loops");
            int connection = static_cast<int>(m_bridge_loops_options.connection);
            if (ImGui::Combo("Connect Loops", &connection, "Open Loop\0Closed Loop\0Loop Pairs\0")) {
                m_bridge_loops_options.connection = static_cast<erhe::geometry::operation::Bridge_connection>(connection);
            }
            ImGui::Checkbox   ("Merge",        &m_bridge_loops_options.merge);
            ImGui::SliderFloat("Merge Factor", &m_bridge_loops_options.merge_factor, 0.0f, 1.0f);
            ImGui::DragInt    ("Twist",        &m_bridge_loops_options.twist_offset, 0.1f, -1000, 1000);
            ImGui::SliderInt  ("Bridge Cuts",  &m_bridge_loops_options.cuts, 0, 100);
            ImGui::PopID();
        }
        if (visible("Flip Normals")) {
            if (make_button("Flip Normals", merge_component_mode, button_size)) {
                flip_normals();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Reverses the winding of the selected faces (point / edge mode: the faces whose points / edges are all selected)");
            }
        }
        if (visible("Recalculate Outside")) {
            if (make_button("Recalculate Outside", selection_aware_mode, button_size)) {
                recalculate_normals(erhe::geometry::operation::Normal_side::outside);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Makes the normals of the selected faces point outside (object mode: every face of the selected meshes) (Shift+N)");
            }
        }
        if (visible("Recalculate Inside")) {
            if (make_button("Recalculate Inside", selection_aware_mode, button_size)) {
                recalculate_normals(erhe::geometry::operation::Normal_side::inside);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Makes the normals of the selected faces point inside (object mode: every face of the selected meshes)");
            }
        }
        for (const erhe::geometry::Weld_action action : {erhe::geometry::Weld_action::weld, erhe::geometry::Weld_action::unweld}) {
            const char* const label = (action == erhe::geometry::Weld_action::weld) ? "Weld Normals" : "Unweld Normals";
            if (visible(label)) {
                if (make_button(label, can_edit_selected_normals(m_context) ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled, button_size)) {
                    weld_normals(action);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", get_normal_weld_tooltip(action, current_component_mode));
                }
            }
        }
        if (visible("Smooth Vertices")) {
            if (make_button("Smooth Vertices", merge_component_mode, button_size)) {
                smooth_vertices();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Moves each selected vertex toward the average of its neighbours");
            }
            ImGui::PushID("smooth_vertices");
            ImGui::SliderFloat("Smoothing", &m_smooth_vertices_options.factor, 0.0f, 1.0f);
            ImGui::SliderInt  ("Repeat",    &m_smooth_vertices_options.repeat, 1, 100);
            ImGui::PopID();
        }
    }

    if (section("Normals")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Normals", Play_gate_extent::group};
        const auto normal_button = [&](const Normal_command command) {
            const char* const label = c_str(command);
            const char* const shown =
                (command == Normal_command::reset_smooth)   ? "Reset Smooth" :
                (command == Normal_command::reset_flat)     ? "Reset Flat"   :
                (command == Normal_command::reset_by_angle) ? "Reset By Angle" : label;
            if (!visible(shown)) {
                return;
            }
            const bool is_paste   = (command == Normal_command::paste_normal) || (command == Normal_command::paste_frame);
            const bool is_enabled = can_edit_selected_normals(m_context) && (!is_paste || m_copied_frame.has_value());
            if (make_button(shown, is_enabled ? erhe::imgui::Item_mode::normal : erhe::imgui::Item_mode::disabled, button_size)) {
                run_normal_command(command);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", get_tooltip(command));
            }
            if (command == Normal_command::reset_by_angle) {
                ImGui::SetNextItemWidth(button_size.x);
                ImGui::DragFloat("##reset_angle", &m_normal_command_options.reset_angle_degrees, 0.5f, 0.0f, 180.0f, "%.1f deg", ImGuiSliderFlags_AlwaysClamp);
            }
        };
        normal_button(Normal_command::reset_smooth);
        normal_button(Normal_command::reset_flat);
        normal_button(Normal_command::reset_by_angle);
        normal_button(Normal_command::flatten);
        normal_button(Normal_command::align);
        normal_button(Normal_command::copy);
        normal_button(Normal_command::paste_normal);
        normal_button(Normal_command::paste_frame);
        normal_button(Normal_command::flip_handedness);
        normal_button(Normal_command::regenerate_tangents);
    }

    if (section("Transform & Joints")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Transform & Joints", Play_gate_extent::group};
        if (visible("Merge") && operation_button("Merge", &m_merge_command, multi_select_meshes, button_size)) {
            merge();
        }
        if (visible("Align") && operation_button("Align", &m_align_command, align_mode, button_size)) {
            align_selection(false);
        }
        if (visible("Align with Scale") && operation_button("Align with Scale", &m_align_with_scale_command, align_mode, button_size)) {
            align_selection(true);
        }
        if (visible("Add Joint")) {
            if (operation_button("Add Joint", &m_add_joint_command, align_mode, button_size)) {
                run_operation(&m_add_joint_command, current_params()); // out of the ImGui iteration: places the stopped bodies
            }
            // Controls what the Add Joint initial-orientation search avoids intersecting.
            const char* const avoidance_items[] = { "Avoid joint pair", "Avoid whole world" };
            int avoidance = static_cast<int>(m_add_joint_avoidance);
            ImGui::SetNextItemWidth(button_size.x);
            if (ImGui::Combo("##add_joint_avoidance", &avoidance, avoidance_items, IM_ARRAYSIZE(avoidance_items))) {
                m_add_joint_avoidance = static_cast<Add_joint_avoidance>(avoidance);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Add Joint / Flip Joint: obstacles avoided when searching the non-intersecting orientation");
            }
        }
        if (visible("Flip Joint") && operation_button("Flip Joint", &m_flip_joint_command, flip_joint_mode, button_size)) {
            run_operation(&m_flip_joint_command, current_params()); // out of the ImGui iteration, as Add Joint
        }
        if (visible("Bake Transform") && operation_button("Bake Transform", &m_bake_transform_command, has_selection_mode, button_size)) {
            bake_transform();
        }
        if (visible("Center Transform") && operation_button("Center Transform", &m_center_transform_command, has_selection_mode, button_size)) {
            center_transform();
        }
        if (visible("Reset Transform") && operation_button("Reset Transform", &m_reset_transform_command, has_selection_mode, button_size)) {
            reset_transform();
        }
    }

    if (section("Subdivision")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Subdivision", Play_gate_extent::group};
        if (visible("Generate UVs")) {
            ImGui::Checkbox("Generate UVs", &m_subdivision_generate_texcoords);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Catmull-Clark / Sqrt3: regenerate facet texture coordinates; off = interpolate the source UVs instead");
            }
        }
        if (visible("Catmull-Clark") && operation_button("Catmull-Clark", &m_catmull_clark_command, selection_aware_mode, button_size)) {
            catmull_clark();
        }
        if (visible("Sqrt3") && operation_button("Sqrt3", &m_sqrt3_command, selection_aware_mode, button_size)) {
            sqrt3();
        }
        if (visible("Triangulate") && operation_button("Triangulate", &m_triangulate_command, has_selection_mode, button_size)) {
            triangulate();
        }
    }

    if (section("Conway")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Conway", Play_gate_extent::group};
        if (visible("Join") && operation_button("Join", &m_join_command, selection_aware_mode, button_size)) {
            join();
        }
        if (visible("Kis")) {
            ImGui::PushID("Kis");
            ImGui::PushID("height");
            ImGui::SliderFloat("##", &m_kis_height, -1.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Kis: Apex height along face normal (0 = flat)"); }
            ImGui::PopID();
            if (operation_button("Kis", &m_kis_command, selection_aware_mode, button_size)) {
                kis();
            }
            ImGui::PopID();
        }
        if (visible("Meta") && operation_button("Meta", &m_meta_command, selection_aware_mode, button_size)) {
            meta();
        }
        if (visible("Ortho") && operation_button("Ortho", &m_ortho_command, selection_aware_mode, button_size)) {
            ortho();
        }
        if (visible("Gyro")) {
            ImGui::PushID("Gyro");
            ImGui::PushID("ratio");
            ImGui::SliderFloat("##", &m_gyro_ratio, -0.49f, 0.49f, "%.2f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Gyro: Edge split position (1/3 = standard gyro, negative = twist the other way)"); }
            ImGui::PopID();
            if (operation_button("Gyro", &m_gyro_command, selection_aware_mode, button_size)) {
                gyro();
            }
            ImGui::PopID();
        }
        if (visible("Chamfer")) {
            ImGui::PushID("Chamfer");
            ImGui::PushID("bevel");
            ImGui::SliderFloat("##", &m_bevel_ratio, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Chamfer: Bevel ratio (how much each face shrinks)"); }
            ImGui::PopID();
            if (operation_button("Chamfer", &m_chamfer3_command, selection_aware_mode, button_size)) {
                chamfer3();
            }
            ImGui::PopID();
        }
        if (visible("Dual") && operation_button("Dual", &m_dual_command, has_selection_mode, button_size)) {
            dual();
        }
        if (visible("Ambo") && operation_button("Ambo", &m_ambo_command, has_selection_mode, button_size)) {
            ambo();
        }
        if (visible("Truncate")) {
            ImGui::PushID("Truncate");
            ImGui::PushID("ratio");
            ImGui::SliderFloat("##", &m_truncate_ratio, 0.01f, 0.5f, "%.2f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Truncate: Cut depth (1/3 = standard, 0.5 = ambo)"); }
            ImGui::PopID();
            if (operation_button("Truncate", &m_truncate_command, selection_aware_mode, button_size)) {
                truncate();
            }
            ImGui::PopID();
        }
    }
    if (section("Remesh & Cleanup")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Remesh & Cleanup", Play_gate_extent::group};
        if (visible("Normalize") && operation_button("Normalize", &m_normalize_command, has_selection_mode, button_size)) {
            normalize();
        }
        if (visible("Reverse") && operation_button("Reverse", &m_reverse_command, has_selection_mode, button_size)) {
            reverse();
        }
        if (visible("Repair") && operation_button("Repair", &m_repair_command, has_selection_mode, button_size)) {
            repair();
        }
        if (visible("Weld") && operation_button("Weld", &m_weld_command, has_selection_mode, button_size)) {
            weld();
        }
        if (visible("Isotropic Remesh")) {
            ImGui::PushID("Remesh");
            ImGui::Checkbox("Regenerate Normals/UVs", &m_remesh_regenerate_attributes);
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("When on, process() recomputes smooth normals and texture coordinates.\nWhen off, Smooth keeps the original UVs/attributes; Isotropic/Anisotropic Remesh produce none (new topology)."); }
            ImGui::PushID("target");
            ImGui::SliderInt("##", &m_remesh_target_vertex_count, 50, 100000, "%d", ImGuiSliderFlags_Logarithmic);
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Remesh: target vertex count"); }
            ImGui::PopID();
            if (operation_button("Isotropic Remesh", &m_remesh_command, has_selection_mode, button_size)) {
                remesh();
            }
            ImGui::PopID();
        }
        if (visible("Anisotropic Remesh")) {
            ImGui::PushID("Remesh");
            ImGui::PushID("anisotropy");
            ImGui::SliderFloat("##", &m_anisotropy, 0.0f, 0.5f, "%.3f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Anisotropic Remesh: anisotropy strength (uses the Isotropic Remesh target vertex count)"); }
            ImGui::PopID();
            if (operation_button("Anisotropic Remesh", &m_anisotropic_remesh_command, has_selection_mode, button_size)) {
                anisotropic_remesh();
            }
            ImGui::PopID();
        }
        if (visible("Decimate")) {
            ImGui::PushID("Decimate");
            ImGui::PushID("ratio");
            ImGui::SliderFloat("##", &m_decimate_ratio, 0.001f, 1.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp);
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Decimate: the share of the triangles to keep"); }
            ImGui::PopID();
            if (operation_button("Decimate", &m_decimate_command, has_selection_mode, button_size)) {
                decimate();
            }
            ImGui::PopID();
        }
        if (visible("Smooth")) {
            ImGui::PushID("Smooth");
            ImGui::PushID("iterations");
            ImGui::SliderInt("##", &m_smooth_iterations, 1, 50, "%d");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Smooth: number of Taubin lambda/mu cycles"); }
            ImGui::PopID();
            ImGui::PushID("strength");
            ImGui::SliderFloat("##", &m_smooth_strength, 0.0f, 1.0f, "%.2f");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Smooth: per-step Laplacian strength (lambda)"); }
            ImGui::PopID();
            if (operation_button("Smooth", &m_smooth_command, has_selection_mode, button_size)) {
                smooth();
            }
            ImGui::PopID();
        }
    }

    if (section("Attributes & Texturing")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Attributes & Texturing", Play_gate_extent::group};
        if (visible("Generate Texture Coordinates")) {
            ImGui::PushID("Atlas");
            {
                const char* const texcoord_slot_items[] = { "Texcoord 0", "Texcoord 1" };
                const char* const parameterizer_items[] = { "Projection", "LSCM", "Spectral LSCM", "ABF" };
                const char* const packer_items[]        = { "None", "Tetris", "XAtlas" };
                ImGui::PushID("slot");
                ImGui::Combo("##", &m_atlas_texcoord_slot, texcoord_slot_items, IM_ARRAYSIZE(texcoord_slot_items));
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Make Atlas: target texture coordinate channel (overwritten)"); }
                ImGui::PopID();
                ImGui::PushID("hard_angles");
                ImGui::SliderFloat("##", &m_atlas_hard_angles_deg, 0.0f, 180.0f, "%.0f deg");
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Make Atlas: dihedral angle above which an edge becomes a chart boundary"); }
                ImGui::PopID();
                ImGui::PushID("param");
                ImGui::Combo("##", &m_atlas_parameterizer, parameterizer_items, IM_ARRAYSIZE(parameterizer_items));
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Make Atlas: per-chart parameterizer (ABF = best quality)"); }
                ImGui::PopID();
                ImGui::PushID("pack");
                ImGui::Combo("##", &m_atlas_packer, packer_items, IM_ARRAYSIZE(packer_items));
                if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Make Atlas: chart packing in texture space (XAtlas = best)"); }
                ImGui::PopID();
            }
            if (operation_button("Generate Texture Coordinates", &m_make_atlas_command, has_selection_mode, button_size)) {
                make_atlas();
            }
            ImGui::PopID();
        }
        if (visible("Gen Tangents") && operation_button("Gen Tangents", &m_generate_tangents_command, has_selection_mode, button_size)) {
            generate_tangents();
        }
        if (visible("Gen Frame Field Tangents")) {
            ImGui::PushID("FrameFieldTangents");
            ImGui::PushID("sharp_angle");
            ImGui::SliderFloat("##", &m_frame_field_sharp_angle_deg, 0.0f, 180.0f, "%.0f deg");
            if (ImGui::IsItemHovered()) { ImGui::SetTooltip("Gen Frame Field Tangents: dihedral angle above which an edge is treated as a sharp feature the cross field aligns to"); }
            ImGui::PopID();
            if (operation_button("Gen Frame Field Tangents", &m_generate_frame_field_tangents_command, has_selection_mode, button_size)) {
                generate_frame_field_tangents();
            }
            ImGui::PopID();
        }
    }

    if (section("Convert & Export")) {
        const Play_gate_scope play_gate{operation_stack, play_hold, "Convert & Export", Play_gate_extent::group};
        if (visible("Make Geometry") && operation_button("Make Geometry", &m_make_geometry_command, has_selection_mode, button_size)) {
            make_geometry();
        }
        if (visible("Make Raytrace") && operation_button("Make Raytrace", &m_make_raytrace_command, has_selection_mode, button_size)) {
            make_raytrace();
        }
        if (visible("Create Brush") && operation_button("Create Brush", &m_create_brush, has_selection_mode, button_size)) {
            create_brush();
        }
        if (visible("Save glTF (standard)") && operation_button("Save glTF (standard)", &m_export_gltf_command, erhe::imgui::Item_mode::normal, button_size)) {
            export_gltf();
        }
    }
}

auto Operations::current_params() const -> Operation_params
{
    Operation_params params{};
    params.kis_height                   = m_kis_height;
    params.gyro_ratio                   = m_gyro_ratio;
    params.bevel_ratio                  = m_bevel_ratio;
    params.truncate_ratio               = m_truncate_ratio;
    params.remesh_target_vertex_count   = m_remesh_target_vertex_count;
    params.decimate_ratio               = m_decimate_ratio;
    params.anisotropy                   = m_anisotropy;
    params.smooth_iterations            = m_smooth_iterations;
    params.smooth_strength              = m_smooth_strength;
    params.remesh_regenerate_attributes = m_remesh_regenerate_attributes;
    params.subdivision_generate_texcoords = m_subdivision_generate_texcoords;
    params.atlas_texcoord_slot          = m_atlas_texcoord_slot;
    params.atlas_hard_angles_deg        = m_atlas_hard_angles_deg;
    params.atlas_parameterizer          = m_atlas_parameterizer;
    params.atlas_packer                 = m_atlas_packer;
    params.frame_field_sharp_angle_deg  = m_frame_field_sharp_angle_deg;
    params.add_joint_avoidance          = static_cast<int>(m_add_joint_avoidance);
    return params;
}

void Operations::run_operation(erhe::commands::Command* command, const Operation_params& params)
{
    const auto i = m_param_invokers.find(command);
    if (i != m_param_invokers.end()) {
        // Out of the ImGui iteration (the invokers come from the window's
        // buttons and the hotbar): an operation may record GPU work.
        const std::function<void(const Operation_params&)> invoker = i->second;
        m_context.imgui_windows->queue(
            [invoker, params]() {
                invoker(params);
            }
        );
    }
}

void Operations::operation_drag_source(erhe::commands::Command* command, const char* label)
{
    // Only operations registered in m_param_invokers are draggable. The source is
    // tied to the immediately-preceding make_button() item, and only fires while
    // that item is actually being dragged.
    if ((command == nullptr) || !m_param_invokers.contains(command)) {
        return;
    }
    if (erhe::imgui::begin_drag_drop_source(ImGuiDragDropFlags_SourceAllowNullID)) {
        Operation_drag_payload payload{};
        payload.command = command;
        payload.params  = current_params();
        ImGui::SetDragDropPayload(c_operation_payload_type, &payload, sizeof(payload));
        ImGui::TextUnformatted(label);
        ImGui::EndDragDropSource();
    }
}

auto Operations::operation_button(const char* label, erhe::commands::Command* command, const erhe::imgui::Item_mode mode, const ImVec2 size) -> bool
{
    const bool pressed = make_button(label, mode, size);
    operation_drag_source(command, label);
    return pressed;
}

void Operations::merge()
{
    // Items (and with them the merge target, out_items.front()) come from the
    // one resolver, so merge follows the same active-item target rule as the
    // CSG booleans (doc/editor/active_item.md D6).
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(false, Operation_reference::active_is_target, items)) {
        return;
    }
    m_context.operation_stack->queue(
        std::make_shared<Merge_operation>(
            Merge_operation::Parameters{
                .context = m_context,
                .items   = std::move(items),
                .build_info{
                    .primitive_types{
                        .fill_triangles  = true,
                        .fill_triangles_expanded = true,
                        .edge_lines      = true,
                        .corner_points   = true,
                        .centroid_points = true
                    },
                    .buffer_info = m_context.mesh_memory->make_primitive_buffer_info()
                }
            }
        )
    );
}

auto Operations::can_attach_to_active() const -> bool
{
    Selection* selection = m_context.selection;
    if (selection == nullptr) {
        return false;
    }
    const std::shared_ptr<erhe::scene::Node> active_node = selection->get_active_item_as<erhe::scene::Node>();
    if (!active_node) {
        return false;
    }
    const erhe::Item_base* active_item = static_cast<const erhe::Item_base*>(active_node.get());
    for (const std::shared_ptr<erhe::Item_base>& item : selection->get_command_target_selection()) {
        if (item.get() == active_item) {
            continue;
        }
        if (erhe::utility::test_all_rhs_bits_set(item->get_type(), erhe::scene::Node::get_static_type())) {
            return true;
        }
    }
    return false;
}

void Operations::attach_selection_to_active()
{
    Selection* selection = m_context.selection;
    if (selection == nullptr) {
        return;
    }
    const std::shared_ptr<erhe::scene::Node> active_node = selection->get_active_item_as<erhe::scene::Node>();
    if (!active_node) {
        log_operations->warn("Attach: no active node to attach to");
        return;
    }
    if (const std::optional<std::string> refusal = locked_layout_child_refusal(*active_node); refusal.has_value()) {
        log_operations->warn("Attach refused: {}", refusal.value());
        return;
    }
    const erhe::Item_base* active_item = static_cast<const erhe::Item_base*>(active_node.get());
    Compound_operation::Parameters compound_operation_parameters;
    std::size_t ancestor_count = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : selection->get_command_target_selection()) {
        if (item.get() == active_item) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node) {
            continue;
        }
        if (active_node->is_ancestor(node.get())) {
            ++ancestor_count;
            continue;
        }
        compound_operation_parameters.operations.push_back(
            std::make_shared<Item_parent_change_operation>(
                active_node,
                node,
                std::shared_ptr<erhe::Hierarchy>{},
                std::shared_ptr<erhe::Hierarchy>{}
            )
        );
        // S6.5: a surface attachment record the new parent makes inert goes in the same entry.
        std::shared_ptr<Operation> surface_follow_up = Level_kits::make_reparent_surface_follow_up(*node, active_node.get());
        if (surface_follow_up) {
            compound_operation_parameters.operations.push_back(std::move(surface_follow_up));
        }
    }
    if (ancestor_count > 0) {
        log_operations->warn(
            "Attach: skipped {} node(s) that are ancestors of the active node '{}'",
            ancestor_count,
            active_node->get_name()
        );
    }
    if (compound_operation_parameters.operations.empty()) {
        return;
    }
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_operation_parameters))
    );
}

auto Operations::can_align() const -> bool
{
    const Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return false;
    }
    const Mesh_component_mode mode = selection->get_mode();
    if (mode == Mesh_component_mode::object) {
        return false;
    }

    // Allocation-free structural check: count selected components of the active
    // mode across live entries and track up to two distinct owning nodes. Each
    // entry's components belong to the same node, so two components on one node
    // (one entry with two, or two primitives of one node) leaves node_b null and
    // is rejected.
    std::size_t              count  = 0;
    const erhe::scene::Node* node_a = nullptr;
    const erhe::scene::Node* node_b = nullptr;
    for (const Mesh_component_entry& entry : selection->get_entries()) {
        if (!selection->is_live(entry)) {
            continue;
        }
        std::size_t n = 0;
        switch (mode) {
            case Mesh_component_mode::vertex: n = entry.vertices.size(); break;
            case Mesh_component_mode::edge:   n = entry.edges.size();    break;
            case Mesh_component_mode::face:   n = entry.facets.size();   break;
            default:                          n = 0;                     break;
        }
        if (n == 0) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (!mesh) {
            continue;
        }
        const erhe::scene::Node* const node = mesh.get();
        if (node == nullptr) {
            continue;
        }
        count += n;
        if (count > 2) {
            return false;
        }
        if (node_a == nullptr) {
            node_a = node;
        } else if ((node != node_a) && (node_b == nullptr)) {
            node_b = node;
        }
    }
    return (count == 2) && (node_a != nullptr) && (node_b != nullptr);
}

auto Operations::align_selection(const bool apply_scale) -> bool
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return false;
    }
    const Alignment alignment = compute_alignment(*selection, apply_scale);
    if (!alignment.valid) {
        return false;
    }
    return queue_align(m_context, alignment.moved_node, alignment.world_delta);
}

auto Operations::add_joint() -> bool
{
    return add_joint(m_add_joint_avoidance);
}

auto Operations::add_joint(const Add_joint_avoidance avoidance) -> bool
{
    Mesh_component_selection* selection = m_context.mesh_component_selection;
    if (selection == nullptr) {
        return false;
    }
    // Add Joint uses the rigid fit (no scaling) so the joined bodies are not resized.
    Alignment alignment = compute_alignment(*selection, false);
    if (!alignment.valid) {
        return false;
    }

    // Precondition (abort with warning): both nodes must already have a rigid body
    // (on themselves or an ancestor); otherwise the joint would be inert.
    erhe::physics::IRigid_body* const anchor_body = nearest_rigid_body(alignment.anchor_node.get());
    erhe::physics::IRigid_body* const moved_body  = nearest_rigid_body(alignment.moved_node.get());
    if ((anchor_body == nullptr) || (moved_body == nullptr)) {
        log_operations->warn("Add Joint: both aligned nodes must have a rigid body; aborting");
        return false;
    }
    if (anchor_body == moved_body) {
        log_operations->warn("Add Joint: both components belong to the same rigid body; aborting");
        return false;
    }

    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return false;
    }
    const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    // The alignment fixes the contact feature but leaves the joint's free
    // rotational DOF (the roll about the hinge axis) unconstrained, so the default
    // fit can leave the bodies interpenetrating. Search that DOF (physics
    // snapshot / trial / rollback) for an orientation where the two bodies do not
    // intersect, and reject the joint when none exists. Tolerance scales with the
    // smaller object so a feature-contact touch is not mistaken for penetration.
    const auto mesh_world_diagonal = [](const std::shared_ptr<erhe::scene::Node>& node) -> float {
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            return 0.0f;
        }
        const erhe::math::Aabb aabb = mesh->get_aabb_world();
        return aabb.is_valid_3d() ? glm::length(aabb.diagonal()) : 0.0f;
    };
    float characteristic_size = std::min(mesh_world_diagonal(alignment.anchor_node), mesh_world_diagonal(alignment.moved_node));
    if (characteristic_size <= 0.0f) {
        characteristic_size = 1.0f;
    }
    const float penetration_tolerance = 0.01f * characteristic_size;
    scene_root->update_stopped_bodies(); // the search reads the poses of the bodies around the pair
    const std::optional<glm::mat4> non_intersecting_delta = find_non_intersecting_delta(
        scene_root->get_physics_world(),
        *moved_body,
        *anchor_body,
        node_rigid_world(*alignment.anchor_node),
        node_rigid_world(*alignment.moved_node),
        alignment,
        penetration_tolerance,
        (avoidance == Add_joint_avoidance::whole_world)
    );
    if (!non_intersecting_delta.has_value()) {
        log_operations->warn("Add Joint: no non-intersecting orientation found; joint not created");
        return false;
    }
    alignment.world_delta = non_intersecting_delta.value();

    // World joint frame at the contact feature. Frame axis X is the hinge axis
    // (edge direction / face normal). Vertex joints are rotationally symmetric, so
    // the orientation is arbitrary (identity).
    glm::mat3 basis{1.0f};
    if (alignment.mode != Mesh_component_mode::vertex) {
        const glm::vec3 hinge_axis = glm::normalize(alignment.world_hinge_axis);
        glm::vec3       tangent;
        glm::vec3       bitangent;
        erhe::math::get_plane_basis(hinge_axis, tangent, bitangent);
        basis = glm::mat3{hinge_axis, tangent, bitangent};
    }
    glm::mat4 world_frame{basis};
    world_frame[3] = glm::vec4{alignment.world_position, 1.0f};

    // Joint settings: lock the contact (all 3 translations) for every mode; for
    // hinges also lock the two off-axis rotations, leaving rotation about frame X
    // (the hinge axis) free; vertex joints leave all rotations free (ball joint).
    // min == max == 0 makes the axis fixed.
    const bool is_hinge = (alignment.mode != Mesh_component_mode::vertex);
    auto settings = std::make_shared<erhe::physics::Physics_joint_settings>(is_hinge ? "Hinge joint" : "Ball joint");
    const auto lock_axis = [&settings](const std::size_t axis) {
        settings->set_axis_limit    (axis, erhe::physics::Joint_axis_limit::limited);
        settings->set_axis_limit_min(axis, 0.0f);
        settings->set_axis_limit_max(axis, 0.0f);
    };
    lock_axis(0);
    lock_axis(1);
    lock_axis(2);
    if (is_hinge) {
        lock_axis(4); // lock rotation about frame Y
        lock_axis(5); // lock rotation about frame Z
    }

    // The joint frame is represented by two nodes (so the transform lives on nodes,
    // not on the joint prim): the joint prim names both as its two frame nodes.
    // Both sit at the world joint frame; Node::set_parent
    // preserves world transform on reparent, so we set each node's transform to the
    // world frame and let insertion recompute the body-local part. The joint node
    // is a child of the anchor body, the connected node a child of the moved body,
    // so find_nearest_body resolves bodies A / B and the frames move with
    // their bodies.
    auto joint_node = std::make_shared<erhe::scene::Xform>("Joint");
    joint_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    joint_node->set_parent_from_node(world_frame);

    auto connected_node = std::make_shared<erhe::scene::Xform>("Joint target");
    connected_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    connected_node->set_parent_from_node(world_frame);

    // Keep collision enabled between the two connected bodies so they cannot pass
    // through each other while the joint moves. This is safe because the alignment
    // search above guarantees the parts start in a non-penetrating pose, so
    // enabling collision does not cause a push-apart on creation.
    auto joint = std::make_shared<Joint>(
        is_hinge ? "Hinge joint" : "Ball joint",
        joint_node,
        connected_node,
        settings,
        true /* enable_collision */
    );
    joint->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);



    // Single compound so one Undo reverts the joint, both frame nodes, the settings
    // asset, and the alignment. Order matters: the moved node is transformed before
    // the connected node (its child) is inserted, so set_parent captures the
    // connected node at the world joint frame rather than dragging it with the body.
    Compound_operation::Parameters compound{};
    compound.operations.push_back(make_align_operation(alignment.moved_node, alignment.world_delta));
    compound.operations.push_back(
        make_library_insert_operation(m_context, content_library, settings)
    );
    compound.operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = m_context,
                .item    = joint_node,
                .parent  = alignment.anchor_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );
    compound.operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = m_context,
                .item    = connected_node,
                .parent  = alignment.moved_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );
    compound.operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = m_context,
                .item    = joint,
                .parent  = joint_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );
    append_attachment_follow_ups(m_context, {alignment.moved_node}, compound.operations);

    m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(compound)));
    return true;
}

auto Operations::can_flip_joint() const -> bool
{
    // doc/editor/active_item.md D6: the reference node is the active item.
    const std::shared_ptr<erhe::scene::Node> node = m_context.selection->get_active_item_as<erhe::scene::Node>();
    if (!node) {
        return false;
    }
    return nearest_rigid_body(node.get()) != nullptr;
}

auto Operations::flip_joint() -> bool
{
    return flip_joint(m_add_joint_avoidance);
}

auto Operations::flip_joint(const Add_joint_avoidance avoidance) -> bool
{
    const std::shared_ptr<erhe::scene::Node> selected_node = m_context.selection->get_active_item_as<erhe::scene::Node>();
    if (!selected_node) {
        log_operations->warn("Flip Joint: no active node");
        return false;
    }
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return false;
    }

    const Flip_joint_target target = find_flip_joint_target(*scene_root, selected_node);
    if (!target.valid) {
        log_operations->warn("Flip Joint: selected node is not a rigid-body party of a hinge joint; aborting");
        return false;
    }

    erhe::physics::IRigid_body* const moved_body  = nearest_rigid_body(target.moved_node.get());
    erhe::physics::IRigid_body* const anchor_body = nearest_rigid_body(target.other_node.get());
    if ((moved_body == nullptr) || (anchor_body == nullptr)) {
        log_operations->warn("Flip Joint: both joint parties must have a rigid body; aborting");
        return false;
    }

    // Unmoved side's rigid world hinge frame: column 0 is the hinge axis, the
    // translation is the contact pivot. The flip is a 180-degree rotation about an
    // axis perpendicular to the hinge, through the pivot, which reverses the hinge
    // edge direction (swaps its endpoints) while leaving the pivot fixed. The choice
    // of perpendicular axis is immaterial: the roll search below sweeps about the
    // hinge axis, and a 180-degree roll maps one perpendicular flip onto the other.
    const glm::mat4 hinge_frame = target.hinge_frame;
    const glm::vec3 pivot       = glm::vec3{hinge_frame[3]};
    const glm::vec3 hinge_axis  = glm::normalize(glm::vec3{hinge_frame[0]});
    const glm::vec3 perp_axis   = glm::normalize(glm::vec3{hinge_frame[1]});

    const glm::mat4 to_pivot   = glm::translate(glm::mat4{1.0f}, -pivot);
    const glm::mat4 from_pivot = glm::translate(glm::mat4{1.0f},  pivot);
    const glm::mat4 flip       = from_pivot * glm::rotate(glm::mat4{1.0f}, glm::pi<float>(), perp_axis) * to_pivot;

    // Describe the hinge to the shared collision-avoidance search so it sweeps the
    // free roll DOF about the hinge axis (mode != vertex selects the hinge sweep).
    Alignment alignment{};
    alignment.valid            = true;
    alignment.mode             = Mesh_component_mode::edge;
    alignment.anchor_node      = target.other_node;
    alignment.moved_node       = target.moved_node;
    alignment.world_delta      = flip;
    alignment.world_position   = pivot;
    alignment.world_hinge_axis = hinge_axis;

    // Penetration tolerance scales with the smaller body (same rule as Add Joint).
    const auto mesh_world_diagonal = [](const std::shared_ptr<erhe::scene::Node>& node) -> float {
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            return 0.0f;
        }
        const erhe::math::Aabb aabb = mesh->get_aabb_world();
        return aabb.is_valid_3d() ? glm::length(aabb.diagonal()) : 0.0f;
    };
    float characteristic_size = std::min(mesh_world_diagonal(target.moved_node), mesh_world_diagonal(target.other_node));
    if (characteristic_size <= 0.0f) {
        characteristic_size = 1.0f;
    }
    const float penetration_tolerance = 0.01f * characteristic_size;

    scene_root->update_stopped_bodies(); // the search reads the poses of the bodies around the pair
    const std::optional<glm::mat4> non_intersecting_delta = find_non_intersecting_delta(
        scene_root->get_physics_world(),
        *moved_body,
        *anchor_body,
        node_rigid_world(*target.other_node),
        node_rigid_world(*target.moved_node),
        alignment,
        penetration_tolerance,
        (avoidance == Add_joint_avoidance::whole_world)
    );
    if (!non_intersecting_delta.has_value()) {
        log_operations->warn("Flip Joint: no non-intersecting orientation found; node not flipped");
        return false;
    }
    const glm::mat4 world_delta = non_intersecting_delta.value(); // rigid: flip composed with the chosen roll

    // Body transform: left-multiply the rigid world delta onto the moved body's world.
    erhe::scene::Node* const moved                   = target.moved_node.get();
    const glm::mat4          world_from_moved_after   = world_delta * moved->world_from_node();
    const glm::mat4          parent_from_moved_after  = moved->parent_from_world() * world_from_moved_after;

    // Re-pin the moved body's joint frame node back onto the unmoved hinge frame so
    // the rebuilt constraint's two frames coincide again (valid hinge, no snap-back).
    // The frame node is a descendant of the moved body, so its parent's world is
    // displaced by the same world_delta; choosing the local transform that maps that
    // displaced parent back to the hinge frame leaves the frame node world-stationary.
    erhe::scene::Node* const frame_node               = target.frame_node.get();
    erhe::scene::Node* const frame_parent             = frame_node->get_parent_node().get();
    if (frame_parent == nullptr) {
        log_operations->warn("Flip Joint: joint frame node has no parent body; aborting");
        return false;
    }
    const glm::mat4          world_from_parent_after   = world_delta * frame_parent->world_from_node();
    const glm::mat4          parent_from_frame_after   = glm::inverse(world_from_parent_after) * hinge_frame;

    Flip_joint_operation::Parameters parameters{
        .moved_node   = target.moved_node,
        .moved_before = moved->parent_from_node_transform(),
        .moved_after  = erhe::scene::Transform{parent_from_moved_after},
        .frame_node   = target.frame_node,
        .frame_before = frame_node->parent_from_node_transform(),
        .frame_after  = erhe::scene::Transform{parent_from_frame_after},
        .joint        = target.joint
    };
    m_context.operation_stack->queue(std::make_shared<Flip_joint_operation>(std::move(parameters)));
    return true;
}

void Operations::triangulate()
{
    async_mesh_operation<Triangulate_operation>();
}

void Operations::normalize()
{
    async_mesh_operation<Normalize_operation>();
}

namespace {

// Mesh_operation_parameters::items: no hotbar etc.
[[nodiscard]] auto get_content_items(const std::vector<std::shared_ptr<erhe::Item_base>>& items) -> std::vector<std::shared_ptr<erhe::Item_base>>
{
    std::vector<std::shared_ptr<erhe::Item_base>> content_items;
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        if (erhe::utility::test_bit_set(item->get_flag_bits(), erhe::Item_flags::content)) {
            content_items.push_back(item);
        }
    }
    return content_items;
}

[[nodiscard]] auto shorten_line(const std::string& text) -> std::string
{
    constexpr std::size_t max_size = 160;
    if (text.size() <= max_size) {
        return text;
    }
    std::size_t size = max_size;
    while ((size > 0) && ((static_cast<unsigned char>(text[size]) & 0xC0u) == 0x80u)) { // inside a UTF-8 character
        --size;
    }
    return text.substr(0, size) + "...";
}

} // anonymous namespace

void Operations::bake_transform()
{
    // Active-scene selection (operation scoping policy); also fills the bake
    // operation's items - constructing it from a bare mesh_context() left
    // items empty, so make_entries produced no entries and only the node
    // transform reset half ever ran.
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(false, Operation_reference::operands_only, items)) {
        return;
    }
    Compound_operation::Parameters compound_operation_parameters;
    // First: Transform geometries using node transforms
    Mesh_operation_parameters bake_parameters = mesh_context();
    bake_parameters.items = get_content_items(items);
    compound_operation_parameters.operations.push_back(
        std::make_shared<Bake_transform_operation>(std::move(bake_parameters))
    );
    // Second: Reset transform in all nodes
    const std::vector<std::shared_ptr<erhe::scene::Node>>& nodes = get_all<erhe::scene::Node>(items);
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        compound_operation_parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node = node,
                    .parent_from_node_before = node->parent_from_node_transform(),
                    .parent_from_node_after = {},
                    .xform_op_stack_before = node->copy_xform_op_stack()
                }
            )
        );
    }
    append_attachment_follow_ups(m_context, nodes, compound_operation_parameters.operations);
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_operation_parameters))
    );
}

void Operations::reset_transform()
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(false, Operation_reference::operands_only, items)) {
        return;
    }
    Compound_operation::Parameters compound_operation_parameters;
    for (const std::shared_ptr<erhe::scene::Node>& node : get_all<erhe::scene::Node>(items)) {
        const erhe::scene::Trs_transform before = node->parent_from_node_transform();
        const erhe::scene::Trs_transform after  = apply_channel_locks(before, erhe::scene::Trs_transform{}, node->get_flag_bits());
        if (after == before) {
            continue;
        }
        compound_operation_parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = node,
                    .parent_from_node_before = before,
                    .parent_from_node_after  = after,
                    .xform_op_stack_before   = node->copy_xform_op_stack()
                }
            )
        );
    }
    if (compound_operation_parameters.operations.empty()) {
        return;
    }
    append_attachment_follow_ups(m_context, get_all<erhe::scene::Node>(items), compound_operation_parameters.operations);
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_operation_parameters))
    );
}

void Operations::center_transform()
{
    // Active-scene selection (operation scoping policy)
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(false, Operation_reference::operands_only, items)) {
        return;
    }
    const Center_transform_edits edits = make_center_transform_edits(get_all<erhe::scene::Node>(get_content_items(items)));
    if (edits.meshes.empty()) {
        refuse("Center Transform needs a selected mesh that is not empty and not skinned");
        return;
    }
    Compound_operation::Parameters compound_operation_parameters;

    // First: move the vertices of each mesh, so that its center is at its origin
    Mesh_operation_parameters                              bake_parameters = mesh_context();
    std::unordered_map<const erhe::scene::Node*, glm::vec3> centers;
    for (const Center_transform_edits::Mesh_edit& edit : edits.meshes) {
        bake_parameters.items.push_back(edit.mesh);
        centers.emplace(edit.mesh.get(), edit.center);
    }
    bake_parameters.make_entry_node_callback = [centers = std::move(centers)](erhe::scene::Node* node, Mesh_operation_parameters& parameters) {
        parameters.transform = erhe::math::create_translation<float>(-centers.at(node));
    };
    compound_operation_parameters.operations.push_back(
        std::make_shared<Bake_transform_operation>(std::move(bake_parameters))
    );

    // Second: move the nodes the other way
    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
    for (const Center_transform_edits::Node_edit& edit : edits.nodes) {
        nodes.push_back(edit.node);
        compound_operation_parameters.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = edit.node,
                    .parent_from_node_before = edit.node->parent_from_node_transform(),
                    .parent_from_node_after  = edit.parent_from_node_after,
                    .xform_op_stack_before   = edit.node->copy_xform_op_stack()
                }
            )
        );
    }
    append_attachment_follow_ups(m_context, nodes, compound_operation_parameters.operations);
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_operation_parameters))
    );
}

void Operations::reverse()
{
    async_mesh_operation<Reverse_operation>();
}

void Operations::repair()
{
    async_mesh_operation<Repair_operation>();
}

void Operations::weld()
{
    async_mesh_operation<Weld_operation>();
}

void Operations::remesh()
{
    remesh(static_cast<unsigned int>(m_remesh_target_vertex_count), m_remesh_regenerate_attributes);
}

void Operations::remesh(const unsigned int target_point_count, const bool regenerate_attributes)
{
    async_for_selected_nodes_with_mesh(
        [this, target_point_count, regenerate_attributes](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Remesh_operation>(std::move(params), target_point_count, regenerate_attributes)
            );
        }
    );
}

void Operations::anisotropic_remesh()
{
    anisotropic_remesh(static_cast<unsigned int>(m_remesh_target_vertex_count), m_anisotropy, m_remesh_regenerate_attributes);
}

void Operations::anisotropic_remesh(const unsigned int target_point_count, const float anisotropy, const bool regenerate_attributes)
{
    async_for_selected_nodes_with_mesh(
        [this, target_point_count, anisotropy, regenerate_attributes](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Anisotropic_remesh_operation>(std::move(params), target_point_count, anisotropy, regenerate_attributes)
            );
        }
    );
}

void Operations::decimate()
{
    decimate(m_decimate_ratio);
}

void Operations::decimate(const float ratio)
{
    const erhe::geometry::operation::Decimate_options options{.ratio = ratio};
    if (std::string refusal = check_decimate_options(options); !refusal.empty()) {
        static_cast<void>(refuse(fmt::format("Decimate: {}", refusal)));
        return;
    }
    if (ratio == 1.0f) {
        static_cast<void>(refuse("Decimate: a ratio of 1 keeps every triangle"));
        return;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Decimate_operation>(std::move(params), options)
            );
        }
    );
}

void Operations::smooth()
{
    smooth(static_cast<unsigned int>(m_smooth_iterations), m_smooth_strength, m_remesh_regenerate_attributes);
}

void Operations::smooth(const unsigned int iterations, const float strength, const bool regenerate_attributes)
{
    async_for_selected_nodes_with_mesh(
        [this, iterations, strength, regenerate_attributes](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Smooth_operation>(std::move(params), iterations, strength, regenerate_attributes)
            );
        }
    );
}

void Operations::make_atlas()
{
    make_atlas(static_cast<std::size_t>(m_atlas_texcoord_slot), m_atlas_hard_angles_deg, m_atlas_parameterizer, m_atlas_packer);
}

void Operations::make_atlas(const std::size_t usage_index, const float hard_angles_threshold, const int parameterizer, const int packer)
{
    const auto atlas_parameterizer = static_cast<erhe::geometry::operation::Atlas_parameterizer>(parameterizer);
    const auto atlas_packer        = static_cast<erhe::geometry::operation::Atlas_packer>(packer);
    async_for_selected_nodes_with_mesh(
        [this, usage_index, hard_angles_threshold, atlas_parameterizer, atlas_packer](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Make_atlas_operation>(std::move(params), usage_index, hard_angles_threshold, atlas_parameterizer, atlas_packer)
            );
        }
    );
}

void Operations::generate_tangents()
{
    async_mesh_operation<Generate_tangents_operation>();
}

void Operations::generate_frame_field_tangents()
{
    generate_frame_field_tangents(m_frame_field_sharp_angle_deg);
}

void Operations::generate_frame_field_tangents(const float sharp_angle_deg)
{
    async_for_selected_nodes_with_mesh(
        [this, sharp_angle_deg](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Generate_frame_field_tangents_operation>(std::move(params), sharp_angle_deg)
            );
        }
    );
}

void Operations::make_geometry()
{
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& mesh_operation_parameters)
        {
            Compound_operation::Parameters compound_parameters;
            for (const std::shared_ptr<erhe::Item_base>& item : mesh_operation_parameters.items) {
                std::shared_ptr<erhe::scene::Mesh> scene_mesh = erhe::scene::get_mesh(item);
                ERHE_VERIFY(scene_mesh);

                erhe::scene::Node*                       node = scene_mesh.get();
                Mesh_operation::Entry::Version           physics_state;
                std::vector<erhe::scene::Mesh_primitive> primitives_before;
                {
                    erhe::Item_host* const item_host = item->get_item_host();
                    ERHE_VERIFY(item_host != nullptr);
                    const Scene_task_lock scene_lock{*item_host};
                    if (!scene_lock.is_scene_open()) {
                        return;
                    }
                    physics_state     = Mesh_operation::capture_physics(*node);
                    primitives_before = scene_mesh->get_primitives();
                }
                std::vector<erhe::scene::Mesh_primitive> primitives_after = primitives_before;

                for (erhe::scene::Mesh_primitive& mesh_primitive : primitives_after) {
                    erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
                    const bool geometry_ok = primitive.make_geometry();
                    if (!geometry_ok) {
                        continue;
                    }
                }

                Mesh_operation_parameters parameters = mesh_context();
                parameters.items.push_back(item);
                std::shared_ptr<Mesh_operation> mesh_operation = std::make_shared<Mesh_operation>(std::move(parameters));
                mesh_operation->add_entry(
                    Mesh_operation::Entry{
                        .scene_mesh = scene_mesh,
                        .before = {
                            .collision_shape       = physics_state.collision_shape,
                            .motion_mode           = physics_state.motion_mode,
                            .primitives            = primitives_before,
                            .collision_shape_scale = physics_state.collision_shape_scale
                        },
                        .after = {
                            .collision_shape       = physics_state.collision_shape,
                            .motion_mode           = physics_state.motion_mode,
                            .primitives            = primitives_after,
                            .collision_shape_scale = physics_state.collision_shape_scale
                        }
                    }
                );
                compound_parameters.operations.push_back(std::move(mesh_operation));
            }

            if (!compound_parameters.operations.empty()) {
                m_context.operation_stack->queue_from_thread(
                    std::make_shared<Compound_operation>(std::move(compound_parameters))
                );
            }
        }
    );
}

void Operations::make_raytrace()
{
    // Ensure every selected mesh has a real (triangle) raytrace. Same two
    // phases as the deferred glTF finalize: build on the worker without
    // touching the live scene, then swap in + rebuild the raytrace instances
    // on the main thread through the scene commit queue.
    async_for_selected_nodes_with_mesh(
        [](Mesh_operation_parameters&& mesh_operation_parameters)
        {
            App_context& context = mesh_operation_parameters.context;
            ERHE_VERIFY(context.scene_commit_queue != nullptr);
            for (const std::shared_ptr<erhe::Item_base>& item : mesh_operation_parameters.items) {
                std::shared_ptr<erhe::scene::Mesh> scene_mesh = erhe::scene::get_mesh(item);
                ERHE_VERIFY(scene_mesh);
                erhe::Item_host* item_host = item->get_item_host();
                ERHE_VERIFY(item_host != nullptr);
                Scene_root* scene_root = static_cast<Scene_root*>(item_host);

                std::vector<erhe::scene::Mesh_primitive> mesh_primitives;
                {
                    const Scene_task_lock scene_lock{*scene_root};
                    if (!scene_lock.is_scene_open()) {
                        return;
                    }
                    mesh_primitives = scene_mesh->get_primitives();
                }
                for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh_primitives) {
                    erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
                    const std::shared_ptr<erhe::primitive::Primitive_shape> raytrace_shape = primitive.get_shape_for_raytrace();
                    if (raytrace_shape && !raytrace_shape->has_real_raytrace()) {
                        if (!raytrace_shape->prepare_real_raytrace()) {
                            log_operations->warn("Make raytrace: could not build raytrace for mesh '{}'", scene_mesh->get_name());
                        }
                    }
                }

                context.scene_commit_queue->enqueue(
                    [scene_mesh, mesh_primitives = std::move(mesh_primitives)]()
                    {
                        Scene_root* const scene_root = static_cast<Scene_root*>(scene_mesh->get_item_host());
                        std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock;
                        if (scene_root != nullptr) {
                            scene_lock = std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)>{scene_root->item_host_mutex};
                            scene_root->begin_mesh_rt_update(scene_mesh);
                        }
                        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh_primitives) {
                            const std::shared_ptr<erhe::primitive::Primitive_shape> raytrace_shape = mesh_primitive.primitive->get_shape_for_raytrace();
                            if (raytrace_shape) {
                                static_cast<void>(raytrace_shape->commit_real_raytrace());
                            }
                        }
                        scene_mesh->update_rt_primitives();
                        if (scene_root != nullptr) {
                            scene_root->end_mesh_rt_update(scene_mesh);
                        }
                    }
                );
            }
        }
    );
}

void Operations::difference()
{
    async_mesh_operation<Difference_operation>(false, Operation_reference::active_is_target);
}

void Operations::intersection()
{
    async_mesh_operation<Intersection_operation>(false, Operation_reference::active_is_target);
}

void Operations::union_()
{
    async_mesh_operation<Union_operation>(false, Operation_reference::active_is_target);
}

void Operations::lattice_deform(erhe::geometry::operation::Lattice_deform_parameters&& parameters, const bool auto_fit_cage)
{
    async_for_selected_nodes_with_mesh(
        [this, parameters = std::move(parameters), auto_fit_cage](Mesh_operation_parameters&& params) mutable {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Lattice_deform_operation>(std::move(params), std::move(parameters), auto_fit_cage)
            );
        }
    );
}

void Operations::project_texcoords(const erhe::geometry::operation::Project_texcoords_parameters parameters)
{
    async_for_selected_nodes_with_mesh(
        [this, parameters](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Project_texcoords_operation>(std::move(params), parameters)
            );
        }
    );
}

// Exact post-process flag set for the subdivision operations: structure plus
// smooth vertex normals, with facet texture coordinate generation controlled by
// the Subdivision section's Generate UVs checkbox.
[[nodiscard]] static auto subdivision_post_process_flags(const bool generate_facet_texcoords) -> uint64_t
{
    uint64_t flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges |
        erhe::geometry::Geometry::process_flag_compute_facet_centroids |
        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals;
    if (generate_facet_texcoords) {
        flags = flags | erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates;
    }
    return flags;
}

void Operations::catmull_clark()
{
    catmull_clark(m_subdivision_generate_texcoords);
}

void Operations::catmull_clark(const bool generate_facet_texcoords)
{
    const uint64_t post_process_flags = subdivision_post_process_flags(generate_facet_texcoords);
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are subdivided (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, post_process_flags](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Catmull_clark_subdivision_operation>(std::move(params), post_process_flags)
            );
        },
        true
    );
}

void Operations::sqrt3()
{
    sqrt3(m_subdivision_generate_texcoords);
}

void Operations::sqrt3(const bool generate_facet_texcoords)
{
    const uint64_t post_process_flags = subdivision_post_process_flags(generate_facet_texcoords);
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are subdivided (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, post_process_flags](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Sqrt3_subdivision_operation>(std::move(params), post_process_flags)
            );
        },
        true
    );
}

void Operations::dual()
{
    async_mesh_operation<Dual_operation>();
}

void Operations::join()
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are joined (the rest of the mesh stays connected).
    async_mesh_operation<Join_operation>(true);
}

void Operations::kis()
{
    kis(m_kis_height);
}

void Operations::kis(const float height)
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are raised (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, height](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Kis_operation>(std::move(params), height)
            );
        },
        true
    );
}

void Operations::meta()
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are split (the rest of the mesh stays connected).
    async_mesh_operation<Meta_operation>(true);
}

void Operations::ortho()
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are subdivided (the rest of the mesh stays connected).
    async_mesh_operation<Subdivide_operation>(true);
}

void Operations::ambo()
{
    async_mesh_operation<Ambo_operation>();
}

void Operations::truncate()
{
    truncate(m_truncate_ratio);
}

void Operations::truncate(const float ratio)
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are truncated (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, ratio](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Truncate_operation>(std::move(params), ratio)
            );
        },
        true
    );
}

void Operations::gyro()
{
    gyro(m_gyro_ratio);
}

void Operations::gyro(const float ratio)
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are gyrated (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, ratio](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Gyro_operation>(std::move(params), ratio)
            );
        },
        true
    );
}

void Operations::chamfer3()
{
    chamfer3(m_bevel_ratio);
}

void Operations::chamfer3(const float bevel_ratio)
{
    // Selection-aware: when a face-mode mesh-component selection is active, only the
    // selected facets are chamfered (the rest of the mesh stays connected).
    async_for_selected_nodes_with_mesh(
        [this, bevel_ratio](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Chamfer3_operation>(std::move(params), bevel_ratio)
            );
        },
        true
    );
}

void Operations::merge_faces()
{
    // Selection-aware: merges each edge-connected group of the selected facets into a
    // single polygon. Requires a face-mode mesh-component selection (gated in the UI).
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Merge_faces_operation>(std::move(params))
            );
        },
        true
    );
}

auto Operations::get_mode_delete_context() const -> std::optional<erhe::geometry::Delete_context>
{
    if (m_context.mesh_component_selection == nullptr) {
        return std::nullopt;
    }
    switch (m_context.mesh_component_selection->get_mode()) {
        case Mesh_component_mode::vertex: return erhe::geometry::Delete_context::vertices;
        case Mesh_component_mode::edge:   return erhe::geometry::Delete_context::edges;
        case Mesh_component_mode::face:   return erhe::geometry::Delete_context::faces;
        default:                          return std::nullopt;
    }
}

namespace {

[[nodiscard]] auto get_delete_context_mode(const erhe::geometry::Delete_context delete_context) -> Mesh_component_mode
{
    switch (delete_context) {
        case erhe::geometry::Delete_context::vertices:             return Mesh_component_mode::vertex;
        case erhe::geometry::Delete_context::edges:                return Mesh_component_mode::edge;
        case erhe::geometry::Delete_context::only_edges_and_faces: return Mesh_component_mode::edge;
        case erhe::geometry::Delete_context::faces:                return Mesh_component_mode::face;
        case erhe::geometry::Delete_context::only_faces:           return Mesh_component_mode::face;
        default:                                                   return Mesh_component_mode::object;
    }
}

// True when a vertex, edge or face mode is active with a live selection and
// no modal component edit runs; logs the reason otherwise. Every command that
// acts on the component selection goes through it.
[[nodiscard]] auto has_component_mode_selection(const App_context& context, const char* operation_name) -> bool
{
    const Mesh_component_selection* mesh_component_selection = context.mesh_component_selection;
    const Mesh_component_mode mode = (mesh_component_selection != nullptr) ? mesh_component_selection->get_mode() : Mesh_component_mode::object;
    if (!is_topology_edit_mode(mode)) {
        log_operations->info("{} needs Point, Edge or Face mode", operation_name);
        return false;
    }
    if (!mesh_component_selection->has_live_mode_selection()) {
        log_operations->info("{}: nothing selected in {} mode", operation_name, c_str(mode));
        return false;
    }
    // A modal gesture (slide, loop cut, inset, bevel, knife) owns the mesh and
    // its keys: the knife's Y axis lock must not split, a slide's F must not
    // fill, Delete during a slide must not delete.
    if ((context.mesh_component_selection_tool != nullptr) && context.mesh_component_selection_tool->is_modal_active()) {
        log_operations->info("{} declined: a modal mesh edit is running", operation_name);
        return false;
    }
    return true;
}

// has_component_mode_selection() in the given mode.
[[nodiscard]] auto has_mode_selection(const App_context& context, const Mesh_component_mode mode, const char* operation_name) -> bool
{
    const Mesh_component_selection* mesh_component_selection = context.mesh_component_selection;
    if ((mesh_component_selection == nullptr) || (mesh_component_selection->get_mode() != mode)) {
        log_operations->info("{} needs {} mode", operation_name, c_str(mode));
        return false;
    }
    return has_component_mode_selection(context, operation_name);
}

} // anonymous namespace

auto Operations::delete_components(const erhe::geometry::Delete_context delete_context) -> bool
{
    if (!has_mode_selection(m_context, get_delete_context_mode(delete_context), "Delete")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, delete_context](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Delete_components_operation>(std::move(params), delete_context)
            );
        },
        true
    );
    return true;
}

auto Operations::dissolve_faces(const erhe::geometry::operation::Dissolve_faces_options options) -> bool
{
    if (!has_mode_selection(m_context, Mesh_component_mode::face, "Dissolve Faces")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Dissolve_faces_operation>(std::move(params), options)
            );
        },
        true
    );
    return true;
}

auto Operations::dissolve_edges(const erhe::geometry::operation::Dissolve_edges_options options) -> bool
{
    if (!has_mode_selection(m_context, Mesh_component_mode::edge, "Dissolve Edges")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Dissolve_edges_operation>(std::move(params), options)
            );
        },
        true
    );
    return true;
}

auto Operations::dissolve_vertices(const erhe::geometry::operation::Dissolve_vertices_options options) -> bool
{
    if (!has_mode_selection(m_context, Mesh_component_mode::vertex, "Dissolve Vertices")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Dissolve_vertices_operation>(std::move(params), options)
            );
        },
        true
    );
    return true;
}

auto Operations::delete_selected_components() -> bool
{
    if (!has_component_mode_selection(m_context, "Delete")) {
        return false;
    }
    const std::optional<erhe::geometry::Delete_context> delete_context = get_mode_delete_context();
    if (!delete_context.has_value()) {
        return false;
    }
    return delete_components(delete_context.value());
}

auto Operations::dissolve_selected_components() -> bool
{
    if (!has_component_mode_selection(m_context, "Dissolve")) {
        return false;
    }
    switch (m_context.mesh_component_selection->get_mode()) {
        case Mesh_component_mode::vertex: return dissolve_vertices(m_dissolve_vertices_options);
        case Mesh_component_mode::edge:   return dissolve_edges   (m_dissolve_edges_options);
        case Mesh_component_mode::face:   return dissolve_faces   (m_dissolve_faces_options);
        default:                          return false;
    }
}

auto Operations::dissolve_limited(const erhe::geometry::operation::Dissolve_limited_options options) -> bool
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(true, Operation_reference::operands_only, items) || items.empty()) {
        log_operations->info("Limited Dissolve: nothing selected");
        return false;
    }
    async_for_nodes_with_mesh(
        m_context,
        items,
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Dissolve_limited_operation>(std::move(params), options)
            );
        }
    );
    return true;
}

auto Operations::merge_vertices(const erhe::geometry::operation::Merge_type type) -> bool
{
    erhe::geometry::operation::Merge_vertices_options options{};
    options.type      = type;
    options.merge_uvs = m_merge_uvs;
    std::optional<glm::vec3> world_position{};
    if (type == erhe::geometry::operation::Merge_type::at_position) {
        if (m_context.mesh_component_selection_tool != nullptr) {
            world_position = m_context.mesh_component_selection_tool->get_hovered_content_position();
        }
        if (!world_position.has_value()) {
            log_operations->info("Merge at Cursor: no hovered content point");
            return false;
        }
    }
    return merge_vertices(options, world_position);
}

auto Operations::merge_vertices(
    const erhe::geometry::operation::Merge_vertices_options options,
    const std::optional<glm::vec3>                          world_position
) -> bool
{
    if (!has_component_mode_selection(m_context, "Merge")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options, world_position](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Merge_vertices_operation>(std::move(params), options, world_position)
            );
        },
        true
    );
    return true;
}

auto Operations::merge_by_distance() -> bool
{
    return merge_by_distance(m_merge_by_distance_options);
}

auto Operations::merge_by_distance(const erhe::geometry::operation::Merge_by_distance_options options) -> bool
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(true, Operation_reference::operands_only, items) || items.empty()) {
        log_operations->info("Merge by Distance: nothing selected");
        return false;
    }
    async_for_nodes_with_mesh(
        m_context,
        items,
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Merge_by_distance_operation>(std::move(params), options)
            );
        }
    );
    return true;
}

namespace {

// An amount that its limit stopped, in the words of a drag at its limit: logged and shown as the notice.
void note_limited_amount(App_context& context, const char* const label, const float used, const Amount_limit& limit)
{
    if (!(used < limit.asked) || (context.operation_stack == nullptr)) {
        return;
    }
    Component_edit_state state;
    state.label       = label;
    state.value       = used;
    state.is_stopped  = true;
    state.limit.limit       = limit.limit;
    state.limit.stop        = used; // the limit, or just short of it
    state.limit.cause       = limit.cause;
    state.limit.edge_length = limit.edge_length;
    state.limit.facet       = limit.facet;
    describe(state, std::string{});
    describe_status(state);
    log_operations->info("{} {:.4g} asked: {}", label, limit.asked, state.status_text);
    context.operation_stack->set_notice(state.status_text);
}

} // anonymous namespace

auto Operations::inset_faces() -> bool
{
    Mesh_component_selection_tool* const tool = m_context.mesh_component_selection_tool;
    if ((tool == nullptr) || !has_component_mode_selection(m_context, "Inset")) {
        return false;
    }
    Inset_result result{};
    std::string  error;
    if (!tool->inset(m_inset_options, result, error)) {
        log_operations->info("Inset: {}", error);
        return false;
    }
    if (result.changed) {
        note_limited_amount(m_context, "Inset", result.thickness_used, result.limit);
    }
    return result.changed;
}

auto Operations::bevel_edges() -> bool
{
    Mesh_component_selection_tool* const tool = m_context.mesh_component_selection_tool;
    if ((tool == nullptr) || !has_component_mode_selection(m_context, "Bevel")) {
        return false;
    }
    Bevel_result result{};
    std::string  error;
    if (!tool->bevel(m_bevel_options, result, error)) {
        log_operations->info("Bevel: {}", error);
        m_context.operation_stack->set_notice(fmt::format("Bevel: {}", error));
        return false;
    }
    if (result.changed) {
        note_limited_amount(m_context, "Bevel", result.amount_used, result.limit);
    }
    return result.changed;
}

auto Operations::subdivide_edges() -> bool
{
    return subdivide_edges(m_subdivide_edges_options);
}

auto Operations::subdivide_edges(const erhe::geometry::operation::Subdivide_edges_options options) -> bool
{
    if (!has_component_mode_selection(m_context, "Subdivide Edges")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Subdivide_edges_operation>(std::move(params), options)
            );
        },
        true
    );
    return true;
}

auto Operations::split_components() -> bool
{
    if (!has_component_mode_selection(m_context, "Split")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Split_components_operation>(std::move(params))
            );
        },
        true
    );
    return true;
}

auto Operations::fill_selection() -> bool
{
    if (!has_component_mode_selection(m_context, "Fill")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Fill_operation>(std::move(params))
            );
        },
        true
    );
    return true;
}

auto Operations::connect_vertex_path() -> bool
{
    const Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
    const Mesh_component_mode mode = (mesh_component_selection != nullptr) ? mesh_component_selection->get_mode() : Mesh_component_mode::object;
    if (mode == Mesh_component_mode::face) {
        log_operations->info("Connect vertex path needs Point or Edge mode");
        return false;
    }
    if (!has_component_mode_selection(m_context, "Connect vertex path")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Connect_vertices_operation>(std::move(params))
            );
        },
        true
    );
    return true;
}

auto Operations::bridge_loops() -> bool
{
    return bridge_loops(m_bridge_loops_options);
}

auto Operations::bridge_loops(const erhe::geometry::operation::Bridge_loops_options options) -> bool
{
    if (!has_component_mode_selection(m_context, "Bridge Edge Loops")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Bridge_loops_operation>(std::move(params), options)
            );
        },
        true
    );
    return true;
}

auto Operations::flip_normals() -> bool
{
    if (!has_component_mode_selection(m_context, "Flip Normals")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Flip_facets_operation>(std::move(params))
            );
        },
        true
    );
    return true;
}

auto Operations::recalculate_normals(const erhe::geometry::operation::Normal_side side) -> bool
{
    const char* const name = (side == erhe::geometry::operation::Normal_side::outside)
        ? "Recalculate Normals Outside"
        : "Recalculate Normals Inside";
    const Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
    const Mesh_component_mode mode = (mesh_component_selection != nullptr) ? mesh_component_selection->get_mode() : Mesh_component_mode::object;
    if (is_mesh_component_mode(mode)) {
        if (!has_component_mode_selection(m_context, name)) {
            return false;
        }
    } else {
        // Object mode: the whole of every selected mesh.
        std::vector<std::shared_ptr<erhe::Item_base>> items;
        if (!resolve_operation_items(true, Operation_reference::operands_only, items)) {
            log_operations->info("{}: no mesh selected", name);
            return false;
        }
        const bool has_mesh = std::any_of(
            items.begin(),
            items.end(),
            [](const std::shared_ptr<erhe::Item_base>& item) -> bool {
                const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
                return node && (erhe::scene::get_mesh(node.get()) != nullptr);
            }
        );
        if (!has_mesh) {
            log_operations->info("{}: no mesh selected", name);
            return false;
        }
    }
    async_for_selected_nodes_with_mesh(
        [this, side](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Recalculate_normals_operation>(std::move(params), side)
            );
        },
        true
    );
    return true;
}

auto Operations::weld_normals(const erhe::geometry::Weld_action action) -> Normal_weld_result
{
    Normal_weld_result result = make_normal_weld_operation(m_context, action);
    if (result.is_queued() && (m_context.operation_stack->queue(result.operation) == Operation_outcome::refused)) {
        result.status  = Normal_weld_status::refused;
        result.message = result.operation->get_error();
    }
    if (!result.is_queued()) {
        log_operations->info("{}: {}", c_str(action), result.message);
    }
    return result;
}

auto Operations::run_normal_command(const Normal_command command, const Normal_command_options& options) -> Normal_command_result
{
    Normal_command_result result = make_normal_command(m_context, command, options, m_copied_frame);
    if (result.is_queued() && (m_context.operation_stack->queue(result.operation) == Operation_outcome::refused)) {
        result.status  = Normal_command_status::refused;
        result.message = result.operation->get_error();
    }
    if (!result.message.empty()) {
        log_operations->info("{}: {}", c_str(command), result.message);
    }
    return result;
}

auto Operations::run_normal_command(const Normal_command command) -> Normal_command_result
{
    return run_normal_command(command, m_normal_command_options);
}

auto Operations::try_normal_command(const Normal_command command) -> bool
{
    const Normal_command_status status = run_normal_command(command).status;
    return (status == Normal_command_status::queued) || (status == Normal_command_status::copied);
}

auto Operations::smooth_vertices() -> bool
{
    return smooth_vertices(m_smooth_vertices_options);
}

auto Operations::smooth_vertices(const erhe::geometry::operation::Smooth_vertices_options options) -> bool
{
    if (!has_component_mode_selection(m_context, "Smooth Vertices")) {
        return false;
    }
    // Positions only: each affected primitive gets one in-place
    // Move_mesh_vertices_operation, which keeps the Geometry object, so the
    // component selection (keyed on it) survives the edit, its undo and redo.
    std::vector<std::shared_ptr<Operation>> operations;
    std::vector<GEO::vec3f>                 positions;
    for (const Mesh_component_entry& entry : m_context.mesh_component_selection->get_entries()) {
        if (!m_context.mesh_component_selection->is_live(entry) || entry.vertices.empty()) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh>        mesh     = entry.mesh.lock();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = entry.geometry.lock();
        if (!mesh || !geometry) {
            continue;
        }
        const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
        if (entry.primitive_index >= primitives.size()) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Primitive>& primitive = primitives[entry.primitive_index].primitive;
        if (!primitive || !primitive->render_shape) {
            continue;
        }
        const std::set<GEO::index_t>& vertex_set = entry.vertices.get();
        erhe::geometry::operation::smooth_vertices(*geometry.get(), vertex_set, options, positions);

        const GEO::Mesh&          geo_mesh = geometry->get_mesh();
        std::vector<GEO::index_t> vertices;
        std::vector<glm::vec3>    after_positions;
        std::size_t               slot = 0;
        for (const GEO::index_t vertex : vertex_set) {
            if (vertex >= geo_mesh.vertices.nb()) {
                continue; // smooth_vertices() skips it too
            }
            const GEO::vec3f before = erhe::geometry::get_pointf(geo_mesh.vertices, vertex);
            const GEO::vec3f after  = positions[slot++];
            if ((before.x == after.x) && (before.y == after.y) && (before.z == after.z)) {
                continue;
            }
            vertices.push_back(vertex);
            after_positions.emplace_back(after.x, after.y, after.z);
        }
        if (vertices.empty()) {
            continue;
        }
        const erhe::primitive::Build_info build_info{
            .primitive_types = {
                .fill_triangles          = true,
                .fill_triangles_expanded = true,
                .edge_lines              = true,
                .corner_points           = true,
                .centroid_points         = true
            },
            // Skinned meshes must rebuild into the skinned vertex format.
            .buffer_info = mesh->skin
                ? m_context.mesh_memory->make_skinned_primitive_buffer_info()
                : m_context.mesh_memory->make_primitive_buffer_info()
        };
        operations.push_back(
            std::make_shared<Move_mesh_vertices_operation>(
                Move_mesh_vertices_operation::Parameters{
                    .mesh             = mesh,
                    .primitive_index  = entry.primitive_index,
                    .geometry         = geometry,
                    .vertices         = std::move(vertices),
                    .after_positions  = std::move(after_positions),
                    .build_info       = build_info,
                    .description      = "Smooth Vertices"
                }
            )
        );
    }
    if (operations.empty()) {
        log_operations->info("Smooth Vertices: nothing moved");
        return false;
    }
    if (operations.size() == 1) {
        m_context.operation_stack->queue(operations.front());
    } else {
        m_context.operation_stack->queue(
            std::make_shared<Compound_operation>(
                Compound_operation::Parameters{.operations = std::move(operations)}
            )
        );
    }
    return true;
}

auto Operations::rip_vertices() -> bool
{
    std::optional<glm::vec3> world_position{};
    if (m_context.mesh_component_selection_tool != nullptr) {
        world_position = m_context.mesh_component_selection_tool->get_hovered_content_position();
    }
    return rip_vertices(erhe::geometry::operation::Rip_options{}, world_position);
}

auto Operations::rip_vertices(
    const erhe::geometry::operation::Rip_options options,
    const std::optional<glm::vec3>               world_position
) -> bool
{
    const Mesh_component_selection* mesh_component_selection = m_context.mesh_component_selection;
    const Mesh_component_mode mode = (mesh_component_selection != nullptr) ? mesh_component_selection->get_mode() : Mesh_component_mode::object;
    if ((mode != Mesh_component_mode::vertex) && (mode != Mesh_component_mode::edge)) {
        log_operations->info("Rip needs Point or Edge mode");
        return false;
    }
    if (!has_component_mode_selection(m_context, "Rip")) {
        return false;
    }
    async_for_selected_nodes_with_mesh(
        [this, options, world_position](Mesh_operation_parameters&& params) {
            m_context.operation_stack->queue_from_thread(
                std::make_shared<Rip_vertices_operation>(std::move(params), options, world_position)
            );
        },
        true
    );
    return true;
}

auto Operations::separate_selection() -> std::shared_ptr<Separate_selection_operation>
{
    if (!has_component_mode_selection(m_context, "Separate")) {
        return {};
    }
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    if (!resolve_operation_items(true, Operation_reference::operands_only, items) || items.empty()) {
        log_operations->info("Separate: no mesh to act on");
        return {};
    }
    Separate_selection_operation::Parameters parameters{
        .context    = m_context,
        .items      = std::move(items),
        .build_info = {
            .primitive_types{
                .fill_triangles  = true,
                .fill_triangles_expanded = true,
                .edge_lines      = true,
                .corner_points   = true,
                .centroid_points = true
            },
            .buffer_info = m_context.mesh_memory->make_primitive_buffer_info()
        },
        .component_selection = {}
    };
    std::unordered_map<const erhe::geometry::Geometry*, std::set<GEO::index_t>> selected_facets;
    snapshot_component_selection(m_context, selected_facets, parameters.component_selection);
    std::shared_ptr<Separate_selection_operation> operation = std::make_shared<Separate_selection_operation>(std::move(parameters));
    if (operation->is_refused()) {
        m_context.operation_stack->note_refusal(fmt::format("Separate refused: {}", operation->get_error()));
        return operation;
    }
    if (operation->is_empty()) {
        log_operations->info("Separate: the selection holds no complete face");
        return {};
    }
    m_context.operation_stack->queue(operation);
    return operation;
}

auto Operations::get_target_scene_root() -> std::shared_ptr<Scene_root>
{
    // The active scene (with its fallbacks: last hovered scene view, then the
    // sole open scene). Targeting the last HOVERED viewport instead diverged
    // from every other command once a scene became active without the mouse
    // crossing its viewport -- e.g. File > Load Scene focuses the new
    // viewport, but File > Save Scene still saved the previously hovered
    // scene (surfacing as a bogus overwrite prompt for a just-loaded scene).
    return m_context.selection->get_active_scene_root();
}

#if defined(ERHE_WINDOW_LIBRARY_SDL)
static void s_export_callback(void* userdata, const char* const* filelist, int filter)
{
    Operations* operations = static_cast<Operations*>(userdata);
    operations->export_callback(filelist, filter);
}
static void s_load_scene_callback(void* userdata, const char* const* filelist, int filter)
{
    Operations* operations = static_cast<Operations*>(userdata);
    operations->load_scene_callback(filelist, filter);
}
#endif

void Operations::export_callback(const char* const* filelist, int filter)
{
    static_cast<void>(filter);
    if (filelist == nullptr) {
        // error
        return;
    }
    const char* const file = *filelist;
    if (file == nullptr) {
        // nothing chosen / canceled
        return;
    }
    // SDL may call this on a thread of its own.
    m_context.imgui_windows->queue([this, path = std::filesystem::path{file}]() { export_gltf_to(path); });
}

void Operations::export_gltf_to(const std::filesystem::path& requested_path)
{
    const std::filesystem::path path = erhe::file::get_user_path(requested_path); // nothing is written into a package
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }
    const std::string refusal = get_prepared_run_refusal(*scene_root, "glTF export");
    if (!refusal.empty()) {
        log_operations->warn("{}", refusal);
        return;
    }
    const std::string play_refusal = get_scene_play_refusal(*scene_root, "glTF export");
    if (!play_refusal.empty()) {
        log_operations->warn("{}", play_refusal);
        return;
    }

    const erhe::scene::Scene& scene = scene_root->get_scene();
    std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    if (!root_node) {
        return;
    }

    if (const std::string warning = m_context.level_kits->get_shape_edits().write_graphs_of_scene(*scene_root); !warning.empty()) {
        log_operations->warn("glTF export of scene '{}': {}", scene_root->get_name(), warning);
    }
    static_cast<void>(save_scene_geometry_group_edits(m_context, *scene_root)); // logged
    m_context.geometry_graph_window->wait_for_evaluation(*scene_root); // the file holds the meshes of the edits

    const std::string self_reference_refusal = m_context.prefab_library->get_self_reference_refusal(*root_node, path);
    if (!self_reference_refusal.empty()) {
        log_operations->error("glTF export of '{}' refused: {}", erhe::file::to_string(path), self_reference_refusal);
        return;
    }

    // A .gltf is text with its buffer in <stem>.bin; anything else a .glb.
    const bool binary = path.extension() != std::filesystem::path{".gltf"};
    const erhe::scene::Physics_description physics_data = build_physics_description(scene, scene_root->get_content_library().get());
    // Prefab instances export as glTF 2.1 externalAsset references
    // instead of flattened content.
    const erhe::gltf::Gltf_export_document document = erhe::gltf::export_gltf_document(
        erhe::gltf::Gltf_export_arguments{
            .root_node             = *root_node.get(),
            .binary                = binary,
            .physics_data          = &physics_data,
            .external_assets       = collect_prefab_external_assets(*root_node, path.parent_path()),
            .folders               = collect_scene_folders(*scene_root),
            .image_source_provider = make_gltf_image_source_provider(scene_root->get_content_library()),
            .animations            = collect_gltf_export_animations(scene_root->get_content_library()),
            .sequences             = get_sequences(*scene_root),
            .excluded_item_flag_bits = Editor_item_flags::rendertarget,
            .excluded_item_type_bits = Editor_item_types::joint
        },
        path
    );
    if (document.empty()) {
        log_operations->error("glTF export of '{}' failed - nothing written: {}", erhe::file::to_string(path), document.error);
    } else if (!erhe::gltf::write_gltf_document(path, document)) {
        log_operations->error("glTF export: writing '{}' failed", erhe::file::to_string(path));
    }
}

void Operations::export_gltf()
{
    if (m_context.context_window->is_headless()) {
        log_operations->warn("A headless run has no native file dialog");
        return;
    }
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    SDL_DialogFileFilter filters[3];
    filters[0].name    = "glTF files";
    filters[0].pattern = "glb;gltf";
    filters[1].name    = "All files";
    filters[1].pattern = "*";
    SDL_Window* window = static_cast<SDL_Window*>(m_context.context_window->get_sdl_window());
    SDL_ShowSaveFileDialog(s_export_callback, this, window, filters, 2, nullptr);
#elif defined(ERHE_OS_WINDOWS)
    try {
        std::optional<std::filesystem::path> path_opt = erhe::file::select_file_for_write();
        if (path_opt.has_value()) {
            std::string path = erhe::file::to_string(path_opt.value());
            const char* const filelist[2] = {
                path.data(),
                nullptr
            };
            int filter = 0;
            export_callback(filelist, filter);
        }
    } catch (const std::exception& e) {
        log_operations->error("glTF export: {}", e.what());
    }
#else
    const char* const filelist[2] =
    {
        "erhe.glb",
        nullptr
    };
    int filter = 0;
    export_callback(filelist, filter);
#endif
}

void Operations::save_scene()
{
    // Scenes are saved as single erhe-authored glTF files
    // (doc/editor/gltf_scene_roundtrip.md phase 4). A scene opened/loaded from
    // a glTF file saves back to its own source file without confirmation
    // (when that file is a loaded prefab, every instance refreshes - this
    // subsumed the former Save Prefab command). A scene with no source file
    // saves to <scene name>.glb under res/editor/scenes; when that file
    // already exists, an Overwrite / Cancel confirmation modal is shown
    // (imgui_modal_dialogs).
    const std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        log_operations->warn("save_scene: no scene to save");
        return;
    }
    save_scene(scene_root, After_save::keep_open);
}

void Operations::save_scene(const std::shared_ptr<Scene_root>& scene_root, const After_save after_save)
{
    const std::string refusal = get_prepared_run_refusal(*scene_root, "Save");
    if (!refusal.empty()) {
        m_context.operation_stack->note_refusal(refusal);
        if (after_save == After_save::exit) {
            cancel_exit();
        }
        return;
    }
    const std::filesystem::path path = resolve_scene_save_path(*scene_root);
    if (scene_root->get_source_path().empty()) {
        std::error_code ec;
        const bool file_exists = std::filesystem::exists(path, ec);
        if (file_exists) {
            m_save_confirm_scene_root    = scene_root;
            m_save_confirm_path          = path;
            m_save_confirm_imgui_context = nullptr;
            m_save_confirm_after_save    = after_save;
            return;
        }
    }
    save_scene_to_file(*scene_root, path, after_save);
}

void Operations::bake_world_space_meshes()
{
    const std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        log_operations->warn("Bake World-Space Meshes: no scene");
        return;
    }
    const std::string refusal = get_export_refusal(*scene_root, get_export_action(Scene_export_mode::bake_world_meshes));
    if (!refusal.empty()) {
        log_operations->warn("{}", refusal);
        return;
    }
    request_world_space_bake(m_context, scene_root, {}, {});
}

#if defined(ERHE_USE_RECAST)
void Operations::build_navigation_mesh()
{
    const std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        log_operations->warn("Build Navigation Mesh: no scene");
        return;
    }
    const std::string refusal = get_navigation_build_refusal(*scene_root);
    if (!refusal.empty()) {
        log_operations->warn("{}", refusal);
        return;
    }
    request_navigation_build(m_context, scene_root, {}, {});
}
#endif

void Operations::export_scene(const Prepare_target target)
{
    const std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        log_operations->warn("export_scene: no scene to export");
        return;
    }
    const std::string refusal = get_export_refusal(*scene_root, "Export");
    if (!refusal.empty()) {
        log_operations->warn("{}", refusal);
        return;
    }
    // An empty path: the default prepared asset location (R2.4).
    m_context.scene_save_service->request(
        Scene_save_request{
            .scene_root     = scene_root,
            .path           = {},
            .job            = Scene_save_job::store,
            .target         = target,
            .on_finished    = [name = scene_root->get_name(), target](const Scene_save_result& result) {
                if (result.saved && result.export_report.has_value()) {
                    log_operations->info("Scene '{}' exported ({}) to '{}'", name, c_str(target), erhe::file::to_string(result.export_report->prepared_asset_path));
                }
            }
        }
    );
}

void Operations::save_scene_to_file(Scene_root& scene_root, const std::filesystem::path& path, const After_save after_save)
{
    // Save follows the scene's own format (doc/erhe/usd_compatibility_design.md
    // E1, G3): Scene_save_service writes a USDA layer for a USD-backed scene
    // and the erhe-authored glTF for everything else. A scene with no file yet
    // lives in the written file afterwards: further saves write back to it
    // without confirmation.
    // So does one opened from a shipped file, which is saved below the user root.
    const Scene_save_source_binding source_binding = (scene_root.get_source_path() != path)
        ? Scene_save_source_binding::set_source
        : Scene_save_source_binding::keep;
    m_context.scene_save_service->request(
        Scene_save_request{
            .scene_root     = scene_root.shared_from_this(),
            .path           = path,
            .job            = Scene_save_job::save_scene,
            .source_binding = source_binding,
            .on_finished    = [this, weak_scene_root = scene_root.weak_from_this(), name = scene_root.get_name(), path, after_save](const Scene_save_result& result) {
                if (!result.saved) {
                    if (after_save == After_save::exit) {
                        cancel_exit();
                    }
                    return; // the service shows why; a scene that was to close stays open
                }
                log_operations->info("Scene '{}' saved to '{}'", name, erhe::file::to_string(path));
                if (!result.unsaved_edits.empty() && (after_save != After_save::keep_open)) {
                    if (after_save == After_save::exit) {
                        cancel_exit();
                    }
                    m_context.operation_stack->note_refusal(fmt::format("Scene '{}' stays open: {}", name, result.unsaved_edits));
                    return;
                }
                const std::shared_ptr<Scene_root> saved_scene_root = weak_scene_root.lock();
                if ((after_save == After_save::close) && saved_scene_root) {
                    close_scene_without_save(saved_scene_root);
                }
                if (after_save == After_save::exit) {
                    continue_exit();
                }
            }
        }
    );
}

auto Operations::get_make_mesh_material() const -> const std::shared_ptr<erhe::primitive::Material>&
{
    return m_make_mesh_config.material;
}

void Operations::on_items_removed(const Removed_items& removed)
{
    // See on_close_scene(): this member is what keeps the weak last-selected
    // material lockable, so it must be dropped explicitly. m_save_confirm_*
    // keys on Scene_root and needs nothing here.
    const std::shared_ptr<erhe::primitive::Material>& make_mesh_material = m_make_mesh_config.material;
    if (make_mesh_material && removed.lookup.contains(make_mesh_material.get())) {
        m_make_mesh_config.material.reset();
    }
}

void Operations::on_close_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    if (m_save_confirm_scene_root == scene_root) {
        if (m_save_confirm_after_save == After_save::exit) {
            cancel_exit();
        }
        m_save_confirm_scene_root.reset();
        m_save_confirm_imgui_context = nullptr;
    }
    if (m_close_confirm_scene_root == scene_root) {
        m_close_confirm_scene_root.reset();
        m_close_confirm_imgui_context = nullptr;
    }
    if (!m_close_lost_content_scenes.empty() && (m_close_lost_content_scenes.front() == scene_root)) {
        m_close_lost_content_imgui_context = nullptr;
    }
    std::erase(m_close_lost_content_scenes, scene_root);
    // imgui() re-resolves get_last_selected<Material>() into this strong
    // reference every frame; because the last-selected entry is a weak_ptr,
    // this member is what keeps it lockable - a self-sustaining pin that
    // would keep a closed scene's material alive. Drop it here; it re-fills
    // from the next material selection. (R5.6: materials are not hosted -
    // the manager's defining-container lookup replaces the host check.)
    const std::shared_ptr<erhe::primitive::Material>& make_mesh_material = m_make_mesh_config.material;
    if (make_mesh_material &&
        (m_context.asset_manager != nullptr) &&
        m_context.asset_manager->is_hosted_or_defined_by(*make_mesh_material, static_cast<erhe::Item_host*>(scene_root.get())))
    {
        m_make_mesh_config.material.reset();
    }
}

void Operations::imgui_modal_dialogs()
{
    save_confirm_dialog();
    close_confirm_dialog();
    exit_confirm_dialog();
    close_lost_content_dialog();
    exit_lost_content_dialog();
}

void Operations::close_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    if (m_context.operation_stack->has_unsaved_changes(*scene_root)) {
        m_close_confirm_scene_root    = scene_root;
        m_close_confirm_imgui_context = nullptr;
        return;
    }
    close_scene_without_save(scene_root);
}

void Operations::close_scene_without_save(const std::shared_ptr<Scene_root>& scene_root)
{
    if (scene_root->get_lost_content().empty()) {
        static_cast<void>(scene_root->request_close(*m_context.app_message_bus));
        return;
    }
    if (std::find(m_close_lost_content_scenes.begin(), m_close_lost_content_scenes.end(), scene_root) == m_close_lost_content_scenes.end()) {
        m_close_lost_content_scenes.push_back(scene_root);
    }
}

void Operations::close_confirm_dialog()
{
    if (!m_close_confirm_scene_root) {
        return;
    }
    constexpr const char* title = "Save changes before closing?";
    if (m_close_confirm_imgui_context == nullptr) {
        m_close_confirm_imgui_context = ImGui::GetCurrentContext();
        ImGui::OpenPopup(title);
    } else if (ImGui::GetCurrentContext() != m_close_confirm_imgui_context) {
        return;
    }
    bool answered = true; // also when Escape closed the popup, which is Cancel
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool        is_only_scene = m_context.app_scenes->get_scene_roots().size() == 1;
        const std::string refusal       = get_save_refusal(*m_close_confirm_scene_root);
        ImGui::Text(is_only_scene ? "The scene '%s' has unsaved changes." : "The scene '%s' may have unsaved changes.", m_close_confirm_scene_root->get_name().c_str());
        ImGui::TextUnformatted("Undo does not bring back a closed scene.");
        if (!refusal.empty()) {
            ImGui::TextUnformatted(refusal.c_str());
        }
        ImGui::Separator();
        ImGui::BeginDisabled(!refusal.empty());
        const bool save = ImGui::Button("Save");
        ImGui::EndDisabled();
        ImGui::SameLine();
        const bool discard = ImGui::Button("Don't Save");
        ImGui::SameLine();
        const bool cancel = ImGui::Button("Cancel");
        if (save) {
            save_scene(m_close_confirm_scene_root, After_save::close);
        }
        if (discard) {
            close_scene_without_save(m_close_confirm_scene_root);
        }
        answered = save || discard || cancel;
        if (answered) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (answered) {
        m_close_confirm_scene_root.reset();
        m_close_confirm_imgui_context = nullptr;
    }
}

auto Operations::ask_about_lost_content(
    const char*                                        title,
    const char*                                        go_on_label,
    const std::span<const std::shared_ptr<Scene_root>> scenes,
    ImGuiContext*&                                     imgui_context
) -> Lost_content_answer
{
    if (imgui_context == nullptr) {
        imgui_context = ImGui::GetCurrentContext();
        ImGui::OpenPopup(title);
    } else if (ImGui::GetCurrentContext() != imgui_context) {
        return Lost_content_answer::none;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        imgui_context = nullptr;
        return Lost_content_answer::keep_open; // Escape closed it
    }
    // The question fits the screen whatever is lost: some lines, each cut; the log has every one in full.
    constexpr std::size_t max_scene_count = 8;
    constexpr std::size_t max_line_count  = 8;
    const std::size_t     shown_scenes    = std::min(scenes.size(), max_scene_count);
    const std::size_t     lines_per_scene = std::max<std::size_t>(1, max_line_count / std::max<std::size_t>(1, shown_scenes));
    bool                  is_shortened    = scenes.size() > shown_scenes;
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 45.0f);
    for (const std::shared_ptr<Scene_root>& scene_root : scenes.first(shown_scenes)) {
        const std::vector<std::string>& entries = scene_root->get_lost_content();
        erhe::imgui::recorded_text(fmt::format("The file of the scene '{}' cannot hold everything:", scene_root->get_name()));
        const std::size_t shown_lines = std::min(entries.size(), lines_per_scene);
        for (std::size_t i = 0; i < shown_lines; ++i) {
            const std::string line = shorten_line(entries[i]);
            is_shortened = is_shortened || (line.size() != entries[i].size());
            ImGui::Bullet();
            erhe::imgui::recorded_text(line);
        }
        if (entries.size() > shown_lines) {
            is_shortened = true;
            ImGui::Bullet();
            erhe::imgui::recorded_text(fmt::format("and {} more", entries.size() - shown_lines));
        }
    }
    if (scenes.size() > shown_scenes) {
        erhe::imgui::recorded_text(fmt::format("The files of {} more scenes cannot hold everything either.", scenes.size() - shown_scenes));
    }
    if (is_shortened) {
        ImGui::TextUnformatted("logs/log.txt names everything in full.");
    }
    ImGui::TextUnformatted("What the file cannot hold is lost when the scene closes.");
    ImGui::PopTextWrapPos();
    ImGui::Separator();
    const bool go_on = ImGui::Button(go_on_label);
    ImGui::SameLine();
    const bool keep_open = ImGui::Button("Keep Open");
    if (go_on || keep_open) {
        ImGui::CloseCurrentPopup();
        imgui_context = nullptr;
    }
    ImGui::EndPopup();
    return go_on ? Lost_content_answer::go_on : keep_open ? Lost_content_answer::keep_open : Lost_content_answer::none;
}

void Operations::close_lost_content_dialog()
{
    // One question at a time: a second popup would close the first.
    const bool is_other_asked = m_save_confirm_scene_root || m_close_confirm_scene_root || (m_exit_confirm_imgui_context != nullptr);
    if (m_close_lost_content_scenes.empty() || is_other_asked) {
        return;
    }
    const Lost_content_answer answer = ask_about_lost_content(
        "Close without what the file cannot hold?", "Close Anyway",
        std::span<const std::shared_ptr<Scene_root>>{m_close_lost_content_scenes}.first(1), m_close_lost_content_imgui_context
    );
    if (answer == Lost_content_answer::none) {
        return;
    }
    const std::shared_ptr<Scene_root> scene_root = m_close_lost_content_scenes.front();
    m_close_lost_content_scenes.erase(m_close_lost_content_scenes.begin());
    if (answer == Lost_content_answer::go_on) {
        static_cast<void>(scene_root->request_close(*m_context.app_message_bus));
    }
}

void Operations::exit_lost_content_dialog()
{
    const bool is_other_asked = m_save_confirm_scene_root || m_close_confirm_scene_root || (m_close_lost_content_imgui_context != nullptr);
    if ((m_exit_state != Exit_state::asking_lost_content) || is_other_asked) {
        return;
    }
    const std::vector<std::shared_ptr<Scene_root>> scenes = get_scenes_with_lost_content();
    const Lost_content_answer answer = scenes.empty() // closed over MCP since
        ? Lost_content_answer::go_on
        : ask_about_lost_content("Exit without what the files cannot hold?", "Exit Anyway", scenes, m_exit_confirm_imgui_context);
    if (answer == Lost_content_answer::none) {
        return;
    }
    cancel_exit();
    if (answer == Lost_content_answer::go_on) {
        m_context.close_requested = true;
    }
}

auto Operations::get_scenes_with_lost_content() const -> std::vector<std::shared_ptr<Scene_root>>
{
    std::vector<std::shared_ptr<Scene_root>> scenes;
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (!scene_root->get_lost_content().empty() && !scene_root->is_close_requested()) {
            scenes.push_back(scene_root);
        }
    }
    return scenes;
}

void Operations::exit_without_save()
{
    m_exit_scenes.clear();
    m_exit_confirm_imgui_context = nullptr;
    if (get_scenes_with_lost_content().empty()) {
        m_context.close_requested = true;
    } else {
        m_exit_state = Exit_state::asking_lost_content;
    }
}

auto Operations::get_save_refusal(const Scene_root& scene_root) const -> std::string
{
    const std::string refusal = get_prepared_run_refusal(scene_root, "Save");
    return refusal.empty() ? m_context.operation_stack->get_play_refusal("Save") : refusal;
}

void Operations::request_exit()
{
    if (m_exit_state != Exit_state::none) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (m_context.operation_stack->has_unsaved_changes(*scene_root)) {
            m_exit_scenes.push_back(scene_root);
        }
    }
    if (m_exit_scenes.empty()) {
        exit_without_save();
        return;
    }
    m_exit_state                 = Exit_state::asking;
    m_exit_confirm_imgui_context = nullptr;
}

void Operations::continue_exit()
{
    while (!m_exit_scenes.empty()) {
        const std::shared_ptr<Scene_root> scene_root = m_exit_scenes.back().lock();
        m_exit_scenes.pop_back();
        if (scene_root && !scene_root->is_close_requested()) {
            save_scene(scene_root, After_save::exit);
            return;
        }
    }
    // Asks again when a scene was edited while another one was saved.
    m_exit_state = Exit_state::none;
    request_exit();
}

void Operations::cancel_exit()
{
    m_exit_state = Exit_state::none;
    m_exit_scenes.clear();
    m_exit_confirm_imgui_context = nullptr;
}

void Operations::exit_confirm_dialog()
{
    if (m_exit_state != Exit_state::asking) {
        return;
    }
    constexpr const char* title = "Save changes before exiting?";
    if (m_exit_confirm_imgui_context == nullptr) {
        m_exit_confirm_imgui_context = ImGui::GetCurrentContext();
        ImGui::OpenPopup(title);
    } else if (ImGui::GetCurrentContext() != m_exit_confirm_imgui_context) {
        return;
    }
    bool save    = false;
    bool discard = false;
    bool cancel  = true; // also when Escape closed the popup
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const bool is_only_scene = m_context.app_scenes->get_scene_roots().size() == 1;
        ImGui::TextUnformatted(is_only_scene ? "This scene has unsaved changes:" : "These scenes may have unsaved changes:");
        std::string refusal;
        for (const std::weak_ptr<Scene_root>& entry : m_exit_scenes) {
            const std::shared_ptr<Scene_root> scene_root = entry.lock();
            if (scene_root) {
                ImGui::BulletText("%s", scene_root->get_name().c_str());
                if (refusal.empty()) {
                    refusal = get_save_refusal(*scene_root);
                }
            }
        }
        if (!refusal.empty()) {
            ImGui::TextUnformatted(refusal.c_str());
        }
        ImGui::Separator();
        ImGui::BeginDisabled(!refusal.empty());
        save = ImGui::Button((m_exit_scenes.size() > 1) ? "Save All" : "Save");
        ImGui::EndDisabled();
        ImGui::SameLine();
        discard = ImGui::Button("Don't Save");
        ImGui::SameLine();
        cancel = ImGui::Button("Cancel");
        if (save || discard || cancel) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (save) {
        m_exit_state                 = Exit_state::saving;
        m_exit_confirm_imgui_context = nullptr;
        continue_exit();
    } else if (discard) {
        exit_without_save();
    } else if (cancel) {
        cancel_exit();
    }
}

void Operations::save_confirm_dialog()
{
    if (!m_save_confirm_scene_root) {
        return;
    }
    // Pin the modal to the imgui host (context) that first renders it; other
    // hosts calling this in the same frame must not touch the popup state.
    if (m_save_confirm_imgui_context == nullptr) {
        m_save_confirm_imgui_context = ImGui::GetCurrentContext();
        ImGui::OpenPopup("Scene already exists");
    } else if (ImGui::GetCurrentContext() != m_save_confirm_imgui_context) {
        return;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2{0.5f, 0.5f});
    if (ImGui::BeginPopupModal("Scene already exists", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("'%s' already exists.", erhe::file::to_string(m_save_confirm_path).c_str());
        ImGui::Separator();
        if (ImGui::Button("Overwrite")) {
            save_scene_to_file(*m_save_confirm_scene_root, m_save_confirm_path, m_save_confirm_after_save);
            m_save_confirm_scene_root.reset();
            m_save_confirm_imgui_context = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            if (m_save_confirm_after_save == After_save::exit) {
                cancel_exit();
            }
            m_save_confirm_scene_root.reset();
            m_save_confirm_imgui_context = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else {
        // The modal was dismissed without choosing (e.g. Esc): treat as Cancel.
        if (m_save_confirm_after_save == After_save::exit) {
            cancel_exit();
        }
        m_save_confirm_scene_root.reset();
        m_save_confirm_imgui_context = nullptr;
    }
}

void Operations::load_scene()
{
    // Load a saved scene: the user picks a .glb / .gltf file (an erhe-authored
    // scene opens with full editor state; a foreign glTF opens as a new scene
    // via Scene_open_operation - see the load_scene_file handler). Open a
    // native file dialog defaulted to res/editor/scenes and queue the load in
    // load_scene_callback(); the native Windows fallback (select_file_for_read)
    // is used for non-SDL Windows builds.
    if (m_context.context_window->is_headless()) {
        log_operations->warn("A headless run has no native file dialog");
        return;
    }
#if defined(ERHE_WINDOW_LIBRARY_SDL)
    SDL_DialogFileFilter filters[3];
    filters[0].name    = "Scene files";
    filters[0].pattern = "glb;gltf;erhe_prepared";
    filters[1].name    = "Prepared assets";
    filters[1].pattern = "erhe_prepared";
    filters[2].name    = "All files";
    filters[2].pattern = "*";
    const std::string default_location = erhe::file::to_string(default_scene_dir());
    SDL_Window* window = static_cast<SDL_Window*>(m_context.context_window->get_sdl_window());
    SDL_ShowOpenFileDialog(s_load_scene_callback, this, window, filters, 3, default_location.c_str(), false);
#elif defined(ERHE_OS_WINDOWS)
    try {
        std::optional<std::filesystem::path> path_opt = erhe::file::select_file_for_read();
        if (path_opt.has_value()) {
            std::string path = erhe::file::to_string(path_opt.value());
            const char* const filelist[2] = {
                path.data(),
                nullptr
            };
            load_scene_callback(filelist, 0);
        }
    } catch (const std::exception& e) {
        log_operations->error("Load scene: {}", e.what());
    }
#else
    log_operations->warn("load_scene: no native file dialog available on this platform");
#endif
}

void Operations::load_scene_callback(const char* const* filelist, int filter)
{
    static_cast<void>(filter);
    if (filelist == nullptr) {
        // error
        return;
    }
    const char* const file = *filelist;
    if (file == nullptr) {
        // nothing chosen / canceled
        return;
    }

    // Queue the load to happen outside ImGui iteration
    m_context.app_message_bus->load_scene_file.queue_message(
        Load_scene_file_message{
            .path = std::filesystem::path{file},
        }
    );
}

void Operations::create_material()
{
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }

    std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    std::shared_ptr<erhe::primitive::Material> new_material = m_context.asset_manager->create<erhe::primitive::Material>(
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
    const std::shared_ptr<Operation> make_material_operation = make_library_insert_operation(m_context, content_library, new_material);

    m_context.operation_stack->queue(make_material_operation);
}

void Operations::create_physics_material()
{
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }

    std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    auto new_physics_material = std::make_shared<erhe::physics::Physics_material>("New Physics Material");

    m_context.operation_stack->queue(
        make_library_insert_operation(m_context, content_library, new_physics_material)
    );
}

void Operations::create_collision_filter()
{
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }

    std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    auto new_collision_filter = std::make_shared<erhe::physics::Collision_filter>("New Collision Filter");

    m_context.operation_stack->queue(
        make_library_insert_operation(m_context, content_library, new_collision_filter)
    );
}

void Operations::create_joint_settings()
{
    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }

    std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    auto new_joint_settings = std::make_shared<erhe::physics::Physics_joint_settings>("New Joint Settings");

    m_context.operation_stack->queue(
        make_library_insert_operation(m_context, content_library, new_joint_settings)
    );
}

void Operations::create_brush()
{
    if (m_context.operation_stack->refuse_during_play("Create Brush")) {
        return;
    }
    // Find mesh: the active mesh (doc/editor/active_item.md D6), else the first
    // selected mesh or the mesh of a selected node.
    std::shared_ptr<erhe::scene::Mesh> mesh = m_context.selection->get_active_item_as<erhe::scene::Mesh>();
    if (!mesh) {
        const std::vector<std::shared_ptr<erhe::Item_base>>& selected_items = m_context.selection->get_selected_items();
        for (const std::shared_ptr<erhe::Item_base>& item : selected_items) {
            std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
            if (node) {
                mesh = erhe::scene::get_mesh(node.get());
                if (mesh) {
                    break;
                }
            }
        }
    }
    if (!mesh) {
        return;
    }

    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh->get_primitives();
    if (primitives.empty()) {
        return;
    }

    const erhe::scene::Mesh_primitive& first_primitive = primitives.front();
    if (!first_primitive.primitive || !first_primitive.primitive->render_shape) {
        return;
    }

    const std::shared_ptr<erhe::geometry::Geometry>& geometry = first_primitive.primitive->render_shape->get_geometry_const();
    if (!geometry) {
        return;
    }

    std::shared_ptr<Scene_root> scene_root = get_target_scene_root();
    if (!scene_root) {
        return;
    }

    std::shared_ptr<Content_library> content_library = scene_root->get_content_library();

    {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        const erhe::primitive::Build_info brush_build_info{
            .primitive_types = {
                .fill_triangles  = true,
                .fill_triangles_expanded = true,
                .edge_lines      = true,
                .corner_points   = true,
                .centroid_points = true
            },
            .buffer_info = m_context.mesh_memory->make_primitive_buffer_info()
        };
        // Derive brush name from mesh, owner node, or geometry
        std::string brush_name;
        if (!mesh->get_name().empty()) {
            brush_name = mesh->get_name();
        } else {
            erhe::scene::Node* owner_node = mesh.get();
            if ((owner_node != nullptr) && !owner_node->get_name().empty()) {
                brush_name = owner_node->get_name();
            } else if (!geometry->get_name().empty()) {
                brush_name = geometry->get_name();
            } else {
                brush_name = "Brush";
            }
        }

        std::shared_ptr<Brush> new_brush = m_context.asset_manager->create<Brush>(
            *scene_root,
            Brush_data{
                .context      = m_context,
                .name         = brush_name,
                .build_info   = brush_build_info,
                .normal_style = erhe::primitive::Normal_style::polygon_normals,
                .geometry     = geometry
            }
        );
        content_library->add(new_brush);
        if (first_primitive.material) {
            new_brush->set_material(first_primitive.material);
        }
    }
}

}
