#include "operations/create_physics_body_operation.hpp"

#include "editor_log.hpp"
#include "operations/compound_operation.hpp"
#include "operations/property_set_operation.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"

#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <utility>

namespace editor {

Collision_shape_operation::Collision_shape_operation(
    std::shared_ptr<erhe::scene::Node>               node,
    std::shared_ptr<erhe::physics::ICollision_shape> source_shape
)
    : m_node        {std::move(node)}
    , m_scale_before{1.0f}
    , m_shape_after {std::move(source_shape)}
{
    const Node_physics_system* const system = find_node_physics_system(*m_node);
    if (system != nullptr) {
        m_shape_before = system->get_source_collision_shape(*m_node);
        m_scale_before = system->get_source_scale(*m_node);
    }
    set_description(fmt::format("[{}] Collision shape of '{}'", get_serial(), m_node->get_name()));
}

Collision_shape_operation::~Collision_shape_operation() noexcept = default;

void Collision_shape_operation::execute(App_context&)
{
    log_operations->trace("Op Execute {}", describe());
    if (Node_physics_system* const system = find_node_physics_system(*m_node); system != nullptr) {
        system->set_collision_shape(*m_node, m_shape_after);
    }
}

void Collision_shape_operation::undo(App_context&)
{
    log_operations->trace("Op Undo {}", describe());
    if (Node_physics_system* const system = find_node_physics_system(*m_node); system != nullptr) {
        system->set_collision_shape(*m_node, m_shape_before, m_scale_before);
    }
}

void Collision_shape_operation::collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const
{
    out_items.insert(m_node.get());
}

auto make_create_physics_body_operation(
    const std::shared_ptr<erhe::scene::Node>&     node,
    const erhe::physics::IRigid_body_create_info& create_info
) -> std::shared_ptr<Operation>
{
    // The key property comes last: the body is made once, from the shape and every value.
    Compound_operation::Parameters parameters;
    parameters.operations.push_back(std::make_shared<Collision_shape_operation>(node, create_info.collision_shape));
    for (Node_physics_value& entry : get_node_physics_values(create_info)) {
        parameters.operations.push_back(
            std::make_shared<Property_set_operation>(
                node, *entry.property, node->read_local_state(*entry.property), erhe::property::Local_state{std::move(entry.value)}
            )
        );
    }
    const std::shared_ptr<Compound_operation> operation = std::make_shared<Compound_operation>(std::move(parameters));
    operation->set_description(fmt::format("[{}] Create physics body of '{}'", operation->get_serial(), node->get_name()));
    return operation;
}

} // namespace editor
