#pragma once

#include "scene/animation_physics_exclusivity.hpp"

#include <memory>
#include <string>

namespace editor {

class Operation;

// The two ways out of a conflict (doc/editor/physics.md "Conflicts in loaded data").
enum class Conflict_resolution : unsigned int {
    remove_physics = 0, // what binds the node: its body, its character kind, its pickup
    remove_channels     // every channel on the node and the transform channels of the nodes above it
};

// Why the resolution cannot be applied; empty when it can.
[[nodiscard]] auto get_resolution_refusal(const Node_conflict& conflict, Conflict_resolution resolution) -> std::string;

// One undo entry from the present state; null when the resolution is refused or finds nothing to remove.
[[nodiscard]] auto make_resolution_operation(const Node_conflict& conflict, Conflict_resolution resolution) -> std::shared_ptr<Operation>;

// Why the node's binding cannot be edited; empty when it can.
[[nodiscard]] auto get_binding_edit_refusal(const erhe::scene::Node& node) -> std::string;

// Takes one binding off the node; the binding's other values stay.
[[nodiscard]] auto make_unbinding_operation(const std::shared_ptr<erhe::scene::Node>& node, Physics_binding binding) -> std::shared_ptr<Operation>;

} // namespace editor
