#include "texture_graph/texture_group_document.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/texture_graph_node.hpp"

#include <fmt/format.h>

#include <cstdint>
#include <filesystem>

namespace editor {

namespace {

[[nodiscard]] auto read_node_reference(
    const nlohmann::json&                                   reference,
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes,
    std::size_t&                                            out_node_id,
    std::string&                                            out_parameter
) -> std::string
{
    if (!reference.is_object() || !reference.contains("node") || !reference["node"].is_number_integer() || (reference["node"].get<std::int64_t>() < 0) || !reference.contains("parameter") || !reference["parameter"].is_string()) {
        return "a target needs 'node' (an index) and 'parameter'";
    }
    const std::size_t index = reference["node"].get<std::size_t>();
    if (index >= nodes.size()) {
        return fmt::format("node index {} is out of range", index);
    }
    out_node_id   = nodes[index]->get_id();
    out_parameter = reference["parameter"].get<std::string>();
    return {};
}

[[nodiscard]] auto read_parameters(const nlohmann::json& array, const std::vector<std::shared_ptr<Texture_graph_node>>& nodes, std::vector<Texture_group_document_parameter>& out) -> std::string
{
    if (!array.is_array()) {
        return "'parameters' is not an array";
    }
    for (const nlohmann::json& entry : array) {
        if (std::string refusal = get_texture_group_parameter_refusal(entry); !refusal.empty()) {
            return refusal;
        }
        Texture_group_document_parameter parameter{};
        parameter.name  = entry.value("name", std::string{});
        parameter.label = entry.value("label", parameter.name);
        if (entry.contains("targets") && entry["targets"].is_array()) {
            parameter.kind = Texture_group_parameter_kind::linked;
            const std::string statement_error = read_texture_group_parameter_statement(entry, parameter.statement);
            if (!statement_error.empty()) {
                return fmt::format("parameter '{}': {}", parameter.name, statement_error);
            }
            for (const nlohmann::json& target_json : entry["targets"]) {
                Texture_group_document_target target{};
                const std::string error = read_node_reference(target_json, nodes, target.node_id, target.parameter);
                if (!error.empty()) {
                    return fmt::format("parameter '{}': {}", parameter.name, error);
                }
                if (target_json.contains("map") && (!target_json["map"].is_string() || !texture_group_target_map_from_name(target_json["map"].get<std::string>(), target.map))) {
                    return fmt::format("parameter '{}': unknown target map {}", parameter.name, target_json["map"].dump());
                }
                parameter.targets.push_back(std::move(target));
            }
        } else if (entry.contains("configurations") && entry["configurations"].is_array()) {
            parameter.kind          = Texture_group_parameter_kind::configuration;
            parameter.default_index = entry.value("default", 0);
            for (const nlohmann::json& configuration_json : entry["configurations"]) {
                Texture_group_document_configuration configuration{};
                configuration.label = configuration_json.value("label", std::string{});
                for (const nlohmann::json& value_json : configuration_json.value("values", nlohmann::json::array())) {
                    Texture_group_document_value value{};
                    const std::string error = read_node_reference(value_json, nodes, value.node_id, value.parameter);
                    if (!error.empty()) {
                        return fmt::format("parameter '{}': {}", parameter.name, error);
                    }
                    value.value = value_json.contains("value") ? value_json["value"] : nlohmann::json{};
                    configuration.values.push_back(std::move(value));
                }
                parameter.configurations.push_back(std::move(configuration));
            }
        } else {
            return fmt::format("parameter '{}' has neither 'targets' nor 'configurations'", parameter.name);
        }
        out.push_back(std::move(parameter));
    }
    return {};
}

[[nodiscard]] auto read_label(const nlohmann::json& root) -> std::string
{
    const nlohmann::json::const_iterator label = root.find("label");
    return ((label != root.end()) && label->is_string()) ? label->get<std::string>() : std::string{};
}

} // namespace

auto make_texture_group_document(App_context&) -> std::shared_ptr<Texture_group_document>
{
    std::shared_ptr<Texture_group_document> document = std::make_shared<Texture_group_document>();
    document->graph = std::make_shared<Graph_texture>("New group asset");
    return document;
}

auto open_texture_group_document(const std::string& path, App_context& context, std::string& out_error) -> std::shared_ptr<Texture_group_document>
{
    nlohmann::json root;
    if (!read_texture_group_asset_file(std::filesystem::path{path}, root, out_error)) {
        return {};
    }
    std::shared_ptr<Texture_group_document> document = std::make_shared<Texture_group_document>();
    document->graph = std::make_shared<Graph_texture>(std::filesystem::path{path}.filename().string());
    document->path  = path;
    if (!read_texture_group_asset_graph(*document->graph, root, texture_group_asset_key(path), context, nullptr)) {
        out_error = fmt::format("'{}' is not a valid texture graph (the log names the error)", path);
        return {};
    }
    out_error = read_parameters(root.value("parameters", nlohmann::json::array()), document->graph->nodes(), document->parameters);
    if (!out_error.empty()) {
        return {};
    }
    document->label = read_label(root);
    return document;
}

auto open_embedded_texture_group_document(
    const std::shared_ptr<Graph_texture>&        owner,
    const std::shared_ptr<const Embedded_group>& entry,
    App_context&                                 context,
    std::string&                                 out_error
) -> std::shared_ptr<Texture_group_document>
{
    const nlohmann::json& root = entry->asset;
    std::shared_ptr<Texture_group_document> document = std::make_shared<Texture_group_document>();
    document->label    = read_label(root);
    document->graph    = std::make_shared<Graph_texture>(document->label.empty() ? entry->name : document->label);
    document->owner    = owner;
    document->embedded = entry;
    if (!read_texture_group_asset_graph(*document->graph, root, embedded_group_guard_key(*entry), context, entry.get())) {
        out_error = fmt::format("embedded group '{}' is not a valid texture graph (the log names the error)", entry->name);
        return {};
    }
    out_error = read_parameters(root.value("parameters", nlohmann::json::array()), document->graph->nodes(), document->parameters);
    if (!out_error.empty()) {
        return {};
    }
    share_owner_tables(*document, *owner);
    return document;
}

void share_owner_tables(Texture_group_document& document, const Graph_texture& owner)
{
    std::string refusal;
    Embedded_descriptor_table descriptors = document.graph->get_embedded_descriptors();
    for (const std::shared_ptr<const Embedded_descriptor>& descriptor : owner.get_embedded_descriptors().get_entries()) {
        if (!descriptors.find(descriptor->name)) {
            static_cast<void>(descriptors.add(descriptor, refusal));
        }
    }
    Embedded_group_table groups = document.graph->get_embedded_groups();
    for (const std::shared_ptr<const Embedded_group>& group : owner.get_embedded_groups().get_entries()) {
        const bool open_entry = document.embedded && (group->name == document.embedded->name);
        if (!open_entry && !groups.find(group->name) && !descriptors.find(group->name)) {
            static_cast<void>(groups.add(group, refusal));
        }
    }
    document.graph->set_embedded_descriptors(std::move(descriptors));
    document.graph->set_embedded_groups(std::move(groups));
}

auto find_texture_group_document_node(const Texture_group_document& document, const std::size_t node_id) -> std::shared_ptr<Texture_graph_node>
{
    for (const std::shared_ptr<Texture_graph_node>& node : document.graph->nodes()) {
        if (node->get_id() == node_id) {
            return node;
        }
    }
    return {};
}

auto write_texture_group_document(Texture_group_document& document, std::string& out_error) -> nlohmann::json
{
    const std::vector<std::shared_ptr<Texture_graph_node>>& nodes = document.graph->nodes();
    // A target must name a node of the graph and a parameter the node writes.
    const auto write_reference = [&nodes](const std::size_t node_id, const std::string& parameter, nlohmann::json& out, std::string& error) -> bool {
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            if (nodes[i]->get_id() != node_id) {
                continue;
            }
            nlohmann::json node_parameters = nlohmann::json::object();
            nodes[i]->write_parameters(node_parameters);
            if (!node_parameters.contains(parameter)) {
                error = fmt::format("node {} has no parameter '{}'", node_id, parameter);
                return false;
            }
            out["node"]      = i;
            out["parameter"] = parameter;
            return true;
        }
        error = fmt::format("node {} is no longer in the graph; remove the target", node_id);
        return false;
    };

