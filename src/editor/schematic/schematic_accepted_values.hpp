#pragma once

#include <memory>

namespace editor {

class Scene_schematic;

// The values the links of a schematic asked for at the steps of one parameter drag and the pieces took: a value refused at
// a later step leaves these (Schematic_piece_node::accept_linked_values()). The preview of the drag owns them, and the
// entry its release records still reads them; the pieces forget them when it goes.
class Schematic_accepted_values
{
public:
    Schematic_accepted_values() = default;
    ~Schematic_accepted_values() noexcept;
    Schematic_accepted_values(const Schematic_accepted_values&) = delete;
    Schematic_accepted_values(Schematic_accepted_values&& other) noexcept;
    auto operator=(const Schematic_accepted_values&) -> Schematic_accepted_values& = delete;
    auto operator=(Schematic_accepted_values&& other) noexcept -> Schematic_accepted_values&;

    void hold(const std::shared_ptr<Scene_schematic>& schematic);

private:
    void forget();

    std::weak_ptr<Scene_schematic> m_schematic;
};

} // namespace editor
