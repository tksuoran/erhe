#include "texture_graph/material_maker_import_structure.hpp"
#include "texture_graph/material_maker_import.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace editor {

auto material_maker_number(const nlohmann::json& object, const char* key, const double fallback) -> double
{
    if (!object.is_object()) {
        return fallback;
    }
    const nlohmann::json::const_iterator i = object.find(key);
    if ((i == object.end()) || !i->is_number()) {
        return fallback;
    }
    const double value = i->get<double>();
    return std::isfinite(value) ? value : fallback; // a value built through the JSON API may be infinite
}

auto truncate_material_maker_text(std::string text, const std::size_t max_bytes) -> std::string
{
    if (text.size() <= max_bytes) {
        return text;
    }
    std::size_t end = (max_bytes > 3) ? (max_bytes - 3) : 0;
    // Back up over UTF-8 continuation bytes so the cut lands on a code point boundary.
    while ((end > 0) && ((static_cast<unsigned char>(text[end]) & 0xc0u) == 0x80u)) {
        --end;
    }
    text.resize(end);
    text += "...";
    return text;
}

auto material_maker_string(const nlohmann::json& object, const char* key, const char* fallback) -> std::string
{
    if (!object.is_object()) {
        return fallback;
    }
    const nlohmann::json::const_iterator i = object.find(key);
    return ((i != object.end()) && i->is_string()) ? i->get<std::string>() : std::string{fallback};
}

