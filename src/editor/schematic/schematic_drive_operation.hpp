#pragma once

#include "operations/operation.hpp"

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class Scene_root;
class Scene_schematic;
class Schematic_accepted_values;
class Schematic_driver;
class Schematic_piece_values;

// The last part of an undo entry or of a drag step: the pieces of a scene take the values their links have after the entry's change, and the
// connections of these pieces follow. The first execute finds out what changes; undo and redo repeat it.
class Schematic_drive_operation : public Operation
{
public:
    // accepted: of the parameter drag whose step this is; null for an undo entry and for a step of a transform or layout
    // drag, where a refused value leaves the one before the drag, as in the entry. Used by the first execute alone.
    Schematic_drive_operation(const std::shared_ptr<Scene_schematic>& schematic, Schematic_accepted_values* accepted);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void clear_refusal() override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

    [[nodiscard]] auto is_empty() const -> bool; // after the first execute: nothing changed

private:
    void record(App_context& context, Scene_root& scene_root);
    // Runs the changes of the pieces and what follows from them, all or none; returns the refusal. out_changed gets the
    // pieces that have other values now, those of the connection flow included.
    [[nodiscard]] auto take(
        App_context&                                     context,
        Scene_root&                                      scene_root,
        std::span<const Schematic_piece_values>          driven,
        std::vector<std::shared_ptr<erhe::scene::Node>>& out_changed
    ) -> std::string;

    std::shared_ptr<Scene_schematic>        m_schematic;
    Schematic_accepted_values*              m_accepted;
    std::vector<std::shared_ptr<Operation>> m_operations;
    bool                                    m_recorded{false};
    double                                  m_evaluate_ms{0.0};
    double                                  m_meshes_ms  {0.0};
    double                                  m_follow_ms  {0.0};
};

// The operation for the scene, executed: null when its links change no piece.
[[nodiscard]] auto drive_schematic(App_context& context, Scene_root& scene_root, Schematic_accepted_values* accepted) -> std::shared_ptr<Operation>;

// The schematics with links follow their scenes, so that find_driver() is right between entries: for a finished load, and by
// Operation_stack before each entry and after each undo and redo. Nothing for a scene without links.
void settle_schematic (Scene_root& scene_root);
void settle_schematics(App_context& context);

// Operation_stack's follow-up of an entry, executed: null when no link of any scene changes a piece.
[[nodiscard]] auto drive_schematics(App_context& context) -> std::shared_ptr<Operation>;

} // namespace editor
