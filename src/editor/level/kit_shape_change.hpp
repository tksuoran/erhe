#pragma once

#include "level/kit_replace.hpp"
#include "operations/operation.hpp"

#include "erhe_property/dependency_property.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class Embedded_group;
class Kit_shape_definition;
class Kit_shape_instances_holder;

// The nodes of the group that name a parameter or a connector.
class Kit_shape_member_name
{
public:
    enum class Kind : unsigned int {
        parameter = 0,
        connector
    };
    [[nodiscard]] auto operator==(const Kit_shape_member_name& other) const -> bool = default;

    Kind        kind{Kind::parameter};
    std::string node_key; // Geometry_graph_node::get_content_key()
    std::string name;
};

// A graph shape as it is, or was, in use. Undo entries hold it: it has the graph and no payload of a node.
class Kit_shape_version
{
public:
    const Kit_shape_definition*                 definition{nullptr}; // the library keeps it
    std::shared_ptr<Kit_shape_instances_holder> instances;           // what its callbacks run on
    std::shared_ptr<const Embedded_group>       group;               // what those instances are made of
    std::vector<std::size_t>                    asset_node_indices;
    std::vector<Kit_shape_member_name>          member_names; // none until its group was open
    std::string                                 content_key;
    std::uint64_t                               mesh_revision{0};
    unsigned int                                triangle_budget{0}; // the definition's while this version is in use
};

// What is in use for the id of a kit shape file, and why the graph of now is not.
class Kit_shape_state
{
public:
    std::shared_ptr<const Kit_shape_version> version; // null: no shape has the id
    std::string                              problem; // empty: version is of the graph
    std::string                              problem_node_key; // Geometry_graph_node::get_content_key(); empty: of no node
};

// The renames from one version to the other: a node of both that has another name now.
[[nodiscard]] auto find_kit_shape_renames(const Kit_shape_version& before, const Kit_shape_version& after) -> Kit_shape_renames;

// Texts of nodes that name parameters, connectors or slots of a shape, in one change.
class Kit_record_change_operation : public Operation
{
public:
    class Change
    {
    public:
        std::shared_ptr<erhe::scene::Node>            node;
        const erhe::property::Property<std::string>*  property{nullptr};
        std::optional<std::string>                    before; // none: no local value
        std::optional<std::string>                    after;
    };

    explicit Kit_record_change_operation(std::vector<Change>&& changes);
    ~Kit_record_change_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    static void apply(App_context& context, const Change& change, const std::optional<std::string>& text);

    std::vector<Change> m_changes;
};

// A change of the shape in use, the last part of the undo entry of the graph edit that made it. The placed pieces take
// their meshes from the refresh queue (Level_kits::update_scene_refreshes()). carry: what takes the records of the
// definition before to those of the one after, not executed yet.
class Kit_shape_change_operation : public Operation
{
public:
    Kit_shape_change_operation(
        const std::string&                        id,
        Kit_shape_state&&                         before,
        Kit_shape_state&&                         after,
        Kit_shape_renames&&                       renames,
        std::vector<std::shared_ptr<Operation>>&& carry
    );
    ~Kit_shape_change_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    void clear_refusal() override;
    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override;

private:
    void put_back(App_context& context); // the shape as it was, with what its pieces carry

    std::string                             m_id;
    Kit_shape_state                         m_before;
    Kit_shape_state                         m_after;
    Kit_shape_renames                       m_renames;
    std::vector<std::shared_ptr<Operation>> m_carry;
    bool                                    m_recorded{false};
    std::vector<std::shared_ptr<Operation>> m_follow; // of the first execute: what is joined to the pieces and rests on them
};

// A user's shape is deleted, with its file. The undo writes the file again; without bytes there was none.
class Kit_shape_delete_operation : public Operation
{
public:
    Kit_shape_delete_operation(const std::string& id, const std::string& file, Kit_shape_state&& state);
    ~Kit_shape_delete_operation() noexcept override;

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    [[nodiscard]] auto get_redo_refusal(App_context& context) const -> std::string override;

private:
    std::string                 m_id;
    std::string                 m_file;
    std::string                 m_deleted_file; // where it is while the shape is deleted; empty: there was none
    Kit_shape_state             m_state;
    std::shared_ptr<const bool> m_hold; // the id stays taken as long as it lives
};

} // namespace editor
