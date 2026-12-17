#pragma once

#include <cstdint>
#include <optional>

namespace erhe::asset_store {

// Values are stored in the container: append new kinds, never renumber.
enum class Item_kind : std::uint32_t
{
    scene         = 1,
    local_mesh    = 2,
    world_mesh    = 3,
    raytrace_bvh  = 4,
    texture       = 5,
    basis_texture = 6,
    pvs           = 7,
    editor_data     = 8,
    navigation_mesh = 9, // a scene's navigation mesh; kept while the editor asset's record names it
    terrain         = 10, // a terrain's settings and region list (meta JSON), in a scene's terrain container
    terrain_region  = 11, // the heights of one terrain region (erhe::terrain region byte form)
    terrain_surface = 12, // the surface map of one terrain region (erhe::terrain surface byte form)
    terrain_texcoord = 13, // the texture displacements of one terrain region (erhe::terrain displacement byte form)
    terrain_walkability = 14, // the walkability layer of one terrain region (erhe::terrain walkability byte form)
    terrain_color       = 15, // the color layer of one terrain region (erhe::terrain color byte form)
    graph_bake          = 16, // a texture graph bake, under a key made from the graph's inputs
    graph_program       = 17, // the SPIR-V of one program of a texture graph, in a prepared asset
    graph_mesh_bake     = 18  // a geometry graph's output meshes, keyed by its evaluated inputs
};

[[nodiscard]] auto c_str(Item_kind kind) -> const char*;
[[nodiscard]] auto item_kind_from_value(std::uint32_t value) -> std::optional<Item_kind>;

}
