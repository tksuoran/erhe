#pragma once

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"

// Group_node holds a Geometry_graph by value; its links vector needs the
// complete Link type wherever Group_node is destroyed.
#include "erhe_asset_store/key.hpp"
#include "erhe_graph/link.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {

class App_context;

// One pin of the group whose asset holds the node (doc/editor/geometry_nodes.md "Groups").
class Group_interface_node : public Geometry_graph_node
{
public:
    explicit Group_interface_node(Geometry_group_direction direction);

    void imgui           () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    [[nodiscard]] auto append_external_bake_inputs(Graph_mesh_bake_inputs&) const -> bool override;

    [[nodiscard]] auto get_group_pin() const -> const Geometry_group_pin&;

private:
    // The pin after a partial parameter change; returns the refusal, else empty.
    [[nodiscard]] auto apply_parameters(const nlohmann::json& in, Geometry_group_pin& out_pin) const -> std::string;
    void rebuild_pin();

    Geometry_group_direction m_direction;
    Geometry_group_pin       m_pin;
    std::string              m_name_edit;
};

// Outputs what its group hands in; its default in a graph that is no group.
class Group_input_node : public Group_interface_node
{
public:
    explicit Group_input_node(App_context& context);

    void evaluate                (Geometry_graph&) override;
    void prepare_for_evaluation  () override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    void on_removed_from_graph   () override;

    // What the next evaluate() outputs; set on the worker's shadow by its group.
    void set_group_value(const Geometry_payload& value);

private:
    App_context&                    m_context;
    Geometry_group_materials        m_materials;
    std::optional<Geometry_payload> m_group_value;
};

class Group_output_node : public Group_interface_node
{
public:
    Group_output_node();

    void evaluate(Geometry_graph&) override;
};

// What fed one input of a group when its subgraph last took it: the state of each linked output.
class Group_input_source
{
public:
    std::size_t   node_id{0};
    std::size_t   slot   {0};
    std::uint64_t revision{0};

    [[nodiscard]] auto operator==(const Group_input_source& rhs) const -> bool = default;
};
using Group_input_sources = std::vector<Group_input_source>;

// An instance of a group: of an entry of the graph's group table, or of a group file named by
// path. The live node owns the subgraph built from the definition; the shadow of an evaluation
// run owns a copy of it (doc/editor/geometry_nodes.md "Groups").
class Group_node : public Geometry_graph_node
{
public:
    explicit Group_node(App_context& context);
    ~Group_node() noexcept override;

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
    void on_removed_from_graph() override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void set_owning_graph_mesh(const std::shared_ptr<Graph_mesh>& graph_mesh) override;
    void set_item_host        (erhe::Item_host* item_host) override;
    void prepare_for_evaluation() override;
    void update_live           () override;
    [[nodiscard]] auto is_updated_live() const -> bool override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void take_back_dirty_state(const Geometry_graph_node& shadow_node) override;
    [[nodiscard]] auto takes_results_of(const Geometry_graph_node& shadow_node) const -> bool override;
    [[nodiscard]] auto append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool override;
    void mark_all_dirty                   () override;
    void release_intermediates            () override;
    void start_with_released_intermediates() override;
    [[nodiscard]] auto has_released_inner() const -> bool override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

    // Makes the node an instance of a table entry; before the node has links.
    void set_embedded_group(const std::shared_ptr<const Embedded_group>& entry);
    // An instance of an entry the graph does not hold: read_parameters() gives it its saved pins.
    void set_missing_entry(std::string&& error);

    [[nodiscard]] auto get_embedded_group () const -> const std::shared_ptr<const Embedded_group>&;
    [[nodiscard]] auto is_entry_instance  () const -> bool;
    [[nodiscard]] auto get_path           () const -> const std::string&;
    [[nodiscard]] auto get_label          () const -> const std::string&;
    [[nodiscard]] auto get_group_pins     () const -> const Geometry_group_interface&;
    // Not empty: the definition is missing, refused or does not fit the node, which keeps its pins, links and values.
    [[nodiscard]] auto get_definition_error() const -> const std::string&;
    // The first definition error of a group in the subgraph.
    [[nodiscard]] auto get_nested_error    () const -> const std::string&;
    [[nodiscard]] auto get_subgraph_nodes  () const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;

    // The worker's copy, with a snapshot of the subgraph. Main thread; takes the dirty state of the live subgraph.
    [[nodiscard]] auto make_shadow() -> std::shared_ptr<Group_node>;

private:
    // Reads the definition and builds the subgraph. saved is the "interface" the parameters carry, or null when
    // they carry none. A failure leaves the subgraph empty and the pins, links and values as they were.
    void load_definition(const nlohmann::json* saved);
    void unload_subgraph();
    // A node of the subgraph, at any nesting level, waits for an evaluation.
    [[nodiscard]] auto is_subgraph_evaluation_needed() const -> bool;
    // Both return the refusal, else empty.
    [[nodiscard]] auto build_subgraph(Geometry_group_interface& out_definition) -> std::string;
    [[nodiscard]] auto fit_pins      (const Geometry_group_interface& definition, const nlohmann::json* saved) const -> std::string;
    void take_saved_pins(const nlohmann::json* saved);
    void rebuild_pins   ();
    void prune_values   ();
    void read_label     (const nlohmann::json& asset);

    // The value of an unlinked value-typed input: the instance's, else the definition's default.
    [[nodiscard]] auto get_input_value(const Geometry_group_pin& pin) const -> const nlohmann::json&;
    // On the shadow, after pull_inputs(): what the subgraph gets, and from where.
    [[nodiscard]] auto make_input_payload(std::size_t slot) const -> Geometry_payload;
    [[nodiscard]] auto get_input_sources (std::size_t slot) const -> Group_input_sources;

    App_context&                                      m_context;
    std::string                                       m_path;
    std::string                                       m_path_edit;
    std::string                                       m_label;
    std::shared_ptr<const Embedded_group>             m_entry;
    bool                                              m_entry_missing{false};
    Geometry_group_interface                          m_group_pins; // what the pins are made of
    nlohmann::json                                    m_values = nlohmann::json::object(); // by input name
    std::string                                       m_definition_error;
    std::string                                       m_nested_error;
    Geometry_group_materials                          m_materials; // of the instance's values and the defaults
    std::uint64_t                                     m_definition_serial{0}; // advances with each load_definition()
    std::optional<erhe::asset_store::Key>             m_definition_hash;      // set while a subgraph is built

    Geometry_graph                                    m_subgraph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_subgraph_nodes;
    std::vector<std::size_t>                          m_input_nodes;    // node indices, parallel to the input pins
    std::vector<std::size_t>                          m_output_nodes;   // node indices, parallel to the output pins
    std::vector<Geometry_graph_node*>                 m_updated_nodes;  // the live subgraph nodes that track the scene
    std::vector<std::optional<Group_input_sources>>   m_input_sources;  // parallel to the input pins; unset: never taken
};

// Calls visit(Geometry_graph_node&) for the nodes and those of every group subgraph, a group before its own.
template <typename Visit>
void visit_geometry_graph_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, const Visit& visit)
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        visit(*node);
        if (const Group_node* const group = dynamic_cast<const Group_node*>(node.get()); group != nullptr) {
            visit_geometry_graph_nodes(group->get_subgraph_nodes(), visit);
        }
    }
}

}
