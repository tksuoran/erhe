// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "parsers/gltf.hpp"
#include "level/level_kits.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "scene/world_space_bake.hpp"
#include "windows/lod_window.hpp"
#include "editor_item_bits.hpp"

#include "parsers/gltf_extensions_export.hpp"
#include "parsers/gltf_extensions_import.hpp"
#include "parsers/physics_export.hpp"
#include "parsers/gltf_physics_import.hpp"

#include "app_context.hpp"
#include "assets/load_memory_budget.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "assets/asset_load_task.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_paths.hpp"
#include "assets/editor_asset.hpp"
#include "assets/prepared_asset.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "assets/navigation_item.hpp"
#endif
#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_bake_item.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "scene/scene_root.hpp"
#include "schematic/schematic_drive_operation.hpp"
#include "texture_graph/graph_bake_export.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "scene/variant_table.hpp"
#include "terrain/terrain_store.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "operations/compound_operation.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/import_gltf_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "prefabs/prefab_library.hpp"

#include "scene/generated/gltf_source_reference.hpp"
#include "config/generated/base_variant_load.hpp"
#include "config/generated/cpu_mesh_data_retention.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/indirect_diffuse_source.hpp"
#include "renderers/id_renderer.hpp"
#include "renderers/lightmap_baker.hpp"
#include "renderers/ray_trace_renderer.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"

#include "items.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_file/file.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_gltf/gltf_uid.hpp"
#include "erhe_gltf/image_transfer.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/mesh_optimizer.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"

#include "erhe_math/math_util.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_task/task.hpp"

#include "scene/generated/scene_settings_serialization.hpp"

#include <fmt/format.h>
#include <simdjson.h>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <chrono>
#include <unordered_map>
#include <unordered_set>

namespace editor {

namespace {

void color_graph(
    erhe::scene::Node*                           node,
    std::unordered_map<erhe::scene::Node*, int>& node_colors,
    const std::unordered_set<int>&               available_colors
) {
    std::unordered_set<int> colors_for_node = available_colors;
    auto parent = node->get_parent_node();
    if (parent) {
        auto i = node_colors.find(parent.get());
        if (i != node_colors.end()) {
            int parent_color = i->second;
            colors_for_node.erase(parent_color);
        }
    }
    for (const auto& child : node->get_children()) {
        auto child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
        if (!child_node) {
            continue;
        }
        auto i = node_colors.find(child_node.get());
        if (i != node_colors.end()) {
            int child_color = i->second;
            colors_for_node.erase(child_color);
        }
    }

    int node_color = *colors_for_node.begin();
    node_colors.emplace(node, node_color);

    for (auto& child : node->get_children()) {
        auto child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
        if (!child_node) {
            continue;
        }
        color_graph(child_node.get(), node_colors, available_colors);
    }
}

// Substitutes THE managed object for a parsed material everywhere in the
// parse: the materials vector (index-based consumers - ERHE_brushes,
// ERHE_node_graphs - see the shared object too), every mesh primitive and
// every animation channel.
void substitute_material_in_parse(
    erhe::gltf::Gltf_data&                            gltf_data,
    const std::size_t                                 material_index,
    const std::shared_ptr<erhe::primitive::Material>& parsed,
    const std::shared_ptr<erhe::primitive::Material>& resolved
)
{
    gltf_data.materials[material_index] = resolved;
    for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            continue;
        }
        const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
        for (std::size_t i = 0, end = mesh_primitives.size(); i < end; ++i) {
            if (mesh_primitives[i].material == parsed) {
                mesh->set_primitive_material(i, resolved);
            }
        }
    }
    for (const std::shared_ptr<erhe::scene::Animation>& animation : gltf_data.animations) {
        if (!animation) {
            continue;
        }
        for (erhe::scene::Animation_channel& channel : animation->channels) {
            if (channel.target == parsed) {
                channel.target = resolved;
            }
        }
    }
}

// ERHE_asset_reference import (asset-manager plan phase R6): materials
// carrying the extension are proxies whose definition lives in another
// container. Each proxy resolves through Asset_manager::acquire (uid first,
// unique conforming name fallback - plan decision 11); on success the
// managed object substitutes the stub everywhere in the parse (materials
// vector + every mesh primitive), so ERHE_brushes / ERHE_node_graphs
// index-based consumers see the shared object too. On failure the stub is
// KEPT (default-material appearance) with a warning - the returned key
// makes the library list it as a reference entry either way, so the key is
// re-emitted on every save and a broken reference is never silently
// converted into a local definition or dropped.
//
// Nested references are not resolved transitively here by construction:
// Asset_manager::get_or_load_container does not resolve its parse's
// proxies (documented v1 restriction), so reference chains cannot recurse
// and cycles cannot hang the import.
auto resolve_material_asset_references(
    App_context&           context,
    erhe::gltf::Gltf_data& gltf_data
) -> std::unordered_map<const erhe::primitive::Material*, Asset_key>
{
    std::unordered_map<const erhe::primitive::Material*, Asset_key> reference_keys;
    if (context.asset_manager == nullptr) {
        return reference_keys;
    }
    simdjson::dom::parser extension_parser;
    for (std::size_t i = 0; i < gltf_data.material_extensions.size(); ++i) {
        const std::shared_ptr<erhe::primitive::Material> material = (i < gltf_data.materials.size()) ? gltf_data.materials[i] : std::shared_ptr<erhe::primitive::Material>{};
        if (!material) {
            continue;
        }
        for (const auto& [extension_name, extension_json] : gltf_data.material_extensions[i].entries) {
            if (extension_name != "ERHE_asset_reference") {
                continue;
            }
            simdjson::dom::element extension_root;
            simdjson::dom::object  extension_object;
            if (
                (extension_parser.parse(simdjson::padded_string{extension_json}).get(extension_root) != simdjson::SUCCESS) ||
                (extension_root.get_object().get(extension_object) != simdjson::SUCCESS)
            ) {
                log_parsers->error("ERHE_asset_reference on material '{}': unparsable extension JSON", material->get_name());
                continue;
            }
            std::uint64_t file_index{0};
            if (extension_object.at_key("file").get_uint64().get(file_index) != simdjson::SUCCESS) {
                log_parsers->error("ERHE_asset_reference on material '{}': missing required 'file' index", material->get_name());
                continue;
            }
            if (file_index >= gltf_data.files.size()) {
                log_parsers->error(
                    "ERHE_asset_reference on material '{}': file index {} out of range ({} files entries)",
                    material->get_name(), file_index, gltf_data.files.size()
                );
                continue;
            }
            const erhe::gltf::Gltf_file_reference& file = gltf_data.files[file_index];
            if (file.embedded || file.resolved_path.empty()) {
                log_parsers->error(
                    "ERHE_asset_reference on material '{}': files entry {} is embedded or has no resolvable path",
                    material->get_name(), file_index
                );
                continue;
            }
            // The uid is optional: a missing or non-string uid leaves it empty.
            std::string_view uid;
            const simdjson::error_code uid_error = extension_object.at_key("uid").get_string().get(uid);
            if (uid_error != simdjson::SUCCESS) {
                uid = std::string_view{};
            }

            Asset_key key{
                .scope = Asset_scope::file,
                .type  = Asset_type::material,
                .path  = asset_path_to_string(make_asset_path_key(file.resolved_path)),
                .uid   = std::string{uid},
                // The proxy's own name doubles as the 2.1 conforming-name
                // fallback identifier (see the extension spec).
                .name  = material->get_name(),
            };

            std::string error;
            const std::shared_ptr<erhe::Item_base> resolved_item = context.asset_manager->acquire(key, error);
            const std::shared_ptr<erhe::primitive::Material> resolved_material = std::dynamic_pointer_cast<erhe::primitive::Material>(resolved_item);
            if (resolved_material) {
                // Self-heal upward: a name-resolved key learns the uid.
                if (key.uid.empty() && !resolved_material->get_gltf_uid().empty()) {
                    key.uid = resolved_material->get_gltf_uid();
                }
                substitute_material_in_parse(gltf_data, i, material, resolved_material);
                reference_keys.emplace(resolved_material.get(), key);
                log_parsers->info(
                    "ERHE_asset_reference: material '{}' resolved to container '{}'",
                    resolved_material->get_name(), key.path
                );
            } else if (resolved_item) {
                log_parsers->error(
                    "ERHE_asset_reference on material '{}': key {} resolved to an object of another kind - keeping the stub",
                    material->get_name(), key.describe()
                );
                reference_keys.emplace(material.get(), key);
            } else {
                log_parsers->warn(
                    "ERHE_asset_reference: material '{}' could not be resolved ({}) - keeping the stub; the key survives re-save",
                    material->get_name(), error
                );
                reference_keys.emplace(material.get(), key);
            }
        }
    }
    return reference_keys;
}

// R7 import-as-reference: route every parsed material that is not already a
// resolved R6 reference through the manager. The import's own parse
// provides the scene structure, but the material OBJECTS are acquired from
// the source container - a later import or reference of the same file
// shares them instead of duplicating definitions (import-as-copy stays the
// default). A material that cannot be acquired (no uid and an ambiguous or
// missing name - decision 11) keeps its parsed definition with a warning.
void acquire_import_materials_as_references(
    App_context&                 context,
    erhe::gltf::Gltf_data&       gltf_data,
    const std::filesystem::path& gltf_path,
    std::unordered_map<const erhe::primitive::Material*, Asset_key>& reference_keys
)
{
    if (context.asset_manager == nullptr) {
        return;
    }
    const std::string container_path = asset_path_to_string(make_asset_path_key(gltf_path));
    for (std::size_t i = 0; i < gltf_data.materials.size(); ++i) {
        const std::shared_ptr<erhe::primitive::Material> material = gltf_data.materials[i];
        if (!material || reference_keys.contains(material.get())) {
            continue; // absent, or already substituted by the R6 resolver
        }
        const Asset_key key{
            .scope = Asset_scope::file,
            .type  = Asset_type::material,
            .path  = container_path,
            .uid   = material->get_gltf_uid(),
            .name  = material->get_name(),
        };
        std::string error;
        const std::shared_ptr<erhe::Item_base> resolved_item = context.asset_manager->acquire(key, error);
        const std::shared_ptr<erhe::primitive::Material> resolved_material = std::dynamic_pointer_cast<erhe::primitive::Material>(resolved_item);
        if (!resolved_material) {
            log_parsers->warn(
                "import-as-reference: material '{}' of '{}' could not be acquired ({}) - keeping the imported definition",
                material->get_name(), container_path, error
            );
            continue;
        }
        substitute_material_in_parse(gltf_data, i, material, resolved_material);
        reference_keys.emplace(resolved_material.get(), context.asset_manager->make_key(*resolved_material));
        log_parsers->info(
            "import-as-reference: material '{}' acquired from container '{}'",
            resolved_material->get_name(), container_path
        );
    }
}

// Content-library attach operations for everything the parsed glTF carries
// besides the node tree: textures (with retained source image bytes),
// materials, skins and animations, each tagged with a Gltf_source_reference.
// Shared by the undoable import compound (make_import_gltf_operation) and
// the not-undoable scene open path (open_scene_gltf), which executes them
// inline and drops them. Materials listed in material_reference_keys (R6
// asset references, resolved or stub-fallback) attach as REFERENCE entries
// carrying their asset key instead of owning definition entries.
void append_content_library_attach_operations(
    App_context&                             context,
    const std::shared_ptr<Content_library>&  content_library,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::string&                       gltf_path_str,
    const std::unordered_map<const erhe::primitive::Material*, Asset_key>& material_reference_keys,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    log_parsers->info("Processing {} textures", gltf_data.images.size());
    for (size_t i = 0; i < gltf_data.images.size(); ++i) {
        const std::shared_ptr<erhe::graphics::Texture>& image = gltf_data.images[i];
        if (image) {
            operations.push_back(
                make_library_attach_operation(
                    context,
                    content_library,
                    image,
                    Gltf_source_reference{
                        .gltf_path  = gltf_path_str,
                        .item_name  = image->get_name(),
                        .item_index = static_cast<int>(i),
                        .item_type  = "texture",
                    },
                    (i < gltf_data.image_sources.size()) ? gltf_data.image_sources[i] : std::shared_ptr<erhe::gltf::Gltf_image_source>{}
                )
            );
        }
    }

    log_parsers->info("Processing {} materials", gltf_data.materials.size());
    for (size_t i = 0; i < gltf_data.materials.size(); ++i) {
        const std::shared_ptr<erhe::primitive::Material>& material = gltf_data.materials[i];
        if (material) {
            const auto reference_it = material_reference_keys.find(material.get());
            const bool is_reference = (reference_it != material_reference_keys.end());
            const Gltf_source_reference source{
                .gltf_path  = gltf_path_str,
                .item_name  = material->get_name(),
                .item_index = static_cast<int>(i),
                .item_type  = "material",
            };
            // An R6 asset reference is a material another container DEFINES:
            // the scene lists it like any resource and records the key, and
            // the manager's record is what says the definition is elsewhere
            // (Scene_root::is_asset_definition).
            operations.push_back(
                make_library_attach_operation(
                    context, content_library, material, source,
                    std::shared_ptr<erhe::gltf::Gltf_image_source>{},
                    is_reference ? std::optional<Asset_key>{reference_it->second} : std::optional<Asset_key>{}
                )
            );
        }
    }

    log_parsers->info("Processing {} skins", gltf_data.skins.size());
    for (size_t i = 0; i < gltf_data.skins.size(); ++i) {
        const std::shared_ptr<erhe::scene::Skin>& skin = gltf_data.skins[i];
        if (skin) {
            operations.push_back(
                make_library_attach_operation(
                    context,
                    content_library,
                    skin,
                    Gltf_source_reference{
                        .gltf_path  = gltf_path_str,
                        .item_name  = skin->get_name(),
                        .item_index = static_cast<int>(i),
                        .item_type  = "skin",
                    }
                )
            );
        }
    }

    log_parsers->info("Processing {} animations", gltf_data.animations.size());
    for (size_t i = 0; i < gltf_data.animations.size(); ++i) {
        const std::shared_ptr<erhe::scene::Animation>& animation = gltf_data.animations[i];
        if (animation) {
            operations.push_back(
                make_library_attach_operation(
                    context,
                    content_library,
                    animation,
                    Gltf_source_reference{
                        .gltf_path  = gltf_path_str,
                        .item_name  = animation->get_name(),
                        .item_index = static_cast<int>(i),
                        .item_type  = "animation",
                    }
                )
            );
        }
    }
}

// World-space bounds of the parsed glTF content: the primitive bounding
// boxes of the mesh prims, transformed by their node's world
// transform. At the point this runs the parsed nodes still hang under the
// (unparented, identity) import root, so this is the space they enter the
// scene in. Invalid (default-constructed) when the file has no meshes.
// exclude_unlit skips primitives with an unlit (KHR_materials_unlit)
// material: sky domes and backdrops surround the scene, so framing the
// camera on them frames nothing.
void include_mesh_world_bounds(
    erhe::math::Aabb&        bounds,
    const erhe::scene::Mesh& mesh,
    const bool               exclude_unlit
)
{
    const glm::mat4 world_from_node = mesh.world_from_node();
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        if (!mesh_primitive.primitive) {
            continue;
        }
        const erhe::primitive::Material* material = mesh_primitive.material.get();
        if (
            exclude_unlit &&
            (material != nullptr) &&
            (material->get_bxdf_model() == erhe::primitive::Bxdf_model::unlit)
        ) {
            continue;
        }
        const erhe::math::Aabb primitive_bounds = mesh_primitive.primitive->get_bounding_box();
        if (!primitive_bounds.is_valid_3d()) {
            continue;
        }
        bounds.include(primitive_bounds.transformed_by(world_from_node));
    }
}

[[nodiscard]] auto compute_content_world_bounds(
    const erhe::gltf::Gltf_data& gltf_data,
    const bool                   exclude_unlit
) -> erhe::math::Aabb
{
    erhe::math::Aabb bounds{};
    for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            continue;
        }
        include_mesh_world_bounds(bounds, *mesh, exclude_unlit);
    }
    return bounds;
}

