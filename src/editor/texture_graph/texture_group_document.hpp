#pragma once

#include "texture_graph/nodes/texture_group_node.hpp"
#include "operations/operation.hpp"

#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Graph_texture;
class Texture_graph_node;

// A target of an exposed parameter while its asset is edited: nodes are named by id, not by index.
class Texture_group_document_target
{
public:
    std::size_t              node_id{0};
    std::string              parameter{};
    Texture_group_target_map map{Texture_group_target_map::none};
};

class Texture_group_document_value
{
public:
    std::size_t    node_id{0};
    std::string    parameter{};
    nlohmann::json value{};
};

class Texture_group_document_configuration
{
public:
    std::string                               label{};
    std::vector<Texture_group_document_value> values{};
};

class Texture_group_document_parameter
{
public:
    std::string                                       name{};
    std::string                                       label{};
    Texture_group_parameter_kind                      kind{Texture_group_parameter_kind::linked};
    std::vector<Texture_group_document_target>        targets{};
    nlohmann::json                                    statement{}; // a linked parameter's own kind and default, or null
    std::vector<Texture_group_document_configuration> configurations{};
    int                                               default_index{0};
};

// A group asset open in the texture graph window (doc/editor/texture_graph.md "Groups").
class Texture_group_document
{
public:
    std::shared_ptr<Graph_texture>                graph{};
    std::string                                   path{}; // empty for a new asset not saved yet
    std::vector<Texture_group_document_parameter> parameters{};
};

// Reads an asset file into a new document; null with the reason in out_error.
[[nodiscard]] auto open_texture_group_document(const std::string& path, App_context& context, std::string& out_error) -> std::shared_ptr<Texture_group_document>;

[[nodiscard]] auto make_texture_group_document(App_context& context) -> std::shared_ptr<Texture_group_document>;

// The asset JSON: the graph plus the parameters array; empty with the reason in out_error when a target is gone.
[[nodiscard]] auto write_texture_group_document(Texture_group_document& document, std::string& out_error) -> nlohmann::json;

// The node of the document's graph with the id, or null.
[[nodiscard]] auto find_texture_group_document_node(const Texture_group_document& document, std::size_t node_id) -> std::shared_ptr<Texture_graph_node>;

// Undoable replacement of a document's parameter list (the panel and "Expose parameter" edits).
class Texture_group_parameters_operation : public Operation
{
public:
    Texture_group_parameters_operation(
        const std::shared_ptr<Texture_group_document>& document,
        std::vector<Texture_group_document_parameter>&& before,
        std::vector<Texture_group_document_parameter>&& after
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    std::shared_ptr<Texture_group_document>       m_document;
    std::vector<Texture_group_document_parameter> m_before;
    std::vector<Texture_group_document_parameter> m_after;
};

} // namespace editor
