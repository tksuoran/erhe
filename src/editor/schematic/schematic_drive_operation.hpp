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

// The last part of an undo entry: the pieces of a scene take the values their links have after the entry's change, and the
// connections of these pieces follow. The first execute finds out what changes; undo and redo repeat it.
class Schematic_drive_operation : public Operation
{
public:
    explicit Schematic_drive_operation(const std::shared_ptr<Scene_schematic>& schematic);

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
    std::vector<std::shared_ptr<Operation>> m_operations;
    bool                                    m_recorded{false};
    double                                  m_evaluate_ms{0.0};
    double                                  m_meshes_ms  {0.0};
    double                                  m_follow_ms  {0.0};
};

// Operation_stack's follow-up of an entry, executed: null when no link of any scene changes a piece.
[[nodiscard]] auto drive_schematics(App_context& context) -> std::shared_ptr<Operation>;

} // namespace editor
