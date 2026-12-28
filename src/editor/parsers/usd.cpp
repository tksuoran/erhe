#include "parsers/usd.hpp"
#include "json_read.hpp"
#include "scene/scene_settings_defaults.hpp"

#include "editor_log.hpp"

#include "assets/asset_paths.hpp"
#include "erhe_primitive/build_info.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace editor {

auto is_usd_file_extension(const std::filesystem::path& path) -> bool
{
    std::string extension = path.extension().generic_string();
    std::transform(
        extension.begin(),
        extension.end(),
        extension.begin(),
        [](const unsigned char c) { return static_cast<char>(std::tolower(c)); }
    );
    return (extension == ".usd") || (extension == ".usda") || (extension == ".usdc") || (extension == ".usdz");
}

} // namespace editor

#if defined(ERHE_USD_LIBRARY_LIGHTUSD)

#include "app_context.hpp"
#include "assets/asset_manager.hpp"
#include "prefabs/prefab_library.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "content_library/style.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "texture_graph/embedded_descriptor.hpp"
#include "graph_editor/embedded_group.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"
#include "texture_graph/texture_graph.hpp"
#include "texture_graph/texture_graph_node.hpp"
#include "texture_graph/texture_graph_node_factory.hpp"
#include "texture_graph/texture_payload.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/scene_content_ready_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "parsers/gltf.hpp"
#include "parsers/gltf_extensions_import.hpp"
#include "parsers/gltf_extensions_names.hpp"
#include "parsers/physics_export.hpp"
#include "parsers/physics_import.hpp"
#include "graphics/texture_file_decode.hpp"
#include "scene/draw_mode_properties.hpp"
#include "scene/ik_properties.hpp"
#include "scene/rig_properties.hpp"
#include "scene/node_physics.hpp"
#include "scene/scene_root.hpp"
#include "schematic/schematic_drive_operation.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "scene/variant_table.hpp"

#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "scene/draw_list_scene_dependencies.hpp"
#include "scene/generated/scene_settings_serialization.hpp"

#include "scene/generated/gltf_source_reference.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/graph.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_gltf/gltf_item_flags.hpp"
#include "erhe_gltf/image_transfer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/image_file_limits.hpp"
#include "erhe_graphics/image_loader.hpp"
#include "erhe_graphics/ktx2_container.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/typed.hpp"
#include "erhe_log/log.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_property/property_string.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/instance_override.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/physics_description.hpp"
#include "erhe_scene/point_instancer.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_usd/usd.hpp"

#include "editor_log.hpp"
#include "items.hpp"

#include <nlohmann/json.hpp>
#include <simdjson.h>

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <chrono>
#include <cstdlib>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace editor {

namespace {

// One image file the stage names, loaded into a GPU texture. USD material
// inputs reference image files, and erhe::usd reads no texel of them (its
// converter runs metadata-only, doc/erhe/usd.md), so the decode goes
// through erhe's Image_loader - the same one Texture_file_loader uses for
// standalone image files - and the upload through a blocking-drain
// Image_transfer, which is what the inline glTF import path does as well.
[[nodiscard]] auto load_usd_image(
    erhe::graphics::Device&                      graphics_device,
    erhe::gltf::Image_transfer&                  image_transfer,
    const erhe::usd::Usd_image&                  image
) -> std::shared_ptr<erhe::graphics::Texture>
{
    ERHE_PROFILE_FUNCTION();

    // An image packed inside a `.usdz` has no file of its own: erhe::usd
    // hands over the archive entry's bytes and the decode reads them
    // directly (Usd_image::bytes).
    const bool      packed = !image.bytes.empty();
    std::error_code error_code;
    if (!packed && (image.path.empty() || !std::filesystem::exists(image.path, error_code))) {
        log_parsers->warn("USD image '{}' not found", image.path.generic_string());
        return {};
    }

    // R1.1: raw GPU blocks are derived data, not a texture source (doc/editor/content_library.md "Importing texture files").
    const bool raw_blocks = packed
        ? erhe::graphics::is_ktx2_raw_blocks(std::span<const std::uint8_t>{image.bytes.data(), image.bytes.size()})
        : erhe::graphics::is_ktx2_raw_blocks_file(image.path);
    if (raw_blocks) {
        log_parsers->error("USD image '{}': a raw block KTX2 image is raw GPU block data, derived data that is not accepted as a source - the texture has no image", image.path.generic_string());
        return {};
    }

    erhe::graphics::Image_loader              loader;
    erhe::graphics::Image_info                info;
    const erhe::graphics::Transcode_format_preference transcode_format_preference =
        erhe::gltf::query_gltf_device_options(graphics_device).transcode_format_preference;
    // `linear` selects the non-color interpretation: a normal or occlusion
    // map carries data, everything else carries sRGB color. The USD source
    // color space says which (erhe::usd::Usd_image::srgb).
    const bool opened = packed
        ? loader.open(std::span<const std::uint8_t>{image.bytes.data(), image.bytes.size()}, info, !image.srgb, transcode_format_preference)
        : loader.open(image.path, info, !image.srgb, transcode_format_preference);
    if (!opened) {
        log_parsers->warn("USD image '{}' could not be decoded", image.path.generic_string());
        return {};
    }

    const std::size_t byte_count = erhe::graphics::get_image_byte_count(info);
    if (byte_count == 0) {
        loader.close();
        log_parsers->warn("USD image '{}' is empty", image.path.generic_string());
        return {};
    }
    const std::string extent_error = erhe::graphics::get_texture_extent_error(info, graphics_device.get_info().max_texture_size);
    if (!extent_error.empty()) {
        loader.close();
        log_parsers->error("USD image '{}' has no texture: {}", erhe::file::to_string(image.path), extent_error);
        return {};
    }
    std::vector<std::uint8_t> pixels;
    if (!try_resize_pixels(pixels, byte_count)) {
        loader.close();
        log_parsers->error("USD image '{}' has no texture: there is no memory for its {} bytes", erhe::file::to_string(image.path), byte_count);
        return {};
    }
    const bool loaded = loader.load(std::span<std::uint8_t>{pixels.data(), pixels.size()});
    loader.close();
    if (!loaded) {
        log_parsers->warn("USD image '{}' pixels could not be read", image.path.generic_string());
        return {};
    }

    erhe::graphics::Texture_create_info texture_create_info{
        .device      = graphics_device,
        .usage_mask  =
            erhe::graphics::Image_usage_flag_bit_mask::sampled |
            erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
        .pixelformat = info.format,
        .use_mipmaps = true,
        .width       = info.width,
        .height      = info.height,
        .depth       = info.depth,
        .level_count = info.level_count,
        .row_stride  = info.row_stride,
        .debug_label = erhe::utility::Debug_label{image.name}
    };
    const int  mipmap_count = texture_create_info.get_texture_level_count();
    const bool generate_mipmap =
        (mipmap_count != info.level_count) &&
        !erhe::dataformat::is_block_compressed(info.format);
    if (generate_mipmap) {
        texture_create_info.usage_mask |= erhe::graphics::Image_usage_flag_bit_mask::transfer_src;
        texture_create_info.level_count = mipmap_count;
    }

    std::shared_ptr<erhe::graphics::Texture> texture = std::make_shared<erhe::graphics::Texture>(
        graphics_device,
        texture_create_info
    );
    texture->set_name(image.name);
    texture->set_source_path(image.path);
    texture->set_two_component_normal(info.two_component_normal);
    // A standalone image states no properties: the decoded format's (R4.2).
    texture->set_texture_properties(erhe::graphics::Texture_properties{
        .transfer_function = erhe::dataformat::is_srgb(info.format) ? erhe::graphics::Texture_transfer_function::srgb : erhe::graphics::Texture_transfer_function::linear,
        .normal_encoding   = info.two_component_normal ? erhe::graphics::Texture_normal_encoding::two_component : erhe::graphics::Texture_normal_encoding::none
    });
    image_transfer.upload(
        info,
        std::span<const std::uint8_t>{pixels.data(), pixels.size()},
        *texture.get(),
        generate_mipmap
    );
    return texture;
}

[[nodiscard]] auto get_material_texture_slot(
    const erhe::primitive::Material_texture_samplers& texture_samplers,
    const erhe::usd::Usd_material_texture_slot        slot
) -> const erhe::primitive::Material_texture_sampler&
{
    switch (slot) {
        case erhe::usd::Usd_material_texture_slot::base_color:         return texture_samplers.base_color;
        case erhe::usd::Usd_material_texture_slot::metallic_roughness: return texture_samplers.metallic_roughness;
        case erhe::usd::Usd_material_texture_slot::normal:             return texture_samplers.normal;
        case erhe::usd::Usd_material_texture_slot::occlusion:          return texture_samplers.occlusion;
        case erhe::usd::Usd_material_texture_slot::emissive:           return texture_samplers.emissive;
        default:                                                       return texture_samplers.base_color;
    }
}

// The image files the stage names, decoded into textures, with every
// material slot the loader recorded filled in. Shared by the import and the
// open path: neither can reach a texture through erhe::usd, which creates no
// GPU object at all.
[[nodiscard]] auto create_usd_textures(
    App_context&         context,
    erhe::usd::Usd_data& usd_data
) -> std::vector<std::shared_ptr<erhe::graphics::Texture>>
{
    std::vector<std::shared_ptr<erhe::graphics::Texture>> textures;
    textures.resize(usd_data.images.size());
    {
        erhe::gltf::Image_transfer image_transfer{*context.graphics_device};
        for (std::size_t i = 0, end = usd_data.images.size(); i < end; ++i) {
            textures[i] = load_usd_image(*context.graphics_device, image_transfer, usd_data.images[i]);
        }
        image_transfer.flush();
    }
    for (const erhe::usd::Usd_material_texture_binding& binding : usd_data.material_texture_bindings) {
        if ((binding.material_index >= usd_data.materials.size()) || (binding.image_index >= textures.size())) {
            continue;
        }
        const std::shared_ptr<erhe::primitive::Material>& material = usd_data.materials[binding.material_index];
        const std::shared_ptr<erhe::graphics::Texture>&   texture  = textures[binding.image_index];
        if (!material || !texture) {
            continue;
        }
        material->set_slot_texture(get_material_texture_slot(material->get_data().texture_samplers, binding.slot), texture);
    }
    return textures;
}

// The content-library attaches for the textures, materials, skins and
// animations one USD file contributed, in the order the glTF import builds
// them.
void append_usd_content_library_operations(
    App_context&                                                 context,
    const std::shared_ptr<Content_library>&                      content_library,
    const std::vector<std::shared_ptr<erhe::graphics::Texture>>& textures,
    const erhe::usd::Usd_data&                                   usd_data,
    const std::string&                                           path_string,
    std::vector<std::shared_ptr<Operation>>&                     operations
)
{
    for (std::size_t i = 0, end = textures.size(); i < end; ++i) {
        if (!textures[i]) {
            continue;
        }
        operations.push_back(
            make_library_attach_operation(
                context,
                content_library,
                textures[i],
                Gltf_source_reference{
                    .gltf_path  = path_string,
                    .item_name  = textures[i]->get_name(),
                    .item_index = static_cast<int>(i),
                    .item_type  = "texture",
                }
            )
        );
    }
    for (std::size_t i = 0, end = usd_data.materials.size(); i < end; ++i) {
        const std::shared_ptr<erhe::primitive::Material>& material = usd_data.materials[i];
        if (!material) {
            continue;
        }
        const Gltf_source_reference gltf_source{
            .gltf_path  = path_string,
            .item_name  = material->get_name(),
            .item_index = static_cast<int>(i),
            .item_type  = "material",
        };
        // A material the file placed is already a prim of the loaded tree
        // (doc/erhe/usd_compatibility_design.md U4), and the tree enters the scene
        // as a whole: the material needs the library's bookkeeping, not an
        // insert of its own. Only a material the file gave no place is
        // attached, which is what creates the `Materials` kind scope.
        if (material->get_parent().lock()) {
            content_library->set_gltf_source(material, gltf_source);
            continue;
        }
        operations.push_back(
            make_library_attach_operation(context, content_library, material, gltf_source)
        );
    }
    // The skins the file's skinned meshes bind, attached the way a glTF
    // file's skins are (doc/erhe/usd_compatibility_design.md K1). A skin is a
    // library resource with no place in the prim tree, so it always gets an
    // attach of its own; the skinned meshes already name it, and
    // Scene_root::register_mesh registers it with the scene when the tree
    // enters it.
    for (std::size_t i = 0, end = usd_data.skins.size(); i < end; ++i) {
        const std::shared_ptr<erhe::scene::Skin>& skin = usd_data.skins[i];
        if (!skin) {
            continue;
        }
        operations.push_back(
            make_library_attach_operation(
                context,
                content_library,
                skin,
                Gltf_source_reference{
                    .gltf_path  = path_string,
                    .item_name  = skin->get_name(),
                    .item_index = static_cast<int>(i),
                    .item_type  = "skin",
                }
            )
        );
    }
    // The animation the file's time-sampled xformOps became, attached the way
    // a glTF file's animations are. One with a prim of its own is placed by
    // place_usd_animations_and_sequences().
    for (std::size_t i = 0, end = usd_data.animations.size(); i < end; ++i) {
        const std::shared_ptr<erhe::scene::Animation>& animation = usd_data.animations[i];
        if (!animation || !usd_data.animation_stage_paths[i].empty()) {
            continue;
        }
        operations.push_back(
            make_library_attach_operation(
                context,
                content_library,
                animation,
                Gltf_source_reference{
                    .gltf_path  = path_string,
                    .item_name  = animation->get_name(),
                    .item_index = static_cast<int>(i),
                    .item_type  = "animation",
                }
            )
        );
    }
}

// The prim one USD prim path names, walked down from `root` by prim name.
// Null when no such prim is in the imported tree. `root` stands for the
// stage's pseudo-root: an item path excludes the root's own name (M1), so the
// first path element is one of the root's children.
[[nodiscard]] auto find_prim_hierarchy(
    const std::shared_ptr<erhe::Hierarchy>& root,
    const std::string&                      prim_path
) -> std::shared_ptr<erhe::Hierarchy>
{
    std::shared_ptr<erhe::Hierarchy> current = root;
    std::size_t                      position = 0;
    while ((position < prim_path.size()) && (current)) {
        while ((position < prim_path.size()) && (prim_path[position] == '/')) {
            ++position;
        }
        if (position >= prim_path.size()) {
            break;
        }
        const std::size_t separator = prim_path.find('/', position);
        const std::string element   = (separator == std::string::npos)
            ? prim_path.substr(position)
            : prim_path.substr(position, separator - position);
        position = (separator == std::string::npos) ? prim_path.size() : separator;

        std::shared_ptr<erhe::Hierarchy> next;
        for (const std::shared_ptr<erhe::Hierarchy>& child : current->get_children()) {
            if (child && (child->get_name() == element)) {
                next = child;
                break;
            }
        }
        current = next;
    }
    return current;
}

// The prims one USD file contributed, by raw pointer: what convert_node and
// convert_prim made, and nothing else.
[[nodiscard]] auto collect_file_prims(const erhe::usd::Usd_data& usd_data) -> std::set<const erhe::Item_base*>
{
    std::set<const erhe::Item_base*> prims;
    for (const std::shared_ptr<erhe::scene::Node>& node : usd_data.nodes) {
        if (node) {
            prims.insert(node.get());
        }
    }
    for (const std::shared_ptr<erhe::Typed>& prim : usd_data.prims) {
        if (prim) {
            prims.insert(prim.get());
        }
    }
    return prims;
}

// Give every prim of one subtree the content flag back. A resource prim of
// the same subtree - a material, a texture - is not in `prims` and keeps the
// flags it had (doc/erhe/usd_compatibility_design.md U4).
void enable_prim_content(
    const std::shared_ptr<erhe::Hierarchy>& item,
    const std::set<const erhe::Item_base*>& prims
)
{
    if (prims.count(item.get()) != 0) {
        item->enable_flag_bits(erhe::Item_flags::content);
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        if (child) {
            enable_prim_content(child, prims);
        }
    }
}

// The asset path key of the file one arc names: the stage's own file for an internal reference, and
// otherwise the asset path resolved against the referencing layer's directory.
[[nodiscard]] auto resolve_reference_asset_path(
    const std::filesystem::path& source_path,
    const std::string&           asset_path
) -> std::filesystem::path
{
    if (asset_path.empty()) {
        return make_asset_path_key(source_path); // internal reference: a prim of the same layer
    }
    return make_asset_path_key(source_path.parent_path() / std::filesystem::path{asset_path}); // an absolute one stays
}

// A MaterialX document, which a `references` arc can name and erhe's USD
// reader cannot open: it is an XML shading document, not a USD layer.
[[nodiscard]] auto is_materialx_document(const std::filesystem::path& path) -> bool
{
    std::string extension = erhe::file::to_string(path.extension());
    for (char& c : extension) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return extension == ".mtlx";
}

// True when `stage_path` is `prefix` or a prim below it. An empty prefix
// accepts every prim.
[[nodiscard]] auto is_under_prim_path(const std::string& stage_path, const std::string& prefix) -> bool
{
    if (prefix.empty()) {
        return true;
    }
    if (stage_path == prefix) {
        return true;
    }
    return (stage_path.size() > prefix.size()) &&
           (stage_path.compare(0, prefix.size(), prefix) == 0) &&
           (stage_path[prefix.size()] == '/');
}

// The prim one path names when a `class` prim holds it
// (doc/erhe/usd_compatibility_design.md X3). A prototype is converted where the class
// prim's holder is, so it is not below the tree's root at the path it has on
// the stage until the caller has moved it under the Style item the class prim
// becomes - which the prefab template load does not do. Null when no class
// prim holds the path.
[[nodiscard]] auto find_class_prototype(
    const erhe::usd::Usd_data& usd_data,
    const std::string&         prim_path
) -> std::shared_ptr<erhe::Hierarchy>
{
    for (const erhe::usd::Usd_class_prototype& prototype : usd_data.class_prototypes) {
        if (!is_under_prim_path(prim_path, prototype.stage_path)) {
            continue;
        }
        const std::shared_ptr<erhe::Hierarchy> item = std::dynamic_pointer_cast<erhe::Hierarchy>(prototype.item);
        if (!item) {
            continue;
        }
        if (prim_path == prototype.stage_path) {
            return item;
        }
        return find_prim_hierarchy(item, prim_path.substr(prototype.stage_path.size()));
    }
    return {};
}

// True when `prim_path` is a prototype of one of the file's point instancers
// (doc/erhe/usd_compatibility_design.md S1), or a prim below one. A prototype is
// held abstract where it sits, so the prim a reference names is content-less
// until the reference clones it.
[[nodiscard]] auto is_point_instancer_prototype_path(
    const erhe::usd::Usd_data& usd_data,
    const std::string&         prim_path
) -> bool
{
    for (const erhe::usd::Usd_point_instancer& instancer : usd_data.point_instancers) {
        for (const std::string& prototype_path : instancer.prototype_paths) {
            if (is_under_prim_path(prim_path, prototype_path)) {
                return true;
            }
        }
    }
    return false;
}

// Take the content flag off one subtree. The counterpart of
// enable_prim_content: what a prim held abstract gets, and what the clone of
// an arc a point instancer's prototype authors gets - the prototype's own
// content draws nowhere, only the instances' clones of it do.
void disable_prim_content(const std::shared_ptr<erhe::Hierarchy>& item)
{
    item->disable_flag_bits(erhe::Item_flags::content);
    for (const std::shared_ptr<erhe::Hierarchy>& child : item->get_children()) {
        if (child) {
            disable_prim_content(child);
        }
    }
}

// True when an arc at `stage_path` is inside a point instancer's prototype
// and is not the arc of the template being loaded, which makes what it brings
// in abstract. Such an arc IS
// instantiated - the prototype prim keeps it, so a save writes it back - but
// the content it brings in is held abstract like the rest of the prototype,
// so the prototype draws nothing at the instancer's origin. A template load
// rooted AT the prototype is the one case that keeps the content: that load
// is what builds the instances' shared content.
[[nodiscard]] auto is_abstract_prototype_arc(
    const erhe::usd::Usd_data& usd_data,
    const std::string&         stage_path,
    const std::string&         prim_path_prefix
) -> bool
{
    for (const erhe::usd::Usd_point_instancer& instancer : usd_data.point_instancers) {
        for (const std::string& prototype_path : instancer.prototype_paths) {
            if (prim_path_prefix == prototype_path) {
                continue;
            }
            if (is_under_prim_path(stage_path, prototype_path)) {
                return true;
            }
        }
    }
    return false;
}

// The `variants` selection an arc carries, in the terms the arc record
// speaks: erhe::Composition_arc names no erhe::usd type, because a prefab is
// a glTF file as readily as a USD one and erhe::usd is an optional
// dependency.
[[nodiscard]] auto to_composition_variant_selections(
    const std::vector<erhe::usd::Usd_variant_selection>& variant_selections
) -> std::vector<erhe::Composition_variant_selection>
{
    std::vector<erhe::Composition_variant_selection> result;
    result.reserve(variant_selections.size());
    for (const erhe::usd::Usd_variant_selection& entry : variant_selections) {
        result.push_back(erhe::Composition_variant_selection{entry.relative_path, entry.set_name, entry.variant_name});
    }
    return result;
}

// The same selection back in erhe::usd's terms, for the load arguments and
// for the writer.
[[nodiscard]] auto to_usd_variant_selections(
    const std::vector<erhe::Composition_variant_selection>& variant_selections
) -> std::vector<erhe::usd::Usd_variant_selection>
{
    std::vector<erhe::usd::Usd_variant_selection> result;
    result.reserve(variant_selections.size());
    for (const erhe::Composition_variant_selection& entry : variant_selections) {
        result.push_back(erhe::usd::Usd_variant_selection{entry.relative_path, entry.set_name, entry.variant_name});
    }
    return result;
}

// The entries of the selection carried into THIS file's load that reach the
// prim at `stage_path`, re-rooted at it. USD composes one variant set per
// prim out of the prim's whole index, so a selection made for a set of that
// prim selects the same set wherever its opinions come from - including the
// layers the prim's own arcs bring in, which erhe loads as templates of their
// own. The selection therefore travels down the arc.
[[nodiscard]] auto propagate_variant_selections(
    const std::string&                           incoming_root_prim_path,
    const std::vector<erhe::Composition_variant_selection>& incoming,
    const std::string&                           stage_path
) -> std::vector<erhe::Composition_variant_selection>
{
    std::vector<erhe::Composition_variant_selection> result;
    for (const erhe::Composition_variant_selection& entry : incoming) {
        const std::string absolute_path = entry.relative_path.empty()
            ? incoming_root_prim_path
            : (incoming_root_prim_path + "/" + entry.relative_path);
        if (absolute_path == stage_path) {
            result.push_back(erhe::Composition_variant_selection{std::string{}, entry.set_name, entry.variant_name});
            continue;
        }
        const std::string prefix = stage_path + "/";
        if (absolute_path.compare(0, prefix.size(), prefix) == 0) {
            result.push_back(
                erhe::Composition_variant_selection{absolute_path.substr(prefix.size()), entry.set_name, entry.variant_name}
            );
        }
    }
    return result;
}

// The selection one arc carries into its target: what the carrier prim
// authors for it, plus - stronger, because it is the outer opinion of one and
// the same set - what reached the carrier from the load above.
[[nodiscard]] auto merge_variant_selections(
    const std::vector<erhe::Composition_variant_selection>& propagated,
    const std::vector<erhe::Composition_variant_selection>& authored
) -> std::vector<erhe::Composition_variant_selection>
{
    std::vector<erhe::Composition_variant_selection> result = propagated;
    for (const erhe::Composition_variant_selection& entry : authored) {
        const std::vector<erhe::Composition_variant_selection>::const_iterator existing = std::find_if(
            result.cbegin(), result.cend(),
            [&entry](const erhe::Composition_variant_selection& kept) {
                return (kept.relative_path == entry.relative_path) && (kept.set_name == entry.set_name);
            }
        );
        if (existing == result.cend()) {
            result.push_back(entry);
        }
    }
    return result;
}

// The path of the prim at `stage_path` measured from `root_prim_path`, which
// is how a selection entry and a consumed variant set spell a prim below a
// template's root: empty for the root prim itself, and the path without the
// holding root and its separator below it. An empty root makes every path
// relative to the stage's pseudo-root, which is how a load of a whole file
// measures them.
[[nodiscard]] auto relative_prim_path(const std::string& stage_path, const std::string& root_prim_path) -> std::string
{
    if (stage_path == root_prim_path) {
        return std::string{};
    }
    if (root_prim_path.empty()) {
        return (!stage_path.empty() && (stage_path[0] == '/')) ? stage_path.substr(1) : stage_path;
    }
    return stage_path.substr(root_prim_path.size() + 1);
}

// One prim of a nested template named from the template holding it: the
// nested prim's own relative path below the carrier that brought it in.
[[nodiscard]] auto join_relative_prim_paths(const std::string& carrier_relative, const std::string& nested_relative) -> std::string
{
    if (carrier_relative.empty()) {
        return nested_relative;
    }
    if (nested_relative.empty()) {
        return carrier_relative;
    }
    return carrier_relative + "/" + nested_relative;
}

// Instantiate every composition arc the file's prims author
// (doc/erhe/usd_compatibility_design.md X1): one composition arc record per arc,
// in the order the arcs resolved to, each with a clone of the template the arc
// names below the carrier prim. `prim_path_prefix` limits this to one subtree,
// which is what a template load wants. Cloned meshes are pointed at
// `content_layer_id` and appended to `out_mesh_node_items` when non-null.
void resolve_usd_references(
    App_context&                                   context,
    Prefab_library&                                prefab_library,
    const erhe::usd::Usd_data&                     usd_data,
    const std::filesystem::path&                   source_path,
    const erhe::scene::Layer_id                    content_layer_id,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items,
    const std::string&                             prim_path_prefix,
    // The selection the arc that named this file carried in, and the stage
    // path its relative paths are measured from: it reaches the arcs of the
    // prims it names (propagate_variant_selections). A scene opened or
    // imported as itself has none.
    const std::string&                             incoming_selection_root = {},
    const std::vector<erhe::Composition_variant_selection>&   incoming_selections = {},
    // Filled, when non-null, with the variant sets the templates these arcs
    // bring in declare, re-rooted at `prim_path_prefix`: part of what the
    // template being loaded consumes (Prefab::consumed_variant_sets).
    std::vector<Prefab_variant_set_key>*           out_consumed_variant_sets = nullptr
)
{
    static_cast<void>(context);
    // The overrides of every carrier, applied once every arc of the file is
    // instantiated: a binding an override authors can name a material another
    // carrier's arc supplies (a body asset that takes its geometry from one
    // arc and its materials from another), which is only in the tree once
    // that carrier has its content.
    std::vector<std::pair<std::shared_ptr<erhe::scene::Node>, const std::vector<erhe::scene::Instance_override>*>> pending_overrides;
    for (const erhe::usd::Usd_prim_references& entry : usd_data.references) {
        // Re-set per arc: loading an arc's template sets breadcrumbs of its
        // own, and the phase between two arcs is this one.
        erhe::log::set_breadcrumb("usd: composition arcs");
        if (!is_under_prim_path(entry.stage_path, prim_path_prefix)) {
            continue;
        }
        const bool abstract_arc = is_abstract_prototype_arc(usd_data, entry.stage_path, prim_path_prefix);
        const std::shared_ptr<erhe::scene::Node> carrier = std::dynamic_pointer_cast<erhe::scene::Node>(entry.item);
        if (!carrier) {
            // A typeless or `Scope` carrier is imported as an `Xform`
            // (doc/erhe/usd_compatibility_design.md S1), so what is left here is a
            // prim of a type that carries no transform and cannot hold a
            // prefab instance.
            const std::shared_ptr<erhe::Typed> typed = std::dynamic_pointer_cast<erhe::Typed>(entry.item);
            const std::string_view type_name = typed ? typed->get_prim_type_name() : std::string_view{};
            log_parsers->warn(
                "USD prim '{}' of type '{}' authors composition arcs, which a prim of this type cannot hold - the arcs are not instantiated",
                entry.stage_path,
                type_name
            );
            continue;
        }
        const std::vector<erhe::Composition_variant_selection> propagated_selections =
            propagate_variant_selections(incoming_selection_root, incoming_selections, entry.stage_path);
        for (const erhe::usd::Usd_reference& reference : entry.references) {
            const std::filesystem::path target_path = resolve_reference_asset_path(source_path, reference.asset_path);
            if (is_materialx_document(target_path)) {
                log_parsers->warn(
                    "USD prim '{}' references '{}': a MaterialX document is not a USD layer - the arc is not instantiated",
                    entry.stage_path,
                    erhe::file::to_string(target_path)
                );
                continue;
            }
            const std::size_t children_before = carrier->get_children().size();
            const std::vector<erhe::Composition_variant_selection> arc_selections = merge_variant_selections(
                propagated_selections,
                to_composition_variant_selections(reference.variant_selections)
            );
            const std::shared_ptr<Prefab> prefab = prefab_library.get_or_load(
                target_path,
                reference.prim_path,
                arc_selections
            );
            if (!prefab) {
                log_parsers->error(
                    "USD prim '{}': failed to load reference target '{}'{} (missing file, no prims, or a reference cycle - see log)",
                    entry.stage_path,
                    erhe::file::to_string(target_path),
                    reference.prim_path
                );
                continue;
            }
            if (out_consumed_variant_sets != nullptr) {
                const std::string carrier_relative = relative_prim_path(entry.stage_path, prim_path_prefix);
                for (const Prefab_variant_set_key& consumed : prefab->consumed_variant_sets) {
                    out_consumed_variant_sets->push_back(
                        Prefab_variant_set_key{
                            join_relative_prim_paths(carrier_relative, consumed.relative_path),
                            consumed.set_name
                        }
                    );
                }
            }
            attach_prefab_instance(
                prefab,
                carrier,
                content_layer_id,
                abstract_arc ? nullptr : out_mesh_node_items,
                (reference.kind == erhe::usd::Usd_reference_kind::payload)
                    ? erhe::Composition_arc_kind::payload
                    : erhe::Composition_arc_kind::reference,
                nullptr,
                &arc_selections
            );
            if (abstract_arc) {
                const std::vector<std::shared_ptr<erhe::Hierarchy>>& children = carrier->get_children();
                for (std::size_t index = children_before, end = children.size(); index < end; ++index) {
                    disable_prim_content(children[index]);
                }
            }
        }
        // The overrides the referencing layer authored over the arcs
        // (doc/erhe/usd_compatibility_design.md X2): an entry names the item at its
        // relative path below the first arc that has one. A USD instance is
        // not sealed, so this needs no help from the attach.
        if (!entry.overrides.empty()) {
            pending_overrides.emplace_back(carrier, &entry.overrides);
        }
    }
    for (const std::pair<std::shared_ptr<erhe::scene::Node>, const std::vector<erhe::scene::Instance_override>*>& entry : pending_overrides) {
        erhe::scene::apply_instance_overrides(*entry.first.get(), *entry.second);
    }
}

// The path of the prim holding the prim at `stage_path`: everything before
// the last '/'. Empty for a top-level prim, which the stage's pseudo-root
// holds.
[[nodiscard]] auto parent_prim_path(const std::string& stage_path) -> std::string
{
    const std::size_t separator = stage_path.rfind('/');
    return (separator == std::string::npos) ? std::string{} : stage_path.substr(0, separator);
}

// One `class` prim as the Style item it is (doc/erhe/usd_compatibility_design.md X3),
// at the place the class prim has, with the classes it holds as Style items
// below it. A class prim's opinions are the style's local values, which is
// what a style is (doc/editor/style_library.md D25).
void create_usd_style(
    const erhe::usd::Usd_class_prim&                                                  class_prim,
    const std::shared_ptr<erhe::Hierarchy>&                                           parent,
    const std::vector<erhe::usd::Usd_class_prototype>&                                prototypes,
    std::map<std::string, std::shared_ptr<Style>>&                                    out_styles,
    std::vector<std::pair<const erhe::usd::Usd_class_prim*, std::shared_ptr<Style>>>& out_created
)
{
    std::shared_ptr<Style> style = std::make_shared<Style>(class_prim.name);
    style->set_parent(parent);
    erhe::scene::apply_property_values(
        *style.get(),
        class_prim.values,
        fmt::format("USD class {}", class_prim.stage_path)
    );
    out_styles.emplace(class_prim.stage_path, style);
    out_created.emplace_back(&class_prim, style);
    // The prototypes the class holds (X3) were converted where the class
    // prim's own holder is; they belong under the Style item, which is what
    // gives them the path the stage spells.
    for (const erhe::usd::Usd_class_prototype& prototype : prototypes) {
        if (prototype.class_path != class_prim.stage_path) {
            continue;
        }
        const std::shared_ptr<erhe::Hierarchy> item = std::dynamic_pointer_cast<erhe::Hierarchy>(prototype.item);
        if (!item) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (node) {
            // set_parent preserves the world transform by rewriting the local
            // one; a prototype keeps the transform it was authored with.
            const erhe::scene::Trs_transform parent_from_node = node->parent_from_node_transform();
            node->set_parent(style);
            node->set_parent_from_node(parent_from_node);
        } else {
            item->Hierarchy::set_parent(style);
        }
    }
    for (const erhe::usd::Usd_class_prim& child : class_prim.children) {
        create_usd_style(child, style, prototypes, out_styles, out_created);
    }
}

// The style one prim's `inherits` arcs name: the first target that resolved to
// a class prim. A second resolving target, a target that is a prim but not a
// class, and a target that names no prim of the file are each one warning -
// USD composes all of them, erhe's style layer takes one source (M7).
void assign_usd_style(
    erhe::Item_base&                                     item,
    const std::string&                                   stage_path,
    const std::vector<std::string>&                      inherits,
    const std::map<std::string, std::shared_ptr<Style>>& styles,
    const std::shared_ptr<erhe::Hierarchy>&              root
)
{
    std::shared_ptr<Style> chosen;
    for (const std::string& target : inherits) {
        const std::map<std::string, std::shared_ptr<Style>>::const_iterator i = styles.find(target);
        if (i != styles.end()) {
            if (!chosen) {
                chosen = i->second;
            } else {
                log_parsers->warn(
                    "USD prim '{}' also inherits from '{}' - a style has one source, so only the first target is used",
                    stage_path, target
                );
            }
            continue;
        }
        if (find_prim_hierarchy(root, target)) {
            log_parsers->warn("USD prim '{}' inherits from '{}', which is not a class prim - it becomes no style", stage_path, target);
        } else {
            log_parsers->warn("USD prim '{}' inherits from '{}', which names no prim of the file", stage_path, target);
        }
    }
    if (!chosen) {
        return;
    }
    if (!item.set_style(chosen)) {
        log_parsers->warn("USD prim '{}': the style '{}' would close a style chain cycle - it is not assigned", stage_path, chosen->get_name());
    }
}

// Every `class` prim of the file as a Style item, and every `inherits` arc as
// a style assignment (doc/erhe/usd_compatibility_design.md X3). The styles are
// created before the chains are set, so a class inheriting a class the file
// spells later resolves. This runs before the import's insert operation is
// built, so an undo of the import takes the styles out with the tree.
void resolve_usd_classes(
    const erhe::usd::Usd_data&              usd_data,
    const std::shared_ptr<erhe::Hierarchy>& root
)
{
    if (usd_data.classes.empty() && usd_data.prim_inherits.empty() && usd_data.class_prototypes.empty()) {
        return;
    }
    std::map<std::string, std::shared_ptr<Style>>                                    styles;
    std::vector<std::pair<const erhe::usd::Usd_class_prim*, std::shared_ptr<Style>>> created;
    for (const erhe::usd::Usd_class_prim& class_prim : usd_data.classes) {
        const std::string                parent_path = parent_prim_path(class_prim.stage_path);
        std::shared_ptr<erhe::Hierarchy> parent      = parent_path.empty()
            ? root
            : find_prim_hierarchy(root, parent_path);
        if (!parent) {
            log_parsers->warn(
                "USD class '{}' names a holding prim the import did not make - it is placed at the top level",
                class_prim.stage_path
            );
            parent = root;
        }
        create_usd_style(class_prim, parent, usd_data.class_prototypes, styles, created);
    }

    for (const std::pair<const erhe::usd::Usd_class_prim*, std::shared_ptr<Style>>& entry : created) {
        if (!entry.first->inherits.empty()) {
            assign_usd_style(*entry.second.get(), entry.first->stage_path, entry.first->inherits, styles, root);
        }
    }

    for (const erhe::usd::Usd_prim_inherits& entry : usd_data.prim_inherits) {
        if (!entry.item) {
            continue;
        }
        assign_usd_style(*entry.item.get(), entry.stage_path, entry.inherits, styles, root);
    }
}

// The Material prim one variant binding names, by the absolute stage path the
// file spelled: a material is a prim of the tree (U4), so its path below the
// prim the file was built under is the stage path without its leading '/'.
[[nodiscard]] auto find_material_by_stage_path(
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const std::string&                        material_path
) -> std::shared_ptr<erhe::primitive::Material>
{
    if (!container_node || material_path.empty() || (material_path.front() != '/')) {
        return {};
    }
    erhe::Hierarchy* const prim = erhe::find_by_path(*container_node.get(), material_path.substr(1));
    if ((prim == nullptr) || !erhe::is<erhe::primitive::Material>(prim)) {
        return {};
    }
    return std::static_pointer_cast<erhe::primitive::Material>(prim->shared_from_this());
}

// The `Animation` and `Animation_sequence` prims of the file (doc/erhe/usd.md,
// "Animation and sequence prims"), each at the place its prim has: they ride
// the loaded tree into the scene. The animations first, as the clips name them.
void place_usd_animations_and_sequences(
    App_context&                              context,
    const std::shared_ptr<Content_library>&   content_library,
    const erhe::usd::Usd_data&                usd_data,
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const std::string&                        path_string,
    std::vector<std::shared_ptr<Operation>>&  operations
)
{
    if (!content_library) {
        return;
    }
    const auto place = [&](const std::shared_ptr<erhe::Typed>& item, const std::string& stage_path, const std::size_t index, const char* const item_type) {
        const Gltf_source_reference source{
            .gltf_path  = path_string,
            .item_name  = item->get_name(),
            .item_index = static_cast<int>(index),
            .item_type  = item_type,
        };
        const std::string                      parent_path = parent_prim_path(stage_path);
        const std::shared_ptr<erhe::Hierarchy> parent      = parent_path.empty()
            ? std::static_pointer_cast<erhe::Hierarchy>(container_node)
            : find_prim_hierarchy(container_node, parent_path);
        if (parent) {
            item->set_parent(parent);
            content_library->set_gltf_source(item, source);
            return;
        }
        log_parsers->warn("USD prim '{}' names a holding prim the import did not make - the {} is placed in the scope of its kind", stage_path, item_type);
        operations.push_back(make_library_attach_operation(context, content_library, item, source));
    };
    for (std::size_t i = 0, end = usd_data.animations.size(); i < end; ++i) {
        if (!usd_data.animation_stage_paths[i].empty()) {
            place(usd_data.animations[i], usd_data.animation_stage_paths[i], i, "animation");
        }
    }
    for (std::size_t i = 0, end = usd_data.sequences.size(); i < end; ++i) {
        accept_loaded_arrangement(usd_data.sequences[i]);
        place(usd_data.sequences[i].sequence, usd_data.sequences[i].stage_path, i, "sequence");
    }
}

// The build info a brush's primitive is built with, which is the one the
// glTF loader gives an imported brush.
[[nodiscard]] auto make_brush_build_info(App_context& context) -> erhe::primitive::Build_info
{
    return erhe::primitive::Build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = true,
            .corner_points           = true,
            .centroid_points         = true,
        },
        .buffer_info = context.mesh_memory->make_primitive_buffer_info()
    };
}