auto read_material_maker_port(const nlohmann::json& object, const char* key, int& out) -> bool
{
    if (!object.is_object()) {
        return false;
    }
    const nlohmann::json::const_iterator i = object.find(key);
    if ((i == object.end()) || !i->is_number()) {
        return false;
    }
    const double value = i->get<double>();
    if (!(value >= 0.0) || (value > 65535.0) || (std::floor(value) != value)) {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

auto material_maker_own_seed(const nlohmann::json& node) -> double
{
    // gen_base.gd MAX_SEED: seed_int is the seed in [0, 1) times this.
    constexpr double max_seed = 4294967296.0;
    if (!node.is_object()) {
        return 0.0;
    }
    if (node.contains("seed_int") && node["seed_int"].is_number()) {
        return node["seed_int"].get<double>() / max_seed;
    }
    if (node.contains("seed") && node["seed"].is_number()) {
        return node["seed"].get<double>();
    }
    if (node.contains("seed_value") && node["seed_value"].is_number()) {
        return node["seed_value"].get<double>();
    }
    const nlohmann::json position = node.value("node_position", nlohmann::json::object());
    const double x = std::clamp(material_maker_number(position, "x", 0.0), -1.0e9, 1.0e9);
    const double y = std::clamp(material_maker_number(position, "y", 0.0), -1.0e9, 1.0e9);
    // get_seed_from_position(): % truncates toward zero, as in GDScript; 64-bit wrapping as GDScript's int.
    const std::uint64_t product = static_cast<std::uint64_t>(static_cast<std::int64_t>(x)) * std::uint64_t{0x1f1f1f1f};
    const std::int64_t  mixed   = static_cast<std::int64_t>(product ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(y)));
    return static_cast<double>(mixed % 65536);
}

namespace {

// Inline graphs nested deeper than this are left out as malformed.
constexpr std::size_t c_max_graph_depth = 32;

constexpr std::size_t c_no_level = std::numeric_limits<std::size_t>::max();

// gen_base.gd _deserialize(): seed_locked as saved, forced on by seed_value, off for a seed taken from the position.
[[nodiscard]] auto is_seed_locked(const nlohmann::json& node) -> bool
{
    if (!node.is_object()) {
        return false;
    }
    const bool has_seed = (node.contains("seed_int") && node["seed_int"].is_number()) || (node.contains("seed") && node["seed"].is_number());
    if (has_seed) {
        return node.contains("seed_locked") && node["seed_locked"].is_boolean() && node["seed_locked"].get<bool>();
    }
    return node.contains("seed_value") && node["seed_value"].is_number();
}

[[nodiscard]] auto is_inline_graph(const nlohmann::json& node) -> bool
{
    const bool material = node.contains("shader_model") && node["shader_model"].is_object() && node["shader_model"].contains("preview_shader");
    return !material && (node.contains("nodes") || node.contains("connections"));
}

// "$name" alone, the form of a named parameter reference.
[[nodiscard]] auto named_reference(const nlohmann::json& value) -> std::string
{
    if (!value.is_string()) {
        return {};
    }
    const std::string& text = value.get_ref<const std::string&>();
    const std::size_t begin = text.find_first_not_of(" \t");
    const std::size_t end   = text.find_last_not_of(" \t");
    if ((begin == std::string::npos) || (text[begin] != '$') || (end <= begin)) {
        return {};
    }
    const std::string name = text.substr(begin + 1, end - begin);
    const bool identifier = std::all_of(name.begin(), name.end(), [](const char c) {
        return ((c >= 'a') && (c <= 'z')) || ((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')) || (c == '_');
    });
    return identifier ? name : std::string{};
}

// The kept graph being converted (its interface is its group node's parameters), or any other graph level.
enum class Level_role : unsigned int
{
    converted_group,
    other
};

enum class Level_node_kind : unsigned int
{
    real,       // becomes a flat node
    graph,      // an inline graph: its outputs forward from its gen_outputs
    inputs,     // gen_inputs: its outputs forward from the enclosing graph node's inputs
    outputs,    // gen_outputs: consumed through the graph node
    portal_in,  // consumed through the portal_out of the same link
    portal_out, // forwards from the portal_in of the same link
    absorbed    // remote, another ios: no outputs
};

class Level_node
{
public:
    Level_node_kind kind {Level_node_kind::real};
    std::size_t     level{0};
    std::string     link{};
};

class Level
{
public:
    std::string                           prefix;     // "" or "<graph path>/"
    std::string                           graph_name; // the full name of the graph node, empty for the root
    std::size_t                           parent{c_no_level};
    double                                seed  {0.0};
    double                                x     {0.0};
    double                                y     {0.0};
    std::map<std::string, nlohmann::json> named_values{}; // the remote's values, then the graph node's parameters
    std::map<std::pair<std::string, std::string>, nlohmann::json> linked_values{}; // (node, parameter) -> a linked_control's value
    nlohmann::json                        overrides = nlohmann::json::object(); // the graph node's parameters the enclosing linked_controls set
    std::shared_ptr<const Material_maker_name_scope> scope{};
};

class Resolved
{
public:
    enum class Status : unsigned int { node, unlinked, dangling };
    Status      status{Status::dangling};
    std::string name{};
    int         port{0};
    std::string detail{};
};

class Flattener
{
public:
    Flattener(Material_maker_import_report& report, const Material_maker_flatten_options& options, std::vector<Material_maker_inline_graph>* survey)
        : m_report {report}
        , m_options{options}
        , m_survey {survey}
    {
    }

    auto run(const nlohmann::json& root) -> Material_maker_flat_graph
    {
        Level level{};
        if (m_options.group != nullptr) {
            level.prefix = m_options.group->path + "/";
            level.seed   = m_options.group->seed;
        } else {
            level.seed = material_maker_own_seed(root);
        }
        m_levels.push_back(std::move(level));
        walk(0, root, (m_options.group != nullptr) ? m_options.group->depth : 0); // the converted graph's depth in the file
        link();
        return std::move(m_result);
    }

private:
    void walk(const std::size_t level_index, const nlohmann::json& graph, const std::size_t depth)
    {
        const nlohmann::json& nodes = graph["nodes"];
        m_report.source_node_count += nodes.size();
        const std::string prefix = m_levels[level_index].prefix;

        // First the remotes and the graph node's own parameters, which the nodes' "$name" values read.
        for (const nlohmann::json& node : nodes) {
            if (node.is_object() && (node.contains("widgets") || (material_maker_string(node, "type", "") == "remote")) && node.contains("parameters") && node["parameters"].is_object()) {
                for (const auto& [key, value] : node["parameters"].items()) {
                    m_levels[level_index].named_values[key] = value;
                }
            }
        }
        // The kept graph being converted takes its values as resolved in its enclosing graph.
        const bool       converted_group = (level_index == 0) && (m_options.group != nullptr);
        const Level_role role            = converted_group ? Level_role::converted_group : Level_role::other;
        nlohmann::json graph_parameters = converted_group ? m_options.group->parameters : graph.value("parameters", nlohmann::json{});
        if (!graph_parameters.is_object()) {
            graph_parameters = nlohmann::json::object();
        }
        for (const auto& [key, value] : m_levels[level_index].overrides.items()) {
            graph_parameters[key] = value;
        }
        for (const auto& [key, value] : graph_parameters.items()) {
            m_levels[level_index].named_values[key] = value;
        }
        // A widget without a value takes its default (gen_remote.gd), as material_maker_widget_values() reads it.
        const nlohmann::json widget_values = material_maker_widget_values(graph);
        for (const auto& [key, value] : widget_values.items()) {
            m_levels[level_index].named_values.emplace(key, value);
        }
        read_linked_controls(level_index, nodes, graph_parameters, role);
        std::shared_ptr<Material_maker_name_scope> scope = std::make_shared<Material_maker_name_scope>();
        scope->named_values    = m_levels[level_index].named_values;
        scope->parent          = (m_levels[level_index].parent != c_no_level) ? m_levels[m_levels[level_index].parent].scope : nullptr;
        scope->converted_group = converted_group;
        m_levels[level_index].scope = std::move(scope);

        for (const nlohmann::json& node : nodes) {
            if (!node.is_object() || !node.contains("name") || !node["name"].is_string()) {
                m_result.nodes.push_back(Material_maker_flat_node{.json = node}); // the importer reports it
                continue;
            }
            const std::string full_name = prefix + node["name"].get<std::string>();
            const bool first = !m_nodes.contains(full_name);
            const std::string type = material_maker_string(node, "type", "");
            Level_node level_node{.level = level_index};
            if (is_inline_graph(node)) {
                const bool well_formed =
                    node.contains("nodes") && node["nodes"].is_array() &&
                    (!node.contains("connections") || node["connections"].is_array() || node["connections"].is_object());
                const std::map<const nlohmann::json*, std::string>::const_iterator kept = m_options.kept_groups.find(&node);
                if (first && well_formed && (kept != m_options.kept_groups.end())) {
                    m_nodes.emplace(full_name, level_node);
                    nlohmann::json shell = node;
                    shell.erase("nodes");
                    shell.erase("connections");
                    shell["parameters"] = material_maker_widget_values(node);
                    Material_maker_flat_node flat_node{.name = full_name, .json = {}};
                    flat_node.json       = flat_json(level_index, shell, full_name, flat_node.group_references);
                    flat_node.role       = Material_maker_flat_role::group;
                    flat_node.scope      = m_levels[level_index].scope;
                    flat_node.group_type = kept->second;
                    flat_node.group_json = &node;
                    m_result.nodes.push_back(std::move(flat_node));
                    continue;
                }
                if (first && well_formed && (depth < c_max_graph_depth)) {
                    level_node.kind = Level_node_kind::graph;
                    m_nodes.emplace(full_name, level_node);
                    walk(add_level(level_index, full_name, node), node, depth + 1);
                    continue;
                }
                // The importer leaves a malformed or too deep inline graph out.
            } else if (node.contains("widgets") || (type == "remote")) {
                level_node.kind = Level_node_kind::absorbed;
            } else if (type == "ios") {
                const std::string name = node["name"].get<std::string>();
                level_node.kind = (name == "gen_inputs") ? Level_node_kind::inputs : (name == "gen_outputs") ? Level_node_kind::outputs : Level_node_kind::absorbed;
                if (first && (level_index == 0) && (m_options.group != nullptr) && (level_node.kind != Level_node_kind::absorbed)) {
                    add_port_nodes(node, prefix, level_node.kind);
                }
            } else if (type == "portal") {
                level_node.kind = (material_maker_number(node, "io", 0.0) == 1.0) ? Level_node_kind::portal_out : Level_node_kind::portal_in;
                level_node.link = material_maker_string(node.value("parameters", nlohmann::json::object()), "link", "aperture_1");
                if (first && (level_node.kind == Level_node_kind::portal_in)) {
                    m_portal_inputs.emplace(std::make_pair(level_index, level_node.link), full_name); // the first one wins
                }
            }
            if (first) {
                m_nodes.emplace(full_name, level_node);
            }
            if (level_node.kind == Level_node_kind::real) {
                // A later node of a taken name (an inline graph's too) is left out: links by that name reach the first.
                Material_maker_flat_node flat_node{
                    .name      = full_name,
                    .json      = {},
                    .malformed = first ? std::string{} : std::string{"another node has the same name"}
                };
                flat_node.json  = flat_json(level_index, node, full_name, flat_node.group_references);
                flat_node.scope = m_levels[level_index].scope;
                m_result.nodes.push_back(std::move(flat_node));
            }
        }
        read_connections(level_index, graph);
    }

    // gen_remote.gd set_parameter(): a linked_control writes its value to each linked widget when the graph loads.
    // The converted kept graph's own interface is its group node's parameters instead.
    void read_linked_controls(const std::size_t level_index, const nlohmann::json& nodes, const nlohmann::json& graph_parameters, const Level_role role)
    {
        for (const nlohmann::json& node : nodes) {
            if (!node.is_object() || !node.contains("widgets") || !node["widgets"].is_array()) {
                continue;
            }
            const bool interface = (material_maker_string(node, "name", "") == "gen_parameters");
            if (interface && (role == Level_role::converted_group)) {
                continue;
            }
            const nlohmann::json remote_values = node.value("parameters", nlohmann::json::object());
            for (const nlohmann::json& widget : node["widgets"]) {
                if (material_maker_string(widget, "type", "") != "linked_control") {
                    continue;
                }
                const std::string name = material_maker_string(widget, "name", "");
                const nlohmann::json* value =
                    (interface && graph_parameters.contains(name))                 ? &graph_parameters[name] :
                    (remote_values.is_object() && remote_values.contains(name))   ? &remote_values[name] :
                    (interface && widget.is_object() && widget.contains("default")) ? &widget["default"] : nullptr;
                if (value == nullptr) {
                    continue;
                }
                for (const nlohmann::json& reference : widget.value("linked_widgets", nlohmann::json::array())) {
                    const std::string target_node   = material_maker_string(reference, "node", "");
                    const std::string target_widget = material_maker_string(reference, "widget", "");
                    if (!target_node.empty() && !target_widget.empty()) {
                        m_levels[level_index].linked_values[std::make_pair(target_node, target_widget)] = *value;
                    }
                }
            }
        }
    }

    auto add_level(const std::size_t parent, const std::string& graph_name, const nlohmann::json& graph) -> std::size_t
    {
        const Level& parent_level = m_levels[parent];
        const nlohmann::json position = graph.value("node_position", nlohmann::json::object());
        Level level{
            .prefix     = graph_name + "/",
            .graph_name = graph_name,
            .parent     = parent,
            .seed       = material_maker_own_seed(graph) + (is_seed_locked(graph) ? 0.0 : parent_level.seed),
            .x          = parent_level.x + material_maker_number(position, "x", 0.0),
            .y          = parent_level.y + material_maker_number(position, "y", 0.0)
        };
        const std::string short_name = material_maker_string(graph, "name", "");
        for (const auto& [target, value] : parent_level.linked_values) {
            if (target.first == short_name) {
                level.overrides[target.second] = value;
            }
        }
        m_levels.push_back(std::move(level));
        if (m_survey != nullptr) {
            Material_maker_inline_graph record{
                .json   = &graph,
                .path   = graph_name,
                .parent = (parent == 0) ? material_maker_no_graph : (parent - 1),
                .depth  = (parent == 0) ? std::size_t{1} : ((*m_survey)[parent - 1].depth + 1),
                .seed   = m_levels.back().seed
            };
            nlohmann::json values = material_maker_widget_values(graph);
            for (const auto& [key, value] : m_levels.back().overrides.items()) {
                values[key] = value;
            }
            for (const auto& [key, value] : values.items()) {
                record.parameters[key] = resolve_named(parent, value, nullptr);
            }
            m_survey->push_back(std::move(record)); // level i is survey entry i - 1
        }
        return m_levels.size() - 1;
    }

    // One flat node per port of the converted graph's gen_inputs or gen_outputs.
    void add_port_nodes(const nlohmann::json& ios, const std::string& prefix, const Level_node_kind kind)
    {
        const bool                     inputs = (kind == Level_node_kind::inputs);
        const Material_maker_flat_role role   = inputs ? Material_maker_flat_role::group_input : Material_maker_flat_role::group_output;
        const nlohmann::json           ports  = ios.value("ports", nlohmann::json::array());
        const nlohmann::json           position = ios.value("node_position", nlohmann::json::object());
        std::size_t& count = inputs ? m_group_input_count : m_group_output_count;
        count = ports.is_array() ? ports.size() : 0;
        for (std::size_t i = 0; i < count; ++i) {
            const std::string name = material_maker_port_node_name(prefix, role, i);
            m_result.nodes.push_back(Material_maker_flat_node{
                .name = name,
                .json = {
                    {"name", name},
                    {"type", "ios"},
                    {"parameters", {
                        {"name",  material_maker_string(ports[i], "name", "")},
                        {"type",  material_maker_string(ports[i], "type", "")},
                        {"order", i}
                    }},
                    {"node_position", {
                        {"x", material_maker_number(position, "x", 0.0)},
                        {"y", material_maker_number(position, "y", 0.0) + (60.0 * static_cast<double>(i))}
                    }}
                },
                .role = role
            });
        }
    }

    // A "$name" value: the named parameter of the enclosing graph, whose value may itself name one a level up.
    // out_root_name (optional) gets the name found in the root level's named values.
    [[nodiscard]] auto resolve_named(std::size_t level_index, const nlohmann::json& value, std::string* out_root_name) const -> nlohmann::json
    {
        std::string name = named_reference(value);
        nlohmann::json result = value;
        while (!name.empty() && (level_index != c_no_level)) {
            const Level& level = m_levels[level_index];
            const std::map<std::string, nlohmann::json>::const_iterator i = level.named_values.find(name);
            if (i == level.named_values.end()) {
                break;
            }
            if ((level_index == 0) && (out_root_name != nullptr)) {
                *out_root_name = name;
            }
            result      = i->second;
            name        = named_reference(result);
            level_index = level.parent;
        }
        return result;
    }

    [[nodiscard]] auto flat_json(
        const std::size_t                   level_index,
        const nlohmann::json&               node,
        const std::string&                  full_name,
        std::map<std::string, std::string>& out_group_references
    ) const -> nlohmann::json
    {
        const Level& level = m_levels[level_index];
        nlohmann::json json = node;
        json["name"] = full_name;
        const std::string short_name = material_maker_string(node, "name", "");
        for (const auto& [target, value] : level.linked_values) {
            if ((target.first == short_name) && (!json.contains("parameters") || json["parameters"].is_object())) {
                json["parameters"][target.second] = value;
            }
        }
        if (json.contains("parameters") && json["parameters"].is_object()) {
            for (auto& [key, value] : json["parameters"].items()) {
                std::string root_name;
                value = resolve_named(level_index, value, (m_options.group != nullptr) ? &root_name : nullptr);
                if (!root_name.empty()) {
                    out_group_references[key] = root_name;
                }
            }
        }
        json["seed"] = material_maker_own_seed(node) + (is_seed_locked(node) ? 0.0 : level.seed);
        json.erase("seed_int");
        json.erase("seed_value");
        if (level_index != 0) {
            const nlohmann::json position = node.value("node_position", nlohmann::json::object());
            json["node_position"] = {
                {"x", level.x + material_maker_number(position, "x", 0.0)},
                {"y", level.y + material_maker_number(position, "y", 0.0)}
            };
        }
        return json;
    }

    void read_connections(const std::size_t level_index, const nlohmann::json& graph)
    {
        const std::string prefix = m_levels[level_index].prefix;
        std::vector<nlohmann::json> connections;
        if (graph.contains("connections") && graph["connections"].is_array()) {
            connections.assign(graph["connections"].begin(), graph["connections"].end());
        } else if (graph.contains("connections") && graph["connections"].is_object()) {
            // gen_graph.gd connections_from_compact(): { to: { "<to_port>": { node, port } } }
            for (const auto& [to, ports] : graph["connections"].items()) {
                if (!ports.is_object()) {
                    connections.push_back(ports);
                    continue;
                }
                for (const auto& [port, from] : ports.items()) {
                    int to_port = -1;
                    const bool numeric = !port.empty() && std::all_of(port.begin(), port.end(), [](const char c) { return (c >= '0') && (c <= '9'); }) && (port.size() < 6);
                    if (numeric) {
                        to_port = std::stoi(port);
                    }
                    connections.push_back({
                        {"from", from.is_object() ? from.value("node", nlohmann::json{}) : nlohmann::json{}},
                        {"from_port", from.is_object() ? from.value("port", nlohmann::json{}) : nlohmann::json{}},
                        {"to", to},
                        {"to_port", (to_port >= 0) ? nlohmann::json(to_port) : nlohmann::json(port)}
                    });
                }
            }
        }
        m_report.source_link_count += connections.size();
        for (const nlohmann::json& json : connections) {
            Material_maker_connection connection{};
            const bool valid =
                json.is_object() &&
                json.contains("from") && json["from"].is_string() &&
                json.contains("to")   && json["to"].is_string() &&
                read_material_maker_port(json, "from_port", connection.from_port) &&
                read_material_maker_port(json, "to_port",   connection.to_port);
            if (!valid) {
                m_report.left_out_links.push_back(Material_maker_left_out_link{
                    .reason = Material_maker_link_reason::malformed, .detail = fmt::format("connection {} in '{}'", truncate_material_maker_text(json.dump(), 60), prefix)
                });
                continue;
            }
            connection.from = prefix + json["from"].get<std::string>();
            connection.to   = prefix + json["to"].get<std::string>();
            m_incoming.emplace(std::make_pair(connection.to, connection.to_port), m_connections.size()); // the first one wins
            m_connections.push_back(std::move(connection));
        }
    }

    [[nodiscard]] auto incoming(const std::string& to, const int port) const -> const Material_maker_connection*
    {
        const std::map<std::pair<std::string, int>, std::size_t>::const_iterator i = m_incoming.find(std::make_pair(to, port));
        return (i == m_incoming.end()) ? nullptr : &m_connections[i->second];
    }

    // One step from an output towards its flat producer; nullopt: the step continues at out_name, out_port.
    [[nodiscard]] auto resolve_step(const std::string& name, const int port, std::string& out_name, int& out_port) const -> std::optional<Resolved>
    {
        const std::map<std::string, Level_node>::const_iterator i = m_nodes.find(name);
        if (i == m_nodes.end()) {
            return Resolved{.status = Resolved::Status::dangling, .detail = fmt::format("no node '{}'", name)};
        }
        const Level_node& node = i->second;
        const Material_maker_connection* upstream = nullptr;
        switch (node.kind) {
            case Level_node_kind::real: {
                return Resolved{.status = Resolved::Status::node, .name = name, .port = port};
            }
            case Level_node_kind::graph: {
                upstream = incoming(name + "/gen_outputs", port);
                break;
            }
            case Level_node_kind::inputs: {
                if ((node.level == 0) && (m_options.group != nullptr)) {
                    if (static_cast<std::size_t>(port) >= m_group_input_count) {
                        return Resolved{.status = Resolved::Status::dangling, .detail = fmt::format("'{}' has no port {}", name, port)};
                    }
                    return Resolved{.status = Resolved::Status::node, .name = material_maker_port_node_name(m_levels[0].prefix, Material_maker_flat_role::group_input, static_cast<std::size_t>(port)), .port = 0};
                }
                const std::string& graph_name = m_levels[node.level].graph_name;
                upstream = graph_name.empty() ? nullptr : incoming(graph_name, port);
                break;
            }
            case Level_node_kind::portal_out: {
                const std::map<std::pair<std::size_t, std::string>, std::string>::const_iterator portal = m_portal_inputs.find(std::make_pair(node.level, node.link));
                upstream = ((port != 0) || (portal == m_portal_inputs.end())) ? nullptr : incoming(portal->second, 0);
                break;
            }
            default: {
                return Resolved{.status = Resolved::Status::dangling, .detail = fmt::format("'{}' has no outputs", name)};
            }
        }
        if (upstream == nullptr) {
            return Resolved{.status = Resolved::Status::unlinked}; // the consumer reads its default
        }
        out_name = upstream->from;
        out_port = upstream->from_port;
        return std::nullopt;
    }

    // The flat producer of an output, through graph boundaries and portals. Each forwarding output is walked once
    // over all calls: the result is kept for every output on the way.
    [[nodiscard]] auto resolve(const std::string& name, const int port) -> Resolved
    {
        using Key = std::pair<std::string, int>;
        std::vector<Key>& path = m_resolve_path;
        path.clear();
        Key key{name, port};
        Resolved result;
        for (;;) {
            const std::map<Key, Resolved>::const_iterator known = m_resolved.find(key);
            if (known != m_resolved.end()) {
                result = known->second;
                break;
            }
            if (!m_resolving.insert(key).second) {
                result = Resolved{.status = Resolved::Status::dangling, .detail = "the link runs in a cycle through group boundaries"};
                break;
            }
            path.push_back(key);
            Key next;
            const std::optional<Resolved> end = resolve_step(key.first, key.second, next.first, next.second);
            if (end.has_value()) {
                result = end.value();
                break;
            }
            key = std::move(next);
        }
        for (const Key& on_path : path) {
            m_resolving.erase(on_path);
            m_resolved.emplace(on_path, result);
        }
        return result;
    }

    void link()
    {
        for (const Material_maker_connection& connection : m_connections) {
            const std::map<std::string, Level_node>::const_iterator sink = m_nodes.find(connection.to);
            const bool group_output =
                (m_options.group != nullptr) && (sink != m_nodes.end()) && (sink->second.kind == Level_node_kind::outputs) && (sink->second.level == 0);
            if ((sink != m_nodes.end()) && (sink->second.kind != Level_node_kind::real) && !group_output) {
                continue; // forwarded: the consumers behind it link to the producer
            }
            if (sink == m_nodes.end()) {
                m_result.connections.push_back(connection); // the importer reports the missing sink
                continue;
            }
            const Resolved source = resolve(connection.from, connection.from_port);
            if (source.status == Resolved::Status::unlinked) {
                continue;
            }
            if (source.status == Resolved::Status::dangling) {
                m_report.left_out_links.push_back(Material_maker_left_out_link{
                    .from = connection.from, .from_port = connection.from_port, .to = connection.to, .to_port = connection.to_port,
                    .reason = Material_maker_link_reason::dangling, .detail = source.detail
                });
                continue;
            }
            if (group_output) {
                if (incoming(connection.to, connection.to_port) != &connection) {
                    continue; // a port takes its first link, as the flattened graph does
                }
                if (static_cast<std::size_t>(connection.to_port) >= m_group_output_count) {
                    m_report.left_out_links.push_back(Material_maker_left_out_link{
                        .from = connection.from, .from_port = connection.from_port, .to = connection.to, .to_port = connection.to_port,
                        .reason = Material_maker_link_reason::dangling, .detail = fmt::format("'{}' has no port {}", connection.to, connection.to_port)
                    });
                    continue;
                }
                const std::string port_name = material_maker_port_node_name(m_levels[0].prefix, Material_maker_flat_role::group_output, static_cast<std::size_t>(connection.to_port));
                m_result.connections.push_back(Material_maker_connection{.from = source.name, .from_port = source.port, .to = port_name, .to_port = 0});
                continue;
            }
            m_result.connections.push_back(Material_maker_connection{.from = source.name, .from_port = source.port, .to = connection.to, .to_port = connection.to_port});
        }
    }

    Material_maker_import_report&                                 m_report;
    const Material_maker_flatten_options&                         m_options;
    std::vector<Material_maker_inline_graph>*                     m_survey{nullptr};
    std::size_t                                                   m_group_input_count {0};
    std::size_t                                                   m_group_output_count{0};
    Material_maker_flat_graph                                     m_result;
    std::vector<Level>                                            m_levels;
    std::map<std::string, Level_node>                             m_nodes;
    std::vector<Material_maker_connection>                        m_connections;
    std::map<std::pair<std::string, int>, std::size_t>            m_incoming;
    std::map<std::pair<std::size_t, std::string>, std::string>    m_portal_inputs;
    std::map<std::pair<std::string, int>, Resolved>               m_resolved;
    std::set<std::pair<std::string, int>>                         m_resolving;
    std::vector<std::pair<std::string, int>>                      m_resolve_path;
};

} // namespace

auto flatten_material_maker_graph(const nlohmann::json& root, Material_maker_import_report& report) -> Material_maker_flat_graph
{
    const Material_maker_flatten_options options{};
    Flattener flattener{report, options, nullptr};
    return flattener.run(root);
}

auto flatten_material_maker_graph(const nlohmann::json& root, Material_maker_import_report& report, const Material_maker_flatten_options& options) -> Material_maker_flat_graph
{
    Flattener flattener{report, options, nullptr};
    return flattener.run(root);
}

auto survey_material_maker_inline_graphs(const nlohmann::json& root, Material_maker_flat_graph& out_flat) -> std::vector<Material_maker_inline_graph>
{
    Material_maker_import_report           scratch;
    const Material_maker_flatten_options   options{};
    std::vector<Material_maker_inline_graph> survey;
    Flattener flattener{scratch, options, &survey};
    out_flat = flattener.run(root);
    return survey;
}

auto material_maker_widget_values(const nlohmann::json& graph) -> nlohmann::json
{
    nlohmann::json values = (graph.contains("parameters") && graph["parameters"].is_object()) ? graph["parameters"] : nlohmann::json::object();
    if (!graph.contains("nodes") || !graph["nodes"].is_array()) {
        return values;
    }
    for (const nlohmann::json& node : graph["nodes"]) {
        if (!node.is_object() || (material_maker_string(node, "name", "") != "gen_parameters") || !node.contains("widgets") || !node["widgets"].is_array()) {
            continue;
        }
        const nlohmann::json remote = node.value("parameters", nlohmann::json::object());
        for (const nlohmann::json& widget : node["widgets"]) {
            const std::string name = material_maker_string(widget, "name", "");
            if (name.empty() || values.contains(name)) {
                continue;
            }
            if (remote.is_object() && remote.contains(name)) {
                values[name] = remote[name];
            } else if (widget.is_object() && widget.contains("default")) {
                values[name] = widget["default"];
            }
        }
        break;
    }
    return values;
}

auto material_maker_named_reference(const nlohmann::json& value) -> std::string
{
    return named_reference(value);
}

auto material_maker_port_node_name(const std::string& prefix, const Material_maker_flat_role role, const std::size_t port) -> std::string
{
    return fmt::format("{}{}:{}", prefix, (role == Material_maker_flat_role::group_input) ? "gen_inputs" : "gen_outputs", port);
}

} // namespace editor
