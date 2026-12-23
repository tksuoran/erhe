#include "schematic/schematic_driver.hpp"
#include "schematic/scene_schematic.hpp"

#include <utility>

namespace editor {

Schematic_driver::Schematic_driver(Scene_schematic& schematic)
    : m_schematic{schematic}
{
}

void Schematic_driver::begin()
{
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

void Schematic_driver::accept_linked_values(Schematic_accepted_values& out_accepted)
{
    // A piece the last step changed is evaluated in this one: the step began with the state before the drag.
    out_accepted.hold(std::dynamic_pointer_cast<Scene_schematic>(m_schematic.shared_from_this()));
    for (const std::shared_ptr<Schematic_piece_node>& piece : m_evaluated) {
        piece->accept_linked_values();
        m_schematic.get_drive_state().accepted.insert(piece);
    }
}

Schematic_accepted_values::Schematic_accepted_values(Schematic_accepted_values&& other) noexcept
    : m_schematic{std::exchange(other.m_schematic, {})}
{
}

Schematic_accepted_values::~Schematic_accepted_values() noexcept
{
    forget();
}

auto Schematic_accepted_values::operator=(Schematic_accepted_values&& other) noexcept -> Schematic_accepted_values&
{
    if (this != &other) {
        forget();
        m_schematic = std::exchange(other.m_schematic, {});
    }
    return *this;
}

void Schematic_accepted_values::hold(const std::shared_ptr<Scene_schematic>& schematic)
{
    if (schematic != m_schematic.lock()) {
        forget();
        m_schematic = schematic;
    }
}

void Schematic_accepted_values::forget()
{
    if (const std::shared_ptr<Scene_schematic> schematic = std::exchange(m_schematic, {}).lock(); schematic) {
        for (const std::shared_ptr<Schematic_piece_node>& piece : std::exchange(schematic->get_drive_state().accepted, {})) {
            piece->forget_accepted_values();
        }
    }
}

} // namespace editor
