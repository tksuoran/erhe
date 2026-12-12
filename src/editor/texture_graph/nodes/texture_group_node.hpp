#pragma once

#include "texture_graph/embedded_group.hpp"
#include "texture_graph/texture_graph_expressions.hpp"
#include "texture_graph/texture_graph_node.hpp"

#include "erhe_texgen/node_descriptor.hpp"
#include "erhe_texgen/value_type.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Graph_texture;
class Texture_group_library_entry;
class Texture_group_node;

// Factory type names (doc/editor/texture_graph.md "Groups").
inline constexpr std::string_view texture_group_type       {"group"};
inline constexpr std::string_view texture_group_input_type {"group_input"};
inline constexpr std::string_view texture_group_output_type{"group_output"};

enum class Texture_group_direction : unsigned int
{
    input  = 0,
    output = 1
};

// group_input / group_output: one pin of a group's interface, with a name, a value type and an order.
class Texture_group_interface_node : public Texture_graph_node
{
public:
    explicit Texture_group_interface_node(Texture_group_direction direction);

    // Implements Texture_graph_node
    void imgui           () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters   (const nlohmann::json& in) const -> std::string override;
    [[nodiscard]] auto descriptor          () const -> const erhe::texgen::Node_descriptor* override;
    [[nodiscard]] auto preview_output_index() const -> int override;

    [[nodiscard]] auto get_interface_name() const -> const std::string&;
    [[nodiscard]] auto get_value_type    () const -> erhe::texgen::Value_type;
    [[nodiscard]] auto get_order         () const -> int;

protected:
    void rebuild_pin();

    Texture_group_direction  m_direction;
    std::string              m_interface_name;
    std::string              m_name_edit;
    erhe::texgen::Value_type m_value_type{erhe::texgen::Value_type::rgba};
    int                      m_order     {0};
    Texture_payload          m_self_payload{}; // this node as the producer of its type
};

// The value entering a group: what is linked to the group node's input pin.
class Texture_group_input_node : public Texture_group_interface_node
{
public:
    Texture_group_input_node();

    // Implements Texture_graph_node
    void evaluate(Texture_graph& graph) override;
    [[nodiscard]] auto get_linked_output  (std::size_t i) const -> Texture_payload override;
    [[nodiscard]] auto compose_input_count() const -> std::size_t override;
    [[nodiscard]] auto compose_input      (std::size_t i) const -> Texture_payload override;

    // Set by the group whose subgraph holds this node; null when the asset is edited on its own.
    void set_group(const Texture_group_node* group, std::size_t input_index);

private:
    const Texture_group_node* m_group      {nullptr};
    std::size_t               m_input_index{0};
};

// The value leaving a group: what is linked to its input.
class Texture_group_output_node : public Texture_group_interface_node
{
public:
    Texture_group_output_node();

    // Implements Texture_graph_node
    void evaluate(Texture_graph& graph) override;

    // The payload the group node forwards from this output.
    [[nodiscard]] auto resolve() const -> Texture_payload;
};

// One pin of a group node: the name and value type of an interface node.
class Texture_group_pin_spec
{
public:
    std::string              name{};
    erhe::texgen::Value_type type{erhe::texgen::Value_type::rgba};
};

// The size exponents of buffer and iteration targets (128 - 2048 pixels).
inline constexpr int texture_group_min_size_exponent = 7;
inline constexpr int texture_group_max_size_exponent = 11;

// A conversion of the value a linked parameter writes (doc/editor/texture_graph.md "Groups"); mmg_convert.py TARGET_MAPS mirrors the names.
enum class Texture_group_target_map : unsigned int
{
    none       = 0,
    pow2       = 1, // a size exponent 7 - 11 to a target size in pixels
    f32_format = 2  // a bool to the target format float32 (true) or float16 (false)
};

// The map of a name ("pow2", "f32_format"); false for an unknown name.
[[nodiscard]] auto texture_group_target_map_from_name(std::string_view name, Texture_group_target_map& out_map) -> bool;
[[nodiscard]] auto texture_group_target_map_name     (Texture_group_target_map map) -> const char*;
// The value written to a target with the map; false when the value is not of the map's input kind.
[[nodiscard]] auto apply_texture_group_target_map    (Texture_group_target_map map, const nlohmann::json& value, nlohmann::json& out_value) -> bool;

// Reads the kind a linked parameter states (kind bool, float or size; default; min and max for float and size)
// into out_statement, null when the entry states none; returns the reason when the statement is malformed.
[[nodiscard]] auto read_texture_group_parameter_statement(const nlohmann::json& entry, nlohmann::json& out_statement) -> std::string;

class Texture_group_parameter_target
{
public:
    std::size_t              node{0};      // index into the asset's nodes
    std::string              parameter{};
    Texture_group_target_map map{Texture_group_target_map::none};
};

