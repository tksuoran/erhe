#pragma once

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "level/kit_shape.hpp"
#include "operations/operation.hpp"

// Group_node holds a Geometry_graph by value; its links vector needs the
// complete Link type wherever Group_node is destroyed.
#include "erhe_asset_store/key.hpp"
#include "erhe_graph/link.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Group_content;
class Group_definition;
class Group_definitions;
class Group_value;

class App_context;
class For_each_index_node;
enum class Geometry_group_action : unsigned int;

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
    [[nodiscard]] auto get_direction() const -> Geometry_group_direction;

protected:
    void pin_imgui         ();
    void edit_refusal_imgui(); // why the last parameter change changed nothing, below the other rows

private:
    // The pin after a partial parameter change; returns the refusal, else empty.
    [[nodiscard]] auto apply_parameters(const nlohmann::json& in, Geometry_group_pin& out_pin) const -> std::string;
    void rebuild_pin();
    void update_seed_pin();
    void on_dirty() override;

    Geometry_group_direction m_direction;
    Geometry_group_pin       m_pin;
    std::string              m_name_edit;
    std::string              m_edit_refusal; // of the last parameter change, shown until the next one
};

// Outputs what its group hands in; its default in a graph that is no group.
class Group_input_node : public Group_interface_node
{
public:
    explicit Group_input_node(App_context& context);

    void imgui                   () override;
    void properties_widgets      () override;
    void read_parameters         (const nlohmann::json& in) override;
    void evaluate                (Geometry_graph&) override;
    void prepare_for_evaluation  () override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    void on_removed_from_graph   () override;

    // What the next evaluate() outputs; set on the worker's shadow by its group.
    void set_group_value(const Geometry_payload& value);

private:
    void edit_parameters(const nlohmann::json& in); // of a widget
    void node_imgui     (); // the rows of the canvas
    void default_imgui  ();
    void parameter_imgui();
    void derive_imgui   ();

    App_context&                    m_context;
    std::string                     m_description_edit;
    std::string                     m_labels_edit; // with commas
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
    void find_index_nodes();
    // Finds the interface node of each pin by name and type.
    void map_interface(const Geometry_group_interface& pins);

    Geometry_graph                                    graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> nodes;
    // map_interface(): node indices, parallel to the pins; unset for one whose node an unsaved edit removed or changed
    std::vector<std::optional<std::size_t>>           input_nodes;
    std::vector<std::optional<std::size_t>>           output_nodes;
    std::vector<std::optional<Group_input_sources>>   input_sources; // parallel to the input pins; unset: never taken
    std::optional<erhe::asset_store::Key>             definition_hash; // set once built
    // update_derived_state()
    std::vector<For_each_index_node*>                 index_nodes;
    std::vector<Geometry_graph_node*>                 updated_nodes; // the live nodes that track the scene
    std::string                                       nested_error;  // the first of a group in the subgraph
    // Of a group that runs once per index: what its outputs gave at each index, the outputs of one index together.
    // The live node and its shadow share it; null: none.
    std::shared_ptr<const std::vector<Geometry_payload>> run_outputs;
    std::shared_ptr<Group_edit_scope>                 edit_scope{std::make_shared<Group_edit_scope>()};
};

// What a reload does with links on pins the new definition no longer has with that name and type.
enum class Lost_link_policy : unsigned int
{
    keep_definition = 0, // the reload is refused: the instance keeps its definition, pins and links
    drop_links           // the links go; the caller records them for undo
};

// How often a group runs in one evaluation (doc/editor/geometry_nodes.md "For each index").
enum class Group_run : unsigned int
{
    once = 0,
    for_each_index // as often as its int input 'count' says; its parts are joined
};

// Whether the input 'count' of a group is another than at its last evaluation.
enum class Group_count : unsigned int
{
    same = 0,
    changed
};

inline constexpr std::string_view c_group_node_type        {"group"};
inline constexpr std::string_view c_for_each_part_node_type{"for_each_part"};
inline constexpr std::string_view c_for_each_index_node_type{"for_each_index"};
inline constexpr std::string_view c_for_each_count_input   {"count"};
constexpr int c_max_for_each_count = 1000;

