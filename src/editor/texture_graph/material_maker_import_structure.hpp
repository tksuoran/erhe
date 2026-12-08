#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace editor {

class Material_maker_import_report;

// The structure of a Material Maker graph flattened into one level
// (doc/plans/material_maker_import.md D3, D4 portal, D5).

class Material_maker_connection
{
public:
    std::string from;
    int         from_port{0};
    std::string to;
    int         to_port{0};
};

// What a flat node stands for: a node of the file, a kept inline graph, or a port of the kept graph being converted.
enum class Material_maker_flat_role : unsigned int
{
    node,
    group,        // a kept inline graph: one group node of type group_type
    group_input,  // a gen_inputs port of the kept graph being converted: one group_input node
    group_output  // a gen_outputs port of the kept graph being converted: one group_output node
};

// The values a formula's $<name> reads (gen_shader.gd get_common_replace_variables()): a graph's remote values and
// parameters, then its enclosing graph's for a value that is itself "$<name>".
class Material_maker_name_scope
{
public:
    std::map<std::string, nlohmann::json>            named_values;
    std::shared_ptr<const Material_maker_name_scope> parent;
    bool                                             converted_group{false}; // the kept graph being converted: its named parameters are the group's
};

// A node of the flattened graph: its JSON with the path name ("<graph>/<node>"), the "$name" parameters resolved
// and "seed" set to the effective seed (its own plus its enclosing graphs' unless seed_locked).
class Material_maker_flat_node
{
public:
    std::string                        name{};
    nlohmann::json                     json;
    std::string                        malformed{}; // non-empty: the importer leaves the node out as malformed with this detail
    Material_maker_flat_role           role{Material_maker_flat_role::node};
    std::string                        group_type{};     // role group
    const nlohmann::json*              group_json{nullptr}; // role group: the inline graph, in the flattened root
    std::map<std::string, std::string> group_references{}; // parameter key -> the converted graph's named parameter its "$name" reads
    std::shared_ptr<const Material_maker_name_scope> scope{}; // of the graph holding the node
};

class Material_maker_flat_graph
{
public:
    std::vector<Material_maker_flat_node>  nodes;
    std::vector<Material_maker_connection> connections; // between flat nodes; inline graphs, ios and portals are gone
};

constexpr std::size_t material_maker_no_graph = std::numeric_limits<std::size_t>::max();

// An inline graph the flattener walks into, in walk order (an enclosing graph before the graphs it holds).
class Material_maker_inline_graph
{
public:
    const nlohmann::json* json  {nullptr}; // into the root passed to survey_material_maker_inline_graphs()
    std::string           path;            // the graph node's full name, "<graph>/<node>"
    std::size_t           parent{material_maker_no_graph};
    std::size_t           depth {1};       // 1 for a graph of the root
    double                seed  {0.0};     // its effective seed, which its unlocked inner seeds add (G3)
    nlohmann::json        parameters = nlohmann::json::object(); // its own, "$name" values resolved in the enclosing graph
};

// The inline graphs flatten_material_maker_graph() walks into, with their seeds and parameter values; out_flat
// gets the flattened graph.
[[nodiscard]] auto survey_material_maker_inline_graphs(const nlohmann::json& root, Material_maker_flat_graph& out_flat) -> std::vector<Material_maker_inline_graph>;

class Material_maker_flatten_options
{
public:
    std::map<const nlohmann::json*, std::string> kept_groups; // inline graphs that stay one group node of this type
    const Material_maker_inline_graph*           group{nullptr}; // root is this kept graph: its ports become group_input / group_output nodes
};

// Flattens the inline graphs of root (a .ptex graph whose 'nodes' is an array) into one level: links through
// gen_inputs, gen_outputs and portal pairs become direct links, and an unlinked group input or portal leaves the
// consumer's input unlinked. Malformed connections and links through a missing node go into the report.
[[nodiscard]] auto flatten_material_maker_graph(const nlohmann::json& root, Material_maker_import_report& report) -> Material_maker_flat_graph;

// As above; the graphs of options.kept_groups stay group nodes, and with options.group the root's gen_inputs and
// gen_outputs ports become flat nodes named "<path>/gen_inputs:<port>" and "<path>/gen_outputs:<port>".
[[nodiscard]] auto flatten_material_maker_graph(
    const nlohmann::json&                 root,
    Material_maker_import_report&         report,
    const Material_maker_flatten_options& options
) -> Material_maker_flat_graph;

// The values of a graph's gen_parameters widgets (gen_remote.gd _enter_tree()): the graph's parameter, else the
// remote's, else the widget's default; only widgets with a value appear.
[[nodiscard]] auto material_maker_widget_values(const nlohmann::json& graph) -> nlohmann::json;

// The name of a value "$name" alone, the form of a named parameter reference; empty for any other value.
[[nodiscard]] auto material_maker_named_reference(const nlohmann::json& value) -> std::string;

// The flat node name of a port of the kept graph being converted.
[[nodiscard]] auto material_maker_port_node_name(const std::string& prefix, Material_maker_flat_role role, std::size_t port) -> std::string;

// gen_base.gd _deserialize(): the seed of a node's own JSON (seed_int / 2^32, seed, seed_value, else from its position).
[[nodiscard]] auto material_maker_own_seed(const nlohmann::json& node) -> double;

// A finite number under key, or fallback when object is not an object or the value is not a finite number.
[[nodiscard]] auto material_maker_number(const nlohmann::json& object, const char* key, double fallback) -> double;

// text cut to at most max_bytes on a UTF-8 code point boundary, with "..." when cut.
[[nodiscard]] auto truncate_material_maker_text(std::string text, std::size_t max_bytes) -> std::string;

// A string under key, or fallback.
[[nodiscard]] auto material_maker_string(const nlohmann::json& object, const char* key, const char* fallback) -> std::string;

// A port index under key: a non-negative integral number.
[[nodiscard]] auto read_material_maker_port(const nlohmann::json& object, const char* key, int& out) -> bool;

} // namespace editor
