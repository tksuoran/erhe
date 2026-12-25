#include "operations/center_transform.hpp"

#include "erhe_math/aabb.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"

#include <algorithm>
#include <unordered_map>

namespace editor {

namespace {

[[nodiscard]] auto get_mesh_bounds(const erhe::scene::Mesh& mesh) -> erhe::math::Aabb
{
    erhe::math::Aabb bounds;
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        const erhe::math::Aabb primitive_bounds = mesh_primitive.primitive->get_bounding_box();
        if (primitive_bounds.is_valid_3d()) {
            bounds.include(primitive_bounds);
        }
    }
    return bounds;
}

// The nodes whose parent node is the prim, also those below its transformless prims (a Scope)
void add_child_nodes(const erhe::Hierarchy& prim, std::vector<std::shared_ptr<erhe::scene::Node>>& out_nodes)
{
    for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
        std::shared_ptr<erhe::scene::Node> child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
        if (child_node) {
            out_nodes.push_back(std::move(child_node));
        } else {
            add_child_nodes(*child, out_nodes);
        }
    }
}

} // anonymous namespace

auto make_center_transform_edits(const std::span<const std::shared_ptr<erhe::scene::Node>> nodes) -> Center_transform_edits
{
    Center_transform_edits edits;

    // Where the origin of each centered node goes, in its own space
    std::unordered_map<const erhe::Hierarchy*, glm::vec3> origins;
    std::vector<std::shared_ptr<erhe::scene::Node>>       centered_nodes;
    const auto add_origin = [&origins, &centered_nodes](const std::shared_ptr<erhe::scene::Node>& node, const glm::vec3 origin) {
        if (origins.emplace(node.get(), origin).second) {
            centered_nodes.push_back(node);
        }
    };
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh || mesh->skin) {
            continue;
        }
        const erhe::math::Aabb bounds = get_mesh_bounds(*mesh);
        if (!bounds.is_valid_3d()) {
            continue;
        }
        const glm::vec3 center = bounds.center();
        if (!origins.contains(mesh.get())) {
            edits.meshes.push_back(Center_transform_edits::Mesh_edit{.mesh = mesh, .center = center});
        }
        add_origin(mesh, center);
        if (mesh != node) {
            add_origin(node, glm::vec3{mesh->parent_from_node() * glm::vec4{center, 1.0f}});
        }
    }

    // Only translations change: node_after = translate(-origin of the parent) * node_before * translate(origin)
    const auto add_node_edit = [&edits, &origins](const std::shared_ptr<erhe::scene::Node>& node) {
        const auto                       origin        = origins.find(node.get());
        const auto                       parent_origin = origins.find(node->get_parent_node().get());
        const erhe::scene::Trs_transform before        = node->parent_from_node_transform();
        glm::vec3                        translation   = before.get_translation();
        if (origin != origins.end()) {
            translation = glm::vec3{before.get_matrix() * glm::vec4{origin->second, 1.0f}};
        }
        if (parent_origin != origins.end()) {
            translation -= parent_origin->second;
        }
        erhe::scene::Trs_transform after = before;
        after.set_translation(translation);
        edits.nodes.push_back(Center_transform_edits::Node_edit{.node = node, .parent_from_node_after = after});
    };
    std::vector<std::shared_ptr<erhe::scene::Node>> child_nodes;
    for (const std::shared_ptr<erhe::scene::Node>& node : centered_nodes) {
        add_node_edit(node);
        child_nodes.clear();
        add_child_nodes(*node, child_nodes);
        for (const std::shared_ptr<erhe::scene::Node>& child_node : child_nodes) {
            if (!origins.contains(child_node.get())) {
                add_node_edit(child_node);
            }
        }
    }
    return edits;
}

} // namespace editor