// The `Brush` prims the file authored, as the Brush items they are
// (doc/erhe/usd_compatibility_design.md E4a): the geometry the reader took from the
// prim's `Mesh` child, the density and normal style it authored, and the
// material its `material:binding` names, at the place the prim has. A brush
// whose holding prim is in the loaded tree is parented there and rides that
// tree's insert, the way a material the file placed does; a brush the file
// gave no place gets an attach operation of its own, which is what creates
// the `Brushes` kind scope.
void resolve_usd_brushes(
    App_context&                              context,
    const std::shared_ptr<Content_library>&   content_library,
    const erhe::usd::Usd_data&                usd_data,
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const std::string&                        path_string,
    std::vector<std::shared_ptr<Operation>>&  operations
)
{
    if (usd_data.brushes.empty() || !content_library || (context.mesh_memory == nullptr)) {
        return;
    }
    const erhe::primitive::Build_info brush_build_info = make_brush_build_info(context);
    int                               brush_index      = 0;
    for (const erhe::usd::Usd_brush_prim& record : usd_data.brushes) {
        const Brush_data create_info{
            .context      = context,
            .name         = record.name,
            .build_info   = brush_build_info,
            .normal_style = normal_style_from_name(
                record.normal_style.empty() ? std::string_view{"corner_normals"} : std::string_view{record.normal_style}
            ),
            .geometry     = record.geometry,
            .density      = record.density,
        };
        // A geometry the file's Mesh prim built carries no edges, which a
        // brush needs; a geometry that already has them is left alone, the
        // way the glTF loader leaves an ERHE_geometry dump alone.
        if (record.geometry->get_mesh().edges.nb() == 0) {
            record.geometry->process({.flags =
                erhe::geometry::Geometry::process_flag_connect                       |
                erhe::geometry::Geometry::process_flag_build_edges                   |
                erhe::geometry::Geometry::process_flag_compute_facet_centroids       |
                erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
                erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
            });
        }
        const std::shared_ptr<Brush> brush = std::make_shared<Brush>(create_info);
        if (!record.material_path.empty()) {
            const std::shared_ptr<erhe::primitive::Material> material =
                find_material_by_stage_path(container_node, record.material_path);
            if (material) {
                brush->set_material(material);
            } else {
                log_parsers->warn(
                    "USD brush '{}' binds material '{}', which the file has no prim for - the binding is dropped",
                    record.stage_path, record.material_path
                );
            }
        }
        erhe::scene::apply_property_values(
            *brush.get(),
            record.values,
            fmt::format("USD brush {}", record.stage_path)
        );

        const Gltf_source_reference gltf_source{
            .gltf_path  = path_string,
            .item_name  = record.name,
            .item_index = brush_index,
            .item_type  = "brush",
        };
        ++brush_index;
        const std::string                      parent_path = parent_prim_path(record.stage_path);
        const std::shared_ptr<erhe::Hierarchy> parent      = parent_path.empty()
            ? std::static_pointer_cast<erhe::Hierarchy>(container_node)
            : find_prim_hierarchy(container_node, parent_path);
        if (parent) {
            brush->set_parent(parent);
            content_library->set_gltf_source(brush, gltf_source);
            continue;
        }
        log_parsers->warn(
            "USD brush '{}' names a holding prim the import did not make - it is placed in the Brushes scope",
            record.stage_path
        );
        operations.push_back(make_library_attach_operation(context, content_library, brush, gltf_source));
    }
}

// --------------------------------------------------------------------------
// Texture node graphs (doc/erhe/usd_node_graphs.md)
// --------------------------------------------------------------------------

// The material slots a USD file carries an image or a node graph for, in the
// order a save writes them.
class Usd_save_slot
{
public:
    erhe::primitive::Material_texture_sampler erhe::primitive::Material_texture_samplers::* member;
    erhe::usd::Usd_material_texture_slot                                                          slot;
    const char*                                                                                   name;
};

constexpr Usd_save_slot c_usd_save_slots[] = {
    {&erhe::primitive::Material_texture_samplers::base_color,         erhe::usd::Usd_material_texture_slot::base_color,         "base_color"},
    {&erhe::primitive::Material_texture_samplers::metallic_roughness, erhe::usd::Usd_material_texture_slot::metallic_roughness, "metallic_roughness"},
    {&erhe::primitive::Material_texture_samplers::normal,             erhe::usd::Usd_material_texture_slot::normal,             "normal"},
    {&erhe::primitive::Material_texture_samplers::occlusion,          erhe::usd::Usd_material_texture_slot::occlusion,          "occlusion"},
    {&erhe::primitive::Material_texture_samplers::emissive,           erhe::usd::Usd_material_texture_slot::emissive,           "emissive"}
};

// The USD value type of a texture graph pin, from the pin key each
// erhe::texgen::Value_type has (doc/erhe/usd_node_graphs.md 2.1).
[[nodiscard]] auto usd_texture_pin_type(const std::size_t pin_key, const std::string& owner) -> std::string
{
    switch (pin_key) {
        case Texture_pin_key::grayscale: return "float";
        case Texture_pin_key::rgb:       return "color3f";
        case Texture_pin_key::rgba:      return "color4f";
        case Texture_pin_key::sdf2d:     return "float";
        case Texture_pin_key::fill:      return "float4";
        default: break;
    }
    log_parsers->warn(
        "save_scene_usd: texture graph pin '{}' has value kind {}, which has no USD type - it is written as a token",
        owner, pin_key
    );
    return "token";
}

// The USD value type of a geometry graph pin, from the payload kind each
// Geometry_pin_key names (doc/erhe/usd_compatibility.md, "Geometry node graphs"):
// the value pins take the USD type of their value, and the opaque payload
// pins - geometry, points, instances, sdf, sdf function, material - are `token`, an erhe
// payload having no USD value and the connection being what matters.
[[nodiscard]] auto usd_geometry_pin_type(const std::size_t pin_key, const std::string& owner) -> std::string
{
    switch (pin_key) {
        case Geometry_pin_key::float_value: return "float";
        case Geometry_pin_key::int_value:   return "int";
        case Geometry_pin_key::bool_value:  return "bool";
        case Geometry_pin_key::vec3_value:  return "float3";
        case Geometry_pin_key::vec4_value:  return "float4";
        case Geometry_pin_key::mat4_value:  return "matrix4d";
        case Geometry_pin_key::geometry:
        case Geometry_pin_key::material:
        case Geometry_pin_key::points:
        case Geometry_pin_key::instances:
        case Geometry_pin_key::sdf:
        case Geometry_pin_key::sdf_function:
        case Geometry_pin_key::part:
        case Geometry_pin_key::profile:
        case Geometry_pin_key::leaf_arc:     return "token";
        default: break;
    }
    log_parsers->warn(
        "save_scene_usd: geometry graph pin '{}' has payload kind {}, which has no USD type - it is written as a token",
        owner, pin_key
    );
    return "token";
}

