#pragma once

#include "graph_editor/embedded_group.hpp"
#include "texture_graph/embedded_descriptor.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <memory>
#include <string>

namespace editor {

// The limits of the shared group table, which texture group files and whole texture graphs are held to as well.
inline constexpr std::size_t texture_group_max_depth              = embedded_group_max_depth;
inline constexpr std::size_t texture_graph_max_instantiated_nodes = embedded_group_max_instantiated_nodes;

// mm_group_<hash>: the name of a texture graph's embedded group asset.
[[nodiscard]] auto make_embedded_group_name(const nlohmann::json& asset) -> std::string;

// A descriptor of a texture graph's Embedded_group; Embedded_descriptor_table resolved it, so it is an Embedded_descriptor.
[[nodiscard]] auto to_embedded_descriptor(const std::shared_ptr<const Embedded_group_descriptor>& descriptor) -> std::shared_ptr<const Embedded_descriptor>;

// The descriptor and group tables a graph JSON's nodes resolve in: its "descriptors" and "groups";
// for the asset of an embedded group, its own "descriptors" and the entries the group names.
[[nodiscard]] auto read_embedded_tables(
    const nlohmann::json&      root,
    const Embedded_group*      embedded_asset,
    Embedded_descriptor_table& out_descriptors,
    Embedded_group_table&      out_groups
) -> std::string;

} // namespace editor