// The same bounds for content that is already in a tree: every Mesh prim
// below (and including) root.
[[nodiscard]] auto compute_subtree_world_bounds(
    erhe::Hierarchy& root,
    const bool       exclude_unlit
) -> erhe::math::Aabb
{
    erhe::math::Aabb bounds{};
    root.for_each<erhe::scene::Mesh>(
        [&bounds, exclude_unlit](erhe::scene::Mesh& mesh) -> bool {
            include_mesh_world_bounds(bounds, mesh, exclude_unlit);
            return true;
        }
    );
    return bounds;
}

// Camera depth range and shadow range derived from the content bounds, so
// that opening a scene (--scene / File > Open Scene / the asset browser)
// shows the whole file instead of clipping it away at the fixed defaults
// (z_far 80, shadow range 22) that only suit a room-sized scene.
class Content_fit
{
public:
    glm::vec3 center       {0.0f};
    float     radius       {0.0f}; // bounding sphere of the framing bounds
    float     view_distance{0.0f}; // camera distance from center that frames it
    float     z_near       {0.03f};
    float     z_far        {80.0f};
    float     shadow_range {22.0f};
};

// Vertical fov the injected default camera is created with; the fit needs it
// to know from how far away the content is viewed.
constexpr float c_default_camera_fov_y = glm::radians(35.0f);

// Distance the default camera needs to keep from the content center for a
// bounding sphere of the given radius to fit the vertical field of view.
[[nodiscard]] auto fit_distance_for_fov_y(const float radius, const float fov_y) -> float
{
    const float tan_half = std::tan(0.5f * fov_y);
    if (!std::isfinite(tan_half) || (tan_half <= 0.0f)) {
        return 2.0f * radius;
    }
    return radius / tan_half;
}

// depth_bounds covers ALL content including unlit backdrops - the far plane
// must reach the sky dome or it clips away. framing_bounds is what the camera
// is placed to look at (and what the shadow range is sized to); it is the
// same box unless unlit primitives are excluded, in which case it is the lit
// content alone. An all-unlit file has no lit content, so framing falls back
// to the depth bounds rather than framing nothing.
[[nodiscard]] auto make_content_fit(
    const erhe::math::Aabb& depth_bounds,
    const erhe::math::Aabb& framing_bounds
) -> std::optional<Content_fit>
{
    if (!depth_bounds.is_valid_3d()) {
        return {};
    }
    const float depth_radius = 0.5f * glm::length(depth_bounds.diagonal());
    if (!std::isfinite(depth_radius) || (depth_radius <= 0.0f)) {
        return {};
    }
    const bool  use_framing_bounds = framing_bounds.is_valid_3d() && (glm::length(framing_bounds.diagonal()) > 0.0f);
    const erhe::math::Aabb& fit_bounds = use_framing_bounds ? framing_bounds : depth_bounds;
    const float radius = use_framing_bounds ? (0.5f * glm::length(framing_bounds.diagonal())) : depth_radius;
    if (!std::isfinite(radius) || (radius <= 0.0f)) {
        return {};
    }

    Content_fit fit;
    fit.center        = fit_bounds.center();
    fit.radius        = radius;
    fit.view_distance = fit_distance_for_fov_y(radius, c_default_camera_fov_y);
    // Far enough to see the content from well outside it (the viewer can
    // back off / orbit without the far plane eating the geometry). Never
    // below the room-sized defaults: a small model still wants room to zoom
    // out into, so the fit only ever widens what the import would have set.
    // Sized from the full content (unlit backdrops included) plus the framing
    // distance, so the camera sees the backdrop from where it is placed.
    const float far_extent = std::max(depth_radius, glm::length(fit.center - depth_bounds.center()) + depth_radius);
    fit.z_far        = std::clamp(8.0f * far_extent, 80.0f, 100000.0f);
    // Near plane grows (mildly) with the content so the depth range stays
    // usable without reverse depth, capped at 10 cm so inspecting detail in
    // a large scene does not clip.
    fit.z_near       = std::clamp(0.0005f * depth_radius, 0.01f, 0.1f);
    // Shadow range is a radius around the VIEW CAMERA, not around the
    // content: from where the camera is placed the far side of the content is
    // view_distance + radius away, and anything past the range gets no shadow
    // at all. Sized to the framing (lit) content - shadows are cast by the lit
    // scene, not by the backdrop - and kept inside the [1, 1000] range the
    // Properties UI slider covers.
    fit.shadow_range = std::clamp(fit.view_distance + radius, 22.0f, 1000.0f);
    return fit;
}

// The editor's own camera for a scene whose file authors none. Framed 8
// units back from the origin looking at it; when a content fit is given,
// backed off far enough for the content's bounding sphere to fill the
// vertical fov instead, with the fitted depth / shadow ranges - a 200 m
// scene is not visible at all through a 80 m far plane. Flagged
// session_only: it is the editor's convenience for this session, so the
// glTF exporter and the USD writer both leave it out and the next open of
// the file injects it again. Also flagged exclude_from_prefab, so it stays
// out of prefab instances (the MCP frame_scene tool recognizes that flag
// and frames the camera as its own). Returned unparented; the caller
// inserts it into the scene.
[[nodiscard]] auto make_default_camera(const std::optional<Content_fit>& content_fit) -> std::shared_ptr<erhe::scene::Camera>
{
    std::shared_ptr<erhe::scene::Camera> default_camera = std::make_shared<erhe::scene::Camera>("Camera");
    default_camera->set_fov_y             (c_default_camera_fov_y);
    default_camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
    default_camera->set_perspective_z_near(0.03f);
    default_camera->set_perspective_z_far (80.0f);
    default_camera->enable_flag_bits(
        erhe::Item_flags::content             |
        erhe::Item_flags::show_in_ui          |
        erhe::Item_flags::exclude_from_prefab |
        erhe::Item_flags::session_only
    );

    glm::vec3 eye_position{0.0f, 0.0f, 8.0f};
    glm::vec3 target_position{0.0f, 0.0f, 0.0f};
    if (content_fit.has_value()) {
        default_camera->set_perspective_z_near(content_fit->z_near);
        default_camera->set_perspective_z_far (content_fit->z_far);
        default_camera->set_shadow_range(content_fit->shadow_range);
        target_position = content_fit->center;
        eye_position    = content_fit->center + glm::vec3{0.0f, 0.0f, 1.0f} * content_fit->view_distance;
    }
    const glm::mat4 m = erhe::math::create_look_at(
        eye_position,                 // eye
        target_position,              // center
        glm::vec3{0.0f, 1.00f, 0.0f}  // up
    );
    default_camera->set_parent_from_node(m);
    return default_camera;
}

}

auto get_cpu_mesh_data_retention(const App_context& context) -> Cpu_mesh_data_retention
{
    const Cpu_mesh_data_retention configured = (context.editor_settings != nullptr)
        ? context.editor_settings->load.cpu_mesh_data
        : Cpu_mesh_data_retention::platform_default;
    switch (configured) {
        case Cpu_mesh_data_retention::keep:    return Cpu_mesh_data_retention::keep;
        case Cpu_mesh_data_retention::release: return Cpu_mesh_data_retention::release;
        default:                               return context.OpenXR ? Cpu_mesh_data_retention::release : Cpu_mesh_data_retention::keep;
    }
}

auto get_base_variant_load(const App_context& context) -> Base_variant_load
{
    const Base_variant_load configured = (context.editor_settings != nullptr)
        ? context.editor_settings->load.base_variant
        : Base_variant_load::platform_default;
    Base_variant_load resolved = Base_variant_load::at_load;
    switch (configured) {
        case Base_variant_load::at_load:   resolved = Base_variant_load::at_load; break;
        case Base_variant_load::on_demand: resolved = Base_variant_load::on_demand; break;
        default:                           resolved = context.OpenXR ? Base_variant_load::on_demand : Base_variant_load::at_load; break;
    }
    if (resolved == Base_variant_load::at_load) {
        return resolved;
    }
    // Features already on at load that read every content mesh's base
    // variant keep it at load (doc/plans/gltf_fast_load.md "Item 10"): an ID
    // pass covering all meshes (fixed at startup), DDGI / radiance cascades
    // (their ray queries read the base buffers), GPU ray tracing, lightmap
    // baking.
    const bool id_pass_covers_all = (context.id_renderer != nullptr) && context.id_renderer->covers_all_meshes();
    const bool indirect_diffuse_traced =
        (context.editor_settings != nullptr) &&
        (context.editor_settings->indirect_diffuse_source != Indirect_diffuse_source::ambient);
    const bool ray_tracing  = (context.ray_trace_renderer != nullptr) && context.ray_trace_renderer->is_enabled();
    const bool baking       = (context.lightmap_baker != nullptr) && context.lightmap_baker->is_baking_enabled();
    if (id_pass_covers_all || indirect_diffuse_traced || ray_tracing || baking) {
        return Base_variant_load::at_load;
    }
    return resolved;
}

auto get_base_mesh_build(
    const Base_variant_load            base_variant,
    const bool                         release_soups,
    const erhe::scene::Mesh&           mesh,
    const erhe::primitive::Build_info& build_info
) -> erhe::primitive::Base_mesh_build
{
    const bool defer =
        (base_variant == Base_variant_load::on_demand) &&
        release_soups &&
        !mesh.skin &&
        build_info.buffer_info.optimize_meshes &&
        (build_info.buffer_info.optimized_vertex_format != nullptr);
    return defer ? erhe::primitive::Base_mesh_build::deferred : erhe::primitive::Base_mesh_build::at_load;
}

// Always recorded: a load over its mesh budget releases soups whatever load.cpu_mesh_data says.
auto get_triangle_soup_reload(const App_context&) -> erhe::gltf::Triangle_soup_reload
{
    return erhe::gltf::Triangle_soup_reload::record;
}

namespace {

// Measured on Sponza: GPU bytes a full build adds per triangle (doc/plans/memory_budget.md).
constexpr std::size_t c_full_build_bytes_per_triangle = 1024;

// on_demand when the full builds of the non-prepared primitives would exceed the mesh budget.
[[nodiscard]] auto get_import_full_build_policy(
    App_context&                                        context,
    std::span<const std::shared_ptr<erhe::scene::Node>> nodes
) -> erhe::primitive::Full_build_policy
{
    if ((context.editor_settings == nullptr) || (context.graphics_device == nullptr) || (context.mesh_memory == nullptr)) {
        return erhe::primitive::Full_build_policy::deferred_finalize;
    }
    const std::size_t budget = get_load_memory_budgets(context.editor_settings->load, *context.graphics_device).mesh_byte_count;
    if (budget == 0) {
        return erhe::primitive::Full_build_policy::deferred_finalize;
    }
    std::size_t used = 0;
    for (const erhe::scene_renderer::Mesh_memory::Pool_statistics& pool : context.mesh_memory->get_pool_statistics()) {
        used += pool.statistics.used_bytes;
    }
    std::size_t triangle_count = 0;
    std::unordered_set<const erhe::primitive::Primitive_render_shape*> seen;
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = node ? erhe::scene::get_mesh(node.get()) : std::shared_ptr<erhe::scene::Mesh>{};
        if (!mesh) {
            continue;
        }
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
            const erhe::primitive::Primitive* const primitive = mesh_primitive.primitive.get();
            if ((primitive == nullptr) || !primitive->render_shape || primitive->is_prepared() || !seen.insert(primitive->render_shape.get()).second) {
                continue;
            }
            triangle_count += primitive->render_shape->get_triangle_soup_counts().index_count / 3;
        }
    }
    const std::size_t estimate = used + (triangle_count * c_full_build_bytes_per_triangle);
    if (estimate <= budget) {
        return erhe::primitive::Full_build_policy::deferred_finalize;
    }
    log_parsers->info(
        "glTF import: full builds of {} triangles would take mesh memory to {:.1f} MiB, budget {:.1f} MiB: Geometry and edge lines on demand, soups released",
        triangle_count,
        static_cast<double>(estimate) / (1024.0 * 1024.0),
        static_cast<double>(budget) / (1024.0 * 1024.0)
    );
    return erhe::primitive::Full_build_policy::on_demand;
}

} // anonymous namespace

auto make_import_build_info(
    App_context&                              context,
    const erhe::scene_renderer::Mesh_memory_queue queue
) -> erhe::primitive::Build_info
{
    return erhe::primitive::Build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = true,
            .corner_points           = true,
            .centroid_points         = true
        },
        .buffer_info = context.mesh_memory->make_primitive_buffer_info(queue)
    };
}

// Worker-side half of finalize_imported_meshes (async-asset-loading plan
// phase 3a): builds every imported primitive's Buffer_mesh. Everything else
// finalize_imported_meshes does - the raytrace proxy, update_rt_primitives,
// collecting the mesh node items - mutates scene-side state and stays on the
// main thread. make_renderable_mesh is idempotent (it returns true when the
// shape already has buffer-mesh triangles), so the later main-thread pass
// simply fast-paths over what this built.
//
// The builds run as parallel executor tasks, one per unique render shape.
// The parse clones a mesh per instantiating node and the clones share
// Primitive objects. make_renderable_mesh checks "already built" before
// taking the shape's build mutex, so two concurrent calls for one shape
// could both build it: the jobs are therefore deduplicated by shape BEFORE
// dispatch, keeping the first reference in node order - the one the serial
// loop built (its Build_info, and its Primitive receives the optimized
// variant), so every later reference fast-paths exactly as before.
// Distinct shapes build concurrently: the multi-stream pool allocation is
// one transaction under buffer_mesh_allocation_mutex(), the pools are
// Published_vectors read without a lock, and the loader
// Buffer_transfer_queue enqueue is mutex-protected - the rules the
// concurrent deferred finalize builds already rely on.
//
// On GL each task holds a Scoped_worker_context around its build only (the
// GPU allocation happens inside it); the caller must NOT hold one, because
// a thread holding a pool context may not schedule tasks
// (erhe::task::verify_thread_may_spawn).
//
// build_info / skinned_build_info must be constructed by the CALLER on the
// main thread: make_primitive_buffer_info can create a Vertex_input_state.
namespace {

// The bytes one shape's load build enqueues on the loader transfer queue:
// every vertex stream of the base format, and of the optimized format when
// the build packs one, plus the index buffer for each.
[[nodiscard]] auto get_build_upload_byte_count(
    const erhe::primitive::Primitive&  primitive,
    const erhe::primitive::Build_info& build_info
) -> std::size_t
{
    const erhe::primitive::Triangle_soup_counts counts = primitive.render_shape->get_triangle_soup_counts();
    const erhe::primitive::Buffer_info& buffer_info = build_info.buffer_info;
    std::size_t vertex_stride_sum = 0;
    for (const erhe::dataformat::Vertex_stream& stream : buffer_info.vertex_format.streams) {
        vertex_stride_sum += stream.stride;
    }
    std::size_t variant_count = 1;
    if (buffer_info.optimize_meshes && (buffer_info.optimized_vertex_format != nullptr)) {
        for (const erhe::dataformat::Vertex_stream& stream : buffer_info.optimized_vertex_format->streams) {
            vertex_stride_sum += stream.stride;
        }
        variant_count = 2;
    }
    const std::size_t index_size = erhe::dataformat::get_format_size_bytes(buffer_info.index_type);
    return (counts.vertex_count * vertex_stride_sum) + (variant_count * counts.index_count * index_size);
}

// The soup a job reads for a shape whose payload the parse deferred,
// estimated at the base vertex format's size; 0 when nothing is pending.
[[nodiscard]] auto get_build_payload_byte_count(
    const erhe::primitive::Primitive&  primitive,
    const erhe::primitive::Build_info& build_info
) -> std::size_t
{
    if (!primitive.render_shape->is_payload_pending()) {
        return 0;
    }
    const erhe::primitive::Triangle_soup_counts counts = primitive.render_shape->get_triangle_soup_counts();
    std::size_t soup_stride = 0;
    for (const erhe::dataformat::Vertex_stream& stream : build_info.buffer_info.vertex_format.streams) {
        soup_stride += stream.stride;
    }
    return (counts.vertex_count * soup_stride) + (counts.index_count * sizeof(uint32_t));
}

} // anonymous namespace

