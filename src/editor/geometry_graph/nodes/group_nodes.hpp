#pragma once

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_group_file.hpp"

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

// The graph a definition was built into, and what its group derives from it.
class Geometry_group_subgraph
{
public:
    Geometry_group_subgraph() = default;
    ~Geometry_group_subgraph() noexcept;
    Geometry_group_subgraph(const Geometry_group_subgraph&) = delete;
    void operator=(const Geometry_group_subgraph&) = delete;

    // A node of the subgraph, at any nesting level, waits for an evaluation.
    [[nodiscard]] auto is_evaluation_needed() const -> bool;
    void update_derived_state();

    Geometry_graph                                    graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> nodes;
    std::vector<std::size_t>                          input_nodes;   // node indices, parallel to the input pins
    std::vector<std::size_t>                          output_nodes;  // node indices, parallel to the output pins
    std::vector<std::optional<Group_input_sources>>   input_sources; // parallel to the input pins; unset: never taken
    std::optional<erhe::asset_store::Key>             definition_hash; // set once built
    // update_derived_state()
    std::vector<Geometry_graph_node*>                 updated_nodes; // the live nodes that track the scene
    std::string                                       nested_error;  // the first of a group in the subgraph
};

// What a reload does with links on pins the new definition no longer has with that name and type.
enum class Lost_link_policy : unsigned int
{
    keep_definition = 0, // the reload is refused: the instance keeps its definition, pins and links
    drop_links           // the links go; the caller records them for undo
};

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

    // Main thread. Builds the subgraph again: from file, or when null from what path or the entry holds now. Links
    // follow their pins by name and type, values stay where the input takes them. Returns the refusal, else empty.
    auto reload_definition (Lost_link_policy policy, const std::shared_ptr<const Geometry_group_file>& file = {}) -> std::string;
    // The same with another definition, whose entry name becomes the type name.
    auto replace_definition(Geometry_group_definition&& definition, Lost_link_policy policy) -> std::string;
    // For undo and redo: the node becomes that instance, failed when the definition does not fit its links.
    void set_definition    (const Geometry_group_definition& definition);
    [[nodiscard]] auto get_definition() const -> Geometry_group_definition;
    [[nodiscard]] auto is_loaded     () const -> bool;
    [[nodiscard]] auto is_subgraph_evaluation_needed() const -> bool;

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
    // Not empty: a reload was refused, the node works with the definition it had before.
    [[nodiscard]] auto get_outdated_reason () const -> const std::string&;
    // The first definition error or outdated definition of a group in the subgraph.
    [[nodiscard]] auto get_nested_error    () const -> const std::string&;
    [[nodiscard]] auto get_subgraph_nodes  () const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;

    // The worker's copy, with a snapshot of the subgraph. Main thread; takes the dirty state of the live subgraph.
    [[nodiscard]] auto make_shadow() -> std::shared_ptr<Group_node>;

private:
    // How load_definition() takes pins that differ from those of the node.
    enum class Pin_fit : unsigned int
    {
        same = 0, // the saved interface and a linked node need the definition's own pins
        rebind    // links follow their pins by name and type
    };

    // Builds the subgraph from path or the entry. saved is the "interface" the parameters carry, or null when they
    // carry none. A failure leaves the subgraph empty and the pins, links and values as they were.
    void load_definition(const nlohmann::json* saved, Pin_fit fit, const std::shared_ptr<const Geometry_group_file>& file = {});
    void set_path       (const std::string& path);
    // Fills the empty out_subgraph; reads the file when definition holds none. Returns the refusal, else empty.
    [[nodiscard]] auto build_subgraph(
        Geometry_group_definition& definition,
        Geometry_group_subgraph&   out_subgraph,
        Geometry_group_interface&  out_pins,
        std::string&               out_label
    ) -> std::string;
    [[nodiscard]] auto build_checked_subgraph(
        Geometry_group_definition& definition,
        Geometry_group_subgraph&   out_subgraph,
        Geometry_group_interface&  out_pins,
        std::string&               out_label
    ) -> std::string;
    void adopt_definition(
        Geometry_group_definition&&                definition,
        std::unique_ptr<Geometry_group_subgraph>&& subgraph,
        Geometry_group_interface&&                 pins,
        std::string&&                              label
    );
    // Both return the refusal, else empty.
    [[nodiscard]] auto fit_pins         (const Geometry_group_interface& pins, const nlohmann::json* saved) const -> std::string;
    [[nodiscard]] auto refuse_lost_links(const Geometry_group_interface& pins) const -> std::string;
    void take_saved_pins(const nlohmann::json* saved);
    // Links whose pin pins has not are disconnected.
    void replace_pins   (Geometry_group_interface&& pins);
    void rebuild_pins   ();
    void prune_values   ();
    void update_enclosing_groups();
    void update_committed_parameters();

    // The value of an unlinked value-typed input: the instance's, else the definition's default.
    [[nodiscard]] auto get_input_value(const Geometry_group_pin& pin) const -> const nlohmann::json&;
    // On the shadow, after pull_inputs(): what the subgraph gets, and from where.
    [[nodiscard]] auto make_input_payload(std::size_t slot) const -> Geometry_payload;
    [[nodiscard]] auto get_input_sources (std::size_t slot) const -> Group_input_sources;

    App_context&                               m_context;
    std::string                                m_path;
    std::string                                m_path_edit;
    std::string                                m_label;
    std::shared_ptr<const Embedded_group>      m_entry;
    std::shared_ptr<const Geometry_group_file> m_file;                // what the subgraph of a path instance was built from
    std::uint64_t                              m_save_serial{0};      // get_geometry_group_save_serial() at the last load
    bool                                       m_entry_missing{false};
    bool                                       m_reload_pending{false}; // prepare_for_evaluation() reloads, once the links are there
    Geometry_group_interface                   m_group_pins;          // what the pins are made of
    nlohmann::json                             m_values = nlohmann::json::object(); // by input name
    std::string                                m_definition_error;
    std::string                                m_outdated_reason;
    Geometry_group_materials                   m_materials;           // of the instance's values and the defaults
    std::uint64_t                              m_definition_serial{0}; // advances with each definition set
    std::unique_ptr<Geometry_group_subgraph>   m_subgraph;            // never null; empty while no definition is loaded
};

// Whether an instance of path would refuse that content; returns the refusal, else empty. Main thread.
[[nodiscard]] auto refuse_geometry_group_file(App_context& context, const std::string& path, const std::shared_ptr<const Geometry_group_file>& file) -> std::string;

// Reloads the instances of the file in the nodes and in the subgraphs of groups, and retries every group that is
// failed or outdated. Appends a result for each instance of the file and each retry that succeeded.
void reload_geometry_group_file_users(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::string&                                       path,
    const std::shared_ptr<const Geometry_group_file>&        file,
    std::vector<Geometry_group_reload_result>&               out_results
);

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
