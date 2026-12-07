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

// The descriptor and group tables a graph JSON's nodes resolve in: its "descriptors" and "groups";
// for the asset of an embedded group, its own "descriptors" and the entries the group names.
[[nodiscard]] auto read_embedded_tables(
    const nlohmann::json&      root,
    const Embedded_group*      embedded_asset,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string;

} // namespace editor