auto collect_imported_build_jobs(
    const erhe::gltf::Gltf_data&       gltf_data,
    const erhe::primitive::Build_info& build_info,
    const erhe::primitive::Build_info& skinned_build_info,
    const Base_variant_load            base_variant,
    const bool                         release_soups,
    std::size_t&                       out_primitive_count
) -> std::vector<Imported_build_job>
{
    ERHE_PROFILE_FUNCTION();

    std::size_t                                                        primitive_count = 0;
    std::vector<Imported_build_job>                                    jobs;
    std::unordered_set<const erhe::primitive::Primitive_render_shape*> seen_shapes;
    for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            continue;
        }
        // Same choice finalize_imported_meshes makes: a skinned mesh needs
        // joint_indices + joint_weights in the GPU vertex buffer, and getting
        // this wrong here would be invisible - the main-thread pass would
        // fast-path over the wrongly-built mesh and skinning would silently
        // not happen.
        const erhe::primitive::Build_info& mesh_build_info = mesh->skin ? skinned_build_info : build_info;
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
            ++primitive_count;
            erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
            if (!primitive.render_shape) {
                // make_renderable_mesh refuses a primitive without a render
                // shape; reported the way the serial build reported it.
                log_parsers->error(
                    "async glTF load: failed to build renderable mesh for '{}' (out of GPU mesh memory?)",
                    mesh->get_name()
                );
                continue;
            }
            if (!seen_shapes.insert(primitive.render_shape.get()).second) {
                continue;
            }
            jobs.push_back(
                Imported_build_job{
                    .primitive         = &primitive,
                    .build_info        = &mesh_build_info,
                    .mesh              = mesh.get(),
                    .base_mesh_build   = get_base_mesh_build(base_variant, release_soups, *mesh, mesh_build_info),
                    .upload_byte_count  = get_build_upload_byte_count(primitive, mesh_build_info),
                    .payload_byte_count = get_build_payload_byte_count(primitive, mesh_build_info)
                }
            );
        }
    }
    out_primitive_count = primitive_count;
    return jobs;
}

auto run_imported_build_job(
    const Imported_build_job&       job,
    erhe::graphics::Device&         graphics_device,
    const bool                      release_soups,
    const Stored_vertex_streams_use stored_streams
) -> Imported_build_result
{
    ERHE_PROFILE_SCOPE("build_imported_buffer_mesh");
    Imported_build_result result{};
    // GPU-ready vertex streams stored in the file: uploaded as they are, no
    // soup is read (doc/editor/async_asset_loading.md "Stored vertex
    // streams"). Kept soups (load.cpu_mesh_data keep) take the soup path,
    // which leaves the soup resident.
    if (stored_streams == Stored_vertex_streams_use::ignore) {
        result.portable_reason = "setting off";
    } else if (!release_soups) {
        result.portable_reason = "soups kept";
    } else {
        const erhe::graphics::Scoped_worker_context worker_context{graphics_device};
        const erhe::primitive::Primitive::Stored_build_result stored = job.primitive->make_stored_meshes(*job.build_info, job.base_mesh_build, result.portable_reason);
        if (stored == erhe::primitive::Primitive::Stored_build_result::failed) {
            log_parsers->error(
                "async glTF load: failed to build renderable mesh for '{}' (out of GPU mesh memory?)",
                job.mesh->get_name()
            );
            return result;
        }
        if (stored == erhe::primitive::Primitive::Stored_build_result::built) {
            result.stored   = true;
            result.prepared = true;
            result.portable_reason.clear();
            const bool optimize_meshes = job.build_info->buffer_info.optimize_meshes && (job.build_info->buffer_info.optimized_vertex_format != nullptr);
            result.released =
                job.primitive->has_real_raytrace() &&
                (!optimize_meshes || job.primitive->optimized_render_shape) &&
                job.primitive->release_triangle_soup();
            return result;
        }
    }
    // The payload first: a deferred parse left the soup in the file. A
    // primitive whose payload does not load builds nothing here; the
    // main-thread finalize pass reports it.
    if (!job.primitive->load_payload()) {
        log_parsers->error("async glTF load: reading the mesh data of '{}' failed", job.mesh->get_name());
        return result;
    }
    // On GL the GPU buffer allocations inside the build need a worker share
    // context; no-op on other backends.
    const erhe::graphics::Scoped_worker_context worker_context{graphics_device};
    // A primitive loaded with prepared mesh data reaches its final load
    // state here: base soup build, optimized variant packed from the core and
    // the raytrace from the stored BVH (doc/editor/async_asset_loading.md
    // "Prepared mesh data"). Nothing draws or traces these primitives yet -
    // the scene insert happens after the build phase - so the optimized
    // variant and the raytrace are installed directly.
    const bool built = job.primitive->is_prepared()
        ? job.primitive->make_prepared_meshes(*job.build_info, job.base_mesh_build)
        : job.primitive->make_renderable_mesh(*job.build_info, erhe::primitive::Normal_style::corner_normals);
    if (!built) {
        log_parsers->error(
            "async glTF load: failed to build renderable mesh for '{}' (out of GPU mesh memory?)",
            job.mesh->get_name()
        );
    }
    result.prepared = job.primitive->is_prepared();
    // The predicate finalize_imported_meshes releases with: the deferred
    // finalize task rebuilds nothing of such a primitive from its soup.
    const bool optimize_meshes = job.build_info->buffer_info.optimize_meshes && (job.build_info->buffer_info.optimized_vertex_format != nullptr);
    if (
        built &&
        release_soups &&
        result.prepared &&
        job.primitive->has_real_raytrace() &&
        (!optimize_meshes || job.primitive->optimized_render_shape) &&
        job.primitive->release_triangle_soup()
    ) {
        result.released = true;
    }
    return result;
}

// Attaches the optimized mesh variant to one imported primitive, per
// doc/erhe/meshoptimizer_integration.md, "The soup path (import time)". Off by
// default (Mesh_memory_config::optimize_meshes).
//
// MUST be called before the owning mesh is registered with the draw list -
// see the call site. Registration bakes the drawn variant's base_vertex and
// index ranges, so attaching afterwards desynchronises the draw from the
// per-primitive record.
//
// Dedup is implicit and idempotent: a Primitive already carrying an optimized
// shape is skipped, which covers both the parse sharing one Primitive across
// every instancing node and this being reached more than once for the same
// primitive. That is what keeps a city-sized import from optimizing a shared
// primitive once per instance.
//
// Attached only once the variant is COMPLETE (make_optimized_render_shape
// builds it before returning it), so a renderer never sees a shape without a
// mesh. The source mappings are deliberately not passed: at this point they
// are empty - geometry is parsed later, by the deferred finalize - and the
// builder-produced mappings that replace them index the built vertex buffer
// rather than the soup, so they must never be composed through a soup remap.
void attach_optimized_render_shape(
    App_context&                       context,
    const erhe::primitive::Build_info& build_info,
    erhe::primitive::Primitive&        primitive,
    const std::string_view             label
)
{
    if ((context.mesh_memory_config == nullptr) || !context.mesh_memory_config->optimize_meshes) {
        return;
    }
    if (!primitive.render_shape || primitive.optimized_render_shape) {
        return;
    }
    ERHE_PROFILE_FUNCTION();

    // The variant is a second build of the same data, so it takes the same
    // buffer_info - and therefore the same vertex format - as the source
    // build, or a skinned mesh would draw without its joints.
    std::shared_ptr<erhe::primitive::Primitive_render_shape> optimized =
        erhe::primitive::make_optimized_render_shape(
            *primitive.render_shape.get(),
            erhe::primitive::Element_mappings{},
            erhe::primitive::Mesh_optimize_options{},
            build_info.buffer_info,
            label,
            primitive.lod_settings.has_value() ? &primitive.lod_settings.value() : nullptr
        );
    if (!optimized) {
        return;
    }
    primitive.publish_optimized_render_shape(std::move(optimized));
}

void finalize_imported_meshes(
    App_context&                                   context,
    const erhe::primitive::Build_info&             build_info,
    std::span<const std::shared_ptr<erhe::scene::Node>> nodes,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items
)
{
    ERHE_PROFILE_FUNCTION();

    const std::chrono::steady_clock::time_point finalize_start_time = std::chrono::steady_clock::now();

    // Deferred load finalize options (doc/editor/async_asset_loading.md). When deferred,
    // the load path builds a fill-only buffer mesh straight from the
    // triangle soup plus an AABB proxy raytrace; the per-mesh tasks of the
    // Async_raytrace_kickoff_operation build the Geometry (edges, smooth
    // normals), the full buffer mesh and the real triangle raytrace after
    // the glTF has finished loading. Without editor settings (or with the
    // options disabled) everything is built here, synchronously.
    // Deferred edge lines put the GPU buffer-mesh build on a worker, which
    // on GL needs a worker share context; without one (headless / null
    // window) the edge lines are built eagerly here on the main thread.
    // Deferred raytrace is CPU-only on the worker and needs no gate.
    const bool worker_contexts  = (context.graphics_device != nullptr) && context.graphics_device->supports_worker_contexts();
    const bool defer_edge_lines = (context.editor_settings != nullptr) && context.editor_settings->load.deferred_edge_lines && worker_contexts;
    const bool defer_raytrace   = (context.editor_settings != nullptr) && context.editor_settings->load.deferred_raytrace;
    // load.cpu_mesh_data: a prepared primitive is final once its buffers and
    // its stored-BVH raytrace are built, and its soup is then only read on
    // demand (doc/editor/async_asset_loading.md "Releasing CPU mesh data").
    const bool release_soups    = (get_cpu_mesh_data_retention(context) == Cpu_mesh_data_retention::release);
    const bool optimize_meshes  = (context.mesh_memory_config != nullptr) && context.mesh_memory_config->optimize_meshes;
    const Base_variant_load base_variant = get_base_variant_load(context);
    std::unordered_set<const erhe::primitive::Primitive*> released_primitives;
    const erhe::primitive::Full_build_policy full_build_policy = get_import_full_build_policy(context, nodes);
    const bool full_build_on_demand = (full_build_policy == erhe::primitive::Full_build_policy::on_demand);

    // Build_info variant for skinned meshes -- same as the caller's
    // build_info but with vertex_format_skinned so the GPU vertex buffer
    // carries joint_indices + joint_weights. Without this, Shader_key::derive
    // won't set USE_SKINNING (it checks the vertex_format for joint
    // attributes), and the standard.vert skinning branch is dead code.
    const erhe::primitive::Build_info skinned_build_info{
        .primitive_types = build_info.primitive_types,
        .buffer_info     = context.mesh_memory->make_skinned_primitive_buffer_info(),
        .constant_color  = build_info.constant_color,
        .keep_geometry   = build_info.keep_geometry,
        .normal_style    = build_info.normal_style,
        .vertex_id_vec3  = build_info.vertex_id_vec3,
        .autocolor       = build_info.autocolor
    };

    std::size_t prepared_count = 0;
    for (const std::shared_ptr<erhe::scene::Node>& node : nodes) {
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            continue;
        }
        if (out_mesh_node_items != nullptr) {
            out_mesh_node_items->push_back(node);
        }

        // Skinned meshes need joint_indices + joint_weights in the GPU
        // vertex buffer so the standard.vert skinning branch can read
        // them via a_joint_indices_0 / a_joint_weights_0. Pick the
        // build_info accordingly; the rest of the build flow is
        // identical.
        const erhe::primitive::Build_info& mesh_build_info = mesh->skin ? skinned_build_info : build_info;
        const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
        std::size_t primitive_index = 0;
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh_primitives) {
            erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
            const std::size_t this_primitive_index = primitive_index++;
            // Prepared mesh data: the base soup build, the optimized variant
            // and the stored-BVH raytrace are the primitive's final load
            // state (build_imported_buffer_meshes builds them on the async
            // path; make_prepared_meshes is idempotent and builds them here
            // on the synchronous paths). No Geometry, no full build, no
            // soup optimizer; only a primitive whose stored BVH was not used
            // falls back to the proxy + deferred raytrace.
            if (primitive.is_prepared()) {
                ++prepared_count;
                if (!primitive.make_prepared_meshes(mesh_build_info, get_base_mesh_build(base_variant, release_soups, *mesh, mesh_build_info))) {
                    log_parsers->error(
                        "glTF import: failed to build renderable mesh for '{}' (out of GPU mesh memory?) - primitive skipped",
                        mesh->get_name()
                    );
                }
                if (!primitive.has_real_raytrace()) {
                    if (defer_raytrace) {
                        static_cast<void>(primitive.make_raytrace_proxy());
                    } else if (!primitive.make_raytrace()) {
                        log_parsers->warn("glTF import: failed to build raytrace for '{}'", mesh->get_name());
                    }
                }
                // A primitive the deferred finalize task still builds from its
                // soup keeps it: one without its real raytrace, or without its
                // optimized variant when meshes are optimized (the task's
                // predicate, is_load_complete() in
                // async_raytrace_kickoff_operation.cpp).
                if (
                    release_soups &&
                    primitive.has_real_raytrace() &&
                    (!optimize_meshes || primitive.optimized_render_shape) &&
                    primitive.release_triangle_soup()
                ) {
                    released_primitives.insert(&primitive);
                }
                continue;
            }
            // glTF arrives with facets + vertices but no edges. Build edges
            // (and the smooth vertex normals used for wireframe bias) so
            // the content wide-line renderer has something to draw.
            // Geometry restored from the ERHE_geometry extension already
            // carries edges (and every other attribute) byte-exact from the
            // dump - reprocessing would overwrite it and break the
            // bit-exact round-trip, so process only when edges are
            // genuinely missing.
            if (primitive.render_shape && full_build_on_demand) {
                primitive.render_shape->set_full_build_policy(full_build_policy);
            }
            if (primitive.render_shape) {
                // Deferred edge lines: leave the (expensive) triangle-soup ->
                // Geometry conversion to the per-mesh background task; only a
                // Geometry that already exists (ERHE_geometry restore) but
                // genuinely lacks edges is processed here. The eager path
                // uses get_geometry(), which lazily converts the soup.
                const std::shared_ptr<erhe::geometry::Geometry>& geometry = (defer_edge_lines || full_build_on_demand)
                    ? primitive.render_shape->get_geometry_const()
                    : primitive.render_shape->get_geometry();
                if (geometry && (geometry->get_mesh().edges.nb() == 0)) {
                    geometry->process({.flags =
                        erhe::geometry::Geometry::process_flag_connect                       |
                        erhe::geometry::Geometry::process_flag_build_edges                   |
                        erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals
                    });
                }
            }
            const bool renderable_ok = primitive.make_renderable_mesh(mesh_build_info, erhe::primitive::Normal_style::corner_normals);
            if (!renderable_ok) {
                log_parsers->error(
                    "glTF import: failed to build renderable mesh for '{}' (out of GPU mesh memory?) - primitive skipped",
                    mesh->get_name()
                );
            }
            // A primitive the deferred finalize task rebuilds in full gets no
            // soup-path variant: the task's prepare_geometry_buffer_mesh builds
            // the optimized variant from the Geometry, and its commit replaces
            // whatever variant is attached here, so a soup-path optimization
            // would be thrown away at the swap. The predicate is the task's
            // own needs_full_build (deferred_finalize_mesh_items in
            // async_raytrace_kickoff_operation.cpp). Without a variant the
            // registration below bakes the source build, and the commit
            // re-registers the mesh after attaching the geometry variant.
            // An on-demand shape gets no variant now either: it is memory the budget does not have.
            const bool deferred_full_build =
                (defer_edge_lines || full_build_on_demand) &&
                primitive.render_shape &&
                primitive.render_shape->has_buffer_mesh_triangles() &&
                !primitive.render_shape->has_edge_lines();
            // Otherwise attach the optimized variant here, after the source
            // build and before mesh->update_rt_primitives() registers the mesh
            // with the draw list (why: attach_optimized_render_shape's header).
            if (!deferred_full_build) {
                attach_optimized_render_shape(
                    context,
                    mesh_build_info,
                    primitive,
                    fmt::format("{}[{}]", mesh->get_name(), this_primitive_index)
                );
            }
            if (defer_raytrace) {
                // Proxy over the renderable-mesh bounds so picking works the
                // moment the scene appears; replaced by the real triangle
                // raytrace when the deferred task commits.
                static_cast<void>(primitive.make_raytrace_proxy());
            } else {
                if (!primitive.make_raytrace()) {
                    log_parsers->warn("glTF import: failed to build raytrace for '{}'", mesh->get_name());
                }
            }
        }

        mesh->update_rt_primitives();
    }

    const std::chrono::steady_clock::duration finalize_duration = std::chrono::steady_clock::now() - finalize_start_time;
    log_parsers->info(
        "finalize_imported_meshes: {} ms (deferred_edge_lines = {}, deferred_raytrace = {}, prepared primitives = {}, triangle soups released = {})",
        std::chrono::duration_cast<std::chrono::milliseconds>(finalize_duration).count(),
        defer_edge_lines,
        defer_raytrace,
        prepared_count,
        released_primitives.size()
    );
    // Session totals, not this import's: primitives are shared and deduped
    // across imports, and the geometry-path optimizations of THIS import have
    // not run yet - the deferred finalize tasks do them later, with no point at
    // which they are all in. Ask get_memory_usage for the figure after a load
    // has settled.
    erhe::primitive::log_mesh_optimize_totals();
}

