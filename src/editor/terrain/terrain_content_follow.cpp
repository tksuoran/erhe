#include "terrain/terrain_content_follow.hpp"
#include "terrain/terrain.hpp"

#include "app_context.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_item/hierarchy.hpp"
#include "erhe_item/item_flags.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <glm/glm.hpp>

namespace editor {

namespace {

// F3 a: the surface under the origin lies within the node's world bounds in height, grown by this.
constexpr float standing_margin = 0.1f;

// Nothing at or below the node is content a stroke moves on its own.
[[nodiscard]] auto is_closed_subtree(const erhe::scene::Node& node) -> bool
{
    using erhe::utility::test_bit_set;
    const uint64_t flags = node.get_flag_bits();
    if (
        test_bit_set(flags, erhe::Item_flags::session_only) ||
        test_bit_set(flags, erhe::Item_flags::render_proxy) ||
        test_bit_set(flags, erhe::Item_flags::draw_mode_proxy)
    ) {
        return true;
    }
    if (dynamic_cast<const Terrain*>(&node) != nullptr) {
        return true;
    }
    // F10 a: a kit layout node and its generated elements stay.
    if (carries_kit_layout(node)) {
        return true;
    }
    // F9 a: a piece a connector join places moves with its join; a surface attached piece rides its support.
    if (node.has_local_value(Kit_piece::attachment_property.get()) || is_surface_attached_to_parent(node)) {
        return true;
    }
    // A dynamic body follows by the lift rule (doc/editor/terrain.md "Collision") and the simulation alone.
    const erhe::physics::IRigid_body* const rigid_body = get_node_rigid_body(node);
    return (rigid_body != nullptr) && (rigid_body->get_motion_mode() == erhe::physics::Motion_mode::e_dynamic);
}

}

void find_terrain_content_moves(
    const Terrain&                      terrain,
    const erhe::terrain::Stroke_record& record,
    std::vector<Terrain_content_move>&  out_moves,
    std::vector<erhe::Hierarchy*>&      stack,
    Terrain_content_walk&               out_walk
)
{
    out_moves.clear();
    stack.clear();
    out_walk = Terrain_content_walk{};
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(terrain.get_item_host());
    if ((scene_root == nullptr) || record.is_empty()) {
        return;
    }
    const erhe::terrain::Terrain_data&     data    = terrain.get_data();
    const float                            spacing = data.get_sample_spacing();
    const erhe::terrain::Sample_rectangle  bounds  = record.get_bounds();
    // A quad touching a held tile: its origin corner is at most one sample before the bounds.
    const glm::vec2 local_min{static_cast<float>(bounds.min.x - 1) * spacing, static_cast<float>(bounds.min.y - 1) * spacing};
    const glm::vec2 local_max{static_cast<float>(bounds.max.x) * spacing, static_cast<float>(bounds.max.y) * spacing};

    const std::shared_ptr<erhe::scene::Node> root = scene_root->get_scene().get_root_node();
    for (const std::shared_ptr<erhe::Hierarchy>& child : root->get_children()) {
        stack.push_back(child.get());
    }
    while (!stack.empty()) {
        erhe::Hierarchy* const hierarchy = stack.back();
        stack.pop_back();
        ++out_walk.visited;
        erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(hierarchy);
        if ((node != nullptr) && is_closed_subtree(*node)) {
            continue;
        }
        bool follows = false;
        erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(hierarchy);
        const uint64_t flags = hierarchy->get_flag_bits();
        // F1 b: content meshes; F8 a: the Y translation lock keeps one where it is.
        if (
            (mesh != nullptr) &&
            erhe::utility::test_bit_set(flags, erhe::Item_flags::content) &&
            !erhe::utility::test_bit_set(flags, erhe::Item_flags::lock_translation_y)
        ) {
            const glm::vec3 origin = glm::vec3{mesh->position_in_world()};
            const glm::vec2 local  = terrain.get_local_position(origin);
            const bool over_record =
                (local.x >= local_min.x) && (local.x <= local_max.x) &&
                (local.y >= local_min.y) && (local.y <= local_max.y);
            if (over_record) {
                ++out_walk.candidates;
                const std::optional<float> before = erhe::terrain::get_before_height(record, data, local);
                const std::optional<float> after  = data.get_height(local);
                const erhe::math::Aabb     box    = mesh->get_aabb_world();
                if (before.has_value() && after.has_value() && (before.value() != after.value()) && box.is_valid_3d()) {
                    const glm::vec3 before_world = terrain.transform_point_from_local_to_world(glm::vec3{local.x, before.value(), local.y});
                    const glm::vec3 after_world  = terrain.transform_point_from_local_to_world(glm::vec3{local.x, after.value(), local.y});
                    follows = (before_world.y >= (box.min.y - standing_margin)) && (before_world.y <= (box.max.y + standing_margin));
                    if (follows) {
                        // F4 a: the rise along the terrain's up axis; rotation, scale and skew kept.
                        const glm::vec3 rise_in_parent = glm::vec3{mesh->parent_from_world() * glm::vec4{after_world - before_world, 0.0f}};
                        const erhe::scene::Trs_transform& before_transform = mesh->parent_from_node_transform();
                        erhe::scene::Trs_transform after_transform = before_transform;
                        after_transform.set_translation(before_transform.get_translation() + rise_in_parent);
                        out_moves.push_back(
                            Terrain_content_move{
                                .node                    = std::static_pointer_cast<erhe::scene::Node>(mesh->shared_from_this()),
                                .parent_from_node_before = before_transform,
                                .parent_from_node_after  = after_transform,
                                .xform_op_stack_before   = mesh->copy_xform_op_stack()
                            }
                        );
                    }
                }
            }
        }
        // A node that follows carries its subtree along the scene graph.
        if (!follows) {
            for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
                stack.push_back(child.get());
            }
        }
    }
}

auto make_terrain_content_operation(App_context& context, const std::span<const Terrain_content_move> moves) -> std::shared_ptr<Operation>
{
    if (moves.empty()) {
        return {};
    }
    Compound_operation::Parameters compound{};
    std::vector<std::shared_ptr<erhe::scene::Node>> moved_nodes;
    moved_nodes.reserve(moves.size());
    for (const Terrain_content_move& move : moves) {
        compound.operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = move.node,
                    .parent_from_node_before = move.parent_from_node_before,
                    .parent_from_node_after  = move.parent_from_node_after,
                    .xform_op_stack_before   = move.xform_op_stack_before,
                    .time_duration           = 0.0f
                }
            )
        );
        moved_nodes.push_back(move.node);
    }
    // F9 a: the pieces joined to a moved piece join again, as after every node move.
    if (context.level_kits != nullptr) {
        context.level_kits->append_attachment_follow_ups(moved_nodes, compound.operations);
    }
    return std::make_shared<Compound_operation>(std::move(compound));
}

} // namespace editor
