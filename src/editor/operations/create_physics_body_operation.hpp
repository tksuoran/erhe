#pragma once

#include "operations/operation.hpp"

#include <glm/glm.hpp>

#include <memory>

namespace erhe::physics {
    class ICollision_shape;
    class IRigid_body_create_info;
}
namespace erhe::scene {
    class Xformable;
    using Node = Xformable;
}

namespace editor {

// The source shape a node's body is built from, which is no value of the node (Node_physics_system::set_collision_shape()).
class Collision_shape_operation : public Operation
{
public:
    Collision_shape_operation(std::shared_ptr<erhe::scene::Node> node, std::shared_ptr<erhe::physics::ICollision_shape> source_shape);
    ~Collision_shape_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    std::shared_ptr<erhe::scene::Node>               m_node;
    std::shared_ptr<erhe::physics::ICollision_shape> m_shape_before;
    glm::vec3                                        m_scale_before;
    std::shared_ptr<erhe::physics::ICollision_shape> m_shape_after;
};

// The body of the create info on a node that has none, as one undo entry.
[[nodiscard]] auto make_create_physics_body_operation(
    const std::shared_ptr<erhe::scene::Node>&     node,
    const erhe::physics::IRigid_body_create_info& create_info
) -> std::shared_ptr<Operation>;

} // namespace editor
