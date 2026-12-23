#pragma once

#include "level/kit_shape.hpp"

#include <memory>
#include <span>
#include <vector>

namespace editor {

class Scene_schematic;
class Schematic_piece_node;

class Schematic_piece_values
{
public:
    std::shared_ptr<Schematic_piece_node> piece;
    Kit_parameter_values                  values;
};

// What the links of a schematic make of the pieces' parameters (doc/editor/schematic_view.md "Links drive parameters").
// It reads no scene and changes none; Schematic_drive_operation makes the pieces take the values.
class Schematic_driver
{
public:
    explicit Schematic_driver(Scene_schematic& schematic);

    // Follows the scene, and lets the pieces that could not take their values try again. Once per undo entry.
    void begin();

    // Gives the pieces the values they have now, evaluates what depends on them, and clears and fills out_driven with the
    // pieces whose links ask for other values than they have, each after those it depends on.
    void evaluate(std::span<const Schematic_piece_values> pieces, std::vector<Schematic_piece_values>& out_driven);

    // The pieces' part of a drag (Schematic_piece_node::accept_linked_values()).
    void accept_linked_values();
    void forget_accepted_values();

private:
    Scene_schematic& m_schematic;
};

} // namespace editor