class Texture_group_configuration_value
{
public:
    std::size_t    node{0};
    std::string    parameter{};
    nlohmann::json value{};
};

class Texture_group_configuration
{
public:
    std::string                                    label{};
    std::vector<Texture_group_configuration_value> values{};
};

enum class Texture_group_parameter_kind : unsigned int
{
    linked        = 0,
    configuration = 1
};

// One exposed parameter of a group asset (doc/editor/texture_graph.md "Groups").
class Texture_group_parameter
{
public:
    std::string                                         name{};
    std::string                                         label{};
    Texture_group_parameter_kind                        kind{Texture_group_parameter_kind::linked};
    std::vector<Texture_group_parameter_target>         targets{};
    std::vector<Texture_group_configuration>            configurations{};
    std::vector<std::string>                            configuration_labels{};
    nlohmann::json                                      value{};
    // The asset's own kind, default and range ({kind, default, min, max}); null when the first target gives them.
    nlohmann::json                                      statement{};
    // The first target's descriptor parameter, relabeled; empty when that target has no descriptor.
    std::optional<erhe::texgen::Parameter_descriptor>   widget{};
    std::size_t                                         widget_parameter_index{0};
};

enum class Texture_group_state : unsigned int
{
    empty  = 0, // no asset path
    loaded = 1,
    failed = 2
};

// Reads a group asset file; returns false with the reason in out_error.
[[nodiscard]] auto read_texture_group_asset_file(const std::filesystem::path& path, nlohmann::json& out_root, std::string& out_error) -> bool;

// The key naming the asset at path in the nesting guard: its weakly canonical path.
[[nodiscard]] auto texture_group_asset_key(const std::string& path) -> std::string;

// Reads an asset's graph into graph_texture with asset_key on the nesting guard's stack; an embedded asset
// (embedded_asset non-null) resolves its nodes in the entries the group names.
[[nodiscard]] auto read_texture_group_asset_graph(Graph_texture& graph_texture, const nlohmann::json& root, const std::string& asset_key, App_context& context, const Embedded_group* embedded_asset) -> bool;

// The nesting guard key of an embedded asset: its name and its table's entry, so an equal name in another table differs.
[[nodiscard]] auto embedded_group_guard_key(const Embedded_group& entry) -> std::string;

// A group asset read and checked, not yet applied to a group node.
class Texture_group_prepared_asset
{
public:
    std::shared_ptr<Graph_texture>          subgraph;
    std::vector<Texture_group_input_node*>  input_nodes;
    std::vector<Texture_group_output_node*> output_nodes;
    std::vector<Texture_group_pin_spec>     input_specs;
    std::vector<Texture_group_pin_spec>     output_specs;
    std::vector<Texture_group_parameter>    parameters;
    bool                                    same_pins{false};
};

// Which inner targets of a group render.
enum class Texture_render_scope : unsigned int
{
    all         = 0,
    bake_inputs = 1 // those marked by Texture_graph_node::mark_bake_input()
};

// A node group: a group asset loaded into a private subgraph, whose interface nodes are this node's pins.
class Texture_group_node : public Texture_graph_node
{
public:
    // Renders the inner targets a bake samples, without this node's thumbnail: the group of a graph no window shows.
    void render_bake_inputs(App_context& context, Texture_renderer& renderer);

    explicit Texture_group_node(App_context& context);
    ~Texture_group_node() noexcept override;

    // Implements Texture_graph_node
    void evaluate             (Texture_graph& graph) override;
    void imgui                () override;
    void render_products      (App_context& context, Texture_renderer& renderer) override;
    void write_parameters     (nlohmann::json& out) const override;
    void read_parameters      (const nlohmann::json& in) override;
    void on_inner_change      () override;
    void on_removed_from_graph() override;
    void release_intermediates() override;
    void collect_textures     (Texture_graph_textures& out) const override;
    [[nodiscard]] auto has_run_in_progress() const -> bool override;
    void set_item_host        (erhe::Item_host* item_host) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    // An exposed parameter is the source of a reference {../<name>} of an inner node (doc/editor/texture_graph.md "Parameter expressions").
    [[nodiscard]] auto resolve_expression_source(std::string_view property_name) const -> erhe::property::Expression_source override;
    [[nodiscard]] auto get_linked_output(std::size_t i) const -> Texture_payload override;
    [[nodiscard]] auto forwards_outputs () const -> bool override;
    [[nodiscard]] auto exports_input    () const -> bool override;

    // Loads a group asset from its JSON; asset_key names it in the nesting guard and the log.
    void load_asset(const nlohmann::json& root, const std::string& asset_key, const nlohmann::json& saved_interface);

    // Makes this node an instance of a library group and loads its asset; called once, by the factory.
    void set_library_entry(const Texture_group_library_entry& entry);

