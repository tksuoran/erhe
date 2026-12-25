// "Center Transform" (operations/center_transform.hpp): the origin goes to the center of the mesh, the world stays as it is.

#include "operations/center_transform.hpp"

#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <vector>

namespace {

using editor::Center_transform_edits;
using editor::make_center_transform_edits;
using erhe::scene::Mesh;
using erhe::scene::Node;
using erhe::scene::Trs_transform;
using erhe::scene::Xform;

constexpr glm::vec3 c_min   {1.0f, 2.0f, 3.0f};
constexpr glm::vec3 c_max   {3.0f, 8.0f, 4.0f};
constexpr glm::vec3 c_center{2.0f, 5.0f, 3.5f};

[[nodiscard]] auto make_mesh(const Trs_transform& parent_from_node) -> std::shared_ptr<Mesh>
{
    erhe::primitive::Buffer_mesh buffer_mesh{};
    buffer_mesh.bounding_box.include(c_min);
    buffer_mesh.bounding_box.include(c_max);
    const std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>("mesh");
    mesh->add_primitive(std::make_shared<erhe::primitive::Primitive>(std::move(buffer_mesh)));
    mesh->set_parent_from_node(parent_from_node);
    return mesh;
}

[[nodiscard]] auto make_turned_transform() -> Trs_transform
{
    return Trs_transform{glm::vec3{5.0f, -1.0f, 2.0f}, glm::angleAxis(0.7f, glm::normalize(glm::vec3{1.0f, 2.0f, 0.5f})), glm::vec3{2.0f, 0.5f, 3.0f}};
}

void expect_near(const glm::vec3 a, const glm::vec3 b)
{
    EXPECT_NEAR(a.x, b.x, 1.0e-4f);
    EXPECT_NEAR(a.y, b.y, 1.0e-4f);
    EXPECT_NEAR(a.z, b.z, 1.0e-4f);
}

// From the local transforms: only a scene updates world_from_node().
[[nodiscard]] auto get_world_from_node(const Node& node) -> glm::mat4
{
    const std::shared_ptr<Node> parent = node.get_parent_node();
    return parent ? (get_world_from_node(*parent) * node.parent_from_node()) : node.parent_from_node();
}

// A corner of the mesh in the world, its vertices moved by -center.
[[nodiscard]] auto get_corner_in_world(const Mesh& mesh, const glm::vec3 center) -> glm::vec3
{
    return glm::vec3{get_world_from_node(mesh) * glm::vec4{c_min - center, 1.0f}};
}

void apply(const Center_transform_edits& edits)
{
    for (const Center_transform_edits::Node_edit& edit : edits.nodes) {
        edit.node->set_parent_from_node(edit.parent_from_node_after);
    }
}

TEST(Center_transform, a_turned_and_scaled_mesh_under_a_parent_stays_in_place)
{
    const std::shared_ptr<Xform> parent = std::make_shared<Xform>("parent");
    parent->set_parent_from_node(Trs_transform{glm::vec3{1.0f, 0.0f, -4.0f}, glm::angleAxis(1.1f, glm::vec3{0.0f, 1.0f, 0.0f}), glm::vec3{1.5f}});
    const std::shared_ptr<Mesh> mesh = make_mesh(Trs_transform{});
    mesh->set_parent(parent);
    mesh->set_parent_from_node(make_turned_transform()); // set_parent() changes it
    const glm::vec3 corner_before = get_corner_in_world(*mesh, glm::vec3{0.0f});
    const glm::vec3 center_before = glm::vec3{get_world_from_node(*mesh) * glm::vec4{c_center, 1.0f}};

    const std::vector<std::shared_ptr<Node>> nodes{mesh};
    const Center_transform_edits edits = make_center_transform_edits(nodes);
    ASSERT_EQ(edits.meshes.size(), 1u);
    EXPECT_EQ(edits.meshes[0].mesh, mesh);
    expect_near(edits.meshes[0].center, c_center);
    ASSERT_EQ(edits.nodes.size(), 1u);
    apply(edits);

    expect_near(get_corner_in_world(*mesh, c_center), corner_before);
    expect_near(glm::vec3{get_world_from_node(*mesh)[3]}, center_before);
    expect_near(mesh->parent_from_node_transform().get_scale(), glm::vec3{2.0f, 0.5f, 3.0f});
}

TEST(Center_transform, a_node_without_a_mesh_does_not_stop_the_others)
{
    const std::shared_ptr<Xform>             empty = std::make_shared<Xform>("empty");
    const std::shared_ptr<Mesh>              mesh  = make_mesh(Trs_transform{});
    const std::vector<std::shared_ptr<Node>> nodes{empty, mesh};
    const Center_transform_edits             edits = make_center_transform_edits(nodes);
    ASSERT_EQ(edits.meshes.size(), 1u);
    ASSERT_EQ(edits.nodes.size(), 1u);
    EXPECT_EQ(edits.nodes[0].node, mesh);
}

TEST(Center_transform, a_node_and_its_mesh_are_centered_and_the_other_children_keep_their_place)
{
    const std::shared_ptr<Xform> node    = std::make_shared<Xform>("node");
    const std::shared_ptr<Xform> sibling = std::make_shared<Xform>("sibling");
    const std::shared_ptr<Xform> below   = std::make_shared<Xform>("below the mesh");
    const std::shared_ptr<Mesh>  mesh    = make_mesh(Trs_transform{});
    mesh   ->set_parent(node);
    sibling->set_parent(node);
    below  ->set_parent(mesh);
    node   ->set_parent_from_node(Trs_transform{glm::vec3{1.0f, 2.0f, 3.0f}, glm::angleAxis(0.4f, glm::vec3{1.0f, 0.0f, 0.0f}), glm::vec3{2.0f}});
    sibling->set_parent_from_node(Trs_transform{glm::vec3{0.0f, 7.0f, 0.0f}});
    below  ->set_parent_from_node(Trs_transform{glm::vec3{0.0f, 0.0f, 9.0f}});
    mesh   ->set_parent_from_node(make_turned_transform());
    const glm::vec3 corner_before  = get_corner_in_world(*mesh, glm::vec3{0.0f});
    const glm::vec3 center_before  = glm::vec3{get_world_from_node(*mesh) * glm::vec4{c_center, 1.0f}};
    const glm::vec3 sibling_before = glm::vec3{get_world_from_node(*sibling)[3]};
    const glm::vec3 below_before   = glm::vec3{get_world_from_node(*below)[3]};

    for (const std::vector<std::shared_ptr<Node>>& nodes : std::vector<std::vector<std::shared_ptr<Node>>>{{node}, {mesh, node}, {node, mesh}}) {
        const Center_transform_edits edits = make_center_transform_edits(nodes);
        ASSERT_EQ(edits.meshes.size(), 1u);
        ASSERT_EQ(edits.nodes.size(), 4u);
        std::map<std::shared_ptr<Node>, Trs_transform> before;
        for (const Center_transform_edits::Node_edit& edit : edits.nodes) {
            before.emplace(edit.node, edit.node->parent_from_node_transform());
        }
        apply(edits);
        expect_near(get_corner_in_world(*mesh, c_center), corner_before);
        expect_near(glm::vec3{get_world_from_node(*mesh)[3]}, center_before);
        expect_near(glm::vec3{get_world_from_node(*node)[3]}, center_before);
        expect_near(glm::vec3{get_world_from_node(*sibling)[3]}, sibling_before);
        expect_near(glm::vec3{get_world_from_node(*below)[3]}, below_before);
        for (const auto& [edited_node, transform] : before) {
            edited_node->set_parent_from_node(transform);
        }
    }
}

TEST(Center_transform, an_empty_mesh_and_a_skinned_mesh_are_left_alone)
{
    const std::shared_ptr<Mesh> empty   = std::make_shared<Mesh>("empty");
    const std::shared_ptr<Mesh> skinned = make_mesh(Trs_transform{});
    skinned->skin = std::make_shared<erhe::scene::Skin>("skin");
    const std::vector<std::shared_ptr<Node>> nodes{empty, skinned};
    const Center_transform_edits             edits = make_center_transform_edits(nodes);
    EXPECT_TRUE(edits.meshes.empty());
    EXPECT_TRUE(edits.nodes.empty());
}

} // anonymous namespace
