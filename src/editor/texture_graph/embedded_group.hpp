#pragma once

#include "texture_graph/embedded_descriptor.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Nesting limit of group assets; a deeper chain is refused at load.
inline constexpr std::size_t texture_group_max_depth = 8;

inline constexpr std::size_t embedded_group_max_count = 20000;

// Nodes one graph may instantiate, its groups' nodes at every nesting level included; a larger load or paste is refused.
inline constexpr std::size_t texture_graph_max_instantiated_nodes = 200000;

// A group asset owned by one Graph Texture (doc/editor/texture_graph.md "Embedded groups").
class Embedded_group
{
public:
    std::string                                             name;        // the factory type name of its group nodes within the graph
    nlohmann::json                                          asset;       // the group asset, as the graph JSON saves it
    std::vector<std::shared_ptr<const Embedded_group>>      groups;      // the entries its nodes name
    std::vector<std::shared_ptr<const Embedded_descriptor>> descriptors; // the graph's descriptors its nodes name
};

// mm_group_<hash>: the first 16 hex digits of the XXH3-128 of the asset's JSON text.
[[nodiscard]] auto make_embedded_group_name(const nlohmann::json& asset) -> std::string;

// One entry of a graph JSON "groups" array.
[[nodiscard]] auto embedded_group_json(const Embedded_group& group) -> nlohmann::json;

// Appends group and every entry it nests, each once, the group before the entries it names.
void collect_embedded_group_closure(const std::shared_ptr<const Embedded_group>& group, std::vector<std::shared_ptr<const Embedded_group>>& out);

// The embedded groups of one graph, by name.
class Embedded_group_table
{
public:
    [[nodiscard]] auto find(std::string_view name) const -> std::shared_ptr<const Embedded_group>;

    // Returns the entry of that name: the added one, or the one held when its
    // asset is the same. A different asset under a held name is refused (null).
    [[nodiscard]] auto add(const std::shared_ptr<const Embedded_group>& group, std::string& out_refusal) -> std::shared_ptr<const Embedded_group>;

    // Adds every entry of a graph JSON "groups" array, resolving the names its assets' nodes use in
    // the array, this table and descriptors; returns the first refusal, else empty. Unchanged on refusal.
    [[nodiscard]] auto read_json(const nlohmann::json& groups, const Embedded_descriptor_table& descriptors) -> std::string;

    [[nodiscard]] auto get_entries() const -> const std::vector<std::shared_ptr<const Embedded_group>>&;

private:
    std::vector<std::shared_ptr<const Embedded_group>> m_entries;
};

// An entry an edit replaced, and its replacement.
class Embedded_group_replacement
{
public:
    std::shared_ptr<const Embedded_group> before;
    std::shared_ptr<const Embedded_group> after;
};

// The entry of an edited asset, named by make_embedded_group_name(), its nodes resolved in table and descriptors as
// read_json() resolves them: the held entry when the table holds that asset; null with the refusal otherwise.
[[nodiscard]] auto make_embedded_group_entry(
    const Embedded_group_table&            table,
    const nlohmann::json&                  asset,
    const Embedded_descriptor_table&       descriptors,
    std::shared_ptr<const Embedded_group>& out_entry
) -> std::string;

// The table with before replaced by after; every entry nesting before, directly or through others, takes the new
// names in its asset and is renamed by make_embedded_group_name(). out_replacements lists each replaced entry.
// Refused when the table no longer holds before (another save replaced it, or a rebuild dropped it as unused).
[[nodiscard]] auto replace_embedded_group(
    const Embedded_group_table&                  table,
    const std::shared_ptr<const Embedded_group>& before,
    const std::shared_ptr<const Embedded_group>& after,
    const Embedded_descriptor_table&             descriptors,
    Embedded_group_table&                        out_table,
    std::vector<Embedded_group_replacement>&     out_replacements
) -> std::string;

// One node per type name plus the nodes each embedded group of that name instantiates at every nesting level,
// counted from the table without building a subgraph; saturates above texture_graph_max_instantiated_nodes.
[[nodiscard]] auto count_instantiated_nodes(const std::vector<std::string>& type_names, const Embedded_group_table& groups) -> std::size_t;

// The type names of a graph JSON's "nodes".
[[nodiscard]] auto node_type_names(const nlohmann::json& graph) -> std::vector<std::string>;

// The descriptor and group tables a graph JSON's nodes resolve in: its "descriptors" and "groups";
// for the asset of an embedded group, its own "descriptors" and the entries the group names.
[[nodiscard]] auto read_embedded_tables(
    const nlohmann::json&      root,
    const Embedded_group*      embedded_asset,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string;

} // namespace editor
