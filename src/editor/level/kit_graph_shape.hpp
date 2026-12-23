#pragma once

#include "level/kit_shape.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

// Kit shapes made of a geometry graph group (doc/plans/level_kit_graph_shapes.md).

namespace editor {

class App_context;
class Embedded_group;
class Kit_shape_instances_holder;

// Whether a kit shape may hold nodes of the type: two instances evaluate them at once with the same bits, without a scene.
[[nodiscard]] auto is_kit_shape_node_type(std::string_view type_name) -> bool;

class Kit_graph_shape
{
public:
    Kit_shape_definition                        definition;
    std::shared_ptr<Kit_shape_instances_holder> instances; // of its callbacks, for a live edit
};

// Main thread. The definition of the shape a group with a shape_output node describes, its generator and the callbacks
// of that node's inputs; they share a pool of instance_count instances (Kit_shape_instances) and the definition may be
// copied and moved. Returns the refusal, which leaves out_shape as it was, else empty.
[[nodiscard]] auto make_kit_shape_definition(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& group,
    std::size_t                                  instance_count,
    Kit_graph_shape&                             out_shape
) -> std::string;

} // namespace editor