// Which USD spelling a tuple-valued node parameter takes: a texture graph's
// three and four component values are colors, a geometry graph's are
// quantities (a translation, a scale, a centre).
enum class Usd_tuple_form
{
    color,
    vector
};

// The shortest text that reads back as the same float, which is what keeps a
// save byte-identical to the one before it (R4).
[[nodiscard]] auto usd_float_text(const float value) -> std::string
{
    return fmt::format("{}", value);
}

// A nested parameter value - a gradient object, a curve array - travels as its
// JSON text as it stands: a string parameter crosses erhe::usd verbatim and
// the USDA writer escapes whatever quotes and backslashes the text carries
// (doc/erhe/usd.md, "Node graphs").
[[nodiscard]] auto usd_nested_json_text(const nlohmann::json& value) -> std::string
{
    return value.dump();
}

// The components of a USD tuple literal `(a, b, c)` as a JSON array of that
// many numbers.
[[nodiscard]] auto usd_float_tuple_json(const std::string& text, const std::size_t count) -> nlohmann::json
{
    nlohmann::json values   = nlohmann::json::array();
    std::size_t    position = 0;
    for (std::size_t index = 0; index < count; ++index) {
        while ((position < text.size()) && ((text[position] == '(') || (text[position] == ',') || (text[position] == ' '))) {
            ++position;
        }
        values.push_back(std::strtof(text.c_str() + position, nullptr));
        while ((position < text.size()) && (text[position] != ',') && (text[position] != ')')) {
            ++position;
        }
    }
    return values;
}

// One node parameter of the editor's JSON as the (USD type, USD literal text)
// pair the record carries (doc/erhe/usd_node_graphs.md 2.2).
void append_usd_node_graph_parameter(
    const std::string&                                name,
    const nlohmann::json&                             value,
    const Usd_tuple_form                              tuple_form,
    std::vector<erhe::usd::Usd_node_graph_parameter>& out_parameters
)
{
    const auto is_number_array = [&value](const std::size_t size) -> bool {
        if (!value.is_array() || (value.size() != size)) {
            return false;
        }
        for (const nlohmann::json& element : value) {
            if (!element.is_number()) {
                return false;
            }
        }
        return true;
    };
    const auto tuple_text = [&value](const std::size_t size) -> std::string {
        std::string text = "(";
        for (std::size_t index = 0; index < size; ++index) {
            if (index > 0) {
                text += ", ";
            }
            text += usd_float_text(value[index].get<float>());
        }
        text += ")";
        return text;
    };

    std::string usd_type;
    std::string text;
    if (value.is_boolean()) {
        usd_type = "bool";
        text     = value.get<bool>() ? "true" : "false";
    } else if (value.is_number_integer() || value.is_number_unsigned()) {
        usd_type = "int";
        text     = std::to_string(value.get<int>());
    } else if (value.is_number()) {
        usd_type = "float";
        text     = usd_float_text(value.get<float>());
    } else if (value.is_string()) {
        usd_type = "string";
        text     = value.get<std::string>();
    } else if (is_number_array(2)) {
        usd_type = "float2";
        text     = tuple_text(2);
    } else if (is_number_array(3)) {
        usd_type = (tuple_form == Usd_tuple_form::color) ? "color3f" : "float3";
        text     = tuple_text(3);
    } else if (is_number_array(4)) {
        usd_type = (tuple_form == Usd_tuple_form::color) ? "color4f" : "float4";
        text     = tuple_text(4);
    } else {
        usd_type = "string";
        text     = usd_nested_json_text(value);
    }
    out_parameters.push_back(
        erhe::usd::Usd_node_graph_parameter{.name = name, .usd_type = usd_type, .value = text}
    );
}

// The inverse: one recorded parameter back into the JSON kind the node's
// read_parameters takes.
void insert_usd_node_graph_parameter(
    const erhe::usd::Usd_node_graph_parameter& parameter,
    nlohmann::json&                            out_parameters
)
{
    if (parameter.usd_type == "float") {
        out_parameters[parameter.name] = std::strtof(parameter.value.c_str(), nullptr);
        return;
    }
    if (parameter.usd_type == "int") {
        out_parameters[parameter.name] = static_cast<int>(std::strtol(parameter.value.c_str(), nullptr, 10));
        return;
    }
    if (parameter.usd_type == "bool") {
        out_parameters[parameter.name] = (parameter.value == "true") || (parameter.value == "1");
        return;
    }
    if (parameter.usd_type == "float2") {
        out_parameters[parameter.name] = usd_float_tuple_json(parameter.value, 2);
        return;
    }
    if ((parameter.usd_type == "color3f") || (parameter.usd_type == "float3")) {
        out_parameters[parameter.name] = usd_float_tuple_json(parameter.value, 3);
        return;
    }
    if ((parameter.usd_type == "color4f") || (parameter.usd_type == "float4")) {
        out_parameters[parameter.name] = usd_float_tuple_json(parameter.value, 4);
        return;
    }
    const std::string& text = parameter.value;
    if (!text.empty() && ((text.front() == '{') || (text.front() == '['))) {
        nlohmann::json parsed = parse_json(text);
        if (parsed.is_discarded()) {
            // A file written before a nested value traveled verbatim spells it
            // with single quotes in place of its own double quotes, which is
            // not valid JSON - so the strict parse above decides, and only a
            // text it rejects is read in the old spelling.
            std::string json_text = text;
            std::replace(json_text.begin(), json_text.end(), '\'', '\"');
            parsed = parse_json(json_text);
        }
        if (!parsed.is_discarded()) {
            out_parameters[parameter.name] = parsed;
            return;
        }
    }
    out_parameters[parameter.name] = text;
}

// The pin of a node that carries a given name, or null when the node has no
// such pin.
// A pin name travels in the file as the USD identifier spelling of it (E1) -
// a geometry pin is named for the reader ("x size"), and an attribute name
// carries no space - so the name a record carries is matched against the
// spelling the pin would be written under.
[[nodiscard]] auto find_usd_graph_pin(
    etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const std::string&                                         name
) -> erhe::graph::Pin*
{
    for (erhe::graph::Pin& pin : pins) {
        if ((pin.get_name() == name) || (erhe::usd::sanitize_usd_identifier(pin.get_name()) == name)) {
            return &pin;
        }
    }
    return nullptr;
}

// The name output pin `index` of `pins` is written under. Output pins of a
// texture node are named by type, so a node with two `fill` outputs would
// write one property for both; a name that repeats gets its pin index
// appended, which makes every output property of a node unique.
[[nodiscard]] auto usd_output_pin_name(
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const std::size_t                                                index
) -> std::string
{
    const std::string name = erhe::usd::sanitize_usd_identifier(pins[index].get_name());
    for (std::size_t other = 0; other < pins.size(); ++other) {
        if ((other != index) && (erhe::usd::sanitize_usd_identifier(pins[other].get_name()) == name)) {
            return fmt::format("{}_{}", name, index);
        }
    }
    return name;
}

// The output pin a record's source pin name belongs to: the pin whose written
// name (usd_output_pin_name) it is. A file written before the index suffix
// names a repeated pin by its plain name, which takes the first pin of that
// name.
[[nodiscard]] auto find_usd_graph_output_pin(
    etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const std::string&                                         name
) -> erhe::graph::Pin*
{
    for (std::size_t index = 0; index < pins.size(); ++index) {
        if (usd_output_pin_name(pins, index) == name) {
            return &pins[index];
        }
    }
    return find_usd_graph_pin(pins, name);
}

// The parameter of `node` a record's parameter name belongs to: the node's
// own key whose USD identifier spelling the file carried. A name no key
// matches is taken as it stands, which is what a node whose keys changed
// since the save leaves the reader with.
[[nodiscard]] auto usd_graph_parameter_key(const nlohmann::json& node_parameters, const std::string& name) -> std::string
{
    for (
        nlohmann::json::const_iterator entry = node_parameters.cbegin(), end = node_parameters.cend();
        entry != end;
        ++entry
    ) {
        if (erhe::usd::sanitize_usd_identifier(entry.key()) == name) {
            return entry.key();
        }
    }
    return name;
}

// One node graph record as the graph asset it is
// (doc/erhe/usd_node_graphs.md 2.5, and section 4 for a geometry graph):
// the nodes through the factory in the record's order, each parameter back
// from its USD text, and the links by node and pin name. A node the factory
// does not make, and a link naming a node or a pin the rebuilt graph has not
// got, is one warning and is left out. The graph is left dirty, so the next
// frame's evaluation bakes it - which is how the glTF path leaves a loaded
// graph too (R3).
//
// The two graph kinds differ in the factory that makes a node and in what a
// node's owning asset is called, so both are handed in: `make_node` takes
// (context, node record) and `set_owning` takes (node, asset).
template <typename AssetT, typename NodeT, typename MakeNodeFn, typename SetOwningFn>
void rebuild_usd_graph_asset(
    App_context&                     context,
    const std::shared_ptr<AssetT>&   asset,
    const erhe::usd::Usd_node_graph& record,
    const MakeNodeFn&                make_node,
    const SetOwningFn&               set_owning
)
{
    constexpr uint64_t flags = erhe::Item_flags::content | erhe::Item_flags::show_in_ui;
    std::map<std::string, std::shared_ptr<NodeT>> nodes_by_name;
    for (const erhe::usd::Usd_node_graph_node& node_record : record.nodes) {
        const std::shared_ptr<NodeT> node = make_node(context, node_record);
        if (!node) {
            log_parsers->warn(
                "USD node graph '{}': node '{}' has type '{}', which the '{}' node factory does not make - it becomes no node",
                record.stage_path, node_record.name, node_record.type_name, record.format
            );
            continue;
        }
        // The node's own parameter keys, which is what maps a recorded name
        // back to the key `read_parameters` reads.
        nlohmann::json node_parameters = nlohmann::json::object();
        node->write_parameters(node_parameters);
        nlohmann::json parameters = nlohmann::json::object();
        for (const erhe::usd::Usd_node_graph_parameter& parameter : node_record.parameters) {
            erhe::usd::Usd_node_graph_parameter named = parameter;
            named.name = usd_graph_parameter_key(node_parameters, parameter.name);
            insert_usd_node_graph_parameter(named, parameters);
        }
        try {
            node->read_parameters(parameters);
        } catch (const std::exception& exception) {
            log_parsers->warn(
                "USD node graph '{}': node '{}' authors a parameter value the node does not take ({}) - the node's defaults stand",
                record.stage_path, node_record.name, exception.what()
            );
        }
        node->set_name(node_record.display_name.empty() ? node_record.name : node_record.display_name);
        if (node_record.has_position) {
            node->set_canvas_position(node_record.position_x, node_record.position_y);
        }
        node->enable_flag_bits(flags);
        set_owning(*node, asset);
        asset->nodes().push_back(node);
        asset->graph().register_node(node.get());
        node->mark_dirty();
        nodes_by_name[node_record.name] = node;
    }

    for (const erhe::usd::Usd_node_graph_node& node_record : record.nodes) {
        const typename std::map<std::string, std::shared_ptr<NodeT>>::const_iterator sink =
            nodes_by_name.find(node_record.name);
        if (sink == nodes_by_name.end()) {
            continue;
        }
        for (const erhe::usd::Usd_node_graph_pin& pin_record : node_record.inputs) {
            if (pin_record.source_node.empty()) {
                continue;
            }
            const typename std::map<std::string, std::shared_ptr<NodeT>>::const_iterator source =
                nodes_by_name.find(pin_record.source_node);
            if (source == nodes_by_name.end()) {
                log_parsers->warn(
                    "USD node graph '{}': '{}.{}' names source node '{}', which the graph has not got - the link is dropped",
                    record.stage_path, node_record.name, pin_record.name, pin_record.source_node
                );
                continue;
            }
            erhe::graph::Pin* const source_pin = find_usd_graph_output_pin(source->second->get_output_pins(), pin_record.source_pin);
            erhe::graph::Pin* const sink_pin   = find_usd_graph_pin(sink->second->get_input_pins(), pin_record.name);
            if ((source_pin == nullptr) || (sink_pin == nullptr)) {
                log_parsers->warn(
                    "USD node graph '{}': '{}.{}' names pin '{}.{}', which the rebuilt nodes have not got - the link is dropped",
                    record.stage_path, node_record.name, pin_record.name, pin_record.source_node, pin_record.source_pin
                );
                continue;
            }
            if (!asset->graph().are_keys_compatible(source_pin->get_key(), sink_pin->get_key())) {
                log_parsers->warn(
                    "USD node graph '{}': the link '{}.{}' -> '{}.{}' was refused (incompatible pin types)",
                    record.stage_path, pin_record.source_node, pin_record.source_pin, node_record.name, pin_record.name
                );
                continue;
            }
            if (asset->graph().connect(source_pin, sink_pin) == nullptr) {
                log_parsers->warn(
                    "USD node graph '{}': the link '{}.{}' -> '{}.{}' was refused (it would create a cycle)",
                    record.stage_path, pin_record.source_node, pin_record.source_pin, node_record.name, pin_record.name
                );
            }
        }
    }
    asset->graph().mark_dirty();
    log_parsers->info(
        "USD node graph '{}' loaded ({} nodes)", record.stage_path, asset->nodes().size()
    );
}

// The geometry a geometry graph's `result` child carried, as the graph's
// baked products: what a `Graph_mesh` rebuilt from a record with no node has
// to show (doc/erhe/usd_node_graphs.md section 4). The products are the
// ones an evaluation publishes - the geometry and a renderable primitive
// built from it - so a bound prim materializes the file's result the way it
// materializes a bake.
void apply_usd_graph_mesh_result(
    App_context&                     context,
    Graph_mesh&                      graph_mesh,
    const erhe::usd::Usd_node_graph& record
)
{
    if (context.mesh_memory == nullptr) {
        return;
    }
    if (record.geometry->get_mesh().facets.nb() == 0) {
        log_parsers->warn(
            "USD node graph '{}': the `result` child holds no facet - the graph shows nothing",
            record.stage_path
        );
        return;
    }
    const erhe::primitive::Build_info build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = true,
            .corner_points           = true,
            .centroid_points         = true
        },
        .buffer_info = context.mesh_memory->make_primitive_buffer_info()
    };
    const std::shared_ptr<erhe::primitive::Primitive> primitive =
        std::make_shared<erhe::primitive::Primitive>(record.geometry);
    if (!primitive->make_renderable_mesh(build_info, erhe::primitive::Normal_style::point_normals)) {
        log_parsers->warn(
            "USD node graph '{}': the `result` child did not build a renderable mesh - the graph shows nothing",
            record.stage_path
        );
        return;
    }
    if (!primitive->make_raytrace()) {
        log_parsers->warn("USD node graph '{}': the `result` child did not build a raytrace shape", record.stage_path);
    }
    Graph_mesh_baked_products products;
    products.geometry  = record.geometry;
    products.primitive = primitive;
    graph_mesh.set_baked_products(products);
}

// A stage path as the item path of the same prim: the leading `/` dropped.
// The scene block spells a prim's path the way an item does (M1), while
// `erhe::usd` hands back and plans stage paths, so this is the one conversion
// between the two.
[[nodiscard]] auto usd_item_path_of(const std::string& stage_path) -> std::string
{
    return ((!stage_path.empty()) && (stage_path.front() == '/'))
        ? stage_path.substr(1)
        : stage_path;
}

// What the `erhe:scene` customLayerData block carries for one geometry graph
// asset: the state of a `Graph_mesh` a `NodeGraph` prim has no form for. The
// prims bound to the graph are the scene prims whose
// Geometry_graph_mesh.graph_mesh value names it - an object reference, which
// no `erhe:` custom attribute can carry (doc/erhe/usd_compatibility.md, property
// system) - and the display / ghost designations are the graph's own
// (Houdini flags, which USD has no counterpart for). Paths are item
// reference paths (M1), the form every prim is addressed by.
class Usd_graph_mesh_state final
{
public:
    std::string              graph_path;
    std::string              display_node;
    std::string              ghost_node;
    std::vector<std::string> bound_prims;
};

// The `NodeGraph` prims the file marked, as the graph assets they are
// (doc/erhe/usd_node_graphs.md 2.5 and section 4): a `Graph_texture` for a
// texture graph and a `Graph_mesh` for a geometry graph, with the material
// slots the file feeds from a texture graph and the scene prims the scene
// block binds to a geometry graph. A graph whose holding prim is in the
// loaded tree is parented there, the way a brush is; a graph the file gave no
// place gets an attach operation of its own, which is what creates the kind
// scope. Runs after the materials exist, so a slot binding finds the material
// it names.
void resolve_usd_node_graphs(
    App_context&                              context,
    const std::shared_ptr<Content_library>&   content_library,
    const erhe::usd::Usd_data&                usd_data,
    const std::vector<Usd_graph_mesh_state>&  graph_mesh_states,
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const std::string&                        path_string,
    std::vector<std::shared_ptr<Operation>>&  operations
)
{
    if (usd_data.node_graphs.empty() || !content_library) {
        return;
    }
    std::map<std::string, std::shared_ptr<Graph_texture>> texture_graphs_by_path;
    std::map<std::string, std::shared_ptr<Graph_mesh>>    mesh_graphs_by_path;
    int                                                   graph_index = 0;
    for (const erhe::usd::Usd_node_graph& record : usd_data.node_graphs) {
        std::shared_ptr<erhe::Typed> asset;
        const char*                  item_type = nullptr;
        if (record.format == erhe::usd::c_texture_graph_format) {
            const std::shared_ptr<Graph_texture> graph_texture = std::make_shared<Graph_texture>(record.name);
            // The graph's own node descriptors come before its nodes, which may be of their types.
            if (!record.descriptors.empty()) {
                const nlohmann::json descriptors = parse_json(record.descriptors);
                Embedded_descriptor_table embedded;
                const std::string refusal = descriptors.is_discarded()
                    ? std::string{"the text is no JSON"}
                    : embedded.read_json(descriptors);
                if (!refusal.empty()) {
                    // As the graph JSON load: a refused table fails the graph.
                    log_parsers->error("USD node graph '{}': its node descriptors are refused ({}) - it becomes no asset", record.stage_path, refusal);
                    continue;
                }
                graph_texture->set_embedded_descriptors(std::move(embedded));
            }
            // The group assets resolve the names their nodes use in the descriptors read above.
            if (!record.groups.empty()) {
                const nlohmann::json groups = parse_json(record.groups);
                Embedded_group_table embedded_groups;
                const std::string refusal = groups.is_discarded()
                    ? std::string{"the text is no JSON"}
                    : embedded_groups.read_json(groups, graph_texture->get_embedded_descriptors());
                if (!refusal.empty()) {
                    log_parsers->error("USD node graph '{}': its group assets are refused ({}) - it becomes no asset", record.stage_path, refusal);
                    continue;
                }
                graph_texture->set_embedded_groups(std::move(embedded_groups));
            }
            rebuild_usd_graph_asset<Graph_texture, Texture_graph_node>(
                context, graph_texture, record,
                [&graph_texture](App_context& node_context, const erhe::usd::Usd_node_graph_node& node_record) {
                    return make_texture_graph_node(
                        node_context, graph_texture->get_embedded_descriptors(), graph_texture->get_embedded_groups(), node_record.type_name
                    );
                },
                [](Texture_graph_node& node, const std::shared_ptr<Graph_texture>& owner) {
                    node.set_owning_graph_texture(owner);
                }
            );
            graph_texture->set_time(record.time);
            graph_texture->on_loaded(); // doc/editor/graph_texture.md "Stored bakes"
            texture_graphs_by_path[record.stage_path] = graph_texture;
            asset     = graph_texture;
            item_type = "graph_texture";
        } else if (record.format == erhe::usd::c_geometry_graph_format) {
            const std::shared_ptr<Graph_mesh> graph_mesh = std::make_shared<Graph_mesh>(record.name);
            // The group assets come before the nodes, which may be instances of them.
            if (!record.groups.empty()) {
                const nlohmann::json groups = parse_json(record.groups);
                Embedded_group_table embedded_groups;
                const std::string refusal = groups.is_discarded()
                    ? std::string{"the text is no JSON"}
                    : embedded_groups.read_json(groups, get_geometry_group_lookup());
                if (!refusal.empty()) {
                    log_parsers->error("USD node graph '{}': its group assets are refused ({}) - it becomes no asset", record.stage_path, refusal);
                    continue;
                }
                graph_mesh->set_embedded_groups(std::move(embedded_groups));
            }
            std::vector<std::string> type_names;
            for (const erhe::usd::Usd_node_graph_node& node_record : record.nodes) {
                type_names.push_back(node_record.type_name);
            }
            if (count_instantiated_nodes(type_names, graph_mesh->get_embedded_groups()) > embedded_group_max_instantiated_nodes) {
                log_parsers->error(
                    "USD node graph '{}': its groups instantiate more than {} nodes - it becomes no asset",
                    record.stage_path, embedded_group_max_instantiated_nodes
                );
                continue;
            }
            rebuild_usd_graph_asset<Graph_mesh, Geometry_graph_node>(
                context, graph_mesh, record,
                [&graph_mesh](App_context& node_context, const erhe::usd::Usd_node_graph_node& node_record) {
                    // The names alone tell a saved group instance; its values follow in read_parameters().
                    nlohmann::json parameter_names = nlohmann::json::object();
                    for (const erhe::usd::Usd_node_graph_parameter& parameter : node_record.parameters) {
                        parameter_names[parameter.name] = nullptr;
                    }
                    return make_saved_geometry_graph_node(node_context, graph_mesh->get_embedded_groups(), node_record.type_name, parameter_names);
                },
                [](Geometry_graph_node& node, const std::shared_ptr<Graph_mesh>& owner) {
                    node.set_owner(owner);
                }
            );
            // A graph the file carried no node for keeps the geometry its
            // `result` child holds: that child is then the only statement of
            // what the graph makes (doc/erhe/usd_node_graphs.md section
            // 4). A graph that has nodes re-evaluates instead, and its own
            // bake is what its bound prims get.
            if (record.nodes.empty() && record.geometry) {
                apply_usd_graph_mesh_result(context, *graph_mesh.get(), record);
            }
            // Keyed the way the scene block spells a path: an item path,
            // which is the planned stage path without its leading .
            mesh_graphs_by_path[usd_item_path_of(record.stage_path)] = graph_mesh;
            asset     = graph_mesh;
            item_type = "graph_mesh";
        } else if (record.format == erhe::usd::c_schematic_format) {
            continue; // open_usd_schematic(); an import leaves the schematic of its target scene alone
        } else {
            log_parsers->warn(
                "USD node graph '{}' is marked '{}', which is no graph kind erhe reads - it becomes no asset",
                record.stage_path, record.format
            );
            continue;
        }

        const Gltf_source_reference gltf_source{
            .gltf_path  = path_string,
            .item_name  = record.name,
            .item_index = graph_index,
            .item_type  = item_type,
        };
        ++graph_index;
        const std::string                      parent_path = parent_prim_path(record.stage_path);
        const std::shared_ptr<erhe::Hierarchy> parent      = parent_path.empty()
            ? std::static_pointer_cast<erhe::Hierarchy>(container_node)
            : find_prim_hierarchy(container_node, parent_path);
        if (parent) {
            asset->set_parent(parent);
            content_library->set_gltf_source(asset, gltf_source);
            continue;
        }
        operations.push_back(make_library_attach_operation(context, content_library, asset, gltf_source));
    }

    for (const erhe::usd::Usd_material_graph_binding& binding : usd_data.material_graph_bindings) {
        const std::map<std::string, std::shared_ptr<Graph_texture>>::const_iterator graph =
            texture_graphs_by_path.find(binding.graph_path);
        if ((graph == texture_graphs_by_path.end()) || (binding.material_index >= usd_data.materials.size())) {
            log_parsers->warn(
                "USD material slot binding to node graph '{}' is not resolved - the slot stays unbound",
                binding.graph_path
            );
            continue;
        }
        const std::shared_ptr<erhe::primitive::Material>& material = usd_data.materials[binding.material_index];
        if (!material) {
            continue;
        }
        for (const Usd_save_slot& slot : c_usd_save_slots) {
            if (slot.slot != binding.slot) {
                continue;
            }
            const erhe::primitive::Material_texture_sampler& sampler = material->get_data().texture_samplers.*(slot.member);
            material->set_slot_texture(sampler, graph->second);
            break;
        }
    }

    // The scene block's geometry graph state: every prim bound to a graph
    // gets its Geometry_graph_mesh.graph_mesh value back, and the graph gets
    // its display / ghost designation back. Nothing is applied here - a
    // loaded graph is born dirty, so the first evaluation pushes the bake,
    // the way the glTF load leaves it.
    for (const Usd_graph_mesh_state& state : graph_mesh_states) {
        const std::map<std::string, std::shared_ptr<Graph_mesh>>::const_iterator graph =
            mesh_graphs_by_path.find(state.graph_path);
        if (graph == mesh_graphs_by_path.end()) {
            log_parsers->warn(
                "USD scene state names geometry graph '{}', which the file holds no NodeGraph prim for - its bindings are dropped",
                state.graph_path
            );
            continue;
        }
        const std::shared_ptr<Graph_mesh>& graph_mesh = graph->second;
        for (const std::string& prim_path : state.bound_prims) {
            const std::shared_ptr<erhe::Hierarchy>   prim = find_prim_hierarchy(container_node, prim_path);
            const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(prim);
            if (!node) {
                log_parsers->warn(
                    "USD scene state binds '{}' to geometry graph '{}', and the file holds no such prim - the binding is dropped",
                    prim_path, state.graph_path
                );
                continue;
            }
            set_geometry_graph_mesh(*node.get(), graph_mesh);
        }
        const auto node_id_by_name = [&graph_mesh, &state](const std::string& name) -> std::size_t {
            if (name.empty()) {
                return 0;
            }
            for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh->nodes()) {
                if (node && (node->get_name() == name)) {
                    return node->get_id();
                }
            }
            log_parsers->warn(
                "USD scene state designates node '{}' of geometry graph '{}', which the graph has not got - the designation is dropped",
                name, state.graph_path
            );
            return 0;
        };
        graph_mesh->graph().set_display_node_id(node_id_by_name(state.display_node));
        graph_mesh->graph().set_ghost_node_id  (node_id_by_name(state.ghost_node));
    }
}

