#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

// Nesting limit of group assets; a deeper chain is refused at load.
inline constexpr std::size_t embedded_group_max_depth = 8;

inline constexpr std::size_t embedded_group_max_count = 20000;

inline constexpr std::size_t embedded_group_max_name_bytes = 256;

// Nodes one graph may instantiate, its groups' nodes at every nesting level included; a larger load or paste is refused.
inline constexpr std::size_t embedded_group_max_instantiated_nodes = 200000;

// A node definition a graph owns besides its groups; a graph kind that has such definitions derives from it.
class Embedded_group_descriptor
{
public:
    virtual ~Embedded_group_descriptor() noexcept = default;
};

// What the group table asks of the kind of graph that owns it.
class Embedded_group_lookup
{
public:
    virtual ~Embedded_group_lookup() noexcept = default;

    // The graph kind as refusals name it, such as "texture graph".
    [[nodiscard]] virtual auto get_graph_kind() const -> std::string_view = 0;

    // What make_embedded_group_name() puts before the hash.
    [[nodiscard]] virtual auto get_group_name_prefix() const -> std::string_view = 0;

    // The graph's descriptor of that name; null for a graph kind without descriptors.
    [[nodiscard]] virtual auto find_group_descriptor(std::string_view name) const -> std::shared_ptr<const Embedded_group_descriptor>;

    // Appends the names of the descriptors the asset itself holds, which hide the graph's; returns the refusal, else empty.
    [[nodiscard]] virtual auto read_asset_descriptor_names(const nlohmann::json& asset, std::vector<std::string>& out_names) const -> std::string;

    // Why an entry may not take that name; empty: it may.
    [[nodiscard]] virtual auto refuse_group_name(std::string_view name) const -> std::string;

    // Why a group asset may not hold a node of that type; empty: it may.
    [[nodiscard]] virtual auto refuse_node_type(std::string_view type_name) const -> std::string;
};

// A group asset owned by one graph asset (doc/editor/texture_graph.md "Embedded groups").
class Embedded_group
{
public:
    std::string                                                   name;        // the factory type name of its group nodes within the graph
    nlohmann::json                                                asset;       // the group asset, as the graph JSON saves it
    std::vector<std::shared_ptr<const Embedded_group>>            groups;      // the entries its nodes name
    std::vector<std::shared_ptr<const Embedded_group_descriptor>> descriptors; // the graph's descriptors its nodes name
};

// <prefix><hash>: the first 16 hex digits of the XXH3-128 of the asset's JSON text.
[[nodiscard]] auto make_embedded_group_name(std::string_view prefix, const nlohmann::json& asset) -> std::string;

// Empty when the asset has none.
[[nodiscard]] auto get_embedded_group_label(const Embedded_group& group) -> std::string;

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
    // the array, this table and lookup; returns the first refusal, else empty. Unchanged on refusal.
    [[nodiscard]] auto read_json(const nlohmann::json& groups, const Embedded_group_lookup& lookup) -> std::string;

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

// The entry of an edited asset, named by make_embedded_group_name(), its nodes resolved in table and lookup as
// read_json() resolves them: the held entry when the table holds that asset; null with the refusal otherwise.
[[nodiscard]] auto make_embedded_group_entry(
    const Embedded_group_table&            table,
    const nlohmann::json&                  asset,
    const Embedded_group_lookup&           lookup,
    std::shared_ptr<const Embedded_group>& out_entry
) -> std::string;

// Adds a group asset that carries the entries it nests in "groups" (a group file) to table: the asset without
// them and each entry it uses, all named by make_embedded_group_name(), the node types following the names.
// Returns the refusal, else empty; table is unchanged on refusal.
[[nodiscard]] auto embed_group_asset(
    Embedded_group_table&                  table,
    const nlohmann::json&                  asset,
    const Embedded_group_lookup&           lookup,
    std::shared_ptr<const Embedded_group>& out_entry
) -> std::string;

// The table with before replaced by after; every entry nesting before, directly or through others, takes the new
// names in its asset and is renamed by make_embedded_group_name(). out_replacements lists each replaced entry.
// Refused when the table no longer holds before (another save replaced it, or a rebuild dropped it as unused).
[[nodiscard]] auto replace_embedded_group(
    const Embedded_group_table&                  table,
    const std::shared_ptr<const Embedded_group>& before,
    const std::shared_ptr<const Embedded_group>& after,
    const Embedded_group_lookup&                 lookup,
    Embedded_group_table&                        out_table,
    std::vector<Embedded_group_replacement>&     out_replacements
) -> std::string;

// One node per type name plus the nodes each embedded group of that name instantiates at every nesting level,
// counted from the table without building a subgraph; saturates above embedded_group_max_instantiated_nodes.
[[nodiscard]] auto count_instantiated_nodes(const std::vector<std::string>& type_names, const Embedded_group_table& groups) -> std::size_t;

// The type names of a graph JSON's "nodes".
[[nodiscard]] auto node_type_names(const nlohmann::json& graph) -> std::vector<std::string>;

} // namespace editor