void finalize_imported_meshes(
    App_context&                                   context,
    const erhe::primitive::Build_info&             build_info,
    const erhe::gltf::Gltf_data&                   gltf_data,
    std::vector<std::shared_ptr<erhe::Item_base>>* out_mesh_node_items
)
{
    finalize_imported_meshes(
        context,
        build_info,
        std::span<const std::shared_ptr<erhe::scene::Node>>{gltf_data.nodes},
        out_mesh_node_items
    );
}

// The asset's KHR_materials_variants list as the scene's own variant table
// (doc/erhe/usd_compatibility_design.md X4): one set named c_gltf_variant_set_name
// carried by `carrier` - the prim the file's content sits under - holding one
// binding per mapped primitive, named by its path below the carrier. glTF
// authors no default selection: a primitive's own `material` is what is bound
// until a variant is picked, so the set starts with none selected and nothing
// is assigned here.
void fill_gltf_variant_table(
    const erhe::gltf::Gltf_data&              gltf_data,
    const std::shared_ptr<erhe::scene::Node>& carrier,
    Variant_table&                            variant_table
)
{
    if (gltf_data.material_variants.empty() || !carrier) {
        return;
    }
    Variant_set set{};
    set.prim     = carrier;
    set.set_name = c_gltf_variant_set_name;
    for (const erhe::gltf::Gltf_material_variant& gltf_variant : gltf_data.material_variants) {
        Variant variant{};
        variant.name = gltf_variant.name;
        for (const erhe::gltf::Gltf_material_variant_binding& gltf_binding : gltf_variant.bindings) {
            if (!gltf_binding.mesh || !gltf_binding.material) {
                continue;
            }
            const std::string relative_path = make_variant_binding_path(
                *carrier.get(), *gltf_binding.mesh.get(), gltf_binding.primitive_index
            );
            if (relative_path.empty()) {
                log_parsers->warn(
                    "KHR_materials_variants: variant '{}' binds mesh '{}' primitive {}, which is not below '{}' - the binding is dropped",
                    gltf_variant.name, gltf_binding.mesh->get_name(), gltf_binding.primitive_index, carrier->get_name()
                );
                continue;
            }
            Variant_binding binding{};
            binding.relative_path = relative_path;
            binding.material      = gltf_binding.material;
            variant.bindings.push_back(std::move(binding));
        }
        set.variants.push_back(std::move(variant));
    }
    variant_table.add(std::move(set));
}

auto make_import_gltf_operation(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path,
    const bool                         materials_as_references,
    const bool                         fit_view_to_content,
    Prepared_gltf_parse* const         prepared_parse,
    Gltf_import_recipe* const          recipe
) -> std::shared_ptr<Operation>
{
    const erhe::property::Sealed_write_scope load_scope; // finishes the items that the file locks
    ERHE_VERIFY(scene_root);
    erhe::graphics::Device& graphics_device = *context.graphics_device;
    tf::Executor&           executor        = *context.foreground_executor;

    // R5.7 record adoption (plan resolution 3): when registering scene_root
    // adopted a loaded container record for this path (the scene-open flow:
    // Scene_open_operation registers before building this import), reuse the
    // record's parse instead of parsing the file again - one parse, one set
    // of asset objects, both directions.
    std::shared_ptr<erhe::scene::Node> root_node;
    erhe::gltf::Gltf_data              gltf_data;
    std::optional<Adopted_container_parse> adopted_parse;
    // An asynchronously prepared parse wins over everything: the caller
    // already checked adoptability before queueing the load, and re-checking
    // here would take a record whose parse we would then throw away.
    if ((prepared_parse == nullptr) && (context.asset_manager != nullptr)) {
        adopted_parse = context.asset_manager->take_adopted_parse(*scene_root, path);
    }
    if (prepared_parse != nullptr) {
        gltf_data = std::move(prepared_parse->gltf_data);
        root_node = prepared_parse->root_node;
        log_parsers->info(
            "import '{}': consuming asynchronously prepared parse",
            erhe::file::to_string(path.filename())
        );
    } else if (adopted_parse.has_value()) {
        gltf_data = std::move(adopted_parse->gltf_data);
        root_node = adopted_parse->root_node;
        // The container's free root node becomes the import_root wrapper:
        // implicit container, not file content; glTF export writes its
        // children in its place so open/save cycles do not nest wrappers.
        root_node->set_name(erhe::file::to_string(path.filename()));
        root_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | erhe::Item_flags::import_root);
        // Container parses use mesh layer 0 (their node trees are never
        // rendered); scene content draws the content layer. Walk the node
        // prims, not gltf_data.meshes: the parse clones the template
        // mesh per instantiating node, and the clones are what enter the
        // scene.
        const erhe::scene::Layer_id content_layer_id = scene_root->layers().content()->id;
        for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
            if (!node) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
            if (mesh) {
                mesh->layer_id = content_layer_id;
            }
        }
    } else {
        erhe::scene::Scene temp_scene{"temp scene", nullptr};
        const std::shared_ptr<erhe::scene::Node> temp_scene_root_node = temp_scene.get_root_node();
        root_node = std::make_shared<erhe::scene::Xform>(erhe::file::to_string(path.filename()));
        // import_root: implicit container, not file content; glTF export writes
        // its children in its place so open/save cycles do not nest wrappers.
        root_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | erhe::Item_flags::import_root);
        root_node->set_parent(temp_scene_root_node);

        erhe::gltf::Image_transfer image_transfer{graphics_device};
        erhe::gltf::Gltf_parse_arguments parse_arguments{
            .executor        = executor,
            .device_options  = make_gltf_device_options(context, graphics_device),
            .root_node       = root_node,
            .mesh_layer_id   = scene_root->layers().content()->id,
            .path            = find_asset_file(path),
            .parallel        = (context.editor_settings == nullptr) || context.editor_settings->load.parallel_gltf_parse,
            .fix_spot_lights = context.fix_gltf_spot_lights,
            .content_hashes         = erhe::gltf::Gltf_content_hash_load::compute,
            .triangle_soup_reload   = get_triangle_soup_reload(context)
        };
        const std::chrono::steady_clock::time_point parse_start_time = std::chrono::steady_clock::now();
        gltf_data = erhe::gltf::parse_gltf(parse_arguments);
        // parse_gltf creates no GPU objects (async-asset-loading plan step 3):
        // it leaves decoded pixels in Gltf_data::image_residency. Drain it in
        // full here, so this path behaves exactly as it did before the split.
        // Step 6 replaces this blocking drain with a budgeted one.
        gltf_data.image_residency.drain(gltf_data, graphics_device, image_transfer);
        const std::chrono::steady_clock::duration parse_duration = std::chrono::steady_clock::now() - parse_start_time;
        log_parsers->info(
            "parse_gltf '{}': {} ms",
            erhe::file::to_string(path.filename()),
            std::chrono::duration_cast<std::chrono::milliseconds>(parse_duration).count()
        );

        if (!gltf_data.errors.empty() && (context.asset_manager != nullptr)) {
            context.asset_manager->report_failed_load(path, gltf_data.errors.front());
        }

        // Detach root_node from temp_scene before it goes out of scope. The
        // Item_insert_remove_operation sub-op below will attach root_node to
        // scene_root_node on execute().
        root_node->set_parent({});
    }

    erhe::scene::Scene* const scene = scene_root->get_hosted_scene();
    std::unordered_set<std::string> node_uids;
    scene->for_each_node([&node_uids](const std::shared_ptr<erhe::scene::Node>& node) {
        node_uids.insert(node->get_gltf_uid());
        return true;
    });
    root_node->for_each_child_const<erhe::scene::Node>([&node_uids](const erhe::scene::Node& node) {
        node_uids.insert(node.get_gltf_uid());
        return true;
    });

    // A previous save can already carry a wrapper derived from this file name.
    const std::string uid_seed = erhe::file::to_string(path.filename());
    const auto derive_node_uid = [&node_uids, &uid_seed](const std::string_view kind) -> std::string {
        const std::string seed = fmt::format("{}|{}", uid_seed, kind);
        std::string uid = erhe::gltf::make_derived_gltf_uid(seed);
        for (std::size_t attempt = 1; !node_uids.insert(uid).second; ++attempt) {
            uid = erhe::gltf::make_derived_gltf_uid(fmt::format("{}#{}", seed, attempt));
        }
        return uid;
    };
    root_node->set_gltf_uid(derive_node_uid("import_root"));

    // ERHE_asset_reference proxies (R6): substitute manager-acquired
    // objects for reference stubs before anything consumes the materials;
    // the returned keys make the library attach below list them as
    // reference entries. Import-as-reference (R7) additionally routes the
    // remaining parsed materials through the manager.
    std::unordered_map<const erhe::primitive::Material*, Asset_key> material_reference_keys =
        resolve_material_asset_references(context, gltf_data);
    if (materials_as_references) {
        acquire_import_materials_as_references(context, gltf_data, path, material_reference_keys);
    }

    // Color-graph computation (currently unused but preserved as in the
    // previous implementation; the wireframe-color application is commented
    // out below).
    std::vector<glm::vec4> colors;
    colors.emplace_back(0.0f, 1.0f, 1.0f, 1.0f);
    colors.emplace_back(0.0f, 1.0f, 0.0f, 1.0f);
    colors.emplace_back(1.0f, 1.0f, 0.0f, 1.0f);
    colors.emplace_back(1.0f, 0.0f, 0.0f, 1.0f);
    colors.emplace_back(1.0f, 0.0f, 1.0f, 1.0f);
    std::unordered_set<int> available_colors;
    for (int i = 0; i < static_cast<int>(colors.size()); ++i) {
        available_colors.insert(i);
    }
    std::unordered_map<erhe::scene::Node*, int> node_colors;

    bool add_default_camera = true;
    bool add_default_light  = true;

    log_parsers->info("Processing {} nodes", gltf_data.nodes.size());

    size_t mesh_count = 0;
    size_t primitive_count = 0;
    for (const auto& node : gltf_data.nodes) {
        if (!node) {
            continue;
        }
        std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (mesh) {
            ++mesh_count;
            const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
            primitive_count += mesh_primitives.size();
        }
    }
    log_parsers->info("Processing {} nodes, {} meshes, {} primitives", gltf_data.nodes.size(), mesh_count, primitive_count);

    std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
    finalize_imported_meshes(context, build_info, gltf_data, &mesh_node_items);

    // The file's variant set joins the target scene's table, carried by the
    // import root: the prim an undo of this import removes, which is what
    // takes the set out of the table again.
    fill_gltf_variant_table(gltf_data, root_node, scene_root->get_variant_table());

    // glTF 2.1 external assets: instantiate each referenced asset under its
    // carrier node (recursively resolved and cached by Prefab_library). The
    // scene's content library receives the template resources as reference
    // entries, like the interactive instantiate_prefab.
    if (context.prefab_library != nullptr) {
        for (const std::filesystem::path& unresolved : resolve_external_assets(*context.prefab_library, gltf_data, scene_root->layers().content()->id, &mesh_node_items, scene_root->get_content_library().get())) {
            scene_root->add_unresolved_source(unresolved);
        }
    }

    // Content extent of the file, used below to size the view (camera depth
    // range and shadow range) to the scene instead of leaving the fixed
    // room-sized defaults. Computed after finalize_imported_meshes(), which
    // is what gives the primitives their bounding boxes.
    // Unlit (KHR_materials_unlit) primitives - sky domes, backdrops - still
    // set the far plane (they must stay visible) but are left out of the
    // framing so the camera frames the lit scene, not the horizon.
    const bool exclude_unlit = (context.editor_settings != nullptr) && context.editor_settings->exclude_unlit_primitives;
    const std::optional<Content_fit> content_fit = fit_view_to_content
        ? make_content_fit(
            compute_content_world_bounds(gltf_data, false),
            exclude_unlit ? compute_content_world_bounds(gltf_data, true) : erhe::math::Aabb{}
        )
        : std::optional<Content_fit>{};
    if (fit_view_to_content) {
        if (content_fit.has_value()) {
            log_parsers->info(
                "Scene content fit: center {} {} {} radius {:.3f} view_distance {:.1f} -> z_near {:.4f} z_far {:.1f} shadow_range {:.1f}",
                content_fit->center.x, content_fit->center.y, content_fit->center.z, content_fit->radius,
                content_fit->view_distance, content_fit->z_near, content_fit->z_far, content_fit->shadow_range
            );
        } else {
            log_parsers->info("Scene content fit: no valid content bounds - keeping default camera / shadow ranges");
        }
    }

    std::vector<std::shared_ptr<erhe::scene::Camera>> imported_cameras;
    for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
        if (!node) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Camera> camera = erhe::scene::get_camera(node.get());
        if (camera) {
            add_default_camera = false;
            imported_cameras.push_back(camera);
        }

        const std::shared_ptr<erhe::scene::Light> light = erhe::scene::get_light(node.get());
        if (light) {
            add_default_light = false;
        }

        if (node->get_parent_node() == root_node) {
            color_graph(node.get(), node_colors, available_colors);
        }
    }

    const std::shared_ptr<erhe::scene::Node> scene_root_node = scene->get_root_node();

    if (!scene->get_cameras().empty()) {
        add_default_camera = false;
    }
    for (const auto& layer : scene->get_light_layers()) {
        if (!layer->lights.empty()) {
            add_default_light = false;
            break;
        }
    }

    // A rebuild (redo of a dropped import) replays the decisions the first
    // build made, instead of re-deriving them from a scene that may have
    // gained a camera or a light meanwhile - otherwise the redo would produce
    // a different node set than the import it is redoing
    // (doc/editor/reloadable_asset_loads.md).
    if (recipe != nullptr) {
        if (recipe->decisions_recorded) {
            add_default_camera = recipe->add_default_camera;
            add_default_light  = recipe->add_default_light;
        } else {
            recipe->add_default_camera = add_default_camera;
            recipe->add_default_light  = add_default_light;
            recipe->decisions_recorded = true;
        }
    }

    // Build default camera and light nodes but do NOT parent them; the
    // Item_insert_remove_operation sub-ops below will parent them to
    // scene_root_node on execute() and detach on undo().
    std::shared_ptr<erhe::scene::Node> default_camera_node;
    std::shared_ptr<erhe::scene::Node> default_key_light_node;
    std::shared_ptr<erhe::scene::Node> default_fill_light_node;

    // The implicit defaults are editor conveniences, not authored content:
    // exclude_from_prefab keeps them out of prefab instances (the flag
    // persists in node extras and instantiation filters flagged items).
    if (add_default_camera) {
        // A Camera is a prim (doc/erhe/usd_compatibility_design.md C5): it carries
        // its own transform, so the camera IS the node inserted below.
        default_camera_node = make_default_camera(content_fit);
    }

    // Cameras the file itself carries: their fov / near plane are authored
    // content and stay as they are, but shadow range is not a glTF concept
    // (it defaults to a room-sized 22) and an authored far plane is often
    // too near to show the whole scene. Only ever widened, never narrowed,
    // so a deliberately larger authored value survives.
    if (content_fit.has_value()) {
        for (const std::shared_ptr<erhe::scene::Camera>& camera : imported_cameras) {
            // Widens a LOCAL value only: a camera that takes its far plane or
            // shadow range from its node or a style (which the editor-state
            // operations assign after this) keeps the author's setup.
            // The fit is a perspective depth: an orthographic camera's clip
            // range is a signed slab around the camera and is left alone.
            if (
                !camera->projection()->is_orthographic() &&
                camera->has_local_value(erhe::scene::Camera::perspective_z_far_property.get()) &&
                (content_fit->z_far > camera->projection()->perspective_z_far)
            ) {
                camera->set_perspective_z_far(content_fit->z_far);
            }
            if (camera->has_local_value(erhe::scene::Camera::shadow_range_property.get()) && (content_fit->shadow_range > camera->get_shadow_range())) {
                camera->set_shadow_range(content_fit->shadow_range);
            }
        }
    }

    if (add_default_light) {
        // A Light is a prim (C5): it carries its own transform.
        std::shared_ptr<erhe::scene::Light> key_light = std::make_shared<erhe::scene::Light>("Key Light");
        key_light->set_gltf_uid(derive_node_uid("default_key_light"));
        default_key_light_node = key_light;
        key_light->set_light_type(erhe::scene::Light::Type::directional);
        key_light->set_color(glm::vec3{1.0f, 1.0f, 1.0});
        key_light->set_intensity(1.0f);
        key_light->layer_id  = scene_root->layers().light()->id;
        key_light->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | erhe::Item_flags::exclude_from_prefab);
        const glm::quat key_quat{0.8535534f, -0.3535534f, -0.353553385f, -0.146446586f};
        default_key_light_node->set_parent_from_node(glm::mat4{key_quat});

        std::shared_ptr<erhe::scene::Light> fill_light = std::make_shared<erhe::scene::Light>("Fill Light");
        fill_light->set_gltf_uid(derive_node_uid("default_fill_light"));
        default_fill_light_node = fill_light;
        fill_light->set_light_type(erhe::scene::Light::Type::directional);
        fill_light->set_color(glm::vec3{1.0f, 1.0f, 1.0});
        fill_light->set_intensity(0.5f);
        fill_light->layer_id  = scene_root->layers().light()->id;
        fill_light->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | erhe::Item_flags::exclude_from_prefab);
        const glm::quat fill_quat{-0.353553444f, -0.8535534f, 0.146446645f, -0.353553325f};
        default_fill_light_node->set_parent_from_node(glm::mat4{fill_quat});
    }

    std::vector<std::shared_ptr<Operation>> operations;
    append_content_library_attach_operations(context, scene_root->get_content_library(), gltf_data, path.generic_string(), material_reference_keys, operations);

    // KHR_physics_rigid_bodies / KHR_implicit_shapes: shared physics items go
    // through content-library attach operations; Node_physics values and Joint
    // prims go straight onto the imported nodes (like meshes) and enter the
    // scene with the insert operation below. Must run after
    // mesh finalization above (mesh-sourced collision shapes need Geometry).
    import_gltf_physics(context, gltf_data, scene_root, path, operations);

    // Editor-domain ERHE_* extensions (doc/editor/gltf_scene_roundtrip.md
    // phase 3): ERHE_collections onto the imported nodes,
    // ERHE_brushes / ERHE_node_graphs into the content library. ERHE_scene
    // is deliberately NOT applied here - importing an asset must not
    // clobber the target scene's settings (the phase-4 Open-Scene path
    // consumes it).
    import_gltf_editor_state(context, gltf_data, scene_root, path, operations);

    operations.push_back(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = context,
                .item    = root_node,
                .parent  = scene_root_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );

    if (default_camera_node) {
        operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = context,
                    .item    = default_camera_node,
                    .parent  = scene_root_node,
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
    }

    if (default_key_light_node) {
        operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = context,
                    .item    = default_key_light_node,
                    .parent  = scene_root_node,
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
    }

    if (default_fill_light_node) {
        operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = context,
                    .item    = default_fill_light_node,
                    .parent  = scene_root_node,
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
    }

    // After the node inserts: a saved library_folders path may name any prim
    // of the scene tree (C5), which only exists from here on. An object
    // reference written as a path names an item of the scene by the same
    // rule.
    append_unresolved_object_property_operations(gltf_data, scene_root, operations);
    append_unresolved_animation_channel_operation(gltf_data, scene_root, operations);
    append_sequence_operations(context, gltf_data, scene_root, path, operations);
    append_library_folders_operation(gltf_data, scene_root, root_node, Library_folder_scene::target, operations);

    operations.push_back(
        std::make_shared<Async_raytrace_kickoff_operation>(
            scene_root,
            std::move(mesh_node_items)
        )
    );

    std::shared_ptr<Compound_operation> compound = std::make_shared<Compound_operation>(
        Compound_operation::Parameters{.operations = std::move(operations)}
    );
    compound->set_description(
        fmt::format("[{}] Import glTF {}", compound->get_serial(), erhe::file::to_string(path.filename()))
    );
    return compound;
}