// One graph asset as the writer's record
// (doc/erhe/usd_node_graphs.md 2.5): the given nodes of the graph in order,
// each with its parameters as (USD type, text) pairs and its pins with the
// links into them, and the graph's interface output taken from the `output`
// sink node's linked input - the value a material slot names (R2). The two
// graph kinds differ in the USD type a pin takes and in the spelling a
// tuple-valued parameter takes, so both are handed in.
template <typename AssetT, typename NodeT, typename PinTypeFn>
[[nodiscard]] auto make_usd_node_graph_record(
    const std::shared_ptr<AssetT>& asset,
    const std::vector<std::shared_ptr<NodeT>>& nodes,
    const std::string_view         format,
    const Usd_tuple_form           tuple_form,
    const PinTypeFn&               pin_type
) -> erhe::usd::Usd_save_node_graph
{
    erhe::usd::Usd_save_node_graph record{};
    record.item   = asset;
    record.format = std::string{format};

    // The record's node names are what its links name, so they are made
    // unique here rather than by the writer's prim naming (M2).
    std::set<std::string>                           taken_names;
    std::map<const erhe::graph::Node*, std::string> names_by_node;
    for (const std::shared_ptr<NodeT>& node : nodes) {
        const std::string base   = std::string{node->get_name()};
        std::string       name   = base;
        int               suffix = 1;
        while (taken_names.count(name) != 0) {
            name = fmt::format("{}_{}", base, suffix);
            ++suffix;
        }
        taken_names.insert(name);
        names_by_node[node.get()] = name;
    }

    const auto pin_source = [&names_by_node](const erhe::graph::Pin& pin, erhe::usd::Usd_node_graph_pin& out_pin) {
        for (const erhe::graph::Link* link : pin.get_links()) {
            const erhe::graph::Pin* const source = link->get_source();
            if ((source == nullptr) || (source == &pin)) {
                continue;
            }
            const std::map<const erhe::graph::Node*, std::string>::const_iterator i =
                names_by_node.find(source->get_owner_node());
            if (i == names_by_node.end()) {
                continue;
            }
            out_pin.source_node = i->second;
            const erhe::graph::Node* const owner = source->get_owner_node();
            const auto& source_pins = owner->get_output_pins();
            const std::size_t source_index = static_cast<std::size_t>(source - source_pins.data());
            out_pin.source_pin  = usd_output_pin_name(source_pins, source_index);
            return;
        }
    };

    for (const std::shared_ptr<NodeT>& node : nodes) {
        erhe::usd::Usd_node_graph_node node_record{};
        node_record.name         = names_by_node[node.get()];
        node_record.display_name = std::string{node->get_name()};
        node_record.type_name    = node->get_factory_type_name();
        if (node->has_canvas_position()) {
            node_record.has_position = true;
            node_record.position_x   = node->get_canvas_x();
            node_record.position_y   = node->get_canvas_y();
        }
        nlohmann::json parameters = nlohmann::json::object();
        node->write_parameters(parameters);
        for (
            nlohmann::json::const_iterator entry = parameters.cbegin(), end = parameters.cend();
            entry != end;
            ++entry
        ) {
            // The texture output node names the scene it assigns its bake
            // into, which it picks among the open scenes and otherwise
            // derives from the graph's own host. A USD file is one scene, so
            // the name is both meaningless in the file and a value a save of
            // a reloaded scene would spell differently (R4); the reload
            // derives it from the host instead.
            if (entry.key() == "scene") {
                continue;
            }
            append_usd_node_graph_parameter(
                erhe::usd::sanitize_usd_identifier(entry.key()), entry.value(), tuple_form, node_record.parameters
            );
        }
        for (const erhe::graph::Pin& pin : node->get_input_pins()) {
            erhe::usd::Usd_node_graph_pin pin_record{
                .name       = erhe::usd::sanitize_usd_identifier(pin.get_name()),
                .value_type = pin_type(pin.get_key(), fmt::format("{}.{}", node_record.name, pin.get_name()))
            };
            pin_source(pin, pin_record);
            node_record.inputs.push_back(std::move(pin_record));
        }
        for (std::size_t index = 0, end = node->get_output_pins().size(); index < end; ++index) {
            const erhe::graph::Pin& pin = node->get_output_pins()[index];
            node_record.outputs.push_back(
                erhe::usd::Usd_node_graph_pin{
                    .name       = usd_output_pin_name(node->get_output_pins(), index),
                    .value_type = pin_type(pin.get_key(), fmt::format("{}.{}", node_record.name, pin.get_name()))
                }
            );
        }
        record.nodes.push_back(std::move(node_record));
    }

    // The interface output: the linked input of the graph's `output` sink
    // node, which is the value a material slot can name.
    for (std::size_t index = 0, end = record.nodes.size(); index < end; ++index) {
        if (record.nodes[index].type_name != "output") {
            continue;
        }
        for (const erhe::usd::Usd_node_graph_pin& pin : record.nodes[index].inputs) {
            if (pin.source_node.empty()) {
                continue;
            }
            record.outputs.push_back(pin);
            break;
        }
        if (!record.outputs.empty()) {
            break;
        }
    }
    return record;
}

// The scene's node graphs as the writer's records: every texture graph and
// every geometry graph the content library holds. The material slots fed from
// a texture graph are recorded alongside, so the writer connects them to the
// graph instead of writing a `UsdUVTexture`; a geometry graph hands over its
// evaluated geometry, which the writer writes as the graph's `result` child
// (doc/erhe/usd_node_graphs.md section 4).
void collect_usd_node_graphs(
    const Content_library&                                         content_library,
    const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials,
    std::vector<erhe::usd::Usd_save_node_graph>&                   out_node_graphs,
    std::vector<erhe::usd::Usd_save_material_graph_binding>&       out_bindings
)
{
    std::map<const erhe::graphics::Texture_reference*, std::shared_ptr<const erhe::Item_base>> written_graphs;
    for (const std::shared_ptr<Graph_texture>& graph_texture : content_library.get_all<Graph_texture>()) {
        if (!graph_texture) {
            continue;
        }
        written_graphs[static_cast<const erhe::graphics::Texture_reference*>(graph_texture.get())] = graph_texture;
        erhe::usd::Usd_save_node_graph record = make_usd_node_graph_record<Graph_texture, Texture_graph_node>(
            graph_texture,
            graph_texture->nodes(),
            erhe::usd::c_texture_graph_format,
            Usd_tuple_form::color,
            &usd_texture_pin_type
        );
        std::string          refusal;
        const nlohmann::json descriptors = write_embedded_descriptors_json(graph_texture->nodes(), refusal);
        const nlohmann::json groups      = descriptors.is_null() ? nlohmann::json{} : write_embedded_groups_json(graph_texture->nodes(), refusal);
        if (descriptors.is_null() || groups.is_null()) {
            log_parsers->error("USD save: Graph Texture '{}' is not written: {}", graph_texture->get_name(), refusal);
            continue;
        }
        if (!descriptors.empty()) {
            record.descriptors = descriptors.dump();
        }
        if (!groups.empty()) {
            record.groups = groups.dump();
        }
        record.time = graph_texture->get_time();
        out_node_graphs.push_back(std::move(record));
    }
    for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library.get_all<Graph_mesh>()) {
        if (!graph_mesh) {
            continue;
        }
        erhe::usd::Usd_save_node_graph record = make_usd_node_graph_record<Graph_mesh, Geometry_graph_node>(
            graph_mesh,
            graph_mesh->nodes(),
            erhe::usd::c_geometry_graph_format,
            Usd_tuple_form::vector,
            &usd_geometry_pin_type
        );
        // What the graph's last evaluation made, written as the `result`
        // child a viewer without erhe sees. A graph that has evaluated
        // nothing hands over none.
        record.geometry = graph_mesh->get_baked_products().geometry;
        std::string          refusal;
        const nlohmann::json groups = write_geometry_groups_json(graph_mesh->nodes(), refusal);
        if (groups.is_null()) {
            log_parsers->error("USD save: Graph Mesh '{}' is not written: {}", graph_mesh->get_name(), refusal);
            continue;
        }
        if (!groups.empty()) {
            record.groups = groups.dump();
        }
        out_node_graphs.push_back(std::move(record));
    }

    for (std::size_t material_index = 0, end = materials.size(); material_index < end; ++material_index) {
        const std::shared_ptr<erhe::primitive::Material>& material = materials[material_index];
        if (!material) {
            continue;
        }
        for (const Usd_save_slot& slot : c_usd_save_slots) {
            const erhe::primitive::Material_texture_sampler& sampler = material->get_data().texture_samplers.*(slot.member);
            const std::map<const erhe::graphics::Texture_reference*, std::shared_ptr<const erhe::Item_base>>::const_iterator graph =
                written_graphs.find(sampler.texture_reference.get());
            if (graph == written_graphs.end()) {
                continue;
            }
            out_bindings.push_back(
                erhe::usd::Usd_save_material_graph_binding{
                    .material_index = material_index,
                    .slot           = slot.slot,
                    .graph          = graph->second
                }
            );
        }
    }
}

// The path the scene block names a prim by: the path `erhe::usd` plans for
// it, in the item-path spelling. The planned path is where the write lands
// the prim - the `World` prim that gathers several top-level prims, the
// identifier spelling of every name and the sibling-unique suffix included -
// so it is also the path the item has once the file is opened again, and an
// entry that carries it matches exactly. A prim the write leaves out has no
// planned path and is named in a warning by the caller.
[[nodiscard]] auto planned_item_path(
    const std::map<const erhe::Item_base*, std::string>& planned_paths,
    const erhe::Item_base&                               item
) -> std::string
{
    const std::map<const erhe::Item_base*, std::string>::const_iterator i = planned_paths.find(&item);
    return (i == planned_paths.end()) ? std::string{} : usd_item_path_of(i->second);
}

// Whether the parameter of a schematic's node names a scene node: by its uid, as write_parameters() of the node has it.
[[nodiscard]] auto is_schematic_scene_node_parameter(const std::string_view type_name, const std::string_view name) -> bool
{
    return ((type_name == c_schematic_piece_type_name) && (name == "node")) || (is_schematic_handle_type(type_name) && (name == c_schematic_anchor_parameter));
}

// The file's schematic into the scene being opened. A `NodeGraph` prim names a scene node by its prim path, as a USD
// file holds no node uids; the piece node takes the uid of the node the prim became.
void open_usd_schematic(App_context& context, const erhe::usd::Usd_data& usd_data, const std::shared_ptr<erhe::scene::Node>& container_node, Scene_root& scene_root)
{
    for (const erhe::usd::Usd_node_graph& file_record : usd_data.node_graphs) {
        if (file_record.format != erhe::usd::c_schematic_format) {
            continue;
        }
        erhe::usd::Usd_node_graph record = file_record;
        for (erhe::usd::Usd_node_graph_node& node : record.nodes) {
            for (erhe::usd::Usd_node_graph_parameter& parameter : node.parameters) {
                if (!is_schematic_scene_node_parameter(node.type_name, parameter.name) || parameter.value.empty()) {
                    continue;
                }
                const std::shared_ptr<erhe::Hierarchy> prim = find_prim_hierarchy(container_node, parameter.value);
                if (!prim) {
                    log_parsers->warn("USD schematic names '{}', and the file holds no such prim", parameter.value);
                }
                if (prim) {
                    parameter.value = prim->get_gltf_uid();
                } else if (node.type_name == c_schematic_piece_type_name) {
                    parameter.value.clear();
                } // an anchor keeps the name, which no node has: a handle without an anchor is one at the scene's origin
            }
        }
        const std::shared_ptr<Scene_schematic> schematic = std::dynamic_pointer_cast<Scene_schematic>(scene_root.get_schematic(context).shared_from_this());
        rebuild_usd_graph_asset<Scene_schematic, Geometry_graph_node>(
            context, schematic, record,
            [&schematic](App_context&, const erhe::usd::Usd_node_graph_node& node_record) { return schematic->make_loaded_node(node_record.type_name); },
            [](Geometry_graph_node& node, const std::shared_ptr<Scene_schematic>& owner) { node.set_owner(owner); }
        );
        schematic->finish_load();
        return;
    }
}

// The piece nodes' scene nodes by the paths the write plans for them; nodes are those of the record, in its order.
void name_usd_schematic_nodes(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const std::map<const erhe::Item_base*, std::string>&     planned_paths,
    erhe::usd::Usd_save_node_graph&                          record
)
{
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const std::shared_ptr<erhe::scene::Node> node = nodes[i]->get_referenced_scene_node();
        if (!node) {
            continue;
        }
        for (erhe::usd::Usd_node_graph_parameter& parameter : record.nodes[i].parameters) {
            if (!is_schematic_scene_node_parameter(record.nodes[i].type_name, parameter.name)) {
                continue;
            }
            const std::string prim_path = planned_item_path(planned_paths, *node);
            if (!prim_path.empty()) {
                parameter.value = prim_path;
            } else {
                log_parsers->warn("USD schematic: node '{}' names '{}', which the file does not hold", nodes[i]->get_name(), node->get_name());
            }
        }
    }
}

// Content of the scene that the saved file does not have (Usd_save_result::lost_content).
void add_loss(std::vector<std::string>& out_lost_content, const std::filesystem::path& path, std::string text)
{
    log_parsers->warn("save_scene_usd '{}': {}", erhe::file::to_string(path), text);
    out_lost_content.push_back(std::move(text));
}

// The scene's geometry graphs as the scene block carries them: one entry per
// graph the tree binds or designates something in. A graph with neither is
// not written - its NodeGraph prim says everything there is to say about it.
[[nodiscard]] auto collect_usd_graph_mesh_states(
    const Content_library&                               content_library,
    const erhe::scene::Node&                             root_node,
    const std::map<const erhe::Item_base*, std::string>& planned_paths,
    const std::filesystem::path&                         path,
    std::vector<std::string>&                            out_lost_content
) -> nlohmann::json
{
    std::map<const Graph_mesh*, std::vector<std::string>> bound_prims;
    const auto walk = [&bound_prims, &planned_paths, &path, &out_lost_content](const erhe::Hierarchy& parent, const auto& self) -> void {
        for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
            const erhe::scene::Node* node = dynamic_cast<const erhe::scene::Node*>(child.get());
            if (node != nullptr) {
                const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(*node);
                if (data.has_value() && data.value().graph_mesh) {
                    const std::string prim_path = planned_item_path(planned_paths, *node);
                    if (prim_path.empty()) {
                        add_loss(
                            out_lost_content, path,
                            fmt::format("prim '{}' sources its mesh from geometry graph '{}' and is not written - the binding is dropped", node->get_name(), data.value().graph_mesh->get_name())
                        );
                    } else {
                        bound_prims[data.value().graph_mesh.get()].push_back(prim_path);
                    }
                }
            }
            if (child) {
                self(*child.get(), self);
            }
        }
    };
    walk(root_node, walk);

    nlohmann::json states = nlohmann::json::array();
    for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library.get_all<Graph_mesh>()) {
        if (!graph_mesh) {
            continue;
        }
        const auto node_name_by_id = [&graph_mesh](const std::size_t id) -> std::string {
            if (id == 0) {
                return std::string{};
            }
            for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh->nodes()) {
                if (node && (node->get_id() == id)) {
                    return std::string{node->get_name()};
                }
            }
            return std::string{};
        };
        const std::string display_node = node_name_by_id(graph_mesh->graph().get_display_node_id());
        const std::string ghost_node   = node_name_by_id(graph_mesh->graph().get_ghost_node_id());
        const std::map<const Graph_mesh*, std::vector<std::string>>::const_iterator bound =
            bound_prims.find(graph_mesh.get());
        const bool has_bindings = (bound != bound_prims.end()) && !bound->second.empty();
        if (!has_bindings && display_node.empty() && ghost_node.empty()) {
            continue;
        }
        const std::string graph_path = planned_item_path(planned_paths, *graph_mesh.get());
        if (graph_path.empty()) {
            add_loss(
                out_lost_content, path,
                fmt::format("geometry graph '{}' is not written - its bindings are dropped", graph_mesh->get_name())
            );
            continue;
        }
        nlohmann::json state{{"graph", graph_path}};
        if (has_bindings) {
            state["bound_prims"] = bound->second;
        }
        if (!display_node.empty()) {
            state["display_node"] = display_node;
        }
        if (!ghost_node.empty()) {
            state["ghost_node"] = ghost_node;
        }
        states.push_back(std::move(state));
    }
    return states;
}

// The scene's variant selections as the scene block carries them
// (doc/erhe/usd_compatibility_design.md X4): the same entries the settings hold,
// with each prim path rewritten to the path the write plans for that prim, so
// a selection resolves against the reloaded scene's own paths. A selection
// whose prim the file does not carry keeps the path it had.
void apply_planned_paths_to_variant_selections(
    Scene_root&                                          scene_root,
    const std::map<const erhe::Item_base*, std::string>& planned_paths,
    Scene_settings&                                      settings
)
{
    Variant_table& variant_table = scene_root.get_variant_table();
    for (Variant_selection& selection : settings.variant_selections) {
        const Variant_set* const set = variant_table.find(
            Variant_set_key{
                .prim_path              = selection.prim_path,
                .set_name               = selection.set_name,
                .enclosing_set_name     = selection.enclosing_set_name,
                .enclosing_variant_name = selection.enclosing_variant_name
            }
        );
        if (set == nullptr) {
            continue;
        }
        const std::shared_ptr<erhe::Item_base> prim = set->prim.lock();
        if (!prim) {
            continue;
        }
        const std::string prim_path = planned_item_path(planned_paths, *prim.get());
        if (!prim_path.empty()) {
            selection.prim_path = prim_path;
        }
    }
}

// Whether a material slot is fed by a texture graph rather than by an image:
// such a slot is written as a connection to the graph's `NodeGraph` prim, so
// the image pass leaves it alone (R2).
[[nodiscard]] auto is_graph_texture_slot(const erhe::primitive::Material_texture_sampler& sampler) -> bool
{
    return dynamic_cast<const Graph_texture*>(sampler.texture_reference.get()) != nullptr;
}

