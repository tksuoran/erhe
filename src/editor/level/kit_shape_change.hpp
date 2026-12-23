#pragma once

#include "operations/operation.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace editor {

class Embedded_group;
class Kit_shape_definition;
class Kit_shape_instances_holder;

// A graph shape as it is, or was, in use. Undo entries hold it: it has the graph and no payload of a node.
class Kit_shape_version
{
public:
    const Kit_shape_definition*                 definition{nullptr}; // the library keeps it
    std::shared_ptr<Kit_shape_instances_holder> instances;           // what its callbacks run on
    std::shared_ptr<const Embedded_group>       group;               // what those instances are made of
    std::vector<std::size_t>                    asset_node_indices;
    std::string                                 content_key;
    std::uint64_t                               mesh_revision{0};
};

// What is in use for the id of a kit shape file, and why the graph of now is not.
class Kit_shape_state
{
public:
    std::shared_ptr<const Kit_shape_version> version; // null: no shape has the id
    std::string                              problem; // empty: version is of the graph
    std::string                              problem_node_key; // Geometry_graph_node::get_content_key(); empty: of no node
};

// A change of the shape in use, the last part of the undo entry of the graph edit that made it. The placed pieces take
// their meshes from the refresh queue (Level_kits::update_scene_refreshes()).
class Kit_shape_change_operation : public Operation
{
public:
    Kit_shape_change_operation(const std::string& id, Kit_shape_state&& before, Kit_shape_state&& after);
    ~Kit_shape_change_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    std::string                             m_id;
    Kit_shape_state                         m_before;
    Kit_shape_state                         m_after;
    bool                                    m_recorded{false};
    std::vector<std::shared_ptr<Operation>> m_follow; // of the first execute: what is joined to the pieces and rests on them
};

} // namespace editor
