#include "terrain/terrain_content_follow.hpp"
#include "terrain/terrain.hpp"

#include "app_context.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "prefabs/instance_structure.hpp"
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

#include <algorithm>
#include <functional>
#include <string>
#include <unordered_map>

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
    // A surface attached piece rides its support.
    if (is_surface_attached_to_parent(node)) {
        return true;
    }
    // A dynamic body follows by the lift rule (doc/editor/terrain.md "Collision") and the simulation alone.
    const erhe::physics::IRigid_body* const rigid_body = get_node_rigid_body(node);
    return (rigid_body != nullptr) && (rigid_body->get_motion_mode() == erhe::physics::Motion_mode::e_dynamic);
}

// F8 a: the Y translation lock and the edit lock keep the node itself where it is.
[[nodiscard]] auto is_locked(const erhe::scene::Node& node) -> bool
{
    const uint64_t flags = node.get_flag_bits();
    return erhe::utility::test_bit_set(flags, erhe::Item_flags::lock_translation_y) || erhe::utility::test_bit_set(flags, erhe::Item_flags::lock_edit);
}

[[nodiscard]] auto is_content(const erhe::scene::Node& node) -> bool
{
    return erhe::utility::test_bit_set(node.get_flag_bits(), erhe::Item_flags::content);
}