    // Makes this node an instance of an embedded group of its graph and loads its asset; called once, by the factory.
    void set_embedded_group(const std::shared_ptr<const Embedded_group>& entry);

    // Makes this node a failed stand-in for a saved library group whose type the library lacks; called once, by graph load.
    void set_missing_library_type(std::string&& error);

    // Loads a changed asset again, keeping the values of parameters it still has; a refused asset leaves the node as it was and the reason is returned.
    [[nodiscard]] auto reload_asset(const nlohmann::json& root, const std::string& asset_key) -> std::string;

    // An embedded group takes the entry that replaced its own (an edit saved into the table): its type becomes the
    // entry's name and it reloads as reload_asset(); a refused asset leaves the node with its previous entry.
    [[nodiscard]] auto replace_embedded_group(const std::shared_ptr<const Embedded_group>& entry) -> std::string;

    // Renders the subgraph's buffers and iteration zones that need it, a nested group's before later ones.
    void render_inner_targets(App_context& context, Texture_renderer& renderer, Texture_render_scope scope);
    // Requests the programs render_inner_targets() needs.
    [[nodiscard]] auto request_inner_programs(Texture_renderer& renderer, Texture_render_scope scope) -> Texture_program_state;

    [[nodiscard]] auto get_state     () const -> Texture_group_state;
    [[nodiscard]] auto get_error     () const -> const std::string&;
    [[nodiscard]] auto get_path      () const -> const std::string&;
    [[nodiscard]] auto get_asset_key () const -> const std::string&;
    [[nodiscard]] auto get_parameters() const -> const std::vector<Texture_group_parameter>&;
    [[nodiscard]] auto get_subgraph  () const -> const std::shared_ptr<Graph_texture>&;
    [[nodiscard]] auto get_input_nodes() const -> const std::vector<Texture_group_input_node*>&;
    [[nodiscard]] auto get_output_nodes() const -> const std::vector<Texture_group_output_node*>&;
    // The library entry of a library group, nullptr for a group that references an asset by its path.
    [[nodiscard]] auto get_library_entry() const -> const Texture_group_library_entry*;
    // The table entry of an embedded group, null for a library or path group.
    [[nodiscard]] auto get_embedded_group() const -> const std::shared_ptr<const Embedded_group>&;

protected:
    void on_dirty() override;

private:
    void load_path         (const nlohmann::json& saved_interface);
    void fail              (std::string&& error, const nlohmann::json& saved_interface);
    void apply_saved_interface(const nlohmann::json& saved_interface);
    void release_subgraph  ();
    [[nodiscard]] auto prepare_asset(const nlohmann::json& root, const std::string& asset_key, Texture_group_prepared_asset& out) const -> std::string;
    void commit_asset      (Texture_group_prepared_asset&& prepared, const std::string& asset_key);
    void set_interface_pins(const std::vector<Texture_group_pin_spec>& inputs, const std::vector<Texture_group_pin_spec>& outputs);
    void set_parameter_value(Texture_group_parameter& parameter, const nlohmann::json& value);
    [[nodiscard]] auto parameter_value_refusal(const Texture_group_parameter& parameter, const nlohmann::json& value) const -> std::string;
    [[nodiscard]] auto saved_interface_mismatch(const nlohmann::json& saved_interface, const std::vector<Texture_group_pin_spec>& inputs, const std::vector<Texture_group_pin_spec>& outputs) const -> std::string;
    void apply_failed_values();
    void make_parameter_sources();
    void update_parameter_source(const Texture_group_parameter& parameter);
    // The subgraph's expressions resolve ".." to this group once it holds the subgraph.
    void resolve_inner_expressions();
    [[nodiscard]] auto write_interface() const -> nlohmann::json;

    App_context&                            m_context;
    const Texture_group_library_entry*      m_library{nullptr};
    bool                                    m_missing_library_type{false};
    std::shared_ptr<const Embedded_group>   m_embedded;
    // Exposed parameter values the group holds while it is failed, written back by a save.
    nlohmann::json                          m_failed_values = nlohmann::json::object();
    std::string                             m_path;
    std::string                             m_path_edit;
    std::string                             m_asset_key;
    std::string                             m_error;
    Texture_group_state                     m_state{Texture_group_state::empty};
    std::shared_ptr<Graph_texture>          m_subgraph;
    std::vector<Texture_group_input_node*>  m_input_nodes;
    std::vector<Texture_group_output_node*> m_output_nodes;
    std::vector<Texture_group_parameter>    m_parameters;
    // One per exposed parameter with a number value, rebuilt with the subgraph.
    std::vector<std::unique_ptr<Texture_group_parameter_source>> m_parameter_sources;
    bool                                    m_inputs_dirty{true};
};

} // namespace editor