// The filter of what an edit changed in a group's own subgraph.
[[nodiscard]] auto make_group_edit_filter(const std::shared_ptr<Group_edit_scope>& scope) -> Edit_filter;

// An instance of a group: of an entry of the graph's group table, or of a group file named by
// path. The live node owns the subgraph built from the definition; the shadow of an evaluation
// run owns a copy of it (doc/editor/geometry_nodes.md "Groups").
class Group_node : public Geometry_graph_node
{
public:
    explicit Group_node(App_context& context, Group_run run = Group_run::once);
    ~Group_node() noexcept override;

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
    void properties_widgets() override;
    void on_removed_from_graph() override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void set_owner(const std::shared_ptr<IGeometry_graph_owner>& owner) override;
    void set_item_host        (erhe::Item_host* item_host) override;
    void prepare_for_evaluation() override;
    void update_live           () override;
    [[nodiscard]] auto is_updated_live() const -> bool override;
    void capture_evaluation_state(const Geometry_graph_node&) override {} // make_shadow() did
    void take_evaluation_state(const Geometry_graph_node& from) override;
    void take_back_dirty_state(const Geometry_graph_node& shadow_node) override;
    [[nodiscard]] auto takes_results_of(const Geometry_graph_node& shadow_node) const -> bool override;
    [[nodiscard]] auto append_external_bake_inputs(Graph_mesh_bake_inputs& inputs) const -> bool override;
    void on_inner_node_dirty    (const Geometry_graph_node& node) override;
    void on_inner_layout_changed() override;
    void on_inner_layout_built(const Geometry_graph_node& node) override;
    void mark_all_dirty                   () override;
    void release_intermediates            () override;
    void start_with_released_intermediates() override;
    [[nodiscard]] auto has_released_inner() const -> bool override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override; // of a run per index, which it names
    [[nodiscard]] auto capture_pin_state() const -> std::shared_ptr<const Graph_pin_state> override;
    void restore_pin_state(const Graph_pin_state& state) override;

    // The instance values (doc/editor/geometry_nodes.md "Instance values"). An index stays with the name and type of
    // its input; null while the group has no such input.
    [[nodiscard]] auto get_property_sub_object_count() const -> std::size_t override;
    [[nodiscard]] auto get_property_sub_object      (std::size_t index) -> erhe::property::Dependency_object* override;
    [[nodiscard]] auto get_property_sub_object      (std::size_t index) const -> const erhe::property::Dependency_object* override;
    [[nodiscard]] auto get_property_sub_object_label(std::size_t index) const -> std::string override;
    [[nodiscard]] auto get_value_index(std::size_t slot) const -> std::optional<std::size_t>; // of an input pin
    void on_value_changed(const Group_value& value);

    // Main thread. Builds the subgraph again: from file, or when null from what path or the entry holds now. Links
    // follow their pins by name and type, values stay where the input takes them. Returns the refusal, else empty.
    auto reload_definition (Lost_link_policy policy, const std::shared_ptr<const Geometry_group_file>& file = {}) -> std::string;
    // The same with another definition, whose entry name becomes the type name.
    auto replace_definition(Geometry_group_definition&& definition, Lost_link_policy policy) -> std::string;
    // For undo and redo: the node becomes that instance, failed when the definition does not fit its links.
    void set_definition    (const Geometry_group_definition& definition);
    // The same with what the instances of the definition share; a name taken from the old label follows the new one.
    void switch_definition (const Geometry_group_definition& definition, const std::shared_ptr<Group_definition>& group_definition);
    // For an outdated instance: takes what its group is by now when the links allow it. Returns the refusal, else empty.
    auto retry_definition  () -> std::string;
    // The links that keep an outdated instance from doing so; returns why no link is to blame, else empty.
    [[nodiscard]] auto find_blocking_links(std::vector<erhe::graph::Link*>& out_links) -> std::string;
    [[nodiscard]] auto get_definition() const -> Geometry_group_definition;
    [[nodiscard]] auto is_loaded     () const -> bool;
    [[nodiscard]] auto is_subgraph_evaluation_needed() const -> bool;

    // Makes the node an instance of a table entry; before the node has links.
    void set_embedded_group(const std::shared_ptr<const Embedded_group>& entry);
    // An instance of an entry the graph does not hold: read_parameters() gives it its saved pins.
    void set_missing_entry(std::string&& error);