// The world bounds of every mesh at or below the hierarchy.
void include_subtree_bounds(erhe::Hierarchy& hierarchy, erhe::math::Aabb& bounds)
{
    const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(&hierarchy);
    if (mesh != nullptr) {
        const erhe::math::Aabb box = mesh->get_aabb_world();
        if (box.is_valid_3d()) {
            bounds.include(box);
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy.get_children()) {
        include_subtree_bounds(*child, bounds);
    }
}

// Below a node the walk does not enter (a kit layout node, a terrain).
[[nodiscard]] auto has_closed_ancestor(const erhe::scene::Node& node) -> bool
{
    for (std::shared_ptr<erhe::scene::Node> parent = node.get_parent_node(); parent; parent = parent->get_parent_node()) {
        if (is_closed_subtree(*parent)) {
            return true;
        }
    }
    return false;
}

// The pieces joined by connector records into one group, and the piece that moves it (F9 a).
class Connection_group
{
public:
    std::vector<erhe::scene::Node*> members;
    erhe::scene::Node*              root  {nullptr};
    bool                            pinned{false}; // a record that does not resolve, a sealed or locked member: it stays
};

class Connection_groups
{
public:
    std::vector<Connection_group>                                      groups;
    std::unordered_map<const erhe::scene::Node*, std::size_t>         group_of;
};

void find_connection_groups(Scene_root& scene_root, Connection_groups& out)
{
    std::vector<erhe::scene::Node*>                             recorded;
    std::unordered_map<std::string, erhe::scene::Node*>          uid_nodes;
    std::unordered_map<std::string, std::size_t>                uid_counts;
    scene_root.get_scene().for_each_node(
        [&recorded](const std::shared_ptr<erhe::scene::Node>& node) -> bool {
            if (node->has_local_value(Kit_piece::attachment_property.get())) {
                recorded.push_back(node.get());
            }
            return true;
        }
    );
    // Most scenes hold no connection: the uids are read only for one that does.
    if (recorded.empty()) {
        return;
    }
    scene_root.get_scene().for_each_node(
        [&uid_nodes, &uid_counts](const std::shared_ptr<erhe::scene::Node>& node) -> bool {
            const std::string& uid = node->get_gltf_uid();
            if (!uid.empty()) {
                uid_nodes[uid] = node.get();
                ++uid_counts[uid];
            }
            return true;
        }
    );
    // Union-find over the pieces the records name.
    std::unordered_map<const erhe::scene::Node*, erhe::scene::Node*> parent_of;
    const std::function<erhe::scene::Node*(erhe::scene::Node*)> find = [&](erhe::scene::Node* node) -> erhe::scene::Node* {
        std::unordered_map<const erhe::scene::Node*, erhe::scene::Node*>::iterator i = parent_of.find(node);
        if (i == parent_of.end()) {
            parent_of.emplace(node, node);
            return node;
        }
        if (i->second == node) {
            return node;
        }
        erhe::scene::Node* const top = find(i->second);
        parent_of[node] = top;
        return top;
    };
    std::vector<erhe::scene::Node*> unresolved;
    for (erhe::scene::Node* const node : recorded) {
        erhe::scene::Node* const own = find(node);
        const std::vector<Kit_attachment> attachments = read_kit_attachments(*node);
        if (attachments.empty()) {
            unresolved.push_back(node);
        }
        for (const Kit_attachment& attachment : attachments) {
            const std::unordered_map<std::string, std::size_t>::const_iterator count = uid_counts.find(attachment.target);
            if ((count == uid_counts.end()) || (count->second != 1)) {
                unresolved.push_back(node);
                continue;
            }
            erhe::scene::Node* const target = find(uid_nodes.at(attachment.target));
            if (target != own) {
                parent_of[target] = find(node);
            }
        }
    }
    std::unordered_map<const erhe::scene::Node*, std::size_t> group_of_top;
    std::vector<erhe::scene::Node*> nodes;
    for (const std::pair<const erhe::scene::Node* const, erhe::scene::Node*>& entry : parent_of) {
        nodes.push_back(const_cast<erhe::scene::Node*>(entry.first));
    }
    for (erhe::scene::Node* const node : nodes) {
        erhe::scene::Node* const top = find(node);
        std::unordered_map<const erhe::scene::Node*, std::size_t>::iterator found = group_of_top.find(top);
        if (found == group_of_top.end()) {
            found = group_of_top.emplace(top, out.groups.size()).first;
            out.groups.emplace_back();
        }
        out.groups[found->second].members.push_back(node);
        out.group_of[node] = found->second;
    }
    for (erhe::scene::Node* const node : unresolved) {
        out.groups[out.group_of.at(node)].pinned = true;
    }
    for (Connection_group& group : out.groups) {
        // The root: the piece no join places; of several, or in a closed cycle, the first made (the lowest id).
        erhe::scene::Node* free_root = nullptr;
        erhe::scene::Node* any_root  = nullptr;
        for (erhe::scene::Node* const member : group.members) {
            if ((any_root == nullptr) || (member->get_id() < any_root->get_id())) {
                any_root = member;
            }
            const bool placed_by_join = member->has_local_value(Kit_piece::attachment_property.get());
            if (!placed_by_join && ((free_root == nullptr) || (member->get_id() < free_root->get_id()))) {
                free_root = member;
            }
            if (is_instance_structure_protected(*member) || is_locked(*member) || is_closed_subtree(*member) || has_closed_ancestor(*member)) {
                group.pinned = true;
            }
        }
        group.root = (free_root != nullptr) ? free_root : any_root;
    }
}

[[nodiscard]] auto has_ancestor_in(const erhe::scene::Node& node, const Connection_group& group) -> bool
{
    for (std::shared_ptr<erhe::scene::Node> parent = node.get_parent_node(); parent; parent = parent->get_parent_node()) {
        if (std::find(group.members.begin(), group.members.end(), parent.get()) != group.members.end()) {
            return true;
        }
    }
    return false;
}

class Follow_reader
{
public:
    const Terrain&                      terrain;
    const erhe::terrain::Stroke_record& record;
    glm::vec2                           local_min;
    glm::vec2                           local_max;

    // The world rise under the origin when the surface there before the stroke lies within the bounds; none otherwise.
    [[nodiscard]] auto get_standing_rise(const glm::vec3 origin, const erhe::math::Aabb& box, Terrain_content_walk& walk) const -> std::optional<glm::vec3>
    {
        const glm::vec2 local = terrain.get_local_position(origin);
        const bool over_record =
            (local.x >= local_min.x) && (local.x <= local_max.x) &&
            (local.y >= local_min.y) && (local.y <= local_max.y);
        if (!over_record) {
            return {};
        }
        ++walk.candidates;
        const erhe::terrain::Terrain_data& data   = terrain.get_data();
        const std::optional<float>         before = erhe::terrain::get_before_height(record, data, local);
        const std::optional<float>         after  = data.get_height(local);
        if (!before.has_value() || !after.has_value() || (before.value() == after.value()) || !box.is_valid_3d()) {
            return {};
        }
        const glm::vec3 before_world = terrain.transform_point_from_local_to_world(glm::vec3{local.x, before.value(), local.y});
        const glm::vec3 after_world  = terrain.transform_point_from_local_to_world(glm::vec3{local.x, after.value(), local.y});
        if ((before_world.y < (box.min.y - standing_margin)) || (before_world.y > (box.max.y + standing_margin))) {
            return {};
        }
        return after_world - before_world;
    }
};

// F4 a: the rise along the terrain's up axis; rotation, scale and skew kept.
void add_move(erhe::scene::Node& node, const glm::vec3 rise_world, std::vector<Terrain_content_move>& out_moves)
{
    const glm::vec3 rise_in_parent = glm::vec3{node.parent_from_world() * glm::vec4{rise_world, 0.0f}};
    const erhe::scene::Trs_transform& before_transform = node.parent_from_node_transform();
    erhe::scene::Trs_transform after_transform = before_transform;
    after_transform.set_translation(before_transform.get_translation() + rise_in_parent);
    out_moves.push_back(
        Terrain_content_move{
            .node                    = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()),
            .parent_from_node_before = before_transform,
            .parent_from_node_after  = after_transform,
            .xform_op_stack_before   = node.copy_xform_op_stack()
        }
    );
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
    const float                           spacing = terrain.get_data().get_sample_spacing();
    const erhe::terrain::Sample_rectangle bounds  = record.get_bounds();
    // A quad touching a held tile: its origin corner is at most one sample before the bounds.
    const Follow_reader reader{
        .terrain   = terrain,
        .record    = record,
        .local_min = glm::vec2{static_cast<float>(bounds.min.x - 1) * spacing, static_cast<float>(bounds.min.y - 1) * spacing},
        .local_max = glm::vec2{static_cast<float>(bounds.max.x) * spacing, static_cast<float>(bounds.max.y) * spacing}
    };
    Connection_groups connection_groups;
    find_connection_groups(*scene_root, connection_groups);

    const std::shared_ptr<erhe::scene::Node> root = scene_root->get_scene().get_root_node();
    for (const std::shared_ptr<erhe::Hierarchy>& child : root->get_children()) {
        stack.push_back(child.get());
    }
    while (!stack.empty()) {
        erhe::Hierarchy* const hierarchy = stack.back();
        stack.pop_back();
        ++out_walk.visited;
        erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(hierarchy);
        if (node == nullptr) {
            for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
                stack.push_back(child.get());
            }
            continue;
        }
        if (is_closed_subtree(*node)) {
            continue;
        }
        // A prefab instance is one unit: its root moves by the rise under its origin, its sealed parts ride it.
        if (is_instance_carrier(*node)) {
            if (!is_locked(*node) && is_content(*node)) {
                erhe::math::Aabb box{};
                include_subtree_bounds(*node, box);
                const std::optional<glm::vec3> rise = reader.get_standing_rise(glm::vec3{node->position_in_world()}, box, out_walk);
                if (rise.has_value()) {
                    add_move(*node, rise.value(), out_moves);
                }
            }
            continue;
        }
        bool follows = false;
        const std::unordered_map<const erhe::scene::Node*, std::size_t>::const_iterator group_entry = connection_groups.group_of.find(node);
        if (group_entry != connection_groups.group_of.end()) {
            // F9 a: a connector-joined group is one unit, moved rigidly by the rise under its root piece.
            const Connection_group& group = connection_groups.groups[group_entry->second];
            if (node != group.root) {
                continue;
            }
            const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(node);
            if (!group.pinned && (mesh != nullptr) && is_content(*node)) {
                const std::optional<glm::vec3> rise = reader.get_standing_rise(glm::vec3{node->position_in_world()}, mesh->get_aabb_world(), out_walk);
                if (rise.has_value()) {
                    follows = true;
                    for (erhe::scene::Node* const member : group.members) {
                        if (!has_ancestor_in(*member, group)) {
                            add_move(*member, rise.value(), out_moves);
                        }
                    }
                }
            }
        } else {
            const erhe::scene::Mesh* const mesh = dynamic_cast<const erhe::scene::Mesh*>(node);
            // F1 b: content meshes.
            if ((mesh != nullptr) && is_content(*node) && !is_locked(*node)) {
                const std::optional<glm::vec3> rise = reader.get_standing_rise(glm::vec3{mesh->position_in_world()}, mesh->get_aabb_world(), out_walk);
                if (rise.has_value()) {
                    follows = true;
                    add_move(*node, rise.value(), out_moves);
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
