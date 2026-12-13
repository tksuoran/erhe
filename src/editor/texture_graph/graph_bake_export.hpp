#pragma once

#include "texture_graph/bake_compression.hpp"
#include "texture_graph/node_bake.hpp"

#include "erhe_gltf/gltf.hpp"

#include <array>
#include <memory>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace erhe::graphics  { class Texture; }
namespace erhe::primitive { class Material; class Material_values; }

enum class Graph_texture_export : unsigned int; // config/generated/graph_texture_export.hpp

namespace editor {

class Content_library;
class Graph_texture;

// A material slot that samples a texture graph bake (doc/editor/graph_texture.md "Saving and Export").
class Graph_bake_slot
{
public:
    Bake_slot                                       slot{Bake_slot::base_color};
    Bake_source                                     bake{};   // none: the graph has not baked
    std::array<erhe::primitive::Texture_channel, 2> channels{erhe::primitive::Texture_channel::r, erhe::primitive::Texture_channel::g}; // the bake channels the material reads
    const Graph_texture*                            graph_texture{nullptr};
    std::string                                     graph_texture_name{};
    std::uint64_t                                   bake_serial{0};
    Bake_layout_hash_cache*                         hash_cache{nullptr}; // the owning node's
    Bake_mip_choice                                 mip{}; // the owning node's choice for the slot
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

// The graphs of the library an Export writes into the Scene item, for the device to bake; the bakes of
// any other become Texture items. Under load those whose every input the prepared asset holds. Main thread.
[[nodiscard]] auto get_exported_graphs(const Content_library& content_library, Graph_texture_export graph_texture_export) -> std::unordered_set<const Graph_texture*>;

// What a bake of the graph reads that a prepared asset does not hold; empty when it holds all of it. Main thread.
[[nodiscard]] auto find_unexported_input(const Graph_texture& graph_texture) -> std::string;

// Appends the images the graph samples, also in its groups. Main thread.
void collect_graph_images(const Graph_texture& graph_texture, std::vector<std::shared_ptr<erhe::graphics::Texture>>& out_images);

// The member of material_override that writes slot.
[[nodiscard]] auto get_gltf_override_slot(erhe::gltf::Gltf_material_override& material_override, Bake_slot slot) -> std::optional<erhe::gltf::Gltf_slot_texture_item>&;

} // namespace editor