    [[nodiscard]] auto get_embedded_group () const -> const std::shared_ptr<const Embedded_group>&;
    [[nodiscard]] auto is_entry_instance  () const -> bool;
    [[nodiscard]] auto get_run            () const -> Group_run;
    [[nodiscard]] auto get_run_count      () const -> int; // of the last evaluation; 0 also when it refused the count
    [[nodiscard]] auto get_path           () const -> const std::string&;
    [[nodiscard]] auto get_label          () const -> const std::string&;
    [[nodiscard]] auto get_group_pins     () const -> const Geometry_group_interface&;
    // The value of an unlinked value-typed input: the instance's, else the definition's default.
    [[nodiscard]] auto get_input_value    (const Geometry_group_pin& pin) const -> const nlohmann::json&;
    // The group is a kit shape: inputs without a value run with the defaults the shape has at these lengths.
    void               set_shape_lengths  (const Kit_lengths& lengths);
    // Not empty: the definition is missing, refused or does not fit the node, which keeps its pins, links and values.
    [[nodiscard]] auto get_definition_error() const -> const std::string&;
    // Not empty: a reload was refused, the node works with the definition it had before.
    [[nodiscard]] auto get_outdated_reason () const -> const std::string&;
    // The first definition error or outdated definition of a group in the subgraph.
    [[nodiscard]] auto get_nested_error    () const -> const std::string&;
    [[nodiscard]] auto get_subgraph_nodes  () const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&;

    // Editing (doc/editor/geometry_nodes.md "Entered groups", geometry_group_edit.hpp). A group is open from the enter
    // to the leave, and longer while it holds edits a leave could not save.
    [[nodiscard]] auto refuse_edit      () const -> std::string; // why the group cannot be entered; empty: it can
    void               begin_edit       (const std::shared_ptr<const Group_content>& content);
    void               end_edit         ();
    // Before the node leaves its graph or takes another definition: closes the group and those in it; the definition
    // takes the unsaved edits, as the undo stack has them (close_geometry_group()).
    void               close_edits      ();
    [[nodiscard]] auto is_open          () const -> bool;
    [[nodiscard]] auto has_unsaved_edits() const -> bool; // of its own nodes and links, not of the groups they hold
    [[nodiscard]] auto holds_unsaved_edits() const -> bool; // its own or those of a group in it: what guards the subgraph
    [[nodiscard]] auto get_subgraph     () const -> Geometry_group_subgraph&;
    void               on_inner_nodes_changed();
    // While open: the content as of the last undo step, and whether a node was touched since.
    [[nodiscard]] auto get_edit_content () -> const std::shared_ptr<const Group_content>&;
    void               set_edit_content (const std::shared_ptr<const Group_content>& content);
    [[nodiscard]] auto get_saved_content() -> const std::shared_ptr<const Group_content>&; // what the definition holds
    // Whether nodes or links came or went since, which no gesture in progress does.
    [[nodiscard]] auto is_edit_structure_changed() const -> bool;
    void               on_inner_links_changed();
    [[nodiscard]] auto is_edit_content_outdated() const -> bool;
    void               note_edits_saved ();
    // Makes definition, which the live subgraph follows, that of the instance. The subgraph and its unsaved edits stay.
    void               adopt_edited_definition(Geometry_group_definition&& definition);
    // Which linked pins the pins lack; empty: none.
    [[nodiscard]] auto refuse_lost_links(const Geometry_group_interface& pins) const -> std::string;
    // What the instances of the group share once one of them was entered; null before.
    [[nodiscard]] auto get_group_definition() const -> const std::shared_ptr<Group_definition>&;
    void               set_group_definition(const std::shared_ptr<Group_definition>& definition);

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
    void take_saved_pins(const nlohmann::json* saved);
    // Links whose pin pins has not are disconnected.
    void replace_pins   (Geometry_group_interface&& pins);
    void forget_changed_definition();
    void settle_placed_nodes();
    [[nodiscard]] auto builds_inner_previews() const -> bool;
    void rebuild_pins   ();
    // Values stay with their inputs: one whose input goes is held until an input of that name and type is there again.
    void prune_values   ();
    void update_value_objects();
    void note_groups_changed ();
    void definition_imgui();
    void status_imgui   ();
    void queue_action   (Geometry_group_action action);
    void values_imgui   ();
    [[nodiscard]] auto get_current_definition() const -> Geometry_group_definition; // of the group, which an outdated instance does not have
    void update_enclosing_groups();
    void update_committed_parameters();