void import_gltf(
    App_context&                       context,
    erhe::primitive::Build_info        build_info,
    const std::shared_ptr<Scene_root>& scene_root,
    const std::filesystem::path&       path,
    const bool                         materials_as_references
)
{
    if (context.operation_stack->refuse_during_play("Import glTF")) {
        return;
    }
    // Asynchronous path (doc/editor/async_asset_loading_design.md step 7): the parse,
    // the Buffer_mesh build and texture residency happen off the tick; the
    // undoable operation is then built from the finished parse and stays the
    // cheap synchronous thing plan 2.8 wants it to be.
    if (context.asset_manager != nullptr) {
        Asset_load_request request{
            .path                    = path,
            .import_target           = scene_root,
            .materials_as_references = materials_as_references
        };
        const std::weak_ptr<Scene_root> weak_scene_root = scene_root;
        std::shared_ptr<Asset_load_handle> handle = context.asset_manager->queue_load(
            std::move(request),
            [&context, weak_scene_root, path, materials_as_references](const Asset_load_result& result) {
                const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
                if (!target) {
                    return; // scene closed while loading; the task cancelled itself
                }
                // A cancelled or failed load has no parse: queueing the
                // operation would re-read the file inline on the main
                // thread. A done load with no parse (record adoption) still
                // queues - the operation takes the record's parse.
                if (result.state != Asset_load_state::done) {
                    log_parsers->info(
                        "Import glTF: '{}' {} - nothing imported",
                        erhe::file::to_string(path),
                        (result.state == Asset_load_state::cancelled) ? "cancelled" : "failed"
                    );
                    return;
                }
                // Wrapped in the reloadable operation so an undo can give the
                // memory back and a redo re-reads the file
                // (doc/editor/reloadable_asset_loads.md). The asynchronously prepared
                // parse is handed over for the first execute; later rebuilds
                // parse inline.
                Gltf_import_recipe recipe{
                    .path                    = path,
                    .scene_root              = target,
                    .materials_as_references = materials_as_references,
                    .fit_view_to_content     = false
                };
                context.operation_stack->queue(
                    std::make_shared<Import_gltf_operation>(std::move(recipe), result.prepared_parse)
                );
            }
        );
        if (handle) {
            return;
        }
    }
    static_cast<void>(build_info); // the reloadable operation makes its own, per build
    Gltf_import_recipe recipe{
        .path                    = path,
        .scene_root              = scene_root,
        .materials_as_references = materials_as_references,
        .fit_view_to_content     = false
    };
    context.operation_stack->queue(std::make_shared<Import_gltf_operation>(std::move(recipe)));
}

auto scan_gltf(const std::filesystem::path& path) -> Gltf_scan_summary
{
    Gltf_scan_summary summary;
    std::vector<std::string>& out = summary.contents;
    erhe::gltf::Gltf_scan scan = erhe::gltf::scan_gltf(find_asset_file(path));
    summary.bounding_box = scan.bounding_box;
    summary.errors       = scan.errors;

    if (!scan.errors.empty()) {
        out.push_back("Errors:");
        for (const std::string& error : scan.errors) {
            out.push_back(" - " + error);
        }
    }

    if (!scan.scenes            .empty()) out.push_back(fmt::format("{} scenes",             scan.scenes            .size()));
    if (!scan.meshes            .empty()) out.push_back(fmt::format("{} meshes",             scan.meshes            .size()));
    if (!scan.animations        .empty()) out.push_back(fmt::format("{} animations",         scan.animations        .size()));
    if (!scan.skins             .empty()) out.push_back(fmt::format("{} skins",              scan.skins             .size()));
    if (!scan.materials         .empty()) out.push_back(fmt::format("{} materials",          scan.materials         .size()));
    if (!scan.nodes             .empty()) out.push_back(fmt::format("{} nodes",              scan.nodes             .size()));
    if (!scan.cameras           .empty()) out.push_back(fmt::format("{} cameras",            scan.cameras           .size()));
    if (!scan.directional_lights.empty()) out.push_back(fmt::format("{} directional lights", scan.directional_lights.size()));
    if (!scan.point_lights      .empty()) out.push_back(fmt::format("{} point lights",       scan.point_lights      .size()));
    if (!scan.spot_lights       .empty()) out.push_back(fmt::format("{} spot lights",        scan.spot_lights       .size()));
    if (!scan.images            .empty()) out.push_back(fmt::format("{} images",             scan.images            .size()));
    if (!scan.samplers          .empty()) out.push_back(fmt::format("{} samplers",           scan.samplers          .size()));
    if (!scan.files             .empty()) out.push_back(fmt::format("{} files",              scan.files             .size()));
    if (!scan.external_assets.empty()) {
        out.push_back(fmt::format("{} external assets:", scan.external_assets.size()));
        for (const std::string& external_asset : scan.external_assets) {
            out.push_back(" - " + external_asset);
        }
    }
    if (!scan.extensions_used.empty()) {
        out.push_back("Extensions used:");
        for (const std::string& extension : scan.extensions_used) {
            out.push_back(" - " + extension);
        }
    }
    if (!scan.extensions_required.empty()) {
        out.push_back("Extensions required:");
        for (const std::string& extension : scan.extensions_required) {
            out.push_back(" - " + extension);
        }
    }
    if (scan.bounding_box.has_value() && scan.bounding_box->is_valid_3d()) {
        const glm::vec3 size = scan.bounding_box->diagonal();
        out.push_back(fmt::format("size: {:.2f} x {:.2f} x {:.2f}", size.x, size.y, size.z));
    }
    summary.extensions_used = std::move(scan.extensions_used);
    summary.material_names  = std::move(scan.materials);
    summary.material_uids   = std::move(scan.material_uids);
    return summary;
}

auto is_erhe_scene(const std::vector<std::string>& extensions_used) -> bool
{
    return std::find(extensions_used.begin(), extensions_used.end(), "ERHE_scene") != extensions_used.end();
}

namespace {

// The whole of an image file, read when the stream is; null when the file cannot be read.
[[nodiscard]] auto make_file_image_source(const std::filesystem::path& path) -> std::shared_ptr<const erhe::gltf::Gltf_image_source>
{
    std::error_code size_error;
    std::error_code time_error;
    const std::uintmax_t                  file_size  = std::filesystem::file_size(path, size_error);
    const std::filesystem::file_time_type write_time = std::filesystem::last_write_time(path, time_error);
    if (size_error || time_error || (file_size == 0)) {
        log_parsers->warn("image source '{}': the file cannot be read", erhe::file::to_string(path));
        return {};
    }
    const std::shared_ptr<erhe::gltf::Gltf_image_source> image_source = std::make_shared<erhe::gltf::Gltf_image_source>();
    image_source->file_path       = path;
    image_source->byte_length     = static_cast<std::size_t>(file_size);
    image_source->file_size       = file_size;
    image_source->file_write_time = write_time;
    constexpr std::size_t  c_magic_byte_count = 16;
    std::vector<std::byte> magic;
    if (!image_source->read_prefix(c_magic_byte_count, magic)) {
        return {};
    }
    image_source->mime_type = erhe::gltf::sniff_image_mime_type(magic);
    return image_source;
}

} // anonymous namespace

auto make_gltf_image_source_provider(const std::shared_ptr<Content_library>& content_library)
    -> std::function<std::shared_ptr<const erhe::gltf::Gltf_image_source>(const erhe::graphics::Texture*)>
{
    // Snapshot the retained sources under the library mutex; the returned
    // provider then runs lock-free inside export_gltf().
    using Source_map = std::unordered_map<const erhe::graphics::Texture*, std::shared_ptr<const erhe::gltf::Gltf_image_source>>;
    std::shared_ptr<Source_map> sources = std::make_shared<Source_map>();
    if (content_library) {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : content_library->get_all<erhe::graphics::Texture>()) {
            const Resource_metadata* const metadata = content_library->find_metadata(*texture);
            if ((metadata != nullptr) && metadata->image_source) {
                (*sources)[texture.get()] = metadata->image_source;
            }
        }
    }
    return [sources](const erhe::graphics::Texture* texture) -> std::shared_ptr<const erhe::gltf::Gltf_image_source> {
        if (texture == nullptr) {
            return {};
        }
        const auto it = sources->find(texture);
        if (it != sources->end()) {
            return it->second;
        }
        // Fallback for textures imported before retention landed: re-read a
        // standalone source image file. Images embedded in a .glb/.gltf
        // cannot be re-extracted here; the exporter warns and skips the slot.
        const std::filesystem::path* source_path = texture->get_source_path();
        if ((source_path != nullptr) && !source_path->empty()) {
            const std::string extension = source_path->extension().generic_string();
            if ((extension != ".glb") && (extension != ".gltf")) {
                const std::shared_ptr<const erhe::gltf::Gltf_image_source> image_source = make_file_image_source(find_asset_file(*source_path));
                if (image_source) {
                    (*sources)[texture] = image_source;
                    return image_source;
                }
            }
        }
        return {};
    };
}

auto collect_gltf_export_animations(const std::shared_ptr<Content_library>& content_library)
    -> std::vector<std::shared_ptr<erhe::scene::Animation>>
{
    if (!content_library) {
        return {};
    }
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
    return content_library->get_all<erhe::scene::Animation>();
}

namespace {

// What a save onto the file the scene's sources read from has to handle
// (doc/editor/scene_serialization.md "Saving onto the source file").
class Overwritten_sources
{
public:
    std::vector<std::shared_ptr<erhe::primitive::Primitive>> primitives; // soup source reads the target file
    std::vector<std::shared_ptr<erhe::graphics::Texture>>    textures;   // image source reads the target file

