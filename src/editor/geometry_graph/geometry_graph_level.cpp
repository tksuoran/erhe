#include "geometry_graph/geometry_graph_level.hpp"

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "level/kit_shape_member.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <set>

namespace editor {

Geometry_graph_level::Geometry_graph_level(const std::shared_ptr<Graph_mesh>& graph_mesh, const std::shared_ptr<Group_node>& group)
    : m_graph_mesh{graph_mesh}
    , m_group     {group}
{
}

Geometry_graph_level::Geometry_graph_level(const Geometry_graph_node& node)
    : m_graph_mesh{node.get_owning_graph_mesh()}
    , m_group     {
        (node.get_enclosing_group() != nullptr)
            ? std::dynamic_pointer_cast<Group_node>(node.get_enclosing_group()->node_from_this())
            : std::shared_ptr<Group_node>{}
    }
{
}

auto Geometry_graph_level::graph() const -> Geometry_graph&
{
    return m_group ? m_group->get_subgraph().graph : m_graph_mesh->graph();
}

auto Geometry_graph_level::nodes() const -> std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_group ? m_group->get_subgraph().nodes : m_graph_mesh->nodes();
}

auto Geometry_graph_level::get_graph_mesh() const -> const std::shared_ptr<Graph_mesh>&
{
    return m_graph_mesh;
}

auto Geometry_graph_level::get_group() const -> const std::shared_ptr<Group_node>&
{
    return m_group;
}

void Geometry_graph_level::insert_node(const std::shared_ptr<Geometry_graph_node>& node) const
{
    node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    if (m_group) {
        node->set_enclosing_group(m_group.get());
    }
    node->set_edit_scope(m_group ? m_group->get_subgraph().edit_scope : std::shared_ptr<Group_edit_scope>{});
    node->set_owner(m_graph_mesh);
    if (m_group && node->get_content_key().empty()) {
        node->set_content_key(fmt::format("n{}", node->get_id()));
    }
    nodes().push_back(node);
    graph().register_node(node.get());
    // Also when it was clean on removal: its payloads and what it published are gone.
    node->mark_dirty();
    note_geometry_group_arrival(*this, *node);
    if (m_group) {
        m_group->on_inner_nodes_changed();
    }
}

void Geometry_graph_level::erase_node(const std::shared_ptr<Geometry_graph_node>& node) const
{
    if (Group_node* const group = dynamic_cast<Group_node*>(node.get()); group != nullptr) {
        group->close_edits(); // while it is in the graph with its links
    }
    std::vector<std::shared_ptr<Geometry_graph_node>>& level_nodes = nodes();
    const std::vector<std::shared_ptr<Geometry_graph_node>>::iterator i = std::find(level_nodes.begin(), level_nodes.end(), node);
    if (i == level_nodes.end()) {
        return;
    }
    // The nodes downstream lose an input; unregister_node() disconnects the links.
    for (const erhe::graph::Pin& pin : node->get_output_pins()) {
        for (const erhe::graph::Link* const link : pin.get_links()) {
            static_cast<Geometry_graph_node&>(*link->get_sink()->get_owner_node()).mark_dirty();
        }
    }
    std::vector<std::shared_ptr<Group_node>> outdated_neighbors; // which the links that go now may have held back
    const auto collect_outdated = [&outdated_neighbors](const erhe::graph::Pin* const pin) {
        const std::shared_ptr<Group_node> group = std::dynamic_pointer_cast<Group_node>(pin->get_owner_node()->node_from_this());
        if (group && !group->get_outdated_reason().empty()) {
            outdated_neighbors.push_back(group);
        }
    };
    for (const erhe::graph::Pin& pin : node->get_input_pins()) {
        for (const erhe::graph::Link* const link : pin.get_links()) {
            collect_outdated(link->get_source());
        }
    }
    for (const erhe::graph::Pin& pin : node->get_output_pins()) {
        for (const erhe::graph::Link* const link : pin.get_links()) {
            collect_outdated(link->get_sink());
        }
    }
    graph().unregister_node(node.get());
    level_nodes.erase(i);
    for (const std::shared_ptr<Group_node>& group : outdated_neighbors) {
        static_cast<void>(group->retry_definition()); // the node tells why it is still outdated
    }
    node->on_removed_from_graph();
    // The undo stack may keep the node beyond its scene; insert_node() gives it the host again.
    node->set_item_host(nullptr);
    if (m_group) {
        node->set_enclosing_group(nullptr);
        m_group->mark_dirty();
        m_group->on_inner_layout_changed();
        m_group->on_inner_nodes_changed();
        return;
    }
    // The scene falls back to the wired input; the id is kept, so an undo restores the designation.
    graph().handle_designated_node_removed(node->get_id());
}

auto Geometry_graph_level::get_file_group() const -> std::shared_ptr<Group_node>
{
    std::shared_ptr<Group_node> group = m_group;
    while (group && group->is_entry_instance()) {
        Geometry_graph_node* const enclosing = group->get_enclosing_group();
        group = (enclosing != nullptr) ? std::dynamic_pointer_cast<Group_node>(enclosing->node_from_this()) : std::shared_ptr<Group_node>{};
    }
    return group;
}

