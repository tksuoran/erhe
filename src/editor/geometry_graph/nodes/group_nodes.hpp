#pragma once

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"

// Group_node holds a Geometry_graph by value; its links vector needs the
// complete Link type wherever Group_node is destroyed.
#include "erhe_asset_store/key.hpp"
#include "erhe_graph/link.hpp"

#include <nlohmann/json.hpp>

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

    void set_group_value(const Geometry_payload& value);

private:
    App_context&             m_context;
    Geometry_group_materials m_materials;
    Geometry_payload         m_group_value;
    bool                     m_has_group_value{false};
};

class Group_output_node : public Group_interface_node
{
public:
    Group_output_node();

    void evaluate(Geometry_graph&) override;
};

// An instance of a group: of an entry of the graph's group table, or of a group file named by
// path. It evaluates a subgraph of its own (doc/editor/geometry_nodes.md "Groups").
class Group_node : public Geometry_graph_node
{
public:
    explicit Group_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void on_removed_from_graph() override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void prepare_for_evaluation  () override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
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
    // Not empty: the definition is missing or does not fit the node, which keeps its pins, links and values.
    [[nodiscard]] auto get_definition_error() const -> const std::string&;
    [[nodiscard]] auto get_evaluation_error() const -> const std::string&;

    // An sdf_raymarch node in the subgraph, or in a nested group; set by evaluate().
    [[nodiscard]] auto has_sdf_raymarch() const -> bool;

    // The worker's copy: the same definition, pins, values and materials, without a table or library lookup.
    [[nodiscard]] auto make_shadow() const -> std::shared_ptr<Group_node>;
    [[nodiscard]] auto prepare_bake_key(int depth = 0) -> std::optional<erhe::asset_store::Key>;

    // Background evaluation support: a scene Output node inside a group
    // asset builds its evaluated products on the shadow clone's private
    // subgraph. This pairs the shadow subgraph's Output (and nested
    // Group) nodes with this live node's - both sides load the same
    // asset, so the node order matches - and moves the products
    // over so apply happens on the live nodes that own the scene items.
    // Skipped when the loaded assets differ (path changed mid-flight);
    // the node is dirty again in that case and re-evaluates. Main thread
    // only.
    void adopt_subgraph_outputs(Group_node& shadow, int depth = 0);

private:
    // saved is the "interface" the parameters carry, or null when they carry none.
    void load_definition (const nlohmann::json* saved);
    void apply_definition(Geometry_group_interface&& definition, const nlohmann::json* saved);
    void fail            (std::string&& error, const nlohmann::json* saved);
    void take_saved_pins (const nlohmann::json* saved);
    void rebuild_pins    ();
    void prune_values    ();
    void read_label      (const nlohmann::json& asset);

    // The value of an unlinked value-typed input: the instance's, else the definition's default.
    [[nodiscard]] auto get_input_value(const Geometry_group_pin& pin) const -> const nlohmann::json&;

    // Builds the subgraph when the definition was set since the last build; a failure leaves it empty.
    void ensure_loaded();
    void unload_subgraph();
    [[nodiscard]] auto load_subgraph() -> std::string;

    App_context&                                      m_context;
    std::string                                       m_path;
    std::string                                       m_path_edit;
    std::string                                       m_label;
    std::shared_ptr<const Embedded_group>             m_entry;
    bool                                              m_entry_missing{false};
    Geometry_group_interface                          m_group_pins; // what the pins are made of
    nlohmann::json                                    m_values = nlohmann::json::object(); // by input name
    std::string                                       m_definition_error;
    std::string                                       m_evaluation_error;
    std::vector<std::string>                          m_definition_materials; // the material names the definition holds
    Geometry_group_materials                          m_materials;            // resolved by prepare_for_evaluation()

    bool                                              m_load_attempted{false};
    std::optional<erhe::asset_store::Key>              m_loaded_hash;
    std::optional<erhe::asset_store::Key>              m_prepared_bake_key;
    std::optional<erhe::asset_store::Key>              m_evaluated_bake_key;
    Geometry_group_interface                          m_loaded_pins; // of the asset the subgraph was built from
    Geometry_graph                                    m_subgraph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_subgraph_nodes;
    std::vector<Group_input_node*>                    m_input_nodes;  // parallel to m_loaded_pins.inputs
    std::vector<Group_output_node*>                   m_output_nodes; // parallel to m_loaded_pins.outputs
    bool                                              m_has_sdf_raymarch{false}; // it never publishes from a subgraph
};

}