    [[nodiscard]] auto empty() const -> bool { return primitives.empty() && textures.empty(); }
};

[[nodiscard]] auto find_overwritten_sources(Scene_root& scene_root, const std::filesystem::path& path) -> Overwritten_sources
{
    Overwritten_sources result;
    // A text .gltf save replaces its buffer file too.
    std::vector<std::filesystem::path> written_paths;
    for (const std::filesystem::path& written_path : {path, erhe::gltf::get_gltf_buffer_file_path(path)}) {
        std::error_code error;
        if (!written_path.empty() && std::filesystem::exists(written_path, error)) {
            written_paths.push_back(written_path);
        }
    }
    if (written_paths.empty()) {
        return result;
    }
    const auto references_written_file = [&written_paths](const erhe::primitive::Triangle_soup_source& source) -> bool {
        for (const std::filesystem::path& written_path : written_paths) {
            if (source.references_file(written_path)) {
                return true;
            }
        }
        return false;
    };
    const auto is_written_file = [&written_paths](const std::filesystem::path& file_path) -> bool {
        for (const std::filesystem::path& written_path : written_paths) {
            if (erhe::gltf::is_same_file(file_path, written_path)) {
                return true;
            }
        }
        return false;
    };
    {
        std::unordered_set<const erhe::primitive::Primitive*> seen;
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root.item_host_mutex};
        for (const std::shared_ptr<erhe::scene::Mesh_layer>& mesh_layer : scene_root.get_scene().get_mesh_layers()) {
            for (const std::shared_ptr<erhe::scene::Mesh>& mesh : mesh_layer->meshes) {
                if (!mesh) {
                    continue;
                }
                for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                    const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh_primitive.primitive;
                    if (!primitive || !primitive->render_shape || !seen.insert(primitive.get()).second) {
                        continue;
                    }
                    const std::shared_ptr<const erhe::primitive::Triangle_soup_source> source = primitive->render_shape->get_triangle_soup_source();
                    const std::shared_ptr<const erhe::primitive::Triangle_soup_source> authoring = primitive->render_shape->get_authoring_soup_source();
                    if ((source && references_written_file(*source)) || (authoring && references_written_file(*authoring))) {
                        result.primitives.push_back(primitive);
                    }
                }
            }
        }
    }
    const std::shared_ptr<Content_library>& content_library = scene_root.get_content_library();
    if (content_library) {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : content_library->get_all<erhe::graphics::Texture>()) {
            const Resource_metadata* const metadata = content_library->find_metadata(*texture);
            if ((metadata != nullptr) && metadata->image_source && metadata->image_source->is_file_backed() && is_written_file(metadata->image_source->file_path)) {
                result.textures.push_back(texture);
            }
        }
    }
    return result;
}

} // anonymous namespace

class Gltf_scene_save::Impl
{
public:
    explicit Impl(Scene_root& scene_root_in, const std::shared_ptr<erhe::scene::Node>& root_node_in)
        : scene_root{scene_root_in}
        , root_node {root_node_in}
    {
    }

    class Mesh_bake_save
    {
    public:
        erhe::asset_store::Key       published_key;
        Graph_mesh_bake_inputs      inputs;
        Graph_mesh_bake_geometry    geometry;
    };

    Scene_root&                                         scene_root;
    std::shared_ptr<erhe::scene::Node>                  root_node;
    std::filesystem::path                               path;
    Gltf_scene_save_kind                                kind{Gltf_scene_save_kind::scene};
    erhe::gltf::Gltf_texture_export                     texture_export{erhe::gltf::Gltf_texture_export::source};
    std::optional<erhe::gltf::Gltf_gpu_vertex_formats>  gpu_vertex_formats;
    // export_arguments points into these: Impl is never moved.
    Physics_description_items                           physics_items;
    erhe::scene::Physics_description                    physics_data;
    erhe::gltf::Gltf_export_prepared_statistics         prepared_statistics;
    erhe::gltf::Gltf_export_texture_statistics          texture_statistics;
    erhe::gltf::Gltf_export_written_layout              written_layout;
    erhe::gltf::Gltf_export_progress                    progress;
    World_space_bake_plan                               world_space_bake;
    std::optional<erhe::gltf::Gltf_export_arguments>    export_arguments;
    std::unique_ptr<erhe::gltf::Gltf_export>            gltf_export; // the captured scene
    std::string                                         error;
    std::vector<std::string>                            lost_content;
    double                                              capture_ms{0.0}; // on the main thread
    Overwritten_sources                                 overwritten;
    std::string                                         editor_asset_record; // R2.2, relative to the written file
    std::shared_ptr<Editor_asset>                       mesh_bake_asset;
    std::vector<Mesh_bake_save>                         mesh_bakes;
    std::size_t                                         detached_primitive_count{0};
    std::unique_ptr<Terrain_store_snapshot>             terrain_store; // a scene file's terrains (doc/editor/terrain.md "Storage")
    Terrain_store_result                                terrain_store_result;
    double                                              export_ms {0.0};
    std::size_t                                         file_bytes{0};
};

Gltf_scene_save::Gltf_scene_save() = default;
Gltf_scene_save::~Gltf_scene_save() noexcept = default;

auto begin_scene_save_gltf(
    App_context&                                        context,
    Scene_root&                                         scene_root,
    const std::filesystem::path&                        path,
    const Gltf_scene_save_kind                          kind,
    const erhe::gltf::Gltf_texture_export               texture_export,
    const Scene_export_settings*                        export_settings
) -> std::unique_ptr<Gltf_scene_save>
{
    // A scene file writes its source images; a Scene item the target's.
    ERHE_VERIFY((kind == Gltf_scene_save_kind::scene_item) || !erhe::gltf::is_raw_block_texture_export(texture_export));
    const bool gpu_streams = (kind == Gltf_scene_save_kind::scene_item);
    const std::string refusal = get_prepared_run_refusal(scene_root, (kind == Gltf_scene_save_kind::scene) ? "Save" : "Export");
    if (!refusal.empty()) {
        log_parsers->warn("{}", refusal);
        return {};
    }
    const erhe::scene::Scene& scene = scene_root.get_scene();
    const std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    if (!root_node) {
        log_parsers->error("save_scene_gltf: scene '{}' has no root node", scene_root.get_name());
        return {};
    }
    std::unique_ptr<Gltf_scene_save> save = std::make_unique<Gltf_scene_save>();
    save->impl = std::make_unique<Gltf_scene_save::Impl>(scene_root, root_node);
    Gltf_scene_save::Impl& impl = *save->impl;
    impl.path           = path;
    impl.kind           = kind;
    impl.texture_export = texture_export;
    // A Scene item carries GPU-ready vertex streams in the running
    // device's vertex layouts (ERHE_gpu_vertex_streams).
    if (gpu_streams && (context.mesh_memory != nullptr)) {
        impl.gpu_vertex_formats = make_gltf_gpu_vertex_formats(*context.mesh_memory);
    }

    // The terrain container and a lightmap tile set baked later carry the id of the scene file.
    if (kind == Gltf_scene_save_kind::scene) {
        static_cast<void>(scene_root.get_scene_id());
    }
    impl.physics_data = build_physics_description(scene, scene_root.get_content_library().get(), &impl.physics_items);
    impl.export_arguments.emplace(erhe::gltf::Gltf_export_arguments{
        .root_node             = *root_node,
        .binary                = path.extension() != std::filesystem::path{".gltf"},
        .physics_data          = &impl.physics_data,
        // A Scene item carries the prefab instances' content as the open scene holds it (R10.3, R10.9).
        .external_assets       = (kind == Gltf_scene_save_kind::scene_item)
            ? std::map<const erhe::scene::Node*, erhe::gltf::Gltf_export_external_asset>{}
            : collect_prefab_external_assets(*root_node, path.parent_path()),
        .folders               = collect_scene_folders(scene_root),
        .image_source_provider = make_gltf_image_source_provider(scene_root.get_content_library()),
        .animations            = collect_gltf_export_animations(scene_root.get_content_library()),
        .sequences             = get_sequences(scene_root),
        .excluded_item_flag_bits = Editor_item_flags::rendertarget,
        .excluded_item_type_bits = Editor_item_types::joint
    });
    erhe::gltf::Gltf_export_arguments& export_arguments = impl.export_arguments.value();
    // R1.1, R8.4: a scene file holds authoring data alone - raw soups (a core
    // loaded from an item writes its authoring soup) and LOD requests; the
    // derived data is in the editor asset. A Scene item holds prepared mesh data.
    export_arguments.prepared_mesh_data = (kind == Gltf_scene_save_kind::scene_item)
        ? erhe::gltf::Prepared_mesh_data::write
        : erhe::gltf::Prepared_mesh_data::none;
    export_arguments.executor            = context.foreground_executor;
    export_arguments.prepared_statistics = &impl.prepared_statistics;
    export_arguments.texture_export      = texture_export;
    export_arguments.texture_statistics  = &impl.texture_statistics;
    export_arguments.gpu_vertex_formats  = impl.gpu_vertex_formats.has_value() ? &impl.gpu_vertex_formats.value() : nullptr;
    export_arguments.progress            = &impl.progress;
    if (export_settings != nullptr) {
        export_arguments.default_lod_settings = get_export_lod_settings(*export_settings);
        if (export_settings->bake_static_to_world_space) {
            std::unordered_set<const erhe::scene::Node*> external_asset_nodes;
            for (const auto& [node, external_asset] : export_arguments.external_assets) {
                static_cast<void>(external_asset);
                external_asset_nodes.insert(node);
            }
            // A Scene item's baked meshes are World-space mesh items, made from geometry-normative primitives too (R4.6).
            impl.world_space_bake = plan_world_space_bake(scene_root, *export_settings, external_asset_nodes);
            export_arguments.world_bake = &impl.world_space_bake.bake;
            log_parsers->info(
                "save_scene_gltf: world-space bake planned: {} meshes ({} static mesh candidates, {} skipped as shared, ~{} KiB duplicated)",
                impl.world_space_bake.bake.baked_meshes.size(),
                impl.world_space_bake.candidate_mesh_count, impl.world_space_bake.shared_skip_count,
                impl.world_space_bake.duplicated_bytes / 1024
            );
            for (const auto& [reason, count] : impl.world_space_bake.kept_reasons) {
                log_parsers->info("save_scene_gltf: world-space bake keeps {} node(s): {}", count, reason);
            }
        }
    }
    // R1.1: a scene file carries no PVS; a bake stores it as the editor asset's PVS item (doc/editor/pvs.md D1).
    const std::shared_ptr<erhe::scene::Pvs_database> pvs_database = scene_root.get_pvs_database();
    if ((kind == Gltf_scene_save_kind::scene) && pvs_database) {
        log_parsers->info("save_scene_gltf: the PVS of '{}' is in the editor asset, not the scene file", scene_root.get_name());
    }
    // R2.2: a scene file records its editor asset; a Scene item does not.
    if (kind == Gltf_scene_save_kind::scene) {
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (library && (context.editor_asset_registry != nullptr)) {
            for (const std::shared_ptr<Graph_mesh>& graph_mesh : library->get_all<Graph_mesh>()) {
                const std::optional<erhe::asset_store::Key> published_key = graph_mesh->get_baked_input_key();
                if (!published_key.has_value()) {
                    continue;
                }
                for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh->nodes()) {
                    node->prepare_for_evaluation();
                }
                std::optional<Graph_mesh_bake_inputs> inputs = capture_graph_mesh_bake_inputs(*graph_mesh);
                if (inputs.has_value()) {
                    const Graph_mesh_baked_products& products = graph_mesh->get_baked_products();
                    impl.mesh_bakes.push_back(Gltf_scene_save::Impl::Mesh_bake_save{
                        .published_key = *published_key,
                        .inputs        = std::move(*inputs),
                        .geometry      = make_graph_mesh_bake_geometry(products)
                    });
                }
            }
            if (!impl.mesh_bakes.empty()) {
                const std::filesystem::path destination = make_asset_path_key(path);
                const std::filesystem::path record = (destination == make_asset_path_key(scene_root.get_source_path()))
                    ? scene_root.get_editor_asset_record()
                    : std::filesystem::path{};
                impl.mesh_bake_asset = context.editor_asset_registry->get(destination, record, Editor_asset_access::store);
            }
        }
        impl.editor_asset_record = make_editor_asset_record(
            context.editor_asset_registry, path, scene_root.get_source_path(), scene_root.get_editor_asset_record()
        );
    }
    // Editor-domain ERHE_* extensions + baked graph-mesh exclusion: this is
    // what makes the file a full scene save instead of an interchange export
    // (ERHE_scene in extensionsUsed is the erhe-authored marker).
    // The Export writes each bound bake of the other graphs as a Texture item (doc/editor/prepared_assets.md "Export").
    const bool select_graphs = (kind == Gltf_scene_save_kind::scene_item) && (export_settings != nullptr) && scene_root.get_content_library();
    const std::unordered_set<const Graph_texture*> exported_graphs =
        select_graphs ? get_exported_graphs(*scene_root.get_content_library(), export_settings->graph_textures) : std::unordered_set<const Graph_texture*>{};
    std::unordered_set<const Graph_mesh*> exported_mesh_graphs;
    if (
        (kind == Gltf_scene_save_kind::scene_item) && (export_settings != nullptr) &&
        !export_settings->bake_static_to_world_space && (export_settings->pvs_mode == Pvs_mode::off) &&
        scene_root.get_variant_table().get_sets().empty()
    ) {
        scene.for_each_node([&exported_mesh_graphs](const std::shared_ptr<erhe::scene::Node>& node) {
            const std::optional<Geometry_graph_mesh_data> binding = read_geometry_graph_mesh(*node);
            const Graph_mesh* graph = binding.has_value() ? binding->graph_mesh.get() : nullptr;
            if ((graph != nullptr) && graph->get_baked_input_key().has_value()) {
                const bool portable = std::all_of(
                    graph->nodes().begin(), graph->nodes().end(),
                    [](const std::shared_ptr<Geometry_graph_node>& graph_node) {
                        return is_self_contained_graph_mesh_node(*graph_node) &&
                               !std::string_view{graph_node->get_factory_type_name()}.starts_with("sdf");
                    }
                );
                if (portable) {
                    exported_mesh_graphs.insert(graph);
                }
            }
            return true;
        });
    }
    add_gltf_editor_state(
        export_arguments, scene_root, path, impl.physics_items,
        (kind == Gltf_scene_save_kind::scene_item) ? Gltf_editor_state_scope::scene_item : Gltf_editor_state_scope::scene_file,
        select_graphs ? &exported_graphs : nullptr,
        impl.editor_asset_record,
        exported_mesh_graphs
    );

    // Saving onto the file the scene's soups and images read from: the save
    // replaces it, so every source over it must point at the written file
    // afterwards or its data must be in memory.
    impl.overwritten = find_overwritten_sources(scene_root, path);
    if (!impl.overwritten.empty()) {
        // A scene file writes every soup as it is (its authoring soup when it
        // has one), so the rebind after the write finds each one in the new
        // file. A Scene item does not reproduce a soup whose prepared data no
        // longer describes it: that soup becomes resident and drops the source.
        for (const std::shared_ptr<erhe::primitive::Primitive>& primitive : impl.overwritten.primitives) {
            if ((kind == Gltf_scene_save_kind::scene) || primitive->render_shape->is_prepared_data_current()) {
                continue;
            }
            if (!primitive->detach_triangle_soup_source()) {
                log_parsers->error("save_scene_gltf: a soup of the scene cannot be read from '{}' - nothing written", erhe::file::to_string(path));
                return {};
            }
            ++impl.detached_primitive_count;
        }
        // The images get resident streams for the export; those the export
        // writes unchanged read from the written file again afterwards.
        const std::shared_ptr<Content_library>& content_library = scene_root.get_content_library();
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : impl.overwritten.textures) {
            std::shared_ptr<erhe::gltf::Gltf_image_source> file_source;
            {
                std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
                const Resource_metadata* const metadata = content_library->find_metadata(*texture);
                file_source = (metadata != nullptr) ? metadata->image_source : std::shared_ptr<erhe::gltf::Gltf_image_source>{};
            }
            if (!file_source) {
                continue;
            }
            std::shared_ptr<erhe::gltf::Gltf_image_source> resident = std::make_shared<erhe::gltf::Gltf_image_source>();
            if (!file_source->read(resident->encoded_bytes)) {
                log_parsers->error("save_scene_gltf: texture '{}' cannot be read from '{}' - nothing written", texture->get_name(), erhe::file::to_string(path));
                return {};
            }
            resident->mime_type = file_source->mime_type;
            std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
            content_library->set_image_source(texture, resident);
        }
        export_arguments.image_source_provider = make_gltf_image_source_provider(content_library);
        export_arguments.written_layout        = &impl.written_layout;
    }
    // The terrains are copied here, on the main thread, and written after the scene file by the write phase.
    if (kind == Gltf_scene_save_kind::scene) {
        impl.terrain_store = begin_terrain_store(scene_root, path, impl.terrain_store_result);
        capture_scene_save_gltf(*save);
    }
    return save;
}