auto Geometry_graph_level::make_groups(const Unused_geometry_groups unused, Embedded_group_table& out_table) const -> std::string
{
    const std::shared_ptr<Group_node> file_group = get_file_group();
    if (!file_group) {
        return make_live_geometry_groups(*m_graph_mesh, unused, out_table);
    }
    return collect_geometry_groups(file_group->get_subgraph_nodes(), Entered_geometry_groups::include, out_table);
}

void Geometry_graph_level::store_groups(Embedded_group_table&& table) const
{
    if (!get_file_group()) {
        m_graph_mesh->set_embedded_groups(std::move(table));
    }
}

namespace {

// Finds a definition the level is inside of in the subgraphs of new nodes, and measures how deep they nest.
class Level_check
{
public:
    std::set<std::string, std::less<>> entry_names;
    std::set<std::string, std::less<>> file_keys;
    std::size_t                        depth{0};
    std::size_t                        node_count{0};
    std::string                        refusal;

    enum class Entries : unsigned int { of_level = 0, of_a_file };

    void visit(const Geometry_graph_node& node, const std::size_t depth_here, const Entries entries)
    {
        ++node_count;
        const Group_node* const group = dynamic_cast<const Group_node*>(&node);
        if ((group == nullptr) || !refusal.empty()) {
            return;
        }
        const std::shared_ptr<const Embedded_group>& entry = group->get_embedded_group();
        if ((entries == Entries::of_level) && entry && entry_names.contains(entry->name)) {
            refusal = fmt::format("group '{}' would contain itself", entry->name);
            return;
        }
        if (!group->get_path().empty() && file_keys.contains(make_geometry_group_file_key(group->get_path()))) {
            refusal = fmt::format("group asset '{}' would contain itself", group->get_path());
            return;
        }
        if (depth_here > embedded_group_max_depth) {
            refusal = fmt::format("groups would nest deeper than {}", embedded_group_max_depth);
            return;
        }
        const Entries inner_entries = group->is_entry_instance() ? entries : Entries::of_a_file;
        for (const std::shared_ptr<Geometry_graph_node>& inner : group->get_subgraph_nodes()) {
            visit(*inner, depth_here + 1, inner_entries);
        }
    }
};

} // anonymous namespace

auto Geometry_graph_level::get_enclosing_entry_names() const -> std::set<std::string, std::less<>>
{
    std::set<std::string, std::less<>> names;
    // The entries of a file are not those of the graph that uses it.
    for (const Group_node* group = m_group.get(); (group != nullptr) && group->is_entry_instance(); group = dynamic_cast<const Group_node*>(group->get_enclosing_group())) {
        names.insert(group->get_factory_type_name());
    }
    return names;
}

auto Geometry_graph_level::refuse_node_type(const std::string_view type_name) const -> std::string
{
    if (m_group) {
        return get_geometry_group_lookup().refuse_node_type(type_name);
    }
    // What else a graph may hold is checked by the table and at the load.
    const bool is_of_shape =
        (type_name == c_shape_output_type) || (type_name == c_connector_node_type) || (type_name == c_handle_node_type) || (type_name == c_supply_node_type);
    return is_of_shape ? fmt::format("a '{}' node belongs in a group that is a kit shape", type_name) : std::string{};
}

auto Geometry_graph_level::refuse_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes) const -> std::string
{
    const auto count_shape_outputs = [](const std::vector<std::shared_ptr<Geometry_graph_node>>& in) {
        return std::ranges::count_if(in, [](const std::shared_ptr<Geometry_graph_node>& node) { return node->get_factory_type_name() == c_shape_output_type; });
    };
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        if (std::string refusal = refuse_node_type(node->get_factory_type_name()); !refusal.empty()) {
            return refusal;
        }
    }
    if (!m_group) {
        return {};
    }
    if (const std::ptrdiff_t added = count_shape_outputs(nodes); (added > 0) && ((added + count_shape_outputs(this->nodes())) > 1)) {
        return fmt::format("a group has one '{}' node", c_shape_output_type);
    }
    Level_check check;
    check.entry_names = get_enclosing_entry_names();
    const Group_node* outermost = m_group.get();
    for (const Group_node* group = m_group.get(); group != nullptr; group = dynamic_cast<const Group_node*>(group->get_enclosing_group())) {
        ++check.depth;
        outermost = group;
        if (!group->is_entry_instance()) {
            check.file_keys.insert(make_geometry_group_file_key(group->get_path()));
        }
    }
    visit_geometry_graph_nodes(outermost->get_subgraph_nodes(), [&check](const Geometry_graph_node&) { ++check.node_count; });
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        check.visit(*node, check.depth + 1, Level_check::Entries::of_level);
    }
    if (check.refusal.empty() && (check.node_count > embedded_group_max_instantiated_nodes)) {
        check.refusal = fmt::format("the group would instantiate more than {} nodes", embedded_group_max_instantiated_nodes);
    }
    return check.refusal;
}

} // namespace editor