// One pending material binding, on the primitives it names: a binding at a
// mesh path covers the primitives the same variant does not bind by the name
// of their group of facets, and a binding at such a name covers that one
// primitive. False when the path reached no primitive.
[[nodiscard]] auto apply_pending_variant_binding(
    erhe::Hierarchy&                                  carrier,
    const erhe::usd::Usd_variant&                     variant,
    const erhe::usd::Usd_variant_binding&             binding,
    const std::shared_ptr<erhe::primitive::Material>& material
) -> bool
{
    erhe::Hierarchy* const bound = erhe::scene::find_instance_item(carrier, binding.relative_path);
    if ((bound != nullptr) && erhe::is<erhe::scene::Mesh>(bound)) {
        erhe::scene::Mesh* const mesh    = static_cast<erhe::scene::Mesh*>(bound);
        bool                     applied = false;
        for (std::size_t index = 0, end = mesh->get_primitives().size(); index < end; ++index) {
            const std::string subset_name = primitive_subset_name(*mesh, index);
            const std::string subset_path = binding.relative_path.empty()
                ? subset_name
                : (binding.relative_path + "/" + subset_name);
            const bool bound_by_subset = !subset_name.empty() && std::any_of(
                variant.pending_bindings.begin(),
                variant.pending_bindings.end(),
                [&subset_path](const erhe::usd::Usd_variant_binding& other) { return other.relative_path == subset_path; }
            );
            if (bound_by_subset) {
                continue;
            }
            mesh->set_primitive_material(index, material);
            applied = true;
        }
        return applied;
    }
    // A group of facets below a mesh, which erhe holds as one primitive of
    // that mesh rather than as an item of its own.
    const std::size_t separator = binding.relative_path.rfind('/');
    if (separator == std::string::npos) {
        return false;
    }
    const std::string      parent_path = binding.relative_path.substr(0, separator);
    const std::string      subset_name = binding.relative_path.substr(separator + 1);
    erhe::Hierarchy* const parent      = erhe::scene::find_instance_item(carrier, parent_path);
    if ((parent == nullptr) || !erhe::is<erhe::scene::Mesh>(parent)) {
        return false;
    }
    erhe::scene::Mesh* const mesh = static_cast<erhe::scene::Mesh*>(parent);
    for (std::size_t index = 0, end = mesh->get_primitives().size(); index < end; ++index) {
        if (primitive_subset_name(*mesh, index) == subset_name) {
            mesh->set_primitive_material(index, material);
            return true;
        }
    }
    return false;
}

// The opinions and bindings a variant authors for a prim a composition arc
// supplies (doc/erhe/usd_compatibility_design.md C6). erhe::usd cannot reach such a
// prim: the arcs of a file are instantiated here, after the load returns, so
// the reader hands those entries over as pending and this is what applies
// them. The path is resolved the way an instance override's is - one segment
// at a time, through the clone of every carrier it crosses
// (erhe::scene::find_instance_item) - and every variant's entries are
// resolved, not only the selected one's, so the base values a later switch
// restores are what the prims held before that variant reached them. Run
// after resolve_usd_references() and before fill_variant_table(), which then
// carries the applied entries into the scene's table.
void apply_pending_variant_opinions(
    erhe::usd::Usd_data&                      usd_data,
    const std::shared_ptr<erhe::scene::Node>& container_node
)
{
    for (erhe::usd::Usd_variant_set& set : usd_data.variant_sets) {
        erhe::Hierarchy* const carrier = dynamic_cast<erhe::Hierarchy*>(set.prim.get());
        if (carrier == nullptr) {
            continue;
        }
        bool any_pending = false;
        for (const erhe::usd::Usd_variant& variant : set.variants) {
            any_pending = any_pending || !variant.pending_overrides.empty() || !variant.pending_bindings.empty();
        }
        if (!any_pending) {
            continue;
        }
        // Every variant's base values first, before any opinion of the
        // selected variant reaches a prim.
        for (const erhe::usd::Usd_variant& variant : set.variants) {
            for (const erhe::scene::Instance_override& entry : variant.pending_overrides) {
                erhe::Hierarchy* const target = erhe::scene::find_instance_item(*carrier, entry.relative_path);
                if (target != nullptr) {
                    erhe::scene::capture_override_base_value(*target, entry, set.base_values);
                }
            }
        }
        for (erhe::usd::Usd_variant& variant : set.variants) {
            const bool        selected = (variant.name == set.selected);
            const std::string owner    = fmt::format(
                "variant '{}' of set '{}' on '{}'", variant.name, set.set_name, set.stage_path
            );
            for (erhe::scene::Instance_override& entry : variant.pending_overrides) {
                erhe::Hierarchy* const target = erhe::scene::find_instance_item(*carrier, entry.relative_path);
                if (target == nullptr) {
                    log_parsers->warn(
                        "{} names '{}', which no composition arc of the prim supplied - the opinion is dropped",
                        owner, entry.relative_path
                    );
                    ++set.unsupported_opinion_count;
                    continue;
                }
                if (selected) {
                    erhe::scene::apply_property_values(*target, entry.values, owner);
                    if (entry.transform_overridden) {
                        erhe::scene::Xformable* const xformable = dynamic_cast<erhe::scene::Xformable*>(target);
                        if (xformable == nullptr) {
                            log_parsers->warn("{}: '{}' carries no transform - the xformOps are dropped", owner, entry.relative_path);
                        } else if (entry.xform_op_stack.has_value()) {
                            xformable->set_xform_op_stack(entry.xform_op_stack.value());
                        } else {
                            xformable->set_parent_from_node(entry.transform);
                        }
                    }
                }
                variant.overrides.push_back(std::move(entry));
            }
            variant.pending_overrides.clear();

            // The whole pending list stays readable while the bindings are
            // applied - one binding asks the others whether a deeper path of
            // the same variant binds a group of facets of the mesh it names -
            // so the applied ones move onto the variant only once every one of
            // them has been looked at.
            std::vector<erhe::usd::Usd_variant_binding> applied_bindings;
            for (const erhe::usd::Usd_variant_binding& binding : variant.pending_bindings) {
                const std::shared_ptr<erhe::primitive::Material> material =
                    find_material_by_stage_path(container_node, binding.material_path);
                if (!material) {
                    log_parsers->warn(
                        "{} binds '{}' to material '{}', which the file has no prim for - the binding is dropped",
                        owner, binding.relative_path, binding.material_path
                    );
                    continue;
                }
                if (selected && !apply_pending_variant_binding(*carrier, variant, binding, material)) {
                    log_parsers->warn(
                        "{} binds '{}', which is no mesh of the composed prim - the binding is dropped",
                        owner, binding.relative_path
                    );
                    continue;
                }
                applied_bindings.push_back(binding);
            }
            variant.pending_bindings.clear();
            for (erhe::usd::Usd_variant_binding& binding : applied_bindings) {
                variant.bindings.push_back(std::move(binding));
            }
        }
    }
}

// The variant sets the file authored, as the scene's own table
// (doc/erhe/usd_compatibility_design.md X4): the carrying prim and the bound
// materials are the items the import made, so a later switch assigns them
// without re-reading the file. The selected variant is already applied by the
// reader; the table is what lets the user pick another one.
void fill_variant_table(
    const erhe::usd::Usd_data&                usd_data,
    const std::filesystem::path&              source_path,
    const std::shared_ptr<erhe::scene::Node>& container_node,
    Variant_table&                            variant_table
)
{
    for (const erhe::usd::Usd_variant_set& usd_set : usd_data.variant_sets) {
        if (!usd_set.prim) {
            continue;
        }
        Variant_set set{};
        set.prim                      = usd_set.prim;
        set.set_name                  = usd_set.set_name;
        set.enclosing_set_name        = usd_set.enclosing_set_name;
        set.enclosing_variant_name    = usd_set.enclosing_variant_name;
        set.selected                  = usd_set.selected;
        set.unsupported_opinion_count = usd_set.unsupported_opinion_count;
        set.base_values = usd_set.base_values;
        for (const erhe::usd::Usd_variant& usd_variant : usd_set.variants) {
            Variant variant{};
            variant.name      = usd_variant.name;
            variant.overrides = usd_variant.overrides;
            for (const erhe::usd::Usd_variant_prim& usd_prim : usd_variant.prims) {
                variant.prims.push_back(
                    Variant_prim{
                        .relative_path = usd_prim.relative_path,
                        .authored_name = usd_prim.authored_name
                    }
                );
            }
            // The arcs the block authors (doc/erhe/usd_compatibility_design.md
            // C6): the carrying prim holds them as prefab instances,
            // and the table is what remembers the block they belong to.
            for (const erhe::usd::Usd_reference& usd_reference : usd_variant.references) {
                variant.references.push_back(
                    Variant_reference{
                        .source_path = resolve_reference_asset_path(source_path, usd_reference.asset_path),
                        .prim_path   = usd_reference.prim_path,
                        .arc_kind    = (usd_reference.kind == erhe::usd::Usd_reference_kind::payload)
                            ? erhe::Composition_arc_kind::payload
                            : erhe::Composition_arc_kind::reference
                    }
                );
            }
            for (const erhe::usd::Usd_variant_binding& usd_binding : usd_variant.bindings) {
                const std::shared_ptr<erhe::primitive::Material> material =
                    find_material_by_stage_path(container_node, usd_binding.material_path);
                if (!material) {
                    log_parsers->warn(
                        "USD prim '{}': variant '{}' of set '{}' binds material '{}', which the file has no prim for - the binding is dropped",
                        usd_set.stage_path, usd_variant.name, usd_set.set_name, usd_binding.material_path
                    );
                    continue;
                }
                Variant_binding binding{};
                binding.relative_path = usd_binding.relative_path;
                binding.material      = material;
                variant.bindings.push_back(std::move(binding));
            }
            set.variants.push_back(std::move(variant));
        }
        variant_table.add(std::move(set));
    }
}

// --------------------------------------------------------------------------
// Physics (doc/erhe/usd_compatibility.md, "Physics")
// --------------------------------------------------------------------------

// The erhe property names that travel as fields of the neutral physics
// description, which the file states as schema attributes of its own. Every
// other local value of the item is an `erhe:Owner:name` custom attribute the
// record carries.
constexpr std::string_view c_physics_material_description_fields[] = {
    std::string_view{"static_friction"},
    std::string_view{"dynamic_friction"},
    std::string_view{"restitution"},
    std::string_view{"friction_combine"},
    std::string_view{"restitution_combine"}
};
// The three system name lists a PhysicsCollisionGroup prim states itself
// (Property_flags::native_gltf, section 4.21), so no custom attribute of the
// record repeats them.
constexpr std::string_view c_collision_filter_description_fields[] = {
    std::string_view{"collision_systems"},
    std::string_view{"collide_with_systems"},
    std::string_view{"not_collide_with_systems"}
};
// The Node_physics values the USD physics writer authors itself, which are
// then not custom attributes of the body's record. The trigger flag and the
// gravity factor are its own `erhe:` attributes, written from the neutral
// description; the four motion values below are the `PhysicsMassAPI` and
// `PhysicsRigidBodyAPI` attributes of a body that HAS a motion record, and
// the mode is `physics:kinematicEnabled` plus the presence of the rigid-body
// schema (`native_usd_property_name`, `erhe_usd/usd_export.cpp`).
constexpr std::string_view c_node_physics_writer_fields[] = {
    std::string_view{"is_trigger"},
    std::string_view{"gravity_factor"}
};
constexpr std::string_view c_node_physics_motion_fields[] = {
    std::string_view{"mass"},
    std::string_view{"initial_linear_velocity"},
    std::string_view{"initial_angular_velocity"},
    std::string_view{"center_of_mass_offset"}
};

// The USD type one erhe property value is spelled with. The pair (type, text)
// is what a physics record carries and what the writer authors the attribute
// from; a value USD has no scalar type for travels as the property text it is.
[[nodiscard]] auto usd_physics_property_type(const erhe::property::Property_type type) -> const char*
{
    switch (type) {
        case erhe::property::Property_type::boolean:  return "bool";
        case erhe::property::Property_type::integer:  return "int";
        case erhe::property::Property_type::floating: return "float";
        case erhe::property::Property_type::vec2:     return "float2";
        case erhe::property::Property_type::vec3:     return "float3";
        case erhe::property::Property_type::vec4:     return "float4";
        case erhe::property::Property_type::quat:     return "float4";
        default:                                      return "string";
    }
}

// The erhe-only local values of one physics item, as the properties of its
// record: the qualified property name, the USD type and the property text.
void collect_usd_physics_properties(
    const erhe::Item_base&                        item,
    const std::span<const std::string_view>       description_fields,
    std::vector<erhe::usd::Usd_physics_property>& out_properties
)
{
    const erhe::property::Owner_type owner_type = item.get_property_owner_type();
    item.for_each_local_value(
        [&item, &description_fields, &out_properties, owner_type](
            const erhe::property::Dependency_property& property,
            const erhe::property::Property_value&      value
        ) {
            const erhe::property::Property_metadata& metadata = property.get_metadata(owner_type);
            if ((metadata.flags & erhe::property::Property_flags::serialize) == 0u) {
                return;
            }
            if (metadata.bridge.is_bound()) {
                return; // a value of the item's own schema attributes
            }
            if (item.get_expression(property).has_value()) {
                return; // formulas are session state (D14)
            }
            const erhe::property::Property_type type = erhe::property::type_of(value);
            if (erhe::property::is_object_reference_type(type)) {
                return; // an object reference travels as the schema's own relationship
            }
            for (const std::string_view field : description_fields) {
                if (property.get_name() == field) {
                    return;
                }
            }
            // Always the qualified `Owner.name` form: it is what the
            // `erhe:<Owner>:<name>` attribute name is spelled from, and the
            // import resolves either spelling back to the property.
            const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
            out_properties.push_back(
                erhe::usd::Usd_physics_property{
                    .name     = fmt::format("{}.{}", registry.get_owner_name(property.get_owner_type()), property.get_name()),
                    .usd_type = std::string{usd_physics_property_type(type)},
                    .value    = erhe::property::to_string(property, value)
                }
            );
        }
    );
}

// The place one shared physics record's item takes: the prim the file
// authored the record on leaves the tree and the item is parented where that
// prim sat, so the item IS the prim the record names and a save writes it
// back to the same path. Null when the file's tree holds no such prim, which
// is what puts the item in its kind scope.
[[nodiscard]] auto take_usd_physics_prim_place(
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const std::string&                        stage_path
) -> std::shared_ptr<erhe::Hierarchy>
{
    if (stage_path.empty()) {
        return {};
    }
    const std::shared_ptr<erhe::Hierarchy> prim = find_prim_hierarchy(container_node, stage_path);
    if (!prim) {
        return {};
    }
    const std::shared_ptr<erhe::Hierarchy> parent = prim->get_parent().lock();
    prim->set_parent({});
    return parent ? parent : std::static_pointer_cast<erhe::Hierarchy>(container_node);
}

// The materials the file's meshes bind: a `Material` prim one of them names
// is the scene's shading material and keeps its place.
[[nodiscard]] auto collect_usd_bound_materials(const erhe::usd::Usd_data& usd_data) -> std::set<const erhe::primitive::Material*>
{
    std::set<const erhe::primitive::Material*> bound;
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : usd_data.meshes) {
        if (!mesh) {
            continue;
        }
        for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
            if (primitive.material) {
                bound.insert(primitive.material.get());
            }
        }
    }
    return bound;
}

// Where the physics material of one record is placed. A `Material` prim no
// mesh binds is the record's own prim: the shading material the conversion
// made of it leaves the tree and the physics material takes its place. A prim
// that is the scene's shading material as well, or that is other content
// carrying `PhysicsMaterialAPI`, keeps its place and the physics material is
// placed in the `Physics Materials` scope.
[[nodiscard]] auto take_usd_physics_material_place(
    erhe::usd::Usd_data&                             usd_data,
    const std::shared_ptr<erhe::scene::Node>&        container_node,
    const std::string&                               stage_path,
    const std::set<const erhe::primitive::Material*>& bound_materials
) -> std::shared_ptr<erhe::Hierarchy>
{
    if (stage_path.empty()) {
        return {};
    }
    const std::shared_ptr<erhe::Hierarchy> prim = find_prim_hierarchy(container_node, stage_path);
    if (!prim) {
        return {};
    }
    if (!erhe::is<erhe::primitive::Material>(prim.get())) {
        log_parsers->warn(
            "USD physics material '{}' sits on a prim that is scene content - the material is placed in the Physics Materials scope",
            stage_path
        );
        return {};
    }
    const erhe::primitive::Material* const material = static_cast<const erhe::primitive::Material*>(prim.get());
    if (bound_materials.count(material) != 0) {
        log_parsers->warn(
            "USD physics material '{}' is bound as a surface material too - the material is placed in the Physics Materials scope",
            stage_path
        );
        return {};
    }
    // The shading material the conversion made of a physics-only Material
    // prim is not scene content: the physics material is what the prim is.
    for (std::shared_ptr<erhe::primitive::Material>& entry : usd_data.materials) {
        if (entry.get() == material) {
            entry.reset();
        }
    }
    const std::shared_ptr<erhe::Hierarchy> parent = prim->get_parent().lock();
    prim->set_parent({});
    return parent ? parent : std::static_pointer_cast<erhe::Hierarchy>(container_node);
}

// The physics of one USD file as editor physics: the neutral description the
// reader filled goes through the import both formats use, with each shared
// item placed at the prim the file authored it on and each record's erhe-only
// values set on the item it becomes. The guide prims whose shape has folded
// into a body leave the tree once the bodies are built, the way the glTF
// import drops the shape carriers it folded.
void resolve_usd_physics(
    App_context&                                   context,
    erhe::usd::Usd_data&                           usd_data,
    const std::shared_ptr<Scene_root>&             scene_root,
    const std::shared_ptr<erhe::scene::Node>&      container_node,
    const std::filesystem::path&                   path,
    std::vector<std::shared_ptr<erhe::Item_base>>& mesh_node_items,
    std::vector<std::shared_ptr<Operation>>&       operations
)
{
    const erhe::scene::Physics_description& physics = usd_data.physics;
    if (
        physics.materials.empty()         &&
        physics.collision_filters.empty() &&
        physics.joints.empty()            &&
        physics.node_physics.empty()
    ) {
        return;
    }

    Physics_import_arguments arguments{};
    arguments.description = &usd_data.physics;
    arguments.path        = path;

    const std::set<const erhe::primitive::Material*> bound_materials = collect_usd_bound_materials(usd_data);
    arguments.materials.reserve(physics.materials.size());
    for (std::size_t i = 0, end = physics.materials.size(); i < end; ++i) {
        const erhe::usd::Usd_physics_record* const record = (i < usd_data.physics_prims.materials.size())
            ? &usd_data.physics_prims.materials[i]
            : nullptr;
        Physics_import_item item{};
        if (record != nullptr) {
            item.parent = take_usd_physics_material_place(usd_data, container_node, record->stage_path, bound_materials);
            for (const erhe::usd::Usd_physics_property& property : record->properties) {
                item.properties.emplace_back(property.name, property.value);
            }
        }
        arguments.materials.push_back(std::move(item));
    }

    arguments.collision_filters.reserve(physics.collision_filters.size());
    for (std::size_t i = 0, end = physics.collision_filters.size(); i < end; ++i) {
        const erhe::usd::Usd_physics_record* const record = (i < usd_data.physics_prims.collision_filters.size())
            ? &usd_data.physics_prims.collision_filters[i]
            : nullptr;
        Physics_import_item item{};
        if (record != nullptr) {
            item.parent = take_usd_physics_prim_place(container_node, record->stage_path);
            for (const erhe::usd::Usd_physics_property& property : record->properties) {
                item.properties.emplace_back(property.name, property.value);
            }
        }
        arguments.collision_filters.push_back(std::move(item));
    }

    arguments.joint_settings.reserve(physics.joints.size());
    for (std::size_t i = 0, end = physics.joints.size(); i < end; ++i) {
        const erhe::usd::Usd_physics_record* const record = (i < usd_data.physics_prims.joint_settings.size())
            ? &usd_data.physics_prims.joint_settings[i]
            : nullptr;
        Physics_import_item item{};
        if (record != nullptr) {
            // A joint prim that states its limits and drives inline is not a
            // prim of the tree, so its settings item is placed in the
            // `Physics Joints` scope under the joint's own name.
            item.parent = take_usd_physics_prim_place(container_node, record->stage_path);
            for (const erhe::usd::Usd_physics_property& property : record->properties) {
                item.properties.emplace_back(property.name, property.value);
            }
        }
        arguments.joint_settings.push_back(std::move(item));
    }

    for (std::size_t i = 0, end = physics.node_physics.size(); i < end; ++i) {
        const erhe::scene::Physics_node_description& body = physics.node_physics[i];
        if (!body.node || (i >= usd_data.physics_prims.bodies.size())) {
            continue;
        }
        const erhe::usd::Usd_physics_record& record = usd_data.physics_prims.bodies[i];
        if (record.properties.empty()) {
            continue;
        }
        Physics_import_body import_body{};
        for (const erhe::usd::Usd_physics_property& property : record.properties) {
            import_body.properties.emplace_back(property.name, property.value);
        }
        arguments.bodies.emplace(body.node.get(), std::move(import_body));
    }

    import_physics(context, arguments, scene_root, operations);

    // The prims whose whole content was the collision shape a body now
    // carries: they have served their purpose, and left in the tree a save
    // would write them beside the guide prims it synthesizes for the body.
    for (const std::shared_ptr<erhe::scene::Node>& guide : usd_data.physics_prims.guide_collider_prims) {
        if (!guide) {
            continue;
        }
        guide->erhe::Hierarchy::set_parent(std::shared_ptr<erhe::Hierarchy>{});
        // A guide prim that carried the tessellation of an implicit shape is
        // a mesh; out of the tree it is no longer one of the meshes the
        // raytrace kickoff builds acceleration structures for.
        const erhe::Item_base* const item = guide.get();
        mesh_node_items.erase(
            std::remove_if(
                mesh_node_items.begin(),
                mesh_node_items.end(),
                [item](const std::shared_ptr<erhe::Item_base>& entry) { return entry.get() == item; }
            ),
            mesh_node_items.end()
        );
    }
}

// The draw modes of one USD file as values of the prims they apply to: the
// values the file authored become local values of the prim named by the
// record, and the key property `Draw_mode.apply_draw_mode` states that the
// prim carries the feature (doc/erhe/property_system.md section 4.24). It
// runs before the tree's own insert, the way the physics does, so the whole
// import is one undoable operation.
void resolve_usd_draw_modes(const erhe::usd::Usd_data& usd_data)
{
    for (const erhe::usd::Usd_draw_mode& record : usd_data.draw_modes) {
        if (!record.prim) {
            continue;
        }
        erhe::scene::Node* const node = dynamic_cast<erhe::scene::Node*>(record.prim.get());
        if (node == nullptr) {
            // A draw mode is a request to the imaging layer to draw a prim's
            // subtree, so only a prim of the tree can carry one.
            log_parsers->warn(
                "USD draw mode of '{}' sits on a prim that is not part of the scene tree - the draw mode is dropped",
                record.stage_path
            );
            continue;
        }
        set_draw_mode_description(*node, record.description);
    }
}

// The draw modes of a scene to write: one entry per prim of the tree carrying
// a draw mode, with the values the prim holds locally.
void collect_usd_draw_modes(
    erhe::scene::Node&                          root_node,
    std::vector<erhe::usd::Usd_save_draw_mode>& out_draw_modes
)
{
    root_node.for_each<erhe::scene::Xformable>(
        [&out_draw_modes](erhe::scene::Xformable& prim) -> bool {
            if (!carries_draw_mode(prim)) {
                return true;
            }
            const erhe::scene::Draw_mode_description description = get_draw_mode_description(prim);
            if (!description.has_authored_value()) {
                return true;
            }
            out_draw_modes.push_back(
                erhe::usd::Usd_save_draw_mode{
                    .item        = prim.shared_node_from_this(),
                    .description = description
                }
            );
            return true;
        }
    );
}

