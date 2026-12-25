#pragma once

#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation.hpp"

#include <memory>
#include <unordered_set>

namespace erhe { class Hierarchy; }

namespace editor {

class App_context;
class Terrain;

// Inserts a terrain item and removes it on undo (doc/plans/terrain_design.md D8); the first execute builds its chunks.
class Terrain_create_operation : public Operation
{
public:
    Terrain_create_operation(App_context& context, const std::shared_ptr<Terrain>& terrain, const std::shared_ptr<erhe::Hierarchy>& parent);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void clear_refusal() override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    std::shared_ptr<Terrain>     m_terrain;
    Item_insert_remove_operation m_insert;
};

} // namespace editor