    void set_run          (Group_run run);
    void run_imgui        ();
    void evaluate_for_each(Group_count group_count); // on the shadow, with the inputs given
    // Runs the indices that io_outputs lacks; returns the first problem of a run.
    [[nodiscard]] auto run_indices(int count, std::vector<Geometry_payload>& io_outputs) -> std::string;
    void set_index(int index, int count);
    // What waits in the shadow's subgraph waits in the live one again.
    void take_back_inner_dirty_state(const Group_node& shadow);

    // On the shadow, after pull_inputs(): what the subgraph gets, and from where.
    [[nodiscard]] auto make_input_payload(std::size_t slot) const -> Geometry_payload;
    void give_shape_defaults(); // to the inputs of a kit shape, also to one that has no pin yet
    [[nodiscard]] auto get_input_sources (std::size_t slot) const -> Group_input_sources;
    // After the subgraph ran.
    [[nodiscard]] auto make_output_payload(std::size_t slot) const -> Geometry_payload;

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
    std::vector<std::unique_ptr<Group_value>>  m_value_objects;       // follow m_values and the defaults
    class Held_value
    {
    public:
        std::string    name;
        std::size_t    key;
        nlohmann::json value;
    };
    std::vector<Held_value>                    m_held_values;         // of inputs the group has not now; not saved
    std::string                                m_definition_error;
    std::string                                m_outdated_reason;
    Geometry_group_materials                   m_materials;           // of the instance's values and the defaults
    std::optional<Kit_lengths>                 m_shape_lengths;       // set: the group is a kit shape
    std::map<std::string, nlohmann::json>      m_shape_defaults;      // by input name, of the evaluation that runs
    std::uint64_t                              m_definition_serial{0}; // advances with each definition set
    std::unique_ptr<Geometry_group_subgraph>   m_subgraph;            // never null; empty while no definition is loaded
    std::shared_ptr<Group_definition>          m_group_definition;    // null until an instance of the group was entered
    std::shared_ptr<Group_definitions>         m_group_definitions;   // its owner: of a file, nothing else may hold them
    class Placed_node
    {
    public:
        std::string key;
        float       x{0.0f};
        float       y{0.0f};
    };
    class Edit
    {
    public:
        std::shared_ptr<const Group_content> content;  // as of the last undo step
        std::shared_ptr<const Group_content> saved;    // what the definition holds
        std::vector<Placed_node>             placed;   // positions the canvas gave, not in the contents yet
        std::vector<std::string>             touched;  // keys of the nodes that became dirty since the last undo step
        bool                                 is_outdated      {false}; // the subgraph may differ from content
        bool                                 is_structure_changed{false}; // nodes or links came or went
        bool                                 is_content_edited{false}; // content differs from saved
        bool                                 is_touched_edited{false}; // a gesture in progress changed a node
        bool                                 is_checked       {true};  // is_touched_edited is current
    };
    std::unique_ptr<Edit>                      m_edit;                // while open
    bool                                       m_makes_inner_previews{false}; // on the shadow of an open group
    Group_run                                  m_run{Group_run::once};
    std::string                                m_run_problem;  // of the last evaluation
    int                                        m_run_count{1}; // as above
};

// The problem of the last evaluation of the node, or of one in its group, with the name of the node; empty: none.
[[nodiscard]] auto find_evaluation_problem(const Geometry_graph_node& node) -> std::string;

// Whether an instance of path would refuse that content; returns the refusal, else empty. Main thread.
[[nodiscard]] auto refuse_geometry_group_file(App_context& context, const std::string& path, const std::shared_ptr<const Geometry_group_file>& file) -> std::string;

// Reloads the instances of the file in the nodes and in the subgraphs of groups, and retries every group that is
// failed or outdated. Appends a result for each instance of the file and each retry that succeeded.
void reload_geometry_group_file_users(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::string&                                       path,
    const std::shared_ptr<const Geometry_group_file>&        file,
    const Group_node*                                        entered, // null: none; it keeps its subgraph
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
