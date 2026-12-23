#pragma once

#include "level/kit_shape.hpp"
#include "schematic/schematic_accepted_values.hpp"

#include <memory>
#include <span>
#include <unordered_set>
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

    // Follows the scene. Once per undo entry or drag step.
    void begin();

    // Gives the pieces the values they have now, evaluates what depends on them, and clears and fills out_driven with the
    // pieces whose links ask for other values than they have, each after those it depends on.
    void evaluate(std::span<const Schematic_piece_values> pieces, std::vector<Schematic_piece_values>& out_driven);

    // The pieces of this step accept their linked values, which out_accepted holds from now on.
    void accept_linked_values(Schematic_accepted_values& out_accepted);

private:
    Scene_schematic&                                          m_schematic;
    std::unordered_set<std::shared_ptr<Schematic_piece_node>> m_evaluated; // since begin()
};

} // namespace editor
