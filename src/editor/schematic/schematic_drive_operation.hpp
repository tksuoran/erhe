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
class Schematic_driver;
class Schematic_piece_values;

// What the operation ends.
enum class Schematic_drive_part : unsigned int
{
    entry = 0,  // an undo entry
    value_step, // a step of a value drag: a refused value leaves what the last step showed, which the entry then takes
    pose_step   // a step of a transform or layout drag: a refused value leaves the one before the drag, as in the entry
};

// The last part of an undo entry or of a drag step: the pieces of a scene take the values their links have after the entry's change, and the
// connections of these pieces follow. The first execute finds out what changes; undo and redo repeat it.
class Schematic_drive_operation : public Operation
{
public:
    Schematic_drive_operation(const std::shared_ptr<Scene_schematic>& schematic, Schematic_drive_part part);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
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
    Schematic_drive_part                    m_part;
    std::vector<std::shared_ptr<Operation>> m_operations;
    bool                                    m_recorded{false};
    double                                  m_evaluate_ms{0.0};
    double                                  m_meshes_ms  {0.0};
    double                                  m_follow_ms  {0.0};
};

// The part of the scene's links, executed: null when they change no piece.
[[nodiscard]] auto drive_schematic(App_context& context, Scene_root& scene_root, Schematic_drive_part part) -> std::shared_ptr<Operation>;

// Operation_stack's follow-up of an entry, executed: null when no link of any scene changes a piece.
[[nodiscard]] auto drive_schematics(App_context& context) -> std::shared_ptr<Operation>;

} // namespace editor
