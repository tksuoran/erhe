#pragma once

#include "erhe_scene/node.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <span>
#include <vector>

namespace erhe::scene { class Mesh; }

namespace editor {

// "Center Transform": the origin of each node goes to the center of its mesh, and everything stays where it is in the world.
class Center_transform_edits
{
public:
    class Mesh_edit
    {
    public:
        std::shared_ptr<erhe::scene::Mesh> mesh;
        glm::vec3                          center{0.0f}; // in the space of the mesh: its vertices move by -center
    };
    class Node_edit
    {
    public:
        std::shared_ptr<erhe::scene::Node> node;
        erhe::scene::Trs_transform         parent_from_node_after;
    };
    std::vector<Mesh_edit> meshes;
    std::vector<Node_edit> nodes; // the nodes, their meshes, and their children, which keep their place
};

// Skips a node without a mesh, and one whose mesh is empty or skinned (the joints place a skinned mesh).
[[nodiscard]] auto make_center_transform_edits(std::span<const std::shared_ptr<erhe::scene::Node>> nodes) -> Center_transform_edits;

} // namespace editor