auto get_scene_save_export_arguments(Gltf_scene_save& save) -> erhe::gltf::Gltf_export_arguments&
{
    return save.impl->export_arguments.value();
}

void capture_scene_save_gltf(Gltf_scene_save& save)
{
    ERHE_PROFILE_FUNCTION();
    Gltf_scene_save::Impl& impl = *save.impl;
    const std::chrono::steady_clock::time_point capture_start = std::chrono::steady_clock::now();
    impl.gltf_export = std::make_unique<erhe::gltf::Gltf_export>(impl.export_arguments.value(), impl.path);
    impl.capture_ms  = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - capture_start).count();
}

auto get_scene_save_error(const Gltf_scene_save& save) -> const std::string&
{
    return save.impl->error;
}

auto get_scene_save_lost_content(const Gltf_scene_save& save) -> const std::vector<std::string>&
{
    return save.impl->lost_content;
}

auto export_scene_save_gltf(Gltf_scene_save& save) -> std::string
{
    ERHE_PROFILE_FUNCTION();
    Gltf_scene_save::Impl& impl = *save.impl;
    ERHE_VERIFY(impl.gltf_export);
    const std::chrono::steady_clock::time_point export_start = std::chrono::steady_clock::now();
    erhe::gltf::Gltf_export_document document = impl.gltf_export->write_document();
    ERHE_VERIFY(document.external_files.empty()); // a Scene item is binary
    impl.export_ms  = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - export_start).count();
    impl.file_bytes = document.bytes.size();
    impl.error      = std::move(document.error);
    return std::move(document.bytes);
}

auto write_scene_save_gltf(Gltf_scene_save& save) -> bool
{
    ERHE_PROFILE_FUNCTION();
    Gltf_scene_save::Impl& impl = *save.impl;
    ERHE_VERIFY(impl.gltf_export);
    const std::chrono::steady_clock::time_point export_start = std::chrono::steady_clock::now();
    const erhe::gltf::Gltf_export_document document = impl.gltf_export->write_document();
    impl.export_ms  = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - export_start).count();
    impl.file_bytes = 0;
    if (document.empty()) {
        // A source that changed on disk since the load: nothing is written, the old file stays as it was.
        impl.error = document.error;
        log_parsers->error("save_scene_gltf: export of '{}' failed - nothing written: {}", erhe::file::to_string(impl.path), document.error);
        return false;
    }
    // Through temporary files: saving onto the scene's own source keeps the
    // old files readable (CPU soups reload from them) until the new ones are
    // complete, and a failed save leaves the old files as they were.
    if (!erhe::gltf::write_gltf_document(impl.path, document)) {
        log_parsers->error("save_scene_gltf: failed to write '{}'", erhe::file::to_string(impl.path));
        return false;
    }
    impl.lost_content = document.lost_content;
    impl.file_bytes   = document.get_byte_count();
    if (impl.mesh_bake_asset) {
        erhe::asset_store::Asset_store& store = impl.mesh_bake_asset->get_store();
        std::unordered_set<erhe::asset_store::Key, erhe::asset_store::Key_hash> stored_keys;
        for (Gltf_scene_save::Impl::Mesh_bake_save& bake : impl.mesh_bakes) {
            const std::optional<erhe::asset_store::Key> key = bake.inputs.finish();
            if ((key != bake.published_key) || stored_keys.contains(bake.published_key)) {
                continue;
            }
            const std::optional<Graph_mesh_bake_item> item = encode_graph_mesh_bake(bake.geometry);
            if (item.has_value()) {
                if (put_graph_mesh_bake(store, bake.published_key, *item)) {
                    stored_keys.insert(bake.published_key);
                } else {
                    log_parsers->warn("save_scene_gltf: mesh bake {} could not be stored", bake.published_key.to_hex());
                }
            }
        }
        if (!stored_keys.empty()) {
            impl.mesh_bake_asset->invalidate_item_catalog();
        }
    }
    if (impl.terrain_store) {
        write_terrain_store(*impl.terrain_store);
    }
    return true;
}

auto get_scene_save_progress(const Gltf_scene_save& save) -> erhe::gltf::Gltf_export_progress_state
{
    return save.impl->progress.get();
}

void finish_scene_save_gltf(App_context& context, Gltf_scene_save& save, Gltf_scene_save_report* const report)
{
    Gltf_scene_save::Impl& impl = *save.impl;
    Scene_root& scene_root = impl.scene_root;
    const std::filesystem::path& path = impl.path;
    erhe::gltf::Gltf_rebind_result rebind_result{};
    if (!impl.overwritten.empty()) {
        rebind_result = erhe::gltf::rebind_sources_to_written_file(path, impl.written_layout);
        const std::shared_ptr<Content_library>& content_library = scene_root.get_content_library();
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        for (const auto& [texture, source] : rebind_result.image_sources) {
            for (const std::shared_ptr<erhe::graphics::Texture>& overwritten_texture : impl.overwritten.textures) {
                if (overwritten_texture.get() == texture) {
                    content_library->set_image_source(overwritten_texture, source);
                }
            }
        }
        log_parsers->info(
            "save_scene_gltf: '{}' was the scene's source: {} primitives and {} images read from the written file, {} primitives made resident, {} failed",
            erhe::file::to_string(path),
            rebind_result.primitive_count, rebind_result.image_sources.size(), impl.detached_primitive_count, rebind_result.failed_count
        );
    }
    const erhe::gltf::Gltf_export_prepared_statistics& prepared_statistics = impl.prepared_statistics;
    const erhe::gltf::Gltf_export_texture_statistics&  texture_statistics  = impl.texture_statistics;
    std::string skip_reasons;
    for (const auto& [reason, count] : prepared_statistics.skip_reasons) {
        skip_reasons += fmt::format("{}{}: {}", skip_reasons.empty() ? "" : ", ", reason, count);
    }
    log_parsers->info(
        "save_scene_gltf: '{}' prepared mesh data: {} prepared ({} retained), {} skipped ({}), BVH reused {} / rebuilt {} / stored {} / none {}, "
        "degenerate triangles dropped {}, preparation {:.1f} ms, scene capture {:.1f} ms (main thread), export {:.1f} ms, file {} bytes",
        erhe::file::to_string(path),
        prepared_statistics.prepared_count,
        prepared_statistics.retained_count,
        prepared_statistics.skipped_count,
        skip_reasons,
        prepared_statistics.bvh_reused_count,
        prepared_statistics.bvh_rebuilt_count,
        prepared_statistics.bvh_stored_count,
        prepared_statistics.bvh_none_count,
        prepared_statistics.dropped_degenerate_triangles,
        prepared_statistics.preparation_ms,
        impl.capture_ms,
        impl.export_ms,
        impl.file_bytes
    );
    if ((prepared_statistics.lod_stored_count + prepared_statistics.lod_generated_count + prepared_statistics.lod_none_count) > 0) {
        log_parsers->info(
            "save_scene_gltf: '{}' LOD chains (ERHE_mesh_lod): {} stored chains written back, {} generated over the export core, {} requests without a chain, {:.1f} ms",
            erhe::file::to_string(path),
            prepared_statistics.lod_stored_count,
            prepared_statistics.lod_generated_count,
            prepared_statistics.lod_none_count,
            prepared_statistics.lod_ms
        );
    }
    if (impl.gpu_vertex_formats.has_value()) {
        log_parsers->info(
            "save_scene_gltf: '{}' GPU vertex streams: {} primitives written, {} not expressible in the layouts, {:.1f} ms",
            erhe::file::to_string(path),
            prepared_statistics.gpu_vertex_stream_count,
            prepared_statistics.gpu_vertex_stream_skipped,
            prepared_statistics.gpu_vertex_stream_ms
        );
    }
    if (erhe::gltf::is_raw_block_texture_export(impl.texture_export)) {
        log_parsers->info(
            "save_scene_gltf: '{}' textures: {} images, {} transcoded to {} KTX2 ({} -> {} bytes, {:.1f} ms), "
            "{} transcodes failed, {} raw KTX2 images in the file",
            erhe::file::to_string(path),
            texture_statistics.image_count,
            texture_statistics.transcoded_count,
            "ASTC 4x4",
            texture_statistics.source_byte_count,
            texture_statistics.transcoded_byte_count,
            texture_statistics.transcode_ms,
            texture_statistics.transcode_failed_count,
            texture_statistics.raw_ktx2_count
        );
    }
    if (report != nullptr) {
        report->prepared   = prepared_statistics;
        report->textures   = texture_statistics;
        report->export_ms  = impl.export_ms;
        report->file_bytes = impl.file_bytes;
        report->overwrote_sources        = !impl.overwritten.empty();
        report->rebound_primitive_count  = rebind_result.primitive_count;
        report->detached_primitive_count = impl.detached_primitive_count;
        report->rebound_image_count      = rebind_result.image_sources.size();
    }

    if ((impl.kind == Gltf_scene_save_kind::scene) && (make_asset_path_key(path) == make_asset_path_key(scene_root.get_source_path()))) {
        scene_root.set_editor_asset_record(make_asset_path_key(path.parent_path() / impl.editor_asset_record));
    }
    if (impl.terrain_store) {
        impl.terrain_store_result = finish_terrain_store(scene_root, *impl.terrain_store);
    }
    if (!impl.terrain_store_result.not_read_at_open.empty()) {
        log_parsers->warn("Save of scene '{}': {}", scene_root.get_name(), impl.terrain_store_result.not_read_at_open);
    }
    if (report != nullptr) {
        report->terrain_store = impl.terrain_store_result;
    }
    if (impl.kind == Gltf_scene_save_kind::scene) {
#if defined(ERHE_USE_DETOUR)
        // A scene built before it had a source file gets its item here (doc/editor/navigation.md "Saving").
        static_cast<void>(store_navigation_item(context, scene_root, path, make_asset_path_key(path.parent_path() / impl.editor_asset_record)));
#endif
        if (context.texture_graph_baker != nullptr) {
            context.texture_graph_baker->get_bake_store().store_scene(scene_root, path, make_asset_path_key(path.parent_path() / impl.editor_asset_record));
        }
        // R5.8: a successful save clears the scene's container record dirty flag
        // (the file now matches the live asset state).
        if (context.asset_manager != nullptr) {
            context.asset_manager->on_scene_saved(scene_root);
        }
        scene_root.get_saved_point().mark(context.operation_stack->get_position());
    }
    // Rescan the asset browser so the freshly saved scene appears without a
    // manual Scan (#256).
    context.app_message_bus->scene_saved.send_message(Scene_saved_message{.path = path});
    // Saving over a loaded prefab source refreshes every instance in every
    // scene (this side effect used to be the separate Save Prefab command).
    if ((impl.kind == Gltf_scene_save_kind::scene) && (context.prefab_library != nullptr)) {
        const std::filesystem::path path_key = make_asset_path_key(path);
        if (context.prefab_library->get_prefabs().contains(Prefab_key{.source_path = path_key})) {
            context.prefab_library->reload(path_key);
        }
    }
}

auto make_gltf_gpu_vertex_formats(const erhe::scene_renderer::Mesh_memory& mesh_memory) -> erhe::gltf::Gltf_gpu_vertex_formats
{
    return erhe::gltf::Gltf_gpu_vertex_formats{
        .base              = &mesh_memory.vertex_format_not_skinned,
        .base_skinned      = &mesh_memory.vertex_format_skinned,
        .optimized         = &mesh_memory.vertex_format_not_skinned_optimized,
        .optimized_skinned = &mesh_memory.vertex_format_skinned_optimized,
        .index_type        = erhe::dataformat::Format::format_32_scalar_uint,
        .encoding_version  = erhe::primitive::vertex_encoding_version
    };
}

auto c_str(const Prepare_target target) -> const char*
{
    return (target == Prepare_target::pc) ? "pc" : "quest";
}

auto get_quest_scene_item_texture_export(const Texture_supercompression supercompression) -> erhe::gltf::Gltf_texture_export
{
    return (supercompression == Texture_supercompression::zstd)
        ? erhe::gltf::Gltf_texture_export::ktx2_astc_4x4
        : erhe::gltf::Gltf_texture_export::ktx2_astc_4x4_uncompressed;
}

auto get_export_lod_settings(const Scene_export_settings& export_settings) -> erhe::primitive::Lod_settings
{
    return to_lod_settings(export_settings.lod);
}

auto default_scene_dir() -> std::filesystem::path
{
    std::error_code ec;
    std::filesystem::path dir = std::filesystem::absolute(c_scene_directory, ec);
    if (ec) {
        dir = c_scene_directory;
    }
    static_cast<void>(erhe::file::ensure_directory_exists(dir));
    return dir;
}

auto resolve_scene_save_path(const Scene_root& scene_root) -> std::filesystem::path
{
    const std::filesystem::path& source_path = scene_root.get_source_path();
    if (!source_path.empty()) {
        if (is_shipped_asset_file(source_path)) { // its directory may not be in the user root yet
            static_cast<void>(erhe::file::ensure_directory_exists(source_path.parent_path()));
        }
        return source_path;
    }
    // A scene with no file yet saves as glTF, the editor's own format; a
    // USD-backed scene always has the file it was opened from.
    const char* const extension = (scene_root.get_source_format() == Scene_source_format::usd) ? ".usda" : ".glb";
    return default_scene_dir() / (scene_root.get_name() + extension);
}

