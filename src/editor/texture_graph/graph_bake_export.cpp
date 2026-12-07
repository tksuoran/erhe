#include "texture_graph/graph_bake_export.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"

#include <algorithm>
#include <vector>

namespace editor {

void collect_graph_bake_slots(
    const erhe::primitive::Material&                      material,
    const std::span<const std::shared_ptr<Graph_texture>> graph_textures,
    std::vector<Graph_bake_slot>&                         out_slots,
    erhe::primitive::Material_values&                     out_source_values
)
{
    // A bake is a child of its Graph_texture, which may be in another scene
    // than material (a cross-scene binding): that owner counts too.
    std::vector<std::shared_ptr<Graph_texture>> owners{graph_textures.begin(), graph_textures.end()};
    for (const Bake_slot slot : c_bake_slots) {
        const erhe::graphics::Texture_reference* const reference = get_bake_slot_sampler(material, slot).texture_reference.get();
        const erhe::graphics::Texture* const texture = dynamic_cast<const erhe::graphics::Texture*>(reference);
        if (texture == nullptr) {
            continue;
        }
        std::shared_ptr<Graph_texture> owner = std::dynamic_pointer_cast<Graph_texture>(texture->get_parent().lock());
        if (owner && (std::find(owners.begin(), owners.end(), owner) == owners.end())) {
            owners.push_back(std::move(owner));
        }
    }

    out_source_values = material.get_values();
    for (const std::shared_ptr<Graph_texture>& graph_texture : owners) {
        for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
            if (const Texture_output_node* const output = dynamic_cast<const Texture_output_node*>(node.get()); output != nullptr) {
                output->apply_source_layout(material, out_source_values);
            } else if (const Texture_material_output_node* const material_output = dynamic_cast<const Texture_material_output_node*>(node.get()); material_output != nullptr) {
                material_output->apply_source_layout(material, out_source_values);
            }
        }
    }

    for (const Bake_slot slot : c_bake_slots) {
        const erhe::graphics::Texture_reference* const reference = get_bake_slot_sampler(material, slot).texture_reference.get();
        if (reference == nullptr) {
            continue;
        }
        Graph_bake_slot entry{.slot = slot, .channels = get_bake_source_channels(out_source_values, slot)};
        bool found = false;
        // A slot bound to a Graph_texture samples its Output node's bake.
        if (const Graph_texture* const graph_texture = dynamic_cast<const Graph_texture*>(reference); graph_texture != nullptr) {
            entry.graph_texture_name = graph_texture->get_name();
            for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
                if (Texture_output_node* const output = dynamic_cast<Texture_output_node*>(node.get()); output != nullptr) {
                    entry.bake        = output->get_export_bake();
                    entry.bake_serial = output->get_bake_serial();
                    entry.hash_cache  = &output->get_bake_hash_cache();
                    break;
                }
            }
            found = true;
        }
        // A Material output node binds its bakes into its material's slots itself.
        for (std::size_t i = 0, end = owners.size(); !found && (i < end); ++i) {
            for (const std::shared_ptr<Texture_graph_node>& node : owners[i]->nodes()) {
                Texture_material_output_node* const material_output = dynamic_cast<Texture_material_output_node*>(node.get());
                if ((material_output != nullptr) && material_output->get_export_bake(material, slot, entry.bake)) {
                    entry.graph_texture_name = owners[i]->get_name();
                    entry.bake_serial        = material_output->get_bake_serial();
                    entry.hash_cache         = &material_output->get_bake_hash_cache();
                    found = true;
                    break;
                }
            }
        }
        if (found) {
            out_slots.push_back(std::move(entry));
        }
    }
}

auto get_gltf_override_slot(erhe::gltf::Gltf_material_override& material_override, const Bake_slot slot) -> std::optional<erhe::gltf::Gltf_slot_texture_item>&
{
    switch (slot) {
        case Bake_slot::emissive:           return material_override.emissive;
        case Bake_slot::normal:             return material_override.normal;
        case Bake_slot::metallic_roughness: return material_override.metallic_roughness;
        case Bake_slot::occlusion:          return material_override.occlusion;
        case Bake_slot::base_color:
        default:                            return material_override.base_color;
    }
}

} // namespace editor
