#pragma once

#include <nlohmann/json.hpp>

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

// A node of the flattened graph: its JSON with the path name ("<graph>/<node>"), the "$name" parameters resolved
// and "seed" set to the effective seed (its own plus its enclosing graphs' unless seed_locked).
class Material_maker_flat_node
{
public:
    std::string    name;
    nlohmann::json json;
    std::string    malformed; // non-empty: the importer leaves the node out as malformed with this detail
};

class Material_maker_flat_graph
{
public:
    std::vector<Material_maker_flat_node>  nodes;
    std::vector<Material_maker_connection> connections; // between flat nodes; inline graphs, ios and portals are gone
};

// Flattens the inline graphs of root (a .ptex graph whose 'nodes' is an array) into one level: links through
// gen_inputs, gen_outputs and portal pairs become direct links, and an unlinked group input or portal leaves the
// consumer's input unlinked. Malformed connections and links through a missing node go into the report.
[[nodiscard]] auto flatten_material_maker_graph(const nlohmann::json& root, Material_maker_import_report& report) -> Material_maker_flat_graph;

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