// Names the nodes whose rig data the file does not have (doc/plans/rigging/pole_target.md R26): the Ik.* and Rig.* values
// of a joint, an array entry of its skeleton and no prim, a pole target, and the bone mark, which a skin gives its joints.
[[nodiscard]] auto name_lost_rig_values(erhe::scene::Node& root_node) -> std::string
{
    std::set<const erhe::scene::Node*> joints;
    root_node.for_each<erhe::scene::Mesh>(
        [&joints](erhe::scene::Mesh& mesh) -> bool {
            if (mesh.skin && mesh.skin->skin_data.skeleton) {
                for (const std::shared_ptr<erhe::scene::Node>& joint : mesh.skin->skin_data.joints) {
                    joints.insert(joint.get());
                }
            }
            return true;
        }
    );
    std::string names;
    root_node.for_each<erhe::scene::Xformable>(
        [&joints, &names](erhe::scene::Xformable& prim) -> bool {
            const bool is_joint     = joints.contains(&prim);
            const bool is_lost_bone = is_joint ? (has_local_ik_value(prim) || has_local_rig_value(prim)) : erhe::scene::is_bone(&prim);
            if (is_lost_bone || (prim.has_local_value(Ik::pole_target_property.get()) && get_ik_pole_target(prim))) {
                names += fmt::format("{}'{}'", names.empty() ? "" : ", ", prim.get_name());
            }
            return true;
        }
    );
    return names;
}

// The physics world's gravity as the file's `PhysicsScene` prim states it.
// USD's own fallbacks stand for what the prim leaves unauthored: the negative
// up axis, and earth gravity.
void apply_usd_physics_scene(const erhe::usd::Usd_data& usd_data, Scene_root& scene_root)
{
    if (!usd_data.physics_prims.scene.present || !scene_root.has_physics_world()) {
        return;
    }
    const glm::vec3 direction = usd_data.physics_prims.scene.gravity_direction.value_or(glm::vec3{0.0f, -1.0f, 0.0f});
    const float     magnitude = usd_data.physics_prims.scene.gravity_magnitude.value_or(9.81f);
    const float     length    = glm::length(direction);
    const glm::vec3 gravity   = (length > 0.0f) ? ((direction / length) * magnitude) : glm::vec3{0.0f};
    scene_root.get_physics_world().set_gravity(gravity);
    log_parsers->info(
        "open_scene_usd: the file's PhysicsScene sets gravity to ({}, {}, {})",
        gravity.x, gravity.y, gravity.z
    );
}

// The physics of a scene to write: the format-neutral description the glTF
// save builds too, with the prim of the tree each record sits on and the
// erhe-only values of it the description has no field for.
void collect_usd_physics(
    Scene_root&                                 scene_root,
    const erhe::scene::Physics_description&     description,
    const Physics_description_items&            items,
    erhe::usd::Usd_save_physics&                physics
)
{
    physics.description = &description;
    physics.materials.reserve(description.materials.size());
    for (std::size_t i = 0, end = description.materials.size(); i < end; ++i) {
        erhe::usd::Usd_save_physics_record record{};
        if ((i < items.materials.size()) && items.materials[i]) {
            record.item = items.materials[i];
            collect_usd_physics_properties(*items.materials[i].get(), c_physics_material_description_fields, record.properties);
        }
        physics.materials.push_back(std::move(record));
    }
    physics.collision_filters.reserve(description.collision_filters.size());
    for (std::size_t i = 0, end = description.collision_filters.size(); i < end; ++i) {
        erhe::usd::Usd_save_physics_record record{};
        if ((i < items.collision_filters.size()) && items.collision_filters[i]) {
            record.item = items.collision_filters[i];
            collect_usd_physics_properties(*items.collision_filters[i].get(), c_collision_filter_description_fields, record.properties);
        }
        physics.collision_filters.push_back(std::move(record));
    }
    physics.joint_settings.reserve(description.joints.size());
    for (std::size_t i = 0, end = description.joints.size(); i < end; ++i) {
        erhe::usd::Usd_save_physics_record record{};
        if ((i < items.joint_settings.size()) && items.joint_settings[i]) {
            record.item = items.joint_settings[i];
            collect_usd_physics_properties(*items.joint_settings[i].get(), {}, record.properties);
        }
        physics.joint_settings.push_back(std::move(record));
    }
    physics.bodies.reserve(description.node_physics.size());
    std::vector<std::string_view> body_writer_fields;
    for (const erhe::scene::Physics_node_description& body : description.node_physics) {
        erhe::usd::Usd_save_physics_record record{};
        record.item = body.node;
        if (body.node) {
            // The rigid-body values are the node's own (P8), so the erhe-only
            // fields are collected from the node itself. Which of them the
            // writer states natively depends on the body: a body with no
            // motion record - a static body - gets no mass or velocity
            // attribute, and the rigid-body schema tells a kinematic body
            // from a dynamic one but not one kinematic mode from the other,
            // so those local values are the record's to carry.
            body_writer_fields.clear();
            for (const std::string_view field : c_node_physics_writer_fields) {
                body_writer_fields.push_back(field);
            }
            if (body.motion.has_value()) {
                for (const std::string_view field : c_node_physics_motion_fields) {
                    body_writer_fields.push_back(field);
                }
            }
            const std::optional<Node_physics_data> data = read_node_physics(*body.node.get());
            const bool mode_is_native =
                !data.has_value() ||
                (data.value().motion_mode != erhe::physics::Motion_mode::e_kinematic_non_physical);
            if (mode_is_native) {
                body_writer_fields.push_back(std::string_view{"motion_mode"});
            }
            collect_usd_physics_properties(*body.node.get(), body_writer_fields, record.properties);
        }
        physics.bodies.push_back(std::move(record));
    }
    physics.has_physics_scene = scene_root.has_physics_world();
    if (scene_root.has_physics_world()) {
        const glm::vec3 gravity   = scene_root.get_physics_world().get_gravity();
        const float     magnitude = glm::length(gravity);
        physics.gravity_direction = (magnitude > 0.0f) ? (gravity / magnitude) : glm::vec3{0.0f, -1.0f, 0.0f};
        physics.gravity_magnitude = magnitude;
    }
}

// The `customLayerData` key the editor's scene state travels under, and the
// key naming the writer's format revision. The value of `erhe:scene` is the
// JSON object the glTF ERHE_scene block carries, verbatim as a string:
// ambient_light, enable_physics and the codegen-serialized per-scene
// settings (doc/editor/scene_serialization.md, USD-backed scenes).
constexpr const char* c_usd_scene_state_key = "erhe:scene";
constexpr const char* c_usd_version_key     = "erhe:version";
constexpr const char* c_usd_version_value   = "1";

// What `erhe:scene` carries, with editor defaults for everything the file
// leaves out.
class Usd_library_texture
{
public:
    std::string name;
    std::string file; // relative to the layer
    bool        srgb{true};
};

class Usd_scene_state
{
public:
    glm::vec3                         ambient_light {0.0f, 0.0f, 0.0f};
    bool                              enable_physics{true};
    std::string                       settings_json;
    // The state of the file's geometry graphs a `NodeGraph` prim has no form
    // for: which prims are bound to a graph, and the graph's designations.
    std::vector<Usd_graph_mesh_state> graph_meshes;
    // The scene item's local property values (name -> text) and the name of
    // the style it uses (doc/erhe/property_system.md section 4.20), the same
    // members the glTF ERHE_scene block carries. The map is present exactly
    // when the file carries it, and is then the item's complete local set.
    std::optional<std::vector<std::pair<std::string, std::string>>> properties;
    std::string                                                     style_name;
    std::string                                                     sequence_path; // the prim of the sequence the scene plays
    // The library textures no material slot of the file names.
    std::vector<Usd_library_texture>                                textures;
};

[[nodiscard]] auto parse_usd_scene_state(const erhe::usd::Usd_data& usd_data) -> Usd_scene_state
{
    Usd_scene_state state{};
    const std::map<std::string, std::string>::const_iterator i = usd_data.custom_layer_data.find(c_usd_scene_state_key);
    if (i == usd_data.custom_layer_data.end()) {
        return state;
    }
    const nlohmann::json payload = parse_json(i->second);
    if (!payload.is_object()) {
        log_parsers->error("open_scene_usd: customLayerData '{}' is not a JSON object - editor defaults are used", c_usd_scene_state_key);
        return state;
    }
    if (payload.contains("ambient_light") && payload["ambient_light"].is_array() && (payload["ambient_light"].size() >= 3)) {
        for (int component = 0; component < 3; ++component) {
            const nlohmann::json& value = payload["ambient_light"][static_cast<std::size_t>(component)];
            if (value.is_number()) {
                state.ambient_light[component] = value.get<float>();
            }
        }
    }
    if (payload.contains("enable_physics") && payload["enable_physics"].is_boolean()) {
        state.enable_physics = payload["enable_physics"].get<bool>();
    }
    if (payload.contains("settings") && payload["settings"].is_object()) {
        nlohmann::json settings = payload["settings"];
        migrate_scene_settings_json(settings);
        state.settings_json = settings.dump();
    }
    if (payload.contains("properties") && payload["properties"].is_object()) {
        std::vector<std::pair<std::string, std::string>> properties;
        for (const auto& [name, value] : payload["properties"].items()) {
            if (value.is_string()) {
                properties.emplace_back(name, value.get<std::string>());
            }
        }
        state.properties = std::move(properties);
    }
    if (payload.contains("style") && payload["style"].is_string()) {
        state.style_name = payload["style"].get<std::string>();
    }
    if (payload.contains("sequence") && payload["sequence"].is_string()) {
        state.sequence_path = payload["sequence"].get<std::string>();
    }
    if (payload.contains("graph_meshes") && payload["graph_meshes"].is_array()) {
        for (const nlohmann::json& entry : payload["graph_meshes"]) {
            if (!entry.is_object()) {
                continue;
            }
            Usd_graph_mesh_state graph_mesh_state{};
            graph_mesh_state.graph_path   = get_json_string(entry, "graph");
            graph_mesh_state.display_node = get_json_string(entry, "display_node");
            graph_mesh_state.ghost_node   = get_json_string(entry, "ghost_node");
            if (entry.contains("bound_prims") && entry["bound_prims"].is_array()) {
                for (const nlohmann::json& prim : entry["bound_prims"]) {
                    if (prim.is_string()) {
                        graph_mesh_state.bound_prims.push_back(prim.get<std::string>());
                    }
                }
            }
            if (!graph_mesh_state.graph_path.empty()) {
                state.graph_meshes.push_back(std::move(graph_mesh_state));
            }
        }
    }
    if (payload.contains("textures") && payload["textures"].is_array()) {
        for (const nlohmann::json& entry : payload["textures"]) {
            if (!entry.is_object()) {
                continue;
            }
            Usd_library_texture texture{
                .name = get_json_string(entry, "name"),
                .file = get_json_string(entry, "file"),
                .srgb = get_json_bool(entry, "srgb", true)
            };
            if (!texture.file.empty()) {
                state.textures.push_back(std::move(texture));
            }
        }
    }
    return state;
}

} // anonymous namespace

auto make_import_usd_operation(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path
) -> Usd_import_result
{
    ERHE_PROFILE_FUNCTION();

    Usd_import_result import_result{};
    if (!scene_root) {
        import_result.error = "no target scene";
        return import_result;
    }
    if (context.graphics_device == nullptr) {
        import_result.error = "no graphics device";
        return import_result;
    }

    // The imported content hangs from an import_root node, exactly as a glTF
    // import does: an implicit container that is not file content. It is
    // parented to a temporary scene while the nodes are built (a node needs a
    // host to attach to) and detached again before the insert operation takes
    // it.
    erhe::scene::Scene temp_scene{"temp usd scene", nullptr};
    std::shared_ptr<erhe::scene::Node> root_node = std::make_shared<erhe::scene::Xform>(
        erhe::file::to_string(path.filename())
    );
    root_node->enable_flag_bits(
        erhe::Item_flags::content    |
        erhe::Item_flags::show_in_ui |
        erhe::Item_flags::import_root
    );
    root_node->set_parent(temp_scene.get_root_node());

    // The whole import runs inside one tick, so its phases carry breadcrumbs
    // of their own, the way the open path does.
    erhe::log::set_breadcrumb("usd: load stage");
    const std::chrono::steady_clock::time_point load_start_time = std::chrono::steady_clock::now();
    erhe::usd::Usd_load_result result = erhe::usd::load_usd(
        erhe::usd::Usd_load_arguments{
            .path          = find_asset_file(path),
            .root_node     = root_node,
            .mesh_layer_id = scene_root->layers().content()->id
        }
    );
    const std::chrono::steady_clock::duration load_duration = std::chrono::steady_clock::now() - load_start_time;
    log_parsers->info(
        "load_usd '{}': {} ms",
        erhe::file::to_string(path.filename()),
        std::chrono::duration_cast<std::chrono::milliseconds>(load_duration).count()
    );
    if (!result.error.empty()) {
        log_parsers->error("USD import '{}' failed: {}", path.generic_string(), result.error);
        root_node->set_parent({});
        import_result.error = result.error;
        return import_result;
    }
    erhe::usd::Usd_data& usd_data = result.data;
    root_node->set_parent({});

    // Textures. erhe::usd names image FILES (it creates no GPU object at
    // all), so this is where they become erhe::graphics::Texture objects and
    // where the material slots the loader recorded are filled.
    erhe::log::set_breadcrumb("usd: textures");
    const std::vector<std::shared_ptr<erhe::graphics::Texture>> textures = create_usd_textures(context, usd_data);

    log_parsers->info(
        "USD import '{}': {} nodes, {} meshes, {} materials, {} textures",
        erhe::file::to_string(path.filename()),
        usd_data.nodes.size(),
        usd_data.meshes.size(),
        usd_data.materials.size(),
        usd_data.images.size()
    );

    std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
    erhe::log::set_breadcrumb("usd: finalize meshes");
    finalize_imported_meshes(
        context,
        build_info,
        std::span<const std::shared_ptr<erhe::scene::Node>>{usd_data.nodes},
        &mesh_node_items
    );

    // Class prims become Style items in the tree, and every `inherits` arc a
    // style assignment; both ride the import_root insert below.
    resolve_usd_classes(usd_data, root_node);

    // A draw mode is a value of the prim it is applied to, so the values
    // stand before the arcs are instantiated: a carrier's own ones are paired
    // with its target's the moment the instance is linked, and a variant
    // opinion naming one resolves on the prim itself.
    resolve_usd_draw_modes(usd_data);

    // Composition arcs: each referencing prim records one arc per arc it
    // authors, with the arc's target cloned below it. The instances ride the
    // import_root insert below, so an undo of the import removes them.
    if (context.prefab_library != nullptr) {
        resolve_usd_references(
            context,
            *context.prefab_library,
            usd_data,
            path,
            scene_root->layers().content()->id,
            &mesh_node_items,
            std::string{}
        );
    }

    // What a variant authors for a prim one of those arcs supplies: the
    // reader left those entries pending because the arcs were not in the tree
    // when it ran (doc/erhe/usd_compatibility_design.md C6).
    apply_pending_variant_opinions(usd_data, root_node);
    set_draw_mode_source_directory(*root_node.get(), path);

    // The file's variant sets join the target scene's table. The selected
    // variant is already bound, so an import needs no switch.
    fill_variant_table(usd_data, path, root_node, scene_root->get_variant_table());

    const std::string                      path_string     = path.generic_string();
    const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
    std::vector<std::shared_ptr<Operation>> operations;
    // The file's own folder tree is the library's: a `Scope` named for a kind
    // is that kind's scope (doc/erhe/usd_compatibility_design.md E4d). The library is
    // told before the attach operations below are built, because each of them
    // resolves the scope its resource goes into as it is constructed, and the
    // loaded tree enters the scene only with the insert at the end.
    content_library->adopt_kind_scopes(*root_node.get());
    // The file's physics, before the material attaches: a `Material` prim the
    // file made a physics material of is not a shading material of the scene.
    resolve_usd_physics(context, usd_data, scene_root, root_node, path, mesh_node_items, operations);
    append_usd_content_library_operations(context, content_library, textures, usd_data, path_string, operations);
    resolve_usd_brushes(context, content_library, usd_data, root_node, path_string, operations);
    place_usd_animations_and_sequences(context, content_library, usd_data, root_node, path_string, operations);
    // An imported file's own scene block says which of its prims its geometry
    // graphs are bound to; everything else the block carries belongs to the
    // scene the file is, which an import does not become.
    resolve_usd_node_graphs(
        context, content_library, usd_data, parse_usd_scene_state(usd_data).graph_meshes,
        root_node, path_string, operations
    );

    erhe::scene::Scene* scene = scene_root->get_hosted_scene();
    operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = context,
                .item    = root_node,
                .parent  = scene->get_root_node(),
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );
    operations.push_back(
        std::make_shared<Async_raytrace_kickoff_operation>(
            scene_root,
            std::move(mesh_node_items)
        )
    );
    // As Import_gltf_operation: each execution walks the imported draws before their first frame.
    operations.push_back(std::make_shared<Scene_content_ready_operation>(scene_root));

    std::shared_ptr<Compound_operation> compound = std::make_shared<Compound_operation>(
        Compound_operation::Parameters{.operations = std::move(operations)}
    );
    compound->set_description(
        fmt::format("[{}] Import USD {}", compound->get_serial(), erhe::file::to_string(path.filename()))
    );
    import_result.operation      = compound;
    import_result.node_count     = usd_data.nodes.size();
    import_result.mesh_count     = usd_data.meshes.size();
    import_result.material_count = usd_data.materials.size();
    import_result.texture_count  = usd_data.images.size();
    return import_result;
}

auto load_usd_prefab_template(
    App_context&                                 context,
    Prefab_library&                              prefab_library,
    const std::filesystem::path&                 path,
    const std::string&                           prim_path,
    const std::vector<erhe::Composition_variant_selection>& variant_selections
) -> Usd_prefab_template
{
    ERHE_PROFILE_FUNCTION();

    Usd_prefab_template usd_template{};
    if (context.graphics_device == nullptr) {
        usd_template.error = "no graphics device";
        return usd_template;
    }

    // The prims are built under a container node parented to a temporary
    // scene (a node needs a host to attach to); the template subtree is taken
    // out of it below and the container is dropped.
    erhe::scene::Scene temp_scene{"temp usd prefab scene", nullptr};
    std::shared_ptr<erhe::scene::Node> container_node = std::make_shared<erhe::scene::Xform>(
        erhe::file::to_string(path.filename())
    );
    container_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    container_node->set_parent(temp_scene.get_root_node());

    erhe::log::set_breadcrumb("usd: prefab template stage");
    erhe::usd::Usd_load_result result = erhe::usd::load_usd(
        erhe::usd::Usd_load_arguments{
            .path          = find_asset_file(path),
            .root_node     = container_node,
            // Instances are retargeted to the destination scene's content
            // layer when the template is cloned.
            .mesh_layer_id = 0,
            // The file is composed under the scene's stage as a reference or
            // payload target, so its own upAxis / metersPerUnit are not
            // applied: the composing stage's correction reaches the template
            // through the carrier prim the instance hangs from.
            .stage_metrics = erhe::usd::Stage_metrics::referenced,
            // The arc's selection is measured from the prim the arc targets
            // (doc/erhe/usd_compatibility_design.md C7). An arc that names no prim
            // path targets the file's default prim: the root is left empty and
            // load_stage resolves it from the layer's own `defaultPrim`.
            .variant_selections = erhe::usd::Usd_variant_selections{
                .root_prim_path = prim_path,
                .entries        = to_usd_variant_selections(variant_selections)
            }
        }
    );
    if (!result.error.empty()) {
        container_node->set_parent({});
        usd_template.error = result.error;
        return usd_template;
    }
    erhe::usd::Usd_data& usd_data = result.data;

    erhe::log::set_breadcrumb("usd: prefab template finalize");
    static_cast<void>(create_usd_textures(context, usd_data));
    finalize_imported_meshes(
        context,
        make_import_build_info(context),
        std::span<const std::shared_ptr<erhe::scene::Node>>{usd_data.nodes},
        nullptr
    );

    // No warning: an internal arc of a scene that plays the sequence itself comes here too.
    for (const erhe::scene::Loaded_animation_sequence& loaded : usd_data.sequences) {
        log_parsers->info("Prefab '{}': instances do not carry the sequence '{}'", path.generic_string(), loaded.sequence->get_name());
    }

    // Which prim the template is rooted at, and the prim the selection is
    // measured from: the arc's prim path, else the file's default prim, else
    // the whole file.
    const std::string root_prim_path = !prim_path.empty()
        ? prim_path
        : (usd_data.default_prim.empty() ? std::string{} : ("/" + usd_data.default_prim));

    // The template's own draw modes, before its arcs: an instance of the
    // template reads them through the reference layer, and a carrier inside
    // the template is paired with its own target the way a scene's carrier
    // is.
    resolve_usd_draw_modes(usd_data);

    // Arcs authored inside the template subtree are instantiated the same way
    // the scene paths do it, so nested references reproduce.
    std::vector<Prefab_variant_set_key> consumed_variant_sets;
    resolve_usd_references(
        context, prefab_library, usd_data, path, 0, nullptr, root_prim_path,
        root_prim_path, variant_selections, &consumed_variant_sets
    );

    // What this template consumes of the selection an arc carries into it: the
    // variant sets the file's own prims declare below the template's root -
    // nested sets included, the reader tables them beside their enclosing set -
    // plus the ones the arcs above reported. A selection entry naming none of
    // these selects nothing here, so the template is the same one with or
    // without it (doc/editor/parsers.md, "A `variants` selection an arc
    // carries").
    for (const erhe::usd::Usd_variant_set& variant_set : usd_data.variant_sets) {
        if (!is_under_prim_path(variant_set.stage_path, root_prim_path)) {
            continue;
        }
        consumed_variant_sets.push_back(
            Prefab_variant_set_key{
                relative_prim_path(variant_set.stage_path, root_prim_path),
                variant_set.set_name
            }
        );
    }
    std::sort(consumed_variant_sets.begin(), consumed_variant_sets.end());
    consumed_variant_sets.erase(
        std::unique(consumed_variant_sets.begin(), consumed_variant_sets.end()),
        consumed_variant_sets.end()
    );
    usd_template.consumed_variant_sets = std::move(consumed_variant_sets);

    // What a variant of this file authors for a prim one of those arcs
    // supplies (doc/erhe/usd_compatibility_design.md C6). A template carries no
    // variant table, but the opinions are the template's own content: an
    // instance of it reads them through the reference layer (X2).
    apply_pending_variant_opinions(usd_data, container_node);
    set_draw_mode_source_directory(*container_node.get(), path);

    if (root_prim_path.empty()) {
        container_node->set_parent({});
        usd_template.root      = container_node;
        usd_template.materials = std::move(usd_data.materials);
        return usd_template;
    }

    // Any prim is a reference target (doc/erhe/usd_compatibility_design.md S1): the
    // target may be an `Xformable`, a `Scope`, the `Typed` prim a typeless
    // `def` or an unrecognized `typeName` becomes, or a prototype a `class`
    // prim holds (X3).
    const std::shared_ptr<erhe::Hierarchy> prototype = find_class_prototype(usd_data, root_prim_path);
    const std::shared_ptr<erhe::Hierarchy> target    = prototype
        ? prototype
        : find_prim_hierarchy(container_node, root_prim_path);
    if (!target) {
        container_node->set_parent({});
        usd_template.error = fmt::format("prim '{}' is not in '{}'", root_prim_path, path.generic_string());
        return usd_template;
    }

    // The template root is a wrapper whose only child is the prim the arc
    // named: an instance clones the wrapper's children, so the prim itself -
    // its class, its transform and its content - rides the instance.
    std::shared_ptr<erhe::scene::Node> template_root = std::make_shared<erhe::scene::Xform>(target->get_name());
    template_root->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
    template_root->set_parent(temp_scene.get_root_node());
    const std::shared_ptr<erhe::scene::Node> target_node = std::dynamic_pointer_cast<erhe::scene::Node>(target);
    if (target_node) {
        // set_parent preserves the world transform by rewriting the local
        // one; a template keeps the local transform it was authored with.
        const erhe::scene::Trs_transform parent_from_node = target_node->parent_from_node_transform();
        target_node->set_parent(template_root);
        target_node->set_parent_from_node(parent_from_node);
    } else {
        // A prim that carries no transform: what reached it composes through
        // it to its children, so the wrapper takes it as it is.
        target->Hierarchy::set_parent(template_root);
    }
    // A prototype held abstract by a `class` prim (X3) is content-less where
    // it sits; a reference materializes it, so the template it becomes is
    // content.
    // A prototype of a point instancer (S1) is held abstract the same way,
    // and the template it becomes is content for the same reason.
    if (prototype || is_point_instancer_prototype_path(usd_data, root_prim_path)) {
        enable_prim_content(target, collect_file_prims(usd_data));
    }

    template_root->set_parent({});
    container_node->set_parent({});
    usd_template.root      = template_root;
    usd_template.materials = std::move(usd_data.materials);
    return usd_template;
}

