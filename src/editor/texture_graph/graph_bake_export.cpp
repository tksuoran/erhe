#include "texture_graph/graph_bake_export.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/nodes/texture_group_node.hpp"
#include "texture_graph/nodes/texture_image_node.hpp"
#include "texture_graph/nodes/texture_material_output_node.hpp"
#include "texture_graph/nodes/texture_output_node.hpp"
#include "texture_graph/nodes/texture_sdf_render_node.hpp"

#include "config/generated/graph_texture_export.hpp"
#include "content_library/content_library.hpp"

#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"

#include <fmt/format.h>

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
        Graph_bake_slot entry{.use = Bake_use{.slot = slot, .channels = get_bake_source_channels(out_source_values, slot)}};
        bool found = false;
        // A slot bound to a Graph_texture samples its Output node's bake.
        if (const Graph_texture* const graph_texture = dynamic_cast<const Graph_texture*>(reference); graph_texture != nullptr) {
            entry.graph_texture      = graph_texture;
            entry.graph_texture_name = graph_texture->get_name();
            for (const std::shared_ptr<Texture_graph_node>& node : graph_texture->nodes()) {
                if (Texture_output_node* const output = dynamic_cast<Texture_output_node*>(node.get()); output != nullptr) {
                    entry.bake        = output->get_export_bake();
                    entry.bake_serial = output->get_bake_serial();
                    entry.hash_cache  = &output->get_bake_hash_cache();
                    entry.use.mip     = get_bake_mip_choice(output->get_mip_settings(), slot);
                    entry.use.encoder = graph_texture->get_bake_encoder();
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
                    entry.graph_texture      = owners[i].get();
                    entry.graph_texture_name = owners[i]->get_name();
                    entry.bake_serial        = material_output->get_bake_serial();
                    entry.hash_cache         = &material_output->get_bake_hash_cache();
                    entry.use.mip            = get_bake_mip_choice(material_output->get_mip_settings(), slot);
                    entry.use.encoder        = owners[i]->get_bake_encoder();
                    entry.use.variance       = material_output->get_bake_variance(slot);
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

namespace {

[[nodiscard]] auto find_unexported_node_input(const Graph_texture& graph_texture) -> std::string
{
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (dynamic_cast<const Texture_sdf_render_node*>(node.get()) != nullptr) {
            return "its SDF Render node reads a Graph Mesh"; // a Scene item holds no geometry graph (R4.9)
        }
        const Texture_group_node* const group = dynamic_cast<const Texture_group_node*>(node.get());
        if (group == nullptr) {
            continue;
        }
        if ((group->get_library_entry() == nullptr) && !group->get_embedded_group()) {
            return fmt::format("it uses the group file '{}'", group->get_path());
        }
        if (group->get_subgraph()) {
            std::string input = find_unexported_node_input(*group->get_subgraph());
            if (!input.empty()) {
                return input;
            }
        }
    }
    return {};
}

} // anonymous namespace

auto find_unexported_input(const Graph_texture& graph_texture) -> std::string
{
    std::string input = find_unexported_node_input(graph_texture);
    if (!input.empty()) {
        return input;
    }
    std::vector<Node_bake> bakes;
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        node->collect_bakes(bakes);
    }
    const bool has_keys = std::all_of(bakes.begin(), bakes.end(), [](const Node_bake& bake) -> bool { return bake.key.key.has_value(); });
    return has_keys ? std::string{} : std::string{"it samples an image without a source, or one a paused buffer holds"};
}

auto get_exported_graphs(const Content_library& content_library, const Graph_texture_export graph_texture_export) -> std::unordered_set<const Graph_texture*>
{
    std::unordered_set<const Graph_texture*> result;
    if (graph_texture_export == Graph_texture_export::load) {
        for (const std::shared_ptr<Graph_texture>& graph_texture : content_library.get_all<Graph_texture>()) {
            if (find_unexported_input(*graph_texture).empty()) {
                result.insert(graph_texture.get());
            }
        }
    }
    return result;
}

void collect_graph_images(const Graph_texture& graph_texture, std::vector<std::shared_ptr<erhe::graphics::Texture>>& out_images)
{
    for (const std::shared_ptr<Texture_graph_node>& node : graph_texture.nodes()) {
        if (const Texture_image_node* const image = dynamic_cast<const Texture_image_node*>(node.get()); image != nullptr) {
            const std::shared_ptr<erhe::graphics::Texture>& texture = image->get_image();
            if (texture && (std::find(out_images.begin(), out_images.end(), texture) == out_images.end())) {
                out_images.push_back(texture);
            }
        } else if (const Texture_group_node* const group = dynamic_cast<const Texture_group_node*>(node.get()); (group != nullptr) && group->get_subgraph()) {
            collect_graph_images(*group->get_subgraph(), out_images);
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