auto finish_open_scene_gltf(
    App_context&                              context,
    const std::filesystem::path&              path,
    erhe::gltf::Gltf_data&                    gltf_data,
    const std::shared_ptr<erhe::scene::Node>& container_node,
    const bool                                adopted,
    const std::shared_ptr<Prepared_asset>&    prepared_asset
) -> std::shared_ptr<Scene_root>
{
    const erhe::property::Sealed_write_scope load_scope; // finishes the items that the file locks
    ERHE_VERIFY(context.current_command_buffer != nullptr);
    const std::optional<Gltf_scene_state> scene_state = parse_gltf_scene_state(gltf_data);
    if (!scene_state.has_value()) {
        // The callers route only ERHE_scene-marked files here, so a missing
        // payload means the file could not be parsed at all.
        log_parsers->error("open_scene_gltf: '{}' has no ERHE_scene payload - not an erhe-authored scene or parse failed", erhe::file::to_string(path));
        return {};
    }

    // Fresh, EMPTY content library: the file carries the scene's own brushes /
    // materials / textures (a create_scene-style library pre-populated with
    // the standard brushes would duplicate the saved ones).
    std::shared_ptr<Content_library> content_library = std::make_shared<Content_library>();
    const Draw_list_scene_dependencies draw_list_dependencies = make_draw_list_scene_dependencies(context);
    std::shared_ptr<Scene_root> scene_root = std::make_shared<Scene_root>(
        context.app_message_bus,
        content_library,
        erhe::file::to_string(path.stem()),
        scene_state->enable_physics,
        &draw_list_dependencies,
        make_scene_root_material_set_create_info(context, "Scene forward material set")
    );
    reset_scene_settings_groups(scene_root->get_scene_settings(), *context.editor_settings);
    // Remember where the scene came from (same as Scene_open_operation does
    // for foreign glTF): Save Scene writes back here, without confirmation.
    scene_root->set_source_path(path, Scene_source_format::gltf);
    scene_root->set_prepared_asset(prepared_asset);
    if (!scene_state->editor_asset.empty() && !prepared_asset) {
        scene_root->set_editor_asset_record(make_asset_path_key(path.parent_path() / scene_state->editor_asset));
    }

    // Apply the ERHE_scene payload - the one thing the import path
    // deliberately leaves alone (importing an asset must not clobber the
    // target scene's settings).
    erhe::scene::Scene& scene = scene_root->get_scene();
    scene.set_ambient_light(scene_state->ambient_light);
    // The scene item's own local values: the explicit field above wrote one,
    // and the map is the item's complete local set (section 4.20), so a
    // style-held ambient color is not local after the reload either. The
    // style the map's owner uses is assigned further below, once the file's
    // style items exist.
    apply_scene_item_properties(scene, scene_state->properties);
    if (!scene_state->settings_json.empty()) {
        simdjson::ondemand::parser settings_parser;
        simdjson::padded_string    settings_padded{scene_state->settings_json};
        simdjson::ondemand::document settings_document;
        simdjson::ondemand::object   settings_object;
        if (
            (settings_parser.iterate(settings_padded).get(settings_document) == simdjson::SUCCESS) &&
            (settings_document.get_object().get(settings_object) == simdjson::SUCCESS) &&
            (deserialize(settings_object, scene_root->get_scene_settings()) == simdjson::SUCCESS)
        ) {
            log_parsers->info("open_scene_gltf: applied the scene's settings");
        } else {
            log_parsers->error("open_scene_gltf: failed to deserialize ERHE_scene settings payload");
        }
    }
    // An erhe scene saved without export settings (every setting at its default
    // wrote none) gets a copy of the editor's defaults, as Add Export Settings
    // does; only the next Save writes them (doc/editor/prepared_assets.md "Export settings").
    if (!scene_root->get_scene_settings().export_settings.has_value() && (context.editor_settings != nullptr)) {
        scene_root->get_scene_settings().export_settings = context.editor_settings->export_settings;
        log_parsers->info("open_scene_gltf: '{}' has no export settings - added a copy of the editor's defaults", erhe::file::to_string(path));
    }

    scene_root->register_to_editor_scenes(*context.app_scenes);

    // ERHE_asset_reference proxies (R6): substitute manager-acquired
    // objects for reference stubs. After registration, so a self-referencing
    // key (prohibited, hand-crafted) resolves against this scene's own
    // still-empty record and falls back to the stub instead of re-parsing
    // the file being opened.
    const std::unordered_map<const erhe::primitive::Material*, Asset_key> material_reference_keys =
        resolve_material_asset_references(context, gltf_data);

    std::vector<std::shared_ptr<erhe::Item_base>> mesh_node_items;
    finalize_imported_meshes(context, make_import_build_info(context), gltf_data, &mesh_node_items);

    // glTF 2.1 external assets: instantiate each referenced prefab under its
    // carrier node. The scene's content library receives the template
    // resources as reference entries, like the interactive
    // instantiate_prefab - without them, register_mesh would mis-adopt the
    // unhosted template materials as scene-owned when the nodes move under
    // the scene root below.
    if (context.prefab_library != nullptr) {
        for (const std::filesystem::path& unresolved : resolve_external_assets(*context.prefab_library, gltf_data, scene_root->layers().content()->id, &mesh_node_items, content_library.get())) {
            scene_root->add_unresolved_source(unresolved);
        }
    }

    // Content-library attaches (textures / materials / skins / animations),
    // physics items and editor-domain ERHE_* state. These build undoable
    // operations for the import path; here they are executed inline and
    // dropped - opening a scene is not undoable. Same ordering as the import
    // compound: everything executes before the nodes enter the scene.
    std::vector<std::shared_ptr<Operation>> operations;
    append_content_library_attach_operations(context, content_library, gltf_data, path.generic_string(), material_reference_keys, operations);
    import_gltf_physics(context, gltf_data, scene_root, path, operations);
    import_gltf_editor_state(context, gltf_data, scene_root, path, operations);
    open_gltf_schematic(context, gltf_data, *scene_root);
    for (const std::shared_ptr<Operation>& operation : operations) {
        operation->execute(context);
    }
    // ERHE_scene `style`: by name, so it waits for the style items the
    // operations above attached to the content library.
    apply_scene_item_style(content_library, scene, scene_state->style_name);

    // Move the parsed top-level nodes directly under the new scene's root:
    // the saved file carries the scene's children in place (import_root
    // wrappers are never written), so open adds no wrapper either. Copy the child list:
    // reparenting mutates it. The local transform is kept as read from the
    // file (set_prim_parent): the container is the parse root at the
    // identity, and the world-preserving set_parent would store the composed
    // world matrix instead of the file's TRS, which the next save decomposes
    // (a few ulps off, a drift on every save).
    const std::shared_ptr<erhe::scene::Node> scene_root_node = scene.get_root_node();
    const std::vector<std::shared_ptr<erhe::Hierarchy>> children = container_node->get_children();
    for (const std::shared_ptr<erhe::Hierarchy>& child : children) {
        const std::shared_ptr<erhe::scene::Xformable> child_xformable = std::dynamic_pointer_cast<erhe::scene::Xformable>(child);
        if (child_xformable) {
            erhe::scene::set_prim_parent(child_xformable, scene_root_node);
        } else {
            child->set_parent(scene_root_node);
        }
    }

    // The scene's terrains, from the terrain container beside the file; a prepared run has none.
    if (!prepared_asset) {
        load_terrain_store(context, *scene_root, path);
    }

    // The injected default camera is session_only and never saved
    // (doc/editor/scene_serialization.md); without one the viewport renders nothing.
    if (scene.get_cameras().empty()) {
        std::shared_ptr<erhe::scene::Camera> default_camera = make_default_camera_for_content(context, *scene_root_node);
        default_camera->set_parent(scene_root_node);
        log_parsers->info("open_scene_gltf: '{}' authors no camera - added the editor default camera", erhe::file::to_string(path));
    }

    // The file's variant set, carried by the scene's own root prim: an
    // erhe-authored file writes its content in the root's place, so that is
    // where the set the file describes sits. A selection the ERHE_scene
    // settings carry is applied once the table holds the set.
    fill_gltf_variant_table(gltf_data, scene_root_node, scene_root->get_variant_table());

    // The file's PVS database (ERHE_pvs; its columns name the parsed nodes'
    // uids, which the nodes keep in the scene).
    if (gltf_data.pvs_database) {
        // As stored, like the bake: get_scene_id() would generate an id that no bake can carry.
        // A bake before the first save has none.
        const std::string& stored_scene_id = scene_root->get_scene_settings().scene_id;
        const std::string& baked_scene_id  = gltf_data.pvs_database->get_header().scene_id;
        if (!baked_scene_id.empty() && (baked_scene_id != stored_scene_id)) {
            log_parsers->warn(
                "open_scene_gltf: the PVS database of '{}' was baked for scene id '{}', the scene's id is '{}'",
                erhe::file::to_string(path), baked_scene_id, stored_scene_id
            );
        }
        scene_root->set_pvs_database(std::move(gltf_data.pvs_database), Mesh_form::source);
    }
    scene_root->apply_variant_selections(context);
    settle_schematic(*scene_root);

    // Kit pieces take their kit brushes over the next frames (doc/editor/level_tools.md "Persistence"); the
    // navigation item's input check runs once they have. A prepared run keeps the meshes it was built with.
    if (!prepared_asset) {
        // Editor-only state from the editor asset; a prepared run has none.
        std::function<void()> load_editor_state = [&context, scene_root]() {
#if defined(ERHE_USE_DETOUR)
            load_navigation_item(context, *scene_root);
#else
            static_cast<void>(context);
            static_cast<void>(scene_root);
#endif
        };
        if (context.level_kits != nullptr) {
            context.level_kits->refresh_scene(scene_root, std::move(load_editor_state));
        } else {
            load_editor_state();
        }
    }

    // After the nodes are in the scene: a saved library_folders path may name
    // any prim of the tree (C5), and so may an object reference written as a
    // path. Same ordering as the import compound.
    {
        std::vector<std::shared_ptr<Operation>> folder_operations;
        append_unresolved_object_property_operations(gltf_data, scene_root, folder_operations);
        append_unresolved_animation_channel_operation(gltf_data, scene_root, folder_operations);
        append_sequence_operations(context, gltf_data, scene_root, path, folder_operations);
        append_library_folders_operation(gltf_data, scene_root, scene_root_node, Library_folder_scene::file, folder_operations);
        for (const std::shared_ptr<Operation>& operation : folder_operations) {
            operation->execute(context);
        }
        if (scene_state->sequence_index.has_value()) {
            if (scene_state->sequence_index.value() < gltf_data.sequences.size()) {
                scene.set_value(
                    erhe::scene::Scene::sequence_property,
                    erhe::property::Weak_object_reference{gltf_data.sequences[scene_state->sequence_index.value()].sequence}
                );
            } else {
                log_parsers->warn("open_scene_gltf: '{}' names sequence {}, which it does not hold", erhe::file::to_string(path), scene_state->sequence_index.value());
            }
        }
        erhe::gltf::apply_item_user_flags(scene, scene_state->user_flags);
    }

    const std::vector<std::shared_ptr<Graph_mesh>> graphs = content_library->get_all<Graph_mesh>();
    if (!graphs.empty()) {
        std::shared_ptr<const erhe::asset_store::Asset_store> store;
        if (prepared_asset) {
            if (context.texture_graph_baker != nullptr) {
                store = context.texture_graph_baker->get_bake_store().get_mesh_cache_store();
            }
        } else if (context.editor_asset_registry != nullptr) {
            const std::shared_ptr<Editor_asset> editor_asset = context.editor_asset_registry->get(
                scene_root->get_source_path(), scene_root->get_editor_asset_record(), Editor_asset_access::read
            );
            if (editor_asset) {
                store = {editor_asset, &editor_asset->get_store()};
            }
        }
        if (store) {
            for (const std::shared_ptr<Graph_mesh>& graph : graphs) {
                graph->request_bake_lookup(store);
            }
        }
    }

    // Raytrace kickoff, mirroring the import compound's final sub-operation.
    Async_raytrace_kickoff_operation raytrace_kickoff{scene_root, std::move(mesh_node_items)};
    raytrace_kickoff.execute(context);

    // Adopted open succeeded: sever the record's structure pins (the parse
    // was consumed in place; the nodes now live in - and must die with -
    // this scene). The record became the scene's record at registration.
    if (adopted && (context.asset_manager != nullptr)) {
        static_cast<void>(context.asset_manager->take_adopted_parse(*scene_root, path));
    }

    log_parsers->info("open_scene_gltf: opened scene '{}' from '{}'", scene_root->get_name(), erhe::file::to_string(path));
    return scene_root;
}

auto make_default_camera_for_content(App_context& context, erhe::Hierarchy& content_root) -> std::shared_ptr<erhe::scene::Camera>
{
    const bool exclude_unlit = (context.editor_settings != nullptr) && context.editor_settings->exclude_unlit_primitives;
    const std::optional<Content_fit> content_fit = make_content_fit(
        compute_subtree_world_bounds(content_root, false),
        exclude_unlit ? compute_subtree_world_bounds(content_root, true) : erhe::math::Aabb{}
    );
    if (content_fit.has_value()) {
        log_parsers->info(
            "Scene content fit: center {} {} {} radius {:.3f} view_distance {:.1f} -> z_near {:.4f} z_far {:.1f} shadow_range {:.1f}",
            content_fit->center.x, content_fit->center.y, content_fit->center.z, content_fit->radius,
            content_fit->view_distance, content_fit->z_near, content_fit->z_far, content_fit->shadow_range
        );
    } else {
        log_parsers->info("Scene content fit: no valid content bounds - keeping default camera / shadow ranges");
    }
    return make_default_camera(content_fit);
}

auto open_scene_gltf(
    App_context&                 context,
    const std::filesystem::path& path,
    const Prepared_open* const   prepared_open
) -> std::shared_ptr<Scene_root>
{
    ERHE_VERIFY(context.current_command_buffer != nullptr);

    // R5.7 record adoption (plan resolution 3): a container already loaded
    // for this path lends its parse - read in place, because the ERHE_scene
    // payload (enable_physics) must be known before the Scene_root can be
    // constructed. Registering the scene below adopts the record; the
    // take_adopted_parse call at the end severs the record's structure pins
    // once the open succeeded. Until then the record stays intact, so a
    // failed open leaves the loaded container exactly as it was.
    std::shared_ptr<Asset_container_record> adoptable_record;
    if ((context.asset_manager != nullptr) && (prepared_open == nullptr)) {
        adoptable_record = context.asset_manager->find_adoptable_container(path);
    }

    // Parse into a temporary container when there is nothing to adopt. Mesh
    // layer ids are editor-wide constants (Mesh_layer_id), so parsing before
    // the destination scene exists is safe.
    erhe::scene::Scene temp_scene{"temp scene", nullptr};
    std::shared_ptr<erhe::scene::Node> container_node;
    erhe::gltf::Gltf_data              parsed_gltf_data;
    if (adoptable_record) {
        container_node = adoptable_record->root_node;
        log_parsers->info("open_scene_gltf: adopting loaded container record for '{}'", erhe::file::to_string(path));
    } else {
        const std::shared_ptr<erhe::scene::Node> temp_scene_root_node = temp_scene.get_root_node();
        container_node = std::make_shared<erhe::scene::Xform>("open scene container");
        container_node->set_parent(temp_scene_root_node);

        erhe::gltf::Image_transfer image_transfer{*context.graphics_device};
        erhe::gltf::Gltf_parse_arguments parse_arguments{
            .executor        = *context.foreground_executor,
            .device_options  = make_gltf_device_options(context, *context.graphics_device),
            .root_node       = container_node,
            .mesh_layer_id   = Mesh_layer_id::content,
            .path            = find_asset_file(path),
            .parallel        = (context.editor_settings == nullptr) || context.editor_settings->load.parallel_gltf_parse,
            .fix_spot_lights = context.fix_gltf_spot_lights,
            .content_hashes         = (prepared_open != nullptr) ? erhe::gltf::Gltf_content_hash_load::none : erhe::gltf::Gltf_content_hash_load::compute,
            .triangle_soup_reload   = get_triangle_soup_reload(context)
        };
        if (prepared_open != nullptr) {
            parse_arguments.glb_reader      = make_scene_item_reader(*prepared_open);
            parse_arguments.glb_size        = prepared_open->scene_item_size;
            parse_arguments.buffer_resolver = make_prepared_buffer_resolver(prepared_open->prepared_asset);
            parse_arguments.stored_bvh_use  = get_stored_bvh_use(prepared_open->format_check);
            parse_arguments.document        = erhe::gltf::Gltf_document::item;
        }
        const std::chrono::steady_clock::time_point parse_start_time = std::chrono::steady_clock::now();
        parsed_gltf_data = erhe::gltf::parse_gltf(parse_arguments);
        // See the note at the other parse_gltf call: residency is a separate
        // step now, drained in full here to keep this path synchronous.
        parsed_gltf_data.image_residency.drain(parsed_gltf_data, *context.graphics_device, image_transfer);
        const std::chrono::steady_clock::duration parse_duration = std::chrono::steady_clock::now() - parse_start_time;
        log_parsers->info(
            "parse_gltf '{}': {} ms",
            erhe::file::to_string(path.filename()),
            std::chrono::duration_cast<std::chrono::milliseconds>(parse_duration).count()
        );
    }
    // Non-const: the R6 asset-reference resolution below substitutes
    // manager-acquired materials into the parse (for the adopted case that
    // mutates the record's data, which the successful open consumes anyway;
    // a failed open bails out before the resolution runs).
    erhe::gltf::Gltf_data& gltf_data = adoptable_record ? adoptable_record->gltf_data : parsed_gltf_data;

    // Container parses use mesh layer 0 (their node trees are never
    // rendered); scene content draws the content layer. Walk the node
    // prims, not gltf_data.meshes: the parse clones the template mesh
    // per instantiating node, and the clones are what enter the scene.
    if (adoptable_record) {
        for (const std::shared_ptr<erhe::scene::Node>& node : gltf_data.nodes) {
            if (!node) {
                continue;
            }
            const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
            if (mesh) {
                mesh->layer_id = Mesh_layer_id::content;
            }
        }
    }

    // The main-thread tail, shared with the asynchronous path
    // (Gltf_load_task): everything from here on constructs the Scene_root,
    // builds Buffer_meshes and mutates the scene, so it may only run on the
    // main thread with a live command buffer.
    std::shared_ptr<Scene_root> scene_root = finish_open_scene_gltf(
        context, path, gltf_data, container_node, adoptable_record ? true : false,
        (prepared_open != nullptr) ? prepared_open->prepared_asset : std::shared_ptr<Prepared_asset>{}
    );
    return scene_root;
}

}