auto open_scene_usd(App_context& context, const std::filesystem::path& path) -> std::shared_ptr<Scene_root>
{
    ERHE_PROFILE_FUNCTION();

    if (context.graphics_device == nullptr) {
        log_parsers->error("open_scene_usd '{}': no graphics device", path.generic_string());
        return {};
    }

    // The prims are built under a container node parented to a temporary
    // scene (a node needs a host to attach to) and moved under the new
    // scene's root below. Unlike the import path this container is NOT an
    // import_root wrapper: the file IS the scene, so its top-level prims are
    // the scene's top-level nodes.
    erhe::scene::Scene temp_scene{"temp usd scene", nullptr};
    std::shared_ptr<erhe::scene::Node> container_node = std::make_shared<erhe::scene::Xform>(
        erhe::file::to_string(path.filename())
    );
    container_node->set_parent(temp_scene.get_root_node());

    // The whole open runs inside one tick, so its phases carry breadcrumbs of
    // their own: the stall watchdog reports the newest breadcrumb the tick
    // thread set, and a phase that sets none is reported under whatever the
    // tick passed through last.
    erhe::log::set_breadcrumb("usd: load stage");
    erhe::usd::Usd_load_result result = erhe::usd::load_usd(
        erhe::usd::Usd_load_arguments{
            .path          = find_asset_file(path),
            .root_node     = container_node,
            .mesh_layer_id = Mesh_layer_id::content
        }
    );
    if (!result.error.empty()) {
        log_parsers->error("open_scene_usd '{}' failed: {}", path.generic_string(), result.error);
        container_node->set_parent({});
        return {};
    }
    erhe::usd::Usd_data& usd_data = result.data;

    const Usd_scene_state scene_state = parse_usd_scene_state(usd_data);

    // Fresh, EMPTY content library: the file carries the scene's own
    // materials and textures, the way an erhe-authored glTF scene does.
    std::shared_ptr<Content_library> content_library = std::make_shared<Content_library>();
    const Draw_list_scene_dependencies draw_list_dependencies = make_draw_list_scene_dependencies(context);
    std::shared_ptr<Scene_root> scene_root = std::make_shared<Scene_root>(
        context.app_message_bus,
        content_library,
        erhe::file::to_string(path.stem()),
        scene_state.enable_physics,
        &draw_list_dependencies,
        make_scene_root_material_set_create_info(context, "Scene forward material set")
    );
    reset_scene_settings_groups(scene_root->get_scene_settings(), *context.editor_settings);
    scene_root->set_source_path(path, Scene_source_format::usd);

    erhe::scene::Scene& scene = scene_root->get_scene();
    scene.set_ambient_light(scene_state.ambient_light);
    // The scene item's own local values: the explicit field above wrote one,
    // and the map is the item's complete local set (doc/erhe/property_system.md
    // section 4.20), so a style-held ambient color is not local after the
    // reload either. The style the map's owner uses is assigned once the
    // file's class prims have become Style items of the scene, further below.
    apply_scene_item_properties(scene, scene_state.properties);
    // A `DomeLight` is erhe's ambient light and it is what the file itself
    // authored, so it wins over the scene block an erhe save may have left in
    // `customLayerData`. The prims are kept so a save writes them back.
    if (!usd_data.dome_lights.empty()) {
        scene.set_ambient_light(usd_data.ambient_light);
        std::vector<Usd_dome_light_record> dome_records;
        dome_records.reserve(usd_data.dome_lights.size());
        for (const erhe::usd::Usd_dome_light& dome : usd_data.dome_lights) {
            dome_records.push_back(
                Usd_dome_light_record{
                    .name         = dome.name,
                    .color        = dome.color,
                    .intensity    = dome.intensity,
                    .exposure     = dome.exposure,
                    .texture_file = dome.texture_file
                }
            );
        }
        scene_root->set_usd_dome_lights(std::move(dome_records));
    }
    // The layers the file's content was composed from. A save writes the
    // composed content into one layer (doc/erhe/usd.md), so the list is
    // kept for the line the save logs.
    scene_root->set_usd_sublayers(std::move(usd_data.sublayers));
    // The stage's time coordinates: what the animation channels were built
    // from and what the save writes back. An import into an existing scene
    // leaves them alone - they belong to the file the scene itself is.
    scene_root->set_usd_time_codes(
        Usd_time_code_record{
            .time_codes_per_second          = usd_data.time_codes.time_codes_per_second,
            .start_time_code                = usd_data.time_codes.start_time_code,
            .end_time_code                  = usd_data.time_codes.end_time_code,
            .time_codes_per_second_authored = usd_data.time_codes.time_codes_per_second_authored,
            .start_time_code_authored       = usd_data.time_codes.start_time_code_authored,
            .end_time_code_authored         = usd_data.time_codes.end_time_code_authored
        }
    );
    if (!scene_state.settings_json.empty()) {
        simdjson::ondemand::parser   settings_parser;
        simdjson::padded_string      settings_padded{scene_state.settings_json};
        simdjson::ondemand::document settings_document;
        simdjson::ondemand::object   settings_object;
        if (
            (settings_parser.iterate(settings_padded).get(settings_document) == simdjson::SUCCESS) &&
            (settings_document.get_object().get(settings_object) == simdjson::SUCCESS) &&
            (deserialize(settings_object, scene_root->get_scene_settings()) == simdjson::SUCCESS)
        ) {
            log_parsers->info("open_scene_usd: applied the scene's settings");
        } else {
            log_parsers->error("open_scene_usd: failed to deserialize the customLayerData settings payload");
        }
    }

    scene_root->register_to_editor_scenes(*context.app_scenes);

    // After the images the stage names, which the material bindings index.
    for (const Usd_library_texture& texture : scene_state.textures) {
        usd_data.images.push_back(
            erhe::usd::Usd_image{
                .name = texture.name,
                .path = find_asset_file((path.parent_path() / erhe::file::from_string(texture.file)).lexically_normal()),
                .srgb = texture.srgb
            }
        );
    }
    const std::vector<std::shared_ptr<erhe::graphics::Texture>> textures = create_usd_textures(context, usd_data);

    std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
    erhe::log::set_breadcrumb("usd: finalize meshes");
    finalize_imported_meshes(
        context,
        make_import_build_info(context),
        std::span<const std::shared_ptr<erhe::scene::Node>>{usd_data.nodes},
        &mesh_node_items
    );

    // Class prims become Style items in the tree, and every `inherits` arc a
    // style assignment, before the prims move under the scene root.
    resolve_usd_classes(usd_data, container_node);

    // A draw mode is a value of the prim it is applied to, so the values
    // stand before the arcs are instantiated: a carrier's own ones are paired
    // with its target's the moment the instance is linked, and a variant
    // opinion naming one resolves on the prim itself.
    resolve_usd_draw_modes(usd_data);

    // Composition arcs: one arc record per arc on its carrier prim, the
    // target cloned below it, before the prims move under the scene root.
    if (context.prefab_library != nullptr) {
        resolve_usd_references(
            context,
            *context.prefab_library,
            usd_data,
            path,
            scene_root->layers().content()->id,
            &mesh_node_items,
            std::string{}
        );
    }

    // What a variant authors for a prim one of those arcs supplies: the
    // reader left those entries pending because the arcs were not in the tree
    // when it ran (doc/erhe/usd_compatibility_design.md C6).
    apply_pending_variant_opinions(usd_data, container_node);
    set_draw_mode_source_directory(*container_node.get(), path);

    // The file's variant sets, while the prims are still under the container
    // the material paths address them from.
    fill_variant_table(usd_data, path, container_node, scene_root->get_variant_table());

    // The file's own folder tree is the library's: a `Scope` named for a kind
    // is that kind's scope (doc/erhe/usd_compatibility_design.md E4d). The library is
    // told before the attach operations below are built, because each of them
    // resolves the scope its resource goes into as it is constructed.
    content_library->adopt_kind_scopes(*container_node.get());

    // The content-library attaches are undoable operations on the import
    // path; opening a scene is not undoable, so they are executed inline and
    // dropped - the same shape finish_open_scene_gltf uses.
    std::vector<std::shared_ptr<Operation>> operations;
    // The file's physics, before the material attaches: a `Material` prim the
    // file made a physics material of is not a shading material of the scene.
    resolve_usd_physics(context, usd_data, scene_root, container_node, path, mesh_node_items, operations);
    apply_usd_physics_scene(usd_data, *scene_root.get());
    append_usd_content_library_operations(context, content_library, textures, usd_data, path.generic_string(), operations);
    resolve_usd_brushes(context, content_library, usd_data, container_node, path.generic_string(), operations);
    place_usd_animations_and_sequences(context, content_library, usd_data, container_node, path.generic_string(), operations);
    resolve_usd_node_graphs(
        context, content_library, usd_data, scene_state.graph_meshes,
        container_node, path.generic_string(), operations
    );
    open_usd_schematic(context, usd_data, container_node, *scene_root);
    erhe::log::set_breadcrumb("usd: content library");
    for (const std::shared_ptr<Operation>& operation : operations) {
        operation->execute(context);
    }

    // The file's top-level prims become the scene's top-level nodes: no
    // wrapper is added, so a save writes back exactly the shape that was
    // read. Copy the child list - reparenting mutates it.
    erhe::log::set_breadcrumb("usd: attach to scene");
    const std::shared_ptr<erhe::scene::Node> scene_root_node = scene.get_root_node();
    const std::vector<std::shared_ptr<erhe::Hierarchy>> children = container_node->get_children();
    for (const std::shared_ptr<erhe::Hierarchy>& child : children) {
        child->set_parent(scene_root_node);
    }
    container_node->set_parent({});

    // The `erhe:scene` `style`: by name, so it waits for the Style items the
    // file's class prims became to reach the content library, which is what
    // the prims entering the scene above does.
    apply_scene_item_style(content_library, scene, scene_state.style_name);

    if (!scene_state.sequence_path.empty()) {
        const std::vector<erhe::scene::Loaded_animation_sequence>::const_iterator i = std::find_if(
            usd_data.sequences.begin(), usd_data.sequences.end(),
            [&scene_state](const erhe::scene::Loaded_animation_sequence& loaded) -> bool { return loaded.stage_path == scene_state.sequence_path; }
        );
        if (i != usd_data.sequences.end()) {
            scene.set_value(erhe::scene::Scene::sequence_property, erhe::property::Weak_object_reference{i->sequence});
        } else {
            log_parsers->warn("open_scene_usd: '{}' names the sequence '{}', which it does not hold", erhe::file::to_string(path), scene_state.sequence_path);
        }
    }

    // A file that authors no camera is looked at through the editor's own
    // default camera, fitted to the content the way a foreign glTF scene is
    // (make_import_gltf_operation): the scene's viewport renders nothing
    // without a camera. It is session state (Item_flags::session_only), so a
    // save writes the file back as what it authored and the next open injects
    // the default camera again.
    if (scene.get_cameras().empty()) {
        std::shared_ptr<erhe::scene::Camera> default_camera = make_default_camera_for_content(context, *scene_root_node);
        default_camera->set_parent(scene_root_node);
        log_parsers->info("open_scene_usd: '{}' authors no camera - added the editor default camera", erhe::file::to_string(path));
    }

    // A selection the scene state carries wins over the one the file's
    // `variants` metadata authored: the prims are under the scene root now,
    // so the entries' prim paths address them.
    scene_root->apply_variant_selections(context);
    settle_schematic(*scene_root);

    Async_raytrace_kickoff_operation raytrace_kickoff{scene_root, std::move(mesh_node_items)};
    raytrace_kickoff.execute(context);

    log_parsers->info(
        "open_scene_usd: opened scene '{}' from '{}': {} nodes, {} meshes, {} materials, {} textures",
        scene_root->get_name(),
        erhe::file::to_string(path),
        usd_data.nodes.size(),
        usd_data.meshes.size(),
        usd_data.materials.size(),
        usd_data.images.size()
    );
    return scene_root;
}

namespace {

// One instance of a point instancer (doc/erhe/usd_compatibility_design.md S1): a
// content child prim of the instancer carrying a composition arc. That is
// what the load makes of an instance - a content prim holding an internal
// reference to its prototype. The content flag is what separates it from a
// prototype, which is held abstract and carries an arc of its own, and the
// arc is what separates it from a prim the user parented under the
// instancer by hand. The writer reads the same two facts off the tree.
[[nodiscard]] auto is_point_instancer_instance(const std::shared_ptr<erhe::Hierarchy>& prim) -> bool
{
    const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(prim);
    if (!node) {
        return false;
    }
    if ((node->get_flag_bits() & erhe::Item_flags::content) == 0) {
        return false;
    }
    return node->has_composition_arcs();
}

void collect_usd_references(
    const std::shared_ptr<erhe::Hierarchy>&                 prim,
    const std::filesystem::path&                            path,
    std::vector<std::string>&                               out_lost_content,
    const std::vector<erhe::usd::Usd_save_variant_set>&     variant_sets,
    std::vector<erhe::usd::Usd_save_prim_references>&       out_references,
    std::vector<erhe::usd::Usd_save_point_instancer>&       out_point_instancers
);

// The prototypes one instancer holds, in the order a save writes
// `rel prototypes` in (doc/erhe/usd_compatibility_design.md S1): a child prim that
// carries no content is a prototype and the walk stops there, and a content
// child that is not an instance is walked for the prototypes below it (the
// `Prototypes` scope such a file usually puts them in). This is the rule the
// writer applies to the planned prims, read off the same tree.
void collect_point_instancer_prototypes(
    const erhe::Hierarchy&                          prim,
    std::vector<std::shared_ptr<erhe::Hierarchy>>&  out_prototypes
)
{
    for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
        if (!child || is_point_instancer_instance(child)) {
            continue;
        }
        if ((child->get_flag_bits() & erhe::Item_flags::content) == 0) {
            out_prototypes.push_back(child);
            continue;
        }
        collect_point_instancer_prototypes(*child.get(), out_prototypes);
    }
}

// The path one prototype has below the instancer holding it, as prim names
// joined by '/' - `Prototypes/teapot` for a prototype in a scope, `Pawn` for
// a direct child. It is what an instance's arc target ends with, and it
// survives a rename of anything above the instancer.
[[nodiscard]] auto prototype_path_below(
    const erhe::Hierarchy& instancer,
    const erhe::Hierarchy& prototype
) -> std::string
{
    std::string             path;
    const erhe::Hierarchy*  item = &prototype;
    while ((item != nullptr) && (item != &instancer)) {
        path = path.empty() ? item->get_name() : (item->get_name() + "/" + path);
        item = item->get_parent().lock().get();
    }
    return (item == &instancer) ? path : std::string{};
}

// Which of `prototypes` one instance prim instances: the prototype whose path
// below the instancer the instance's arc target ends with, longest match
// first, so a prototype named `Pawn` and one named `spare/Pawn` stay apart.
// The size of `prototypes` means "no prototype of this instancer".
[[nodiscard]] auto find_instance_prototype_index(
    const erhe::Hierarchy&                               instancer,
    const std::vector<std::shared_ptr<erhe::Hierarchy>>& prototypes,
    const erhe::scene::Node&                             instance
) -> std::size_t
{
    // An instance holds one internal arc, so its first arc names the
    // prototype.
    std::string                              target_path;
    const std::span<const erhe::Composition_arc> instance_arcs = instance.get_composition_arcs();
    if (!instance_arcs.empty()) {
        target_path = instance_arcs.front().prim_path;
    }
    std::size_t best_index  = prototypes.size();
    std::size_t best_length = 0;
    for (std::size_t index = 0, end = prototypes.size(); index < end; ++index) {
        const std::string suffix = "/" + prototype_path_below(instancer, *prototypes[index].get());
        if (suffix.size() <= 1) {
            continue;
        }
        const bool matches =
            (target_path.size() >= suffix.size()) &&
            (target_path.compare(target_path.size() - suffix.size(), suffix.size(), suffix) == 0);
        if (matches && (suffix.size() > best_length)) {
            best_index  = index;
            best_length = suffix.size();
        }
    }
    return best_index;
}

// One point instancer as the writer's record (doc/erhe/usd_compatibility_design.md
// S1): its instance children in tree order, each with the prototype it
// references. Nothing of the instancer is carried by the item itself - the
// arrays a save writes are all read back off these prims - so an instance
// added, removed or reordered in the tree is what the file gets.
void collect_usd_point_instancers(
    const std::shared_ptr<erhe::scene::Point_instancer>&    instancer,
    const std::filesystem::path&                            path,
    std::vector<std::string>&                               out_lost_content,
    const std::vector<erhe::usd::Usd_save_variant_set>&     variant_sets,
    std::vector<erhe::usd::Usd_save_prim_references>&       out_references,
    std::vector<erhe::usd::Usd_save_point_instancer>&       out_point_instancers
)
{
    std::vector<std::shared_ptr<erhe::Hierarchy>> prototypes;
    collect_point_instancer_prototypes(*instancer.get(), prototypes);

    erhe::usd::Usd_save_point_instancer entry{};
    entry.item = instancer;
    for (const std::shared_ptr<erhe::Hierarchy>& child : instancer->get_children()) {
        if (!is_point_instancer_instance(child)) {
            // A prototype: a prim of its own, and its arcs are written.
            collect_usd_references(child, path, out_lost_content, variant_sets, out_references, out_point_instancers);
            continue;
        }
        const std::shared_ptr<erhe::scene::Node> instance = std::dynamic_pointer_cast<erhe::scene::Node>(child);
        const std::size_t proto_index = find_instance_prototype_index(*instancer.get(), prototypes, *instance.get());
        if (proto_index >= prototypes.size()) {
            add_loss(
                out_lost_content, path,
                fmt::format(
                    "point instancer '{}': instance '{}' does not reference any of its prototypes - it is not written",
                    instancer->get_name(), instance->get_name()
                )
            );
            continue;
        }
        entry.instances.push_back(
            erhe::usd::Usd_save_point_instance{.item = instance, .proto_index = proto_index}
        );
    }
    out_point_instancers.push_back(std::move(entry));
}

// The composition arcs the scene carries, one entry per carrier prim: a prim
// holding composition arcs is a referencing prim, and the record holds them
// in authored order (doc/erhe/usd_compatibility_design.md X1,
// doc/erhe/item.md "Composition arcs"). The writer needs no prefab library -
// the record already names the target file, the target prim and the arc
// form.
// Whether one arc of `item` is an arc a variant block of one of its sets
// authored: those are written inside the block, not on the prim
// (doc/erhe/usd_compatibility_design.md C6).
[[nodiscard]] auto is_variant_authored_arc(
    const std::vector<erhe::usd::Usd_save_variant_set>& variant_sets,
    const erhe::Item_base&                              item,
    const erhe::usd::Usd_save_reference&                arc
) -> bool
{
    for (const erhe::usd::Usd_save_variant_set& set : variant_sets) {
        if (set.item.get() != &item) {
            continue;
        }
        for (const erhe::usd::Usd_save_variant& variant : set.variants) {
            for (const erhe::usd::Usd_save_reference& variant_arc : variant.references) {
                if (
                    (variant_arc.prim_path == arc.prim_path) &&
                    (variant_arc.kind      == arc.kind)      &&
                    (variant_arc.source_path.lexically_normal() == arc.source_path.lexically_normal())
                ) {
                    return true;
                }
            }
        }
    }
    return false;
}

void collect_usd_references(
    const std::shared_ptr<erhe::Hierarchy>&                 prim,
    const std::filesystem::path&                            path,
    std::vector<std::string>&                               out_lost_content,
    const std::vector<erhe::usd::Usd_save_variant_set>&     variant_sets,
    std::vector<erhe::usd::Usd_save_prim_references>&       out_references,
    std::vector<erhe::usd::Usd_save_point_instancer>&       out_point_instancers
)
{
    // A point instancer's instance children are its expansion, not carriers
    // of their own (doc/erhe/usd_compatibility_design.md S1): the instancer writes
    // them as its instance arrays, so their internal references are not
    // written and nothing below them is walked.
    const std::shared_ptr<erhe::scene::Point_instancer> point_instancer =
        std::dynamic_pointer_cast<erhe::scene::Point_instancer>(prim);
    if (point_instancer) {
        collect_usd_point_instancers(point_instancer, path, out_lost_content, variant_sets, out_references, out_point_instancers);
        return;
    }

    const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(prim);
    if (node) {
        erhe::usd::Usd_save_prim_references entry{};
        for (const erhe::Composition_arc& carried_arc : node->get_composition_arcs()) {
            const erhe::usd::Usd_save_reference arc{
                .source_path = carried_arc.source_path,
                .prim_path   = carried_arc.prim_path,
                .kind        = (carried_arc.kind == erhe::Composition_arc_kind::payload)
                    ? erhe::usd::Usd_reference_kind::payload
                    : erhe::usd::Usd_reference_kind::reference,
                .variant_selections = to_usd_variant_selections(carried_arc.variant_selections)
            };
            if (is_variant_authored_arc(variant_sets, *node.get(), arc)) {
                continue; // the variant block writes it
            }
            entry.references.push_back(arc);
        }
        if (!entry.references.empty()) {
            entry.item = node;
            out_references.push_back(std::move(entry));
            return; // the prims below are instance content the arcs supply
        }
    }
    for (const std::shared_ptr<erhe::Hierarchy>& child : prim->get_children()) {
        collect_usd_references(child, path, out_lost_content, variant_sets, out_references, out_point_instancers);
    }
}