    std::string    refusal;
    nlohmann::json root = write_graph_texture_graph(*document.graph, refusal);
    if (root.is_null()) {
        out_error = refusal;
        return {};
    }
    nlohmann::json parameters_json = nlohmann::json::array();
    for (const Texture_group_document_parameter& parameter : document.parameters) {
        nlohmann::json entry = nlohmann::json::object();
        entry["name"]  = parameter.name;
        entry["label"] = parameter.label;
        std::string error;
        if (parameter.kind == Texture_group_parameter_kind::linked) {
            nlohmann::json targets = nlohmann::json::array();
            for (const Texture_group_document_target& target : parameter.targets) {
                nlohmann::json target_json = nlohmann::json::object();
                if (!write_reference(target.node_id, target.parameter, target_json, error)) {
                    out_error = fmt::format("parameter '{}': {}", parameter.name, error);
                    return {};
                }
                if (target.map != Texture_group_target_map::none) {
                    if (targets.empty() && parameter.statement.is_null()) {
                        out_error = fmt::format("parameter '{}': its first target carries the map {}; the first target gives the kind and range", parameter.name, texture_group_target_map_name(target.map));
                        return {};
                    }
                    target_json["map"] = texture_group_target_map_name(target.map);
                }
                targets.push_back(std::move(target_json));
            }
            entry["targets"] = std::move(targets);
            if (parameter.statement.is_object()) {
                for (const auto& [key, value] : parameter.statement.items()) {
                    entry[key] = value;
                }
            }
        } else {
            nlohmann::json configurations = nlohmann::json::array();
            for (const Texture_group_document_configuration& configuration : parameter.configurations) {
                nlohmann::json values = nlohmann::json::array();
                for (const Texture_group_document_value& value : configuration.values) {
                    nlohmann::json value_json = nlohmann::json::object();
                    if (!write_reference(value.node_id, value.parameter, value_json, error)) {
                        out_error = fmt::format("parameter '{}': {}", parameter.name, error);
                        return {};
                    }
                    value_json["value"] = value.value;
                    values.push_back(std::move(value_json));
                }
                configurations.push_back(nlohmann::json{{"label", configuration.label}, {"values", std::move(values)}});
            }
            entry["configurations"] = std::move(configurations);
            entry["default"]        = parameter.default_index;
        }
        parameters_json.push_back(std::move(entry));
    }
    root["parameters"] = std::move(parameters_json);
    if (!document.label.empty()) {
        root["label"] = document.label;
    }
    return root;
}

Texture_group_parameters_operation::Texture_group_parameters_operation(
    const std::shared_ptr<Texture_group_document>& document,
    std::vector<Texture_group_document_parameter>&& before,
    std::vector<Texture_group_document_parameter>&& after
)
    : m_document{document}
    , m_before  {std::move(before)}
    , m_after   {std::move(after)}
{
    set_description("Texture group asset parameters");
}

void Texture_group_parameters_operation::execute(App_context&)
{
    m_document->parameters = m_after;
}

void Texture_group_parameters_operation::undo(App_context&)
{
    m_document->parameters = m_before;
}

} // namespace editor
