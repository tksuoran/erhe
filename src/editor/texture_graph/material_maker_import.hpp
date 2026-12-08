#pragma once

#include "texture_graph/graph_attribution.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Material Maker graph (.ptex) import: a pure JSON-to-JSON function with no editor state
// (doc/plans/material_maker_import.md D1, D3, D4, D6, D7, D8, D17 - D19).

// Imported canvas positions are Material Maker's times this: erhe's graph nodes are larger (D1).
constexpr double material_maker_position_scale = 2.0;

// Why a node was left out (D7).
enum class Material_maker_left_out_reason : unsigned int
{
    unported,      // no erhe node type for it (and no type map row)
    generic_arity, // its generic_size is above the arity erhe's node takes
    three_d,       // a 3D type ("3d")
    engine,        // an engine node erhe has no counterpart for
    website,       // a website:<id> node
    inline_shader, // an inline shader_model node
    switch_arity,  // a switch erhe cannot express
    profile,       // a revolution or extrusion profile erhe cannot express
    malformed      // the node's JSON is not a node
};

// Why a link was left out.
enum class Material_maker_link_reason : unsigned int
{
    old_output,   // an output of an older version the newer erhe node lacks
    dangling,     // an end names no node, or a port the node lacks
    incompatible, // pin types no conversion node bridges
    cycle,        // the link would close a cycle
    duplicate,    // a second link into one input
    malformed     // the connection's JSON is not a connection
};

[[nodiscard]] auto c_str(Material_maker_left_out_reason reason) -> const char*;
[[nodiscard]] auto c_str(Material_maker_link_reason reason) -> const char*;

class Material_maker_left_out_node
{
public:
    std::string                    name;
    std::string                    mm_type;
    Material_maker_left_out_reason reason{Material_maker_left_out_reason::unported};
    std::string                    detail;
    std::vector<std::string>       lost_inputs{}; // "<node>:<port>" of imported nodes that lost an input
};

class Material_maker_approximate_node
{
public:
    std::string name;
    std::string mm_type;
    std::string erhe_type;
    std::string reason;    // the type map row's one line, or why the parameter's value is not imported
    std::string parameter{}; // the Material Maker parameter whose value is not imported; empty: an approximate type map row
    std::string expression{}; // the formula the import could not translate; empty: no formula
};

class Material_maker_left_out_link
{
public:
    std::string                from{};
    int                        from_port{0};
    std::string                to{};
    int                        to_port{0};
    Material_maker_link_reason reason{Material_maker_link_reason::dangling};
    std::string                detail;
};

class Material_maker_note
{
public:
    std::string node{}; // empty for the graph
    std::string text;
};

class Material_maker_import_report
{
public:
    std::vector<Material_maker_left_out_node>    left_out;
    std::vector<Material_maker_approximate_node> approximate;
    std::vector<Material_maker_left_out_link>    left_out_links;
    std::vector<Material_maker_note>             notes;
    std::size_t                                  source_node_count{0};
    std::size_t                                  source_link_count{0};
    std::size_t                                  node_count       {0}; // erhe nodes written, inserted ones included
    std::size_t                                  link_count       {0}; // erhe links written
    std::size_t                                  geometry_node_count{0}; // nodes of the geometry graph (D17)
    std::size_t                                  geometry_link_count{0};
    std::size_t                                  group_count        {0}; // inline graphs kept as group nodes (G7)
    std::size_t                                  group_asset_count  {0}; // distinct embedded group assets

    [[nodiscard]] auto is_complete() const -> bool; // no node, link or parameter value left out
    [[nodiscard]] auto to_json    () const -> nlohmann::json;
};

// What becomes of an inline graph (doc/plans/material_maker_import_groups.md Q1).
enum class Material_maker_group_mode : unsigned int
{
    keep,   // a group node of an embedded group asset, where G4 allows
    flatten // its nodes join the enclosing graph (R6, D5)
};

class Material_maker_import_options
{
public:
    Material_maker_group_mode groups{Material_maker_group_mode::keep};
    std::string name; // the material_output node's name; empty keeps erhe's default
    // The asset JSON of a texture library group by type name, or nullptr. Unset: no library groups.
    std::function<const nlohmann::json*(std::string_view name)> find_library_group;
    Graph_attribution attribution; // written into the graph JSON when not empty (D10)
    std::string graph_mesh_name; // the Graph Mesh the sdf_render nodes name; empty: "<name> SDF" (D17)
    std::string material_name;   // the Material the first material_output node drives; empty: none
};

class Material_maker_import_result
{
public:
    std::string                  error;          // non-empty: the file was refused and nothing was imported
    nlohmann::json               texture_graph;  // erhe texture graph JSON, version 1 (graph_texture_serialization.hpp)
    nlohmann::json               geometry_graph; // geometry graph JSON, version 1 (graph_mesh_serialization.hpp); null: no 3D SDF node
    Material_maker_import_report report;
};

[[nodiscard]] auto import_material_maker_graph(const nlohmann::json& ptex, const Material_maker_import_options& options) -> Material_maker_import_result;

// Parses .ptex text with the lenient rules of the importer (Godot's JSON accepts a comma before a closing bracket).
// A discarded value, with error set, when the text is not JSON or nests too deep.
[[nodiscard]] auto parse_material_maker_ptex_text(std::string_view ptex_text, std::string& error) -> nlohmann::json;

// Parses .ptex text, which Godot's JSON lets carry a comma before a closing bracket, then imports it.
[[nodiscard]] auto import_material_maker_graph_text(std::string_view ptex_text, const Material_maker_import_options& options) -> Material_maker_import_result;

} // namespace editor