// The scene's brushes as the writer's records (doc/erhe/usd_compatibility_design.md
// E4a): the writer needs what a brush holds, since erhe::usd names no editor
// type. Where the prim goes is the tree's business, not this list's - a brush
// prim of the tree the list does not name is written without its geometry.
void collect_usd_brushes(
    const Content_library&                        content_library,
    const std::filesystem::path&                  path,
    std::vector<erhe::usd::Usd_save_brush>&       out_brushes
)
{
    for (const std::shared_ptr<Brush>& brush : content_library.get_all<Brush>()) {
        if (!brush) {
            continue;
        }
        const std::shared_ptr<erhe::geometry::Geometry> geometry = brush->get_geometry();
        if (!geometry) {
            log_parsers->warn(
                "save_scene_usd '{}': brush '{}' has no geometry - the prim is written without its Mesh child",
                erhe::file::to_string(path), brush->get_name()
            );
        }
        out_brushes.push_back(
            erhe::usd::Usd_save_brush{
                .item         = brush,
                .geometry     = geometry,
                .density      = brush->get_density(),
                .normal_style = normal_style_name(brush->get_normal_style()),
                .material     = brush->get_material()
            }
        );
    }
}

// The scene's variant sets as the writer's table (X4): the selection the
// scene holds today, every variant's bindings with the material each binds,
// the property opinions each variant authors and the prims each variant adds.
// A set whose carrying prim is gone is dropped before this runs. An opinion
// erhe has no place for is not written, so the loss is named once per set.
void collect_usd_variant_sets(
    Scene_root&                                        scene_root,
    const std::filesystem::path&                       path,
    std::vector<std::string>&                          out_lost_content,
    std::vector<erhe::usd::Usd_save_variant_set>&      out_variant_sets
)
{
    Variant_table& variant_table = scene_root.get_variant_table();
    variant_table.drop_expired_sets();
    for (const Variant_set& set : variant_table.get_sets()) {
        const std::shared_ptr<erhe::Item_base> prim = set.prim.lock();
        if (!prim) {
            continue;
        }
        if (set.unsupported_opinion_count > 0) {
            add_loss(
                out_lost_content, path,
                fmt::format("variant set '{}' on '{}': {} opinions erhe has no place for are not written", set.set_name, set.get_prim_path(), set.unsupported_opinion_count)
            );
        }
        erhe::usd::Usd_save_variant_set save_set{};
        save_set.item                   = prim;
        save_set.set_name               = set.set_name;
        save_set.enclosing_set_name     = set.enclosing_set_name;
        save_set.enclosing_variant_name = set.enclosing_variant_name;
        save_set.selected               = set.selected;
        for (const Variant& variant : set.variants) {
            erhe::usd::Usd_save_variant save_variant{};
            save_variant.name      = variant.name;
            save_variant.overrides = variant.overrides;
            for (const Variant_prim& variant_prim : variant.prims) {
                const std::shared_ptr<erhe::Item_base> item = resolve_variant_prim(set, variant_prim.relative_path);
                if (!item) {
                    add_loss(
                        out_lost_content, path,
                        fmt::format("variant '{}' of set '{}' on '{}' adds '{}', which is no longer in the scene - the prim is not written", variant.name, set.set_name, set.get_prim_path(), variant_prim.authored_name)
                    );
                    continue;
                }
                save_variant.prims.push_back(
                    erhe::usd::Usd_save_variant_prim{
                        .item          = item,
                        .authored_name = variant_prim.authored_name
                    }
                );
            }
            for (const Variant_binding& binding : variant.bindings) {
                const std::shared_ptr<erhe::primitive::Material> material = binding.material.lock();
                if (!material) {
                    add_loss(
                        out_lost_content, path,
                        fmt::format("variant '{}' of set '{}' on '{}' binds a material that is no longer in the editor - the binding is not written", variant.name, set.set_name, set.get_prim_path())
                    );
                    continue;
                }
                save_variant.bindings.push_back(
                    erhe::usd::Usd_save_variant_binding{
                        .relative_path = binding.relative_path,
                        .material      = material
                    }
                );
            }
            for (const Variant_reference& reference : variant.references) {
                save_variant.references.push_back(
                    erhe::usd::Usd_save_reference{
                        .source_path = reference.source_path,
                        .prim_path   = reference.prim_path,
                        .kind        = (reference.arc_kind == erhe::Composition_arc_kind::payload)
                            ? erhe::usd::Usd_reference_kind::payload
                            : erhe::usd::Usd_reference_kind::reference
                    }
                );
            }
            save_set.variants.push_back(std::move(save_variant));
        }
        out_variant_sets.push_back(std::move(save_set));
    }
}

} // anonymous namespace

namespace {

// The library textures no written material slot names, as the scene block carries them
// (doc/editor/scene_serialization.md "USD-backed scenes").
[[nodiscard]] auto collect_usd_library_textures(
    const Content_library&                           content_library,
    const std::set<const erhe::graphics::Texture*>& slot_textures,
    const std::filesystem::path&                     path,
    std::vector<std::string>&                        out_lost_content
) -> nlohmann::json
{
    nlohmann::json entries = nlohmann::json::array();
    for (const std::shared_ptr<erhe::graphics::Texture>& texture : content_library.get_all<erhe::graphics::Texture>()) {
        if (!texture || slot_textures.contains(texture.get()) || ((texture->get_flag_bits() & erhe::Item_flags::session_only) != 0)) {
            continue;
        }
        // A graph's bake is derived from the graph, which the file carries.
        if (std::dynamic_pointer_cast<Graph_texture>(texture->get_parent().lock())) {
            continue;
        }
        const std::filesystem::path* const source = texture->get_source_path();
        std::error_code                    error_code;
        if ((source == nullptr) || source->empty() || !std::filesystem::is_regular_file(*source, error_code)) {
            add_loss(
                out_lost_content, path,
                fmt::format("library texture '{}' has no source image file - it is not written", texture->get_name())
            );
            continue;
        }
        const std::filesystem::path directory = std::filesystem::absolute(path, error_code).parent_path();
        const std::u8string         file_text = make_stored_path(*source, directory).generic_u8string();
        entries.push_back(
            nlohmann::json{
                {"name", texture->get_name()},
                {"file", std::string{file_text.begin(), file_text.end()}},
                {"srgb", texture->get_texture_properties().transfer_function == erhe::graphics::Texture_transfer_function::srgb}
            }
        );
    }
    return entries;
}

} // anonymous namespace

class Usd_scene_save::Impl
{
public:
    Scene_root*                       scene_root{nullptr};
    std::filesystem::path             path;
    // save_arguments.physics points at the description.
    Physics_description_items         physics_items;
    erhe::scene::Physics_description  physics_description;
    erhe::usd::Usd_save_arguments     save_arguments;
    std::unique_ptr<erhe::usd::Usd_save> usd_save; // the captured scene
    std::string                          error;
    std::string                          warning;
    std::vector<std::string>             lost_content;
};

Usd_scene_save::Usd_scene_save() = default;
Usd_scene_save::~Usd_scene_save() noexcept = default;

auto begin_scene_save_usd(Scene_root& scene_root, const std::filesystem::path& path) -> std::unique_ptr<Usd_scene_save>
{
    ERHE_PROFILE_FUNCTION();

    const erhe::scene::Scene&                scene     = scene_root.get_scene();
    const std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    if (!root_node) {
        log_parsers->error("save_scene_usd: scene '{}' has no root node", scene_root.get_name());
        return {};
    }

    static_cast<void>(scene_root.get_scene_id()); // a lightmap tile set baked later carries the id of the scene file
    std::unique_ptr<Usd_scene_save> save = std::make_unique<Usd_scene_save>();
    save->impl = std::make_unique<Usd_scene_save::Impl>();
    save->impl->scene_root = &scene_root;
    save->impl->path       = path;
    erhe::usd::Usd_save_arguments& save_arguments = save->impl->save_arguments;
    save_arguments = erhe::usd::Usd_save_arguments{
        .path                    = path,
        .root_node               = root_node,
        .excluded_item_flag_bits = Editor_item_flags::rendertarget,
        .excluded_item_type_bits = Editor_item_types::joint
    };
    save_arguments.time_codes_per_second = scene_root.get_usd_time_codes().time_codes_per_second;

    // Before the arcs: a prim's arc that one of its variant blocks authored is
    // written inside that block, so collecting the arcs needs the table.
    collect_usd_variant_sets(scene_root, path, save->impl->lost_content, save_arguments.variant_sets);
    for (const std::shared_ptr<erhe::Hierarchy>& child : root_node->get_children()) {
        collect_usd_references(
            child, path, save->impl->lost_content, save_arguments.variant_sets, save_arguments.references, save_arguments.point_instancers
        );
    }
    // The domes the file this scene was opened from authored: written back as
    // the `DomeLight` prims they were. A scene that read none writes none -
    // its ambient light travels in the `customLayerData` scene block below.
    for (const Usd_dome_light_record& dome : scene_root.get_usd_dome_lights()) {
        save_arguments.dome_lights.push_back(
            erhe::usd::Usd_dome_light{
                .name         = dome.name,
                .color        = dome.color,
                .intensity    = dome.intensity,
                .exposure     = dome.exposure,
                .texture_file = dome.texture_file
            }
        );
    }
    // A scene opened from a sublayered root layer is edited as the one
    // composed stage it became, so the save writes that content into this one
    // layer and authors no `subLayers` (doc/erhe/usd.md; a sublayer
    // stack the editor could edit layer by layer is
    // doc/plans/usd_compatibility.md, "Layer-stack editing").
    const std::vector<std::string>& sublayers = scene_root.get_usd_sublayers();
    if (!sublayers.empty()) {
        std::string sublayer_list;
        for (const std::string& sublayer : sublayers) {
            if (!sublayer_list.empty()) {
                sublayer_list += ", ";
            }
            sublayer_list += sublayer;
        }
        log_parsers->info(
            "save_scene_usd '{}': the file this scene was opened from composed {} subLayer(s) ({}) - their content is written into this one layer",
            erhe::file::to_string(path), sublayers.size(), sublayer_list
        );
    }

    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (content_library) {
        save_arguments.materials = content_library->get_all<erhe::primitive::Material>();
        // The joint channels of these are written as the `SkelAnimation` of
        // the skeleton they drive (doc/erhe/usd_compatibility_design.md K1); every
        // other channel travels as the sampled xformOps of its prim.
        save_arguments.animations = content_library->get_all<erhe::scene::Animation>();
        collect_usd_brushes(*content_library.get(), path, save_arguments.brushes);
        collect_usd_node_graphs(
            *content_library.get(),
            save_arguments.materials,
            save_arguments.node_graphs,
            save_arguments.material_graph_bindings
        );
    }
    std::vector<std::shared_ptr<Geometry_graph_node>> schematic_nodes; // those the last record of node_graphs holds
    if (Scene_schematic* const schematic = scene_root.find_schematic(); schematic != nullptr) {
        schematic->collect_saved_nodes(schematic_nodes);
        if (!schematic_nodes.empty()) {
            save_arguments.node_graphs.push_back(
                make_usd_node_graph_record<Scene_schematic, Geometry_graph_node>(
                    std::dynamic_pointer_cast<Scene_schematic>(schematic->shared_from_this()),
                    schematic_nodes,
                    erhe::usd::c_schematic_format,
                    Usd_tuple_form::vector,
                    &usd_geometry_pin_type
                )
            );
        }
    }
    std::set<const erhe::graphics::Texture*> slot_textures;
    for (std::size_t material_index = 0, end = save_arguments.materials.size(); material_index < end; ++material_index) {
        const std::shared_ptr<erhe::primitive::Material>& material = save_arguments.materials[material_index];
        if (!material) {
            continue;
        }
        for (const Usd_save_slot& slot : c_usd_save_slots) {
            const erhe::primitive::Material_texture_sampler& sampler = material->get_data().texture_samplers.*(slot.member);
            if (!sampler.texture_reference) {
                continue;
            }
            // A slot fed by a texture graph is written as a connection to the
            // graph's NodeGraph prim (doc/erhe/usd_node_graphs.md R2), not
            // as an image.
            if (is_graph_texture_slot(sampler)) {
                continue;
            }
            const erhe::graphics::Texture* texture = sampler.texture_reference->get_referenced_texture();
            const std::filesystem::path*   source  = (texture != nullptr) ? texture->get_source_path() : nullptr;
            if (texture != nullptr) {
                slot_textures.insert(texture); // the writer reports the slot of one without a file
            }
            if ((source == nullptr) || source->empty()) {
                // A generated texture has no bytes on disk, so USD has no
                // asset path to name (doc/erhe/usd.md).
                log_parsers->warn(
                    "save_scene_usd '{}': material '{}' slot '{}' has no source image file - the slot is not written",
                    erhe::file::to_string(path), material->get_name(), slot.name
                );
                continue;
            }
            save_arguments.textures.push_back(
                erhe::usd::Usd_save_texture{
                    .material_index = material_index,
                    .slot           = slot.slot,
                    .path           = *source,
                    // A normal or occlusion map carries data, everything else
                    // carries sRGB color - the same rule the load applies.
                    .srgb           =
                        (slot.slot != erhe::usd::Usd_material_texture_slot::normal) &&
                        (slot.slot != erhe::usd::Usd_material_texture_slot::occlusion)
                }
            );
        }
    }

    // The scene's physics (doc/erhe/usd_compatibility.md, "Physics"): the
    // format-neutral description the glTF save builds too, the prim of the
    // tree each record sits on and the physics world's gravity. It is
    // complete before the plan below, which reserves the names of the prims a
    // body adds under itself.
    save->impl->physics_description = build_physics_description(scene, content_library.get(), &save->impl->physics_items);
    collect_usd_physics(scene_root, save->impl->physics_description, save->impl->physics_items, save_arguments.physics);

    // The draw modes of the tree (doc/erhe/usd_compatibility.md, "Draw modes"):
    // one `GeomModelAPI` per prim carrying the draw-mode values, complete before
    // the plan below, which turns each item into a path.
    collect_usd_draw_modes(*root_node.get(), save_arguments.draw_modes);

    const std::string lost_rig_values = name_lost_rig_values(*root_node.get());
    if (!lost_rig_values.empty()) {
        add_loss(save->impl->lost_content, path, fmt::format("rig data (bone mark, IK settings, pole target or rest transform) of {} is not written", lost_rig_values));
    }

    // The editor's scene state, in the JSON shape the glTF ERHE_scene block
    // carries, as one `customLayerData` string. What it says about a prim it
    // says by the path the write plans for that prim, so the arguments are
    // complete before this and the plan is made from them; the save below
    // hands the same arguments over and lands the same paths.
    {
        const std::map<const erhe::Item_base*, std::string> planned_paths =
            erhe::usd::plan_usd_prim_paths(save_arguments);
        if (!schematic_nodes.empty()) {
            name_usd_schematic_nodes(schematic_nodes, planned_paths, save_arguments.node_graphs.back());
        }
        const glm::vec3 ambient_light = scene.get_animation_base_value(erhe::scene::Scene::ambient_light_property);
        nlohmann::json scene_json{
            {"ambient_light",  {ambient_light.x, ambient_light.y, ambient_light.z, 0.0f}},
            {"enable_physics", scene_root.has_physics_world()}
        };
        // The scene item's own local values next to the explicit field, and
        // the style it uses (doc/erhe/property_system.md section 4.20), in the
        // form the glTF ERHE_scene block writes them.
        {
            nlohmann::json scene_properties = nlohmann::json::parse(
                erhe::gltf::item_local_properties_to_json(scene), nullptr, false
            );
            if (scene_properties.is_object()) {
                scene_properties.erase(std::string{erhe::scene::Scene::sequence_property.get().get_name()}); // named by its prim below
                scene_json["properties"] = scene_properties;
            }
            if (scene.get_style()) {
                scene_json["style"] = scene.get_style()->get_reference_path();
            }
        }
        const std::shared_ptr<erhe::Item_base> scene_sequence =
            std::dynamic_pointer_cast<erhe::Item_base>(scene.get_value(erhe::scene::Scene::sequence_property).object.lock());
        if (const std::map<const erhe::Item_base*, std::string>::const_iterator i = planned_paths.find(scene_sequence.get()); i != planned_paths.end()) {
            scene_json["sequence"] = i->second;
        }
        if (content_library) {
            const nlohmann::json graph_meshes = collect_usd_graph_mesh_states(
                *content_library.get(), *root_node.get(), planned_paths, path, save->impl->lost_content
            );
            if (!graph_meshes.empty()) {
                scene_json["graph_meshes"] = graph_meshes;
            }
            const nlohmann::json library_textures = collect_usd_library_textures(
                *content_library.get(), slot_textures, path, save->impl->lost_content
            );
            if (!library_textures.empty()) {
                scene_json["textures"] = library_textures;
            }
        }
        Scene_settings written_settings = scene_root.get_scene_settings();
        apply_planned_paths_to_variant_selections(scene_root, planned_paths, written_settings);
        const nlohmann::json settings_json = nlohmann::json::parse(serialize(written_settings, 0), nullptr, false);
        if (!settings_json.is_discarded()) {
            scene_json["settings"] = settings_json;
        } else {
            log_parsers->error("save_scene_usd: Scene_settings serialization did not parse - settings not written");
        }
        save_arguments.custom_layer_data[c_usd_scene_state_key] = scene_json.dump();
        save_arguments.custom_layer_data[c_usd_version_key]     = c_usd_version_value;
    }

    const std::chrono::steady_clock::time_point capture_start = std::chrono::steady_clock::now();
    save->impl->usd_save = std::make_unique<erhe::usd::Usd_save>(save_arguments);
    log_parsers->info(
        "save_scene_usd: '{}' scene capture {:.1f} ms (main thread)",
        erhe::file::to_string(path), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - capture_start).count()
    );
    return save;
}

auto get_scene_save_error(const Usd_scene_save& save) -> const std::string&
{
    return save.impl->error;
}

auto get_scene_save_warning(const Usd_scene_save& save) -> const std::string&
{
    return save.impl->warning;
}

auto get_scene_save_lost_content(const Usd_scene_save& save) -> const std::vector<std::string>&
{
    return save.impl->lost_content;
}

auto write_scene_save_usd(Usd_scene_save& save) -> bool
{
    ERHE_PROFILE_FUNCTION();

    const std::filesystem::path&     path   = save.impl->path;
    const erhe::usd::Usd_save_result result = save.impl->usd_save->write();
    if (!result.warning.empty()) {
        log_parsers->warn("save_scene_usd '{}': {}", erhe::file::to_string(path), result.warning);
    }
    // What the collection found first, then what the writer found.
    save.impl->warning = fmt::format(
        "{}{}{}",
        fmt::join(save.impl->lost_content, "; "), (save.impl->lost_content.empty() || result.warning.empty()) ? "" : "; ", result.warning
    );
    save.impl->lost_content.insert(save.impl->lost_content.end(), result.lost_content.begin(), result.lost_content.end());
    if (!result.error.empty()) {
        log_parsers->error("save_scene_usd '{}' failed: {}", erhe::file::to_string(path), result.error);
        save.impl->error = result.error;
        return false;
    }
    return true;
}

void finish_scene_save_usd(App_context& context, Usd_scene_save& save)
{
    Scene_root&                  scene_root = *save.impl->scene_root;
    const std::filesystem::path& path       = save.impl->path;

    // Same post-save bookkeeping the glTF save does, minus the prefab reload
    // (a USD file is not a prefab source).
    if (context.asset_manager != nullptr) {
        context.asset_manager->on_scene_saved(scene_root);
    }
    scene_root.get_saved_point().mark(context.operation_stack->get_position());
    context.app_message_bus->scene_saved.send_message(Scene_saved_message{.path = path});
    log_parsers->info("save_scene_usd: scene '{}' saved to '{}'", scene_root.get_name(), erhe::file::to_string(path));
}

void import_usd(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path
)
{
    if ((context.operation_stack == nullptr) || context.operation_stack->refuse_during_play("Import USD")) {
        return;
    }
    const Usd_import_result import_result = make_import_usd_operation(context, build_info, scene_root, path);
    if (!import_result.operation) {
        return; // make_import_usd_operation logged the reason
    }
    context.operation_stack->queue(import_result.operation);
}

} // namespace editor

#else

#include "editor_log.hpp"

namespace editor {

auto make_import_usd_operation(
    App_context&,
    erhe::primitive::Build_info,
    const std::shared_ptr<Scene_root>&,
    const std::filesystem::path& path
) -> Usd_import_result
{
    log_parsers->error("USD import '{}': USD support not built (ERHE_USD_LIBRARY=none)", path.generic_string());
    Usd_import_result import_result{};
    import_result.error = "USD support not built (ERHE_USD_LIBRARY=none)";
    return import_result;
}

void import_usd(
    App_context&,
    erhe::primitive::Build_info,
    const std::shared_ptr<Scene_root>&,
    const std::filesystem::path& path
)
{
    log_parsers->error("USD import '{}': USD support not built (ERHE_USD_LIBRARY=none)", path.generic_string());
}

auto open_scene_usd(App_context&, const std::filesystem::path& path) -> std::shared_ptr<Scene_root>
{
    log_parsers->error("open_scene_usd '{}': USD support not built (ERHE_USD_LIBRARY=none)", path.generic_string());
    return {};
}

class Usd_scene_save::Impl
{
public:
    std::string              error;
    std::string              warning;
    std::vector<std::string> lost_content;
};

Usd_scene_save::Usd_scene_save() = default;
Usd_scene_save::~Usd_scene_save() noexcept = default;

auto begin_scene_save_usd(Scene_root&, const std::filesystem::path& path) -> std::unique_ptr<Usd_scene_save>
{
    log_parsers->error("save_scene_usd '{}': USD support not built (ERHE_USD_LIBRARY=none)", path.generic_string());
    return {};
}

auto write_scene_save_usd(Usd_scene_save&) -> bool
{
    return false;
}

auto get_scene_save_error(const Usd_scene_save& save) -> const std::string&
{
    return save.impl->error;
}

auto get_scene_save_warning(const Usd_scene_save& save) -> const std::string&
{
    return save.impl->warning;
}

auto get_scene_save_lost_content(const Usd_scene_save& save) -> const std::vector<std::string>&
{
    return save.impl->lost_content;
}

void finish_scene_save_usd(App_context&, Usd_scene_save&)
{
}

auto load_usd_prefab_template(
    App_context&,
    Prefab_library&,
    const std::filesystem::path& path,
    const std::string&,
    const std::vector<erhe::Composition_variant_selection>&
) -> Usd_prefab_template
{
    log_parsers->error("USD prefab template '{}': USD support not built (ERHE_USD_LIBRARY=none)", path.generic_string());
    Usd_prefab_template usd_template{};
    usd_template.error = "USD support not built (ERHE_USD_LIBRARY=none)";
    return usd_template;
}

} // namespace editor

#endif
