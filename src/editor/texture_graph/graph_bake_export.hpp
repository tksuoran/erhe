#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"

#include "erhe_gltf/gltf.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace erhe::graphics  { class Texture; }
namespace erhe::primitive { class Material; class Material_values; }

namespace editor {

class Graph_texture;

// A material slot that samples a texture graph bake (doc/editor/graph_texture.md "Saving and Export").
class Graph_bake_slot
{
public:
    Bake_slot                                       slot{Bake_slot::base_color};
    Bake_source                                     bake{};   // none: the graph has not baked
    std::array<erhe::primitive::Texture_channel, 2> channels{erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g}; // the bake channels the material reads
    std::string                                     graph_texture_name{};
    std::uint64_t                                   bake_serial{0};
    Bake_layout_hash_cache*                         hash_cache{nullptr}; // the owning node's
};

// Appends the slots of material bound to a Graph_texture, or holding a bake (or its compressed
// copy) of a Material output node of one of graph_textures or of the bake's owning Graph_texture
// (a cross-scene binding), and writes into out_source_values the
// material's values with its bakes uncompressed (the layout settings a compression changed put back).
// Main thread.
void collect_graph_bake_slots(
    const erhe::primitive::Material&                  material,
    std::span<const std::shared_ptr<Graph_texture>>   graph_textures,
    std::vector<Graph_bake_slot>&                     out_slots,
    erhe::primitive::Material_values&                 out_source_values
);

// The member of material_override that writes slot.
[[nodiscard]] auto get_gltf_override_slot(erhe::gltf::Gltf_material_override& material_override, Bake_slot slot) -> std::optional<erhe::gltf::Gltf_slot_texture_item>&;

} // namespace editor
