#pragma once

#include "erhe_asset_store/key.hpp"
#include "erhe_primitive/enums.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::asset_store { class Asset_store; }
namespace erhe::geometry { class Geometry; }

namespace editor {

enum class Mesh_bake_publication : unsigned int {
    evaluated,
    restored
};

// A present entry with two null geometries represents a successful empty bake.
class Graph_mesh_bake_geometry
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    std::shared_ptr<erhe::geometry::Geometry> ghost_geometry;
    // The normals the meshes of the two show.
    erhe::primitive::Normal_style             normal_style      {erhe::primitive::Normal_style::point_normals};
    erhe::primitive::Normal_style             ghost_normal_style{erhe::primitive::Normal_style::point_normals};
};

class Graph_mesh_bake_item
{
public:
    std::string            meta;
    std::vector<std::byte> payload;
};

// The native mesh bake item (doc/editor/geometry_graph_mesh.md "Stored mesh bakes").
[[nodiscard]] auto encode_graph_mesh_bake(const Graph_mesh_bake_geometry& bake) -> std::optional<Graph_mesh_bake_item>;
[[nodiscard]] auto decode_graph_mesh_bake(std::string_view meta, std::span<const std::byte> payload) -> std::optional<Graph_mesh_bake_geometry>;

[[nodiscard]] auto put_graph_mesh_bake(
    erhe::asset_store::Asset_store& store,
    const erhe::asset_store::Key&   key,
    const Graph_mesh_bake_item&     item
) -> bool;

[[nodiscard]] auto read_graph_mesh_bake(
    const erhe::asset_store::Asset_store& store,
    const erhe::asset_store::Key&         key
) -> std::optional<Graph_mesh_bake_geometry>;

} // namespace editor
