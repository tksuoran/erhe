#pragma once

#include "level/kit_shape.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Kit shapes made of a geometry graph group (doc/plans/level_kit_graph_shapes.md).

namespace editor {

class App_context;
class Embedded_group;
class Geometry_group_pin;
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
// copied and moved. Returns the refusal, which leaves out_shape as it was, else empty; out_problem_node_index then has the
// node of the group it is of, when it is of one.
[[nodiscard]] auto make_kit_shape_definition(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& group,
    std::size_t                                  instance_count,
    Kit_graph_shape&                             out_shape,
    std::optional<std::size_t>*                  out_problem_node_index = nullptr
) -> std::string;

// The defaults a shape with these inputs has at the lengths (make_default_values()), by input name; those of inputs that make no
// parameter are not there.
[[nodiscard]] auto make_kit_shape_input_defaults(std::span<const Geometry_group_pin> inputs, const Kit_lengths& lengths) -> std::map<std::string, nlohmann::json>;

// The shape_output node of the group; none when it has none.
[[nodiscard]] auto find_kit_shape_output_node(const Embedded_group& group) -> std::optional<std::size_t>;

} // namespace editor
