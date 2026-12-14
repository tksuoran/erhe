#pragma once

#include "erhe_scene/layout.hpp"
#include "erhe_scene/node_system.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace erhe { class Hierarchy; }

namespace erhe::scene {

class Trs_transform;
class Xformable; using Node = Xformable;

// The per-scene owner of the `Layout` value group's runtime state
// (doc/erhe/scene.md "Node systems"): the layout nodes, each one's effective
// container values, and which of them have to solve again (doc/erhe/layout.md
// "When a layout solves"). Each `Scene` owns one.
//
// The record is keyed by a raw `Node*` and holds no `shared_ptr`, and
// `on_node_unregistered` erases it, so a scene close releases everything the
// system holds.
class Layout_system : public INode_system
{
public:
    ~Layout_system() noexcept override;

    // Implements INode_system
    void on_node_registered    (Node& node) override;
    void on_node_unregistered  (Node& node) override;
    void on_values_changed     (Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(Node& node) override;

    // The layout nodes of this scene with their effective container values.
    [[nodiscard]] auto get_records() const -> const std::unordered_map<Node*, Layout_data>&;

    // The effective container values of one layout node, or null when the node
    // is not a layout node of this scene. Reading through the record costs no
    // allocation, which is what a per-frame reader (the debug visualization)
    // needs.
    [[nodiscard]] auto find(const Node& node) const -> const Layout_data*;

    // Any thread. The node's transform or its own mesh content changed: the
    // layout that measures the node solves at the next update().
    void on_content_changed (const Node& node);

    // Any thread. A child of the node was added, removed or moved in order.
    void on_children_changed(const Node& node);

    // Arrange the children of the layout nodes something was changed for
    // since the last call, shallow-to-deep so a parent layout runs before any
    // nested child layout. Called once per frame by Scene::update_layouts()
    // before the world-transform passes.
    void update();

    // Layouts solved since the scene was made.
    [[nodiscard]] auto get_solve_count() const -> std::uint64_t;

private:
    void refresh_record   (Node& node);
    void mark_first_layout(const erhe::Hierarchy* item); // m_mutex held
    void place_child      (Node& child, const Trs_transform& parent_from_node);

    void apply       (Node& layout_node, const Layout_data& data);
    void layout_stack(Node& layout_node, const Layout_data& data);
    void layout_grid (Node& layout_node, const Layout_data& data);
    void layout_flow (Node& layout_node, const Layout_data& data);

    // A flow "line": children packed along the primary axis. cross_s / cross_t
    // are the maximum child sizes along the secondary / tertiary axes.
    class Flow_line
    {
    public:
        std::size_t first_member{0}; // index into m_flow_members
        std::size_t member_count{0};
        float       used_p {0.0f};
        float       cross_s{0.0f};
        float       cross_t{0.0f};
    };

    // A flow "sheet": lines stacked along the secondary axis. cross_t is the
    // maximum line tertiary size in this sheet.
    class Flow_sheet
    {
    public:
        std::size_t first_line {0}; // index into m_flow_sheet_lines
        std::size_t line_count {0};
        float       used_s {0.0f};
        float       cross_t{0.0f};
    };

    std::unordered_map<Node*, Layout_data>    m_records;

    mutable std::mutex                        m_mutex; // the records and the members below; held for no callback
    std::vector<Node*>                        m_changed; // layout nodes to solve, with repeats
    const Node*                               m_placed_child{nullptr}; // its transform is being written by this system
    std::uint64_t                             m_solve_count{0};

    // Scratch of update(); cleared at the start of each use, capacity kept.
    std::vector<std::pair<std::size_t, Node*>> m_sorted;
    std::array<std::vector<float>, 3>          m_track_edges;
    std::vector<std::shared_ptr<Node>>         m_flow_children;
    std::vector<erhe::math::Aabb>              m_flow_contents;
    std::vector<std::size_t>                   m_flow_members;
    std::vector<std::size_t>                   m_flow_sheet_lines;
    std::vector<Flow_line>                     m_flow_lines;
    std::vector<Flow_sheet>                    m_flow_sheets;
};

} // namespace erhe::scene
