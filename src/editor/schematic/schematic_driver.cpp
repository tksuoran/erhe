#include "schematic/schematic_driver.hpp"
#include "schematic/scene_schematic.hpp"

namespace editor {

Schematic_driver::Schematic_driver(Scene_schematic& schematic)
    : m_schematic{schematic}
{
}

void Schematic_driver::begin()
{
    for (const std::shared_ptr<Schematic_piece_node>& piece : m_schematic.get_drive_state().held) {
        piece->release_values();
    }
    m_schematic.get_drive_state().held.clear();
    m_schematic.update();
}

void Schematic_driver::evaluate(const std::span<const Schematic_piece_values> pieces, std::vector<Schematic_piece_values>& out_driven)
{
    for (const Schematic_piece_values& entry : pieces) {
        entry.piece->set_values(entry.values);
    }
    m_schematic.evaluate();
    out_driven.clear();
    std::vector<std::shared_ptr<Schematic_piece_node>>& evaluated = m_schematic.get_drive_state().evaluated;
    std::unordered_set<std::shared_ptr<Schematic_piece_node>> seen;
    for (const std::shared_ptr<Schematic_piece_node>& piece : evaluated) {
        if (seen.insert(piece).second && piece->is_asked_for_other_values()) {
            out_driven.push_back(Schematic_piece_values{.piece = piece, .values = piece->get_linked_values()});
        }
    }
    evaluated.clear();
    m_evaluated.merge(seen);
}

void Schematic_driver::keep_values(const std::shared_ptr<Schematic_piece_node>& piece, const std::string_view refusal)
{
    piece->keep_values(refusal);
    m_schematic.get_drive_state().held.insert(piece);
}

void Schematic_driver::accept_linked_values()
{
    // A piece the last step changed is evaluated in this one: the step began with the state before the drag.
    for (const std::shared_ptr<Schematic_piece_node>& piece : m_evaluated) {
        piece->accept_linked_values();
        m_schematic.get_drive_state().accepted.insert(piece);
    }
}

void Schematic_driver::forget_accepted_values()
{
    for (const std::shared_ptr<Schematic_piece_node>& piece : m_schematic.get_drive_state().accepted) {
        piece->forget_accepted_values();
    }
    m_schematic.get_drive_state().accepted.clear();
}

} // namespace editor
