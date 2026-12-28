#include "parsers/gltf_extensions_import.hpp"
#include "json_read.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "editor_item_bits.hpp"

#include "parsers/gltf_extensions_names.hpp"

#include "app_context.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "content_library/style.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_exclusivity.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"

#include "scene/generated/gltf_source_reference.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_gltf/gltf_animation.hpp"
#include "erhe_gltf/gltf_item_flags.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <nlohmann/json.hpp>

#include <cmath>
#include <mutex>
#include <unordered_set>

#include <geogram/mesh/mesh.h>

namespace editor {

namespace {

// The minified JSON of an ERHE_* extension captured on an object, or
// nullptr when the object does not carry it.
[[nodiscard]] auto find_extension(const erhe::gltf::Gltf_raw_extensions& extensions, const std::string_view name) -> const std::string*
{
    for (const auto& [extension_name, extension_json] : extensions.entries) {
        if (extension_name == name) {
            return &extension_json;
        }
    }
    return nullptr;
}

[[nodiscard]] auto parse_extension_object(const std::string& extension_json, const char* extension_name, const std::string& owner_name) -> nlohmann::json
{
    nlohmann::json parsed = parse_json(extension_json);
    if (parsed.is_discarded() || !parsed.is_object()) {
        log_parsers->warn("glTF editor state: {} on '{}' does not parse as an object - ignored", extension_name, owner_name);
        return nlohmann::json{};
    }
    return parsed;
}

[[nodiscard]] auto to_vec3(const nlohmann::json& value, const glm::vec3& fallback) -> glm::vec3
{
    if (
        !value.is_array() || (value.size() < 3) ||
        !value[0].is_number() || !value[1].is_number() || !value[2].is_number()
    ) {
        // Element type check per element: an unguarded get<float>() on a
        // non-numeric element throws and would abort the whole scene load.
        return fallback;
    }
    return glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
}

[[nodiscard]] auto to_ivec3(const nlohmann::json& value, const glm::ivec3& fallback) -> glm::ivec3
{
    if (!value.is_array() || (value.size() < 3)) {
        return fallback;
    }
    return glm::ivec3{value[0].get<int>(), value[1].get<int>(), value[2].get<int>()};
}

// Applies a "flags" name array exactly (enable listed, disable unlisted
// persistent flags) and the "properties" local values (D23); leaves the
// item's flags untouched when the payload carries no flags array (older /
// foreign files keep their default set). Flags without a properties object
// is an older file: visible / shadow_cast / lightmapped come from its flags.
void apply_flags(erhe::Item_base& item, const nlohmann::json& payload)
{
    const auto it = payload.find("flags");
    const bool has_flags = (it != payload.end()) && it->is_array();
    uint64_t listed_bits = 0;
    if (has_flags) {
        for (const nlohmann::json& flag_name : *it) {
            if (flag_name.is_string()) {
                listed_bits |= erhe::gltf::persistent_item_flag_from_name(flag_name.get<std::string>());
            }
        }
        erhe::gltf::apply_persistent_item_flags(item, listed_bits);
    }
    const auto properties_it = payload.find("properties");
    if ((properties_it != payload.end()) && properties_it->is_object()) {
        for (const auto& [name, value] : properties_it->items()) {
            if (value.is_string()) {
                static_cast<void>(erhe::gltf::apply_item_local_property(item, name, value.get<std::string>()));
            }
        }
    } else if (has_flags) {
        erhe::gltf::apply_legacy_derived_item_flags(item, listed_bits);
    }
}

[[nodiscard]] auto to_names(const nlohmann::json& value) -> std::vector<std::string>
{
    std::vector<std::string> names;
    if (value.is_array()) {
        for (const nlohmann::json& name : value) {
            if (name.is_string()) {
                names.push_back(name.get<std::string>());
            }
        }
    }
    return names;
}

// The `user_flags` of an item's entry (doc/gltf_extensions/flags.md "User flags").
[[nodiscard]] auto read_user_flags(const nlohmann::json& entry) -> std::vector<std::string>
{
    const auto it = entry.find("user_flags");
    return (it != entry.end()) ? to_names(*it) : std::vector<std::string>{};
}

} // anonymous namespace

auto parse_gltf_scene_state(const erhe::gltf::Gltf_data& gltf_data) -> std::optional<Gltf_scene_state>
{
    const std::string* extension_json = find_extension(gltf_data.scene_extensions, "ERHE_scene");
    if (extension_json == nullptr) {
        return std::nullopt;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_scene", "scene");
    if (payload.is_null()) {
        return std::nullopt;
    }
    Gltf_scene_state state{};
    const auto ambient_it = payload.find("ambient_light");
    if ((ambient_it != payload.end()) && ambient_it->is_array() && (ambient_it->size() >= 3)) {
        state.ambient_light = glm::vec3{
            (*ambient_it)[0].get<float>(),
            (*ambient_it)[1].get<float>(),
            (*ambient_it)[2].get<float>()
        };
    }
    if (payload.contains("enable_physics") && payload["enable_physics"].is_boolean()) {
        state.enable_physics = payload["enable_physics"].get<bool>();
    }
    if (payload.contains("settings") && payload["settings"].is_object()) {
        nlohmann::json settings = payload["settings"];
        migrate_scene_settings_json(settings);
        state.settings_json = settings.dump();
    }
    const auto properties_it = payload.find("properties");
    if ((properties_it != payload.end()) && properties_it->is_object()) {
        std::vector<std::pair<std::string, std::string>> properties;
        for (const auto& [name, value] : properties_it->items()) {
            if (value.is_string()) {
                properties.emplace_back(name, value.get<std::string>());
            }
        }
        state.properties = std::move(properties);
    }
    if (payload.contains("style") && payload["style"].is_string()) {
        state.style_name = payload["style"].get<std::string>();
    }
    if (payload.contains("sequence") && payload["sequence"].is_number_unsigned()) {
        state.sequence_index = payload["sequence"].get<std::size_t>();
    }
    if (payload.contains("editor_asset") && payload["editor_asset"].is_string()) {
        state.editor_asset = payload["editor_asset"].get<std::string>();
    }
    state.user_flags = read_user_flags(payload);
    return state;
}

void apply_scene_item_properties(
    erhe::Item_base&                                                       scene_item,
    const std::optional<std::vector<std::pair<std::string, std::string>>>& properties
)
{
    if (!properties.has_value()) {
        // A file written before the map existed: the explicit `ambient_light`
        // field is the scene's local value, as it was.
        return;
    }
    const std::vector<std::pair<std::string, std::string>>& entries = properties.value();
    for (const std::pair<std::string, std::string>& entry : entries) {
        erhe::gltf::apply_item_local_property(scene_item, entry.first, entry.second);
    }
    erhe::gltf::clear_local_properties_not_listed(
        scene_item,
        [&scene_item, &entries](const erhe::property::Dependency_property& property) -> bool {
            const erhe::property::Property_registry& registry = erhe::property::Property_registry::get();
            for (const std::pair<std::string, std::string>& entry : entries) {
                if (registry.find_for_object(scene_item, entry.first) == &property) {
                    return true;
                }
            }
            return false;
        }
    );
}

auto parse_gltf_physics_item_names(const erhe::gltf::Gltf_data& gltf_data) -> Gltf_physics_item_names
{
    Gltf_physics_item_names names{};
    const std::string* extension_json = find_extension(gltf_data.scene_extensions, "ERHE_scene");
    if (extension_json == nullptr) {
        return names;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_scene", "scene");
    if (!payload.is_object()) {
        return names;
    }
    const auto read_names = [&payload](const char* key, std::vector<std::string>& out) {
        const auto it = payload.find(key);
        if ((it == payload.end()) || !it->is_array()) {
            return;
        }
        for (const nlohmann::json& entry : *it) {
            out.push_back(entry.is_string() ? entry.get<std::string>() : std::string{});
        }
    };
    // The two item arrays of the same shape: `{"name", "properties"}` per
    // KHR entry index, the properties being the item's complete local set.
    const auto read_records = [&payload](const char* key, std::vector<Gltf_physics_item_record>& out) {
        const auto array_it = payload.find(key);
        if ((array_it == payload.end()) || !array_it->is_array()) {
            return;
        }
        for (const nlohmann::json& entry : *array_it) {
            Gltf_physics_item_record record{};
            if (entry.is_object()) {
                record.name       = get_json_string(entry, "name");
                record.user_flags = read_user_flags(entry);
                const auto properties_it = entry.find("properties");
                if ((properties_it != entry.end()) && properties_it->is_object()) {
                    record.has_properties = true;
                    for (const auto& [property_name, value] : properties_it->items()) {
                        if (value.is_string()) {
                            record.properties.emplace_back(property_name, value.get<std::string>());
                        }
                    }
                }
            }
            out.push_back(std::move(record));
        }
    };
    read_records("physics_materials", names.physics_materials);
    read_records("physics_joints",    names.physics_joints);
    read_names("collision_filter_names", names.collision_filters);
    const auto filter_flags_it = payload.find("collision_filter_user_flags");
    if ((filter_flags_it != payload.end()) && filter_flags_it->is_array()) {
        for (const nlohmann::json& entry : *filter_flags_it) {
            names.collision_filter_user_flags.push_back(to_names(entry));
        }
    }
    return names;
}

auto parse_gltf_physics_joints(const erhe::gltf::Gltf_data& gltf_data) -> std::unordered_map<const erhe::scene::Node*, Physics_import_joint>
{
    std::unordered_map<const erhe::scene::Node*, Physics_import_joint> joints;
    for (std::size_t i = 0, end = std::min(gltf_data.node_extensions.size(), gltf_data.nodes.size()); i < end; ++i) {
        if (!gltf_data.nodes[i]) {
            continue;
        }
        const std::string* const extension_json = find_extension(gltf_data.node_extensions[i], "ERHE_physics_joint");
        if (extension_json == nullptr) {
            continue;
        }
        const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_physics_joint", gltf_data.nodes[i]->get_name());
        if (!payload.is_object()) {
            continue;
        }
        Physics_import_joint joint{};
        joint.name = get_json_string(payload, "name");
        const auto flags_it = payload.find("flags");
        if ((flags_it != payload.end()) && flags_it->is_array()) {
            uint64_t flag_bits = 0;
            for (const nlohmann::json& flag_name : *flags_it) {
                if (flag_name.is_string()) {
                    flag_bits |= erhe::gltf::persistent_item_flag_from_name(flag_name.get<std::string>());
                }
            }
            joint.flag_bits = flag_bits;
        }
        const auto properties_it = payload.find("properties");
        if ((properties_it != payload.end()) && properties_it->is_object()) {
            for (const auto& [property_name, value] : properties_it->items()) {
                if (value.is_string()) {
                    joint.properties.emplace_back(property_name, value.get<std::string>());
                }
            }
        }
        joints.emplace(gltf_data.nodes[i].get(), std::move(joint));
    }
    return joints;
}

namespace {

void import_collections(const erhe::gltf::Gltf_data& gltf_data)
{
    const std::string* extension_json = find_extension(gltf_data.asset_extensions, "ERHE_collections");
    if (extension_json == nullptr) {
        return;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_collections", "asset");
    const auto collections_it = payload.find("collections");
    if ((collections_it == payload.end()) || !collections_it->is_array()) {
        return;
    }
    for (const nlohmann::json& collection : *collections_it) {
        if (!collection.is_object() || !collection.contains("name") || !collection["name"].is_string()) {
            continue;
        }
        const std::string name = collection["name"].get<std::string>();
        const auto items_it = collection.find("items");
        if ((items_it == collection.end()) || !items_it->is_array()) {
            continue;
        }
        for (const nlohmann::json& item : *items_it) {
            if (!item.is_number_unsigned()) {
                continue;
            }
            const std::size_t node_index = item.get<std::size_t>();
            if ((node_index >= gltf_data.nodes.size()) || !gltf_data.nodes[node_index]) {
                log_parsers->warn("glTF editor state: collection '{}' references node index {} out of range - skipped", name, node_index);
                continue;
            }
            gltf_data.nodes[node_index]->add_tag(name);
        }
    }
}

// Resolve (creating as needed) the folder scope for a slash-separated path
// relative to the given scope, so the saved folder hierarchy is reconstructed
// instead of flattened (doc/editor/content_library_folders.md D2: a folder is a
// Scope).
[[nodiscard]] auto resolve_library_folder(
    const std::shared_ptr<erhe::Scope>& root,
    const std::string&                  folder_path
) -> std::shared_ptr<erhe::Scope>
{
    std::shared_ptr<erhe::Scope> current = root;
    std::size_t start = 0;
    while (current && (start < folder_path.size())) {
        const std::size_t slash = folder_path.find('/', start);
        const std::string name  = (slash == std::string::npos)
            ? folder_path.substr(start)
            : folder_path.substr(start, slash - start);
        start = (slash == std::string::npos) ? folder_path.size() : slash + 1;
        if (name.empty()) {
            continue;
        }
        std::shared_ptr<erhe::Scope> found{};
        for (const std::shared_ptr<erhe::Hierarchy>& child : current->get_children()) {
            const std::shared_ptr<erhe::Scope> child_scope = std::dynamic_pointer_cast<erhe::Scope>(child);
            if (child_scope && (child_scope->get_name() == name)) {
                found = child_scope;
                break;
            }
        }
        if (!found) {
            found = std::make_shared<erhe::Scope>(name);
            found->enable_flag_bits(erhe::Item_flags::show_in_ui);
            found->set_parent(current);
        }
        current = found;
    }
    return current;
}

void import_brushes(
    App_context&                             context,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Content_library>&  content_library,
    const std::string&                       gltf_path_str,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::string* extension_json = find_extension(gltf_data.asset_extensions, "ERHE_brushes");
    if (extension_json == nullptr) {
        return;
    }
    if (!content_library) {
        return;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_brushes", "asset");
    const auto brushes_it = payload.find("brushes");
    if ((brushes_it == payload.end()) || !brushes_it->is_array()) {
        return;
    }

    const erhe::primitive::Build_info brush_build_info{
        .primitive_types = {
            .fill_triangles          = true,
            .fill_triangles_expanded = true,
            .edge_lines              = true,
            .corner_points           = true,
            .centroid_points         = true,
        },
        .buffer_info = context.mesh_memory->make_primitive_buffer_info()
    };

    int brush_index = 0;
    for (const nlohmann::json& entry : *brushes_it) {
        ++brush_index;
        if (!entry.is_object() || !entry.contains("mesh") || !entry["mesh"].is_number_unsigned()) {
            log_parsers->warn("glTF editor state: ERHE_brushes entry {} has no mesh index - skipped", brush_index - 1);
            continue;
        }
        const std::string name       = get_json_string(entry, "name", fmt::format("Brush {}", brush_index - 1));
        const std::size_t mesh_index = entry["mesh"].get<std::size_t>();
        if ((mesh_index >= gltf_data.meshes.size()) || !gltf_data.meshes[mesh_index]) {
            log_parsers->warn("glTF editor state: brush '{}' references mesh index {} out of range - skipped", name, mesh_index);
            continue;
        }

        // Brush geometry: the first geometry-carrying primitive of the
        // referenced (node-unreferenced) glTF mesh, restored bit-exact
        // through ERHE_geometry.
        std::shared_ptr<erhe::geometry::Geometry> geometry{};
        for (const erhe::scene::Mesh_primitive& mesh_primitive : gltf_data.meshes[mesh_index]->get_primitives()) {
            if (mesh_primitive.primitive && mesh_primitive.primitive->render_shape) {
                geometry = mesh_primitive.primitive->render_shape->get_geometry();
                if (geometry) {
                    break;
                }
            }
        }
        if (!geometry) {
            log_parsers->warn("glTF editor state: brush '{}' mesh {} carries no geometry (ERHE_geometry missing?) - skipped", name, mesh_index);
            continue;
        }
        // Geometry restored from the ERHE_geometry dump already carries
        // edges (and every other attribute) byte-exact - reprocessing would
        // overwrite it. Process only when edges are genuinely missing.
        if (geometry->get_mesh().edges.nb() == 0) {
            geometry->process({.flags =
                erhe::geometry::Geometry::process_flag_connect                       |
                erhe::geometry::Geometry::process_flag_build_edges                   |
                erhe::geometry::Geometry::process_flag_compute_facet_centroids       |
                erhe::geometry::Geometry::process_flag_compute_smooth_vertex_normals |
                erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
            });
        }

        std::shared_ptr<erhe::primitive::Material> material{};
        if (entry.contains("material") && entry["material"].is_number_unsigned()) {
            const std::size_t material_index = entry["material"].get<std::size_t>();
            if (material_index < gltf_data.materials.size()) {
                material = gltf_data.materials[material_index];
            } else {
                log_parsers->warn("glTF editor state: brush '{}' references material index {} out of range - reference dropped", name, material_index);
            }
        }

        const Brush_data create_info{
            .context      = context,
            .name         = name,
            .build_info   = brush_build_info,
            .normal_style = normal_style_from_name(get_json_string(entry, "normal_style", "corner_normals")),
            .geometry     = geometry,
            .density      = static_cast<float>(get_json_number(entry, "density", 1.0)),
        };
        const std::shared_ptr<Brush> brush = std::make_shared<Brush>(create_info);
        if (material) {
            brush->set_material(material);
        }
        erhe::gltf::apply_item_user_flags(*brush, read_user_flags(entry));
        // folder_path is read from older files only; the writer places
        // brushes through ERHE_scene library_folders (D5).
        const std::string folder_path = get_json_string(entry, "folder_path");
        const std::shared_ptr<erhe::Scope> folder = folder_path.empty()
            ? std::shared_ptr<erhe::Scope>{}
            : resolve_library_folder(content_library->get_scope(editor::Editor_item_types::brush), folder_path);
        operations.push_back(
            make_library_attach_operation(
                context,
                content_library,
                brush,
                Gltf_source_reference{
                    .gltf_path  = gltf_path_str,
                    .item_name  = name,
                    .item_index = brush_index - 1,
                    .item_type  = "brush",
                },
                std::shared_ptr<erhe::gltf::Gltf_image_source>{},
                std::optional<Asset_key>{},
                folder
            )
        );
    }
}

void import_node_graphs(
    App_context&                             context,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Content_library>&  content_library,
    const std::string&                       gltf_path_str,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::string* extension_json = find_extension(gltf_data.asset_extensions, "ERHE_node_graphs");
    if (extension_json == nullptr) {
        return;
    }
    if (!content_library) {
        return;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_node_graphs", "asset");
    if (payload.is_null()) {
        return;
    }

    // Graph assets: created directly, added through undoable attach
    // operations. Graphs load born-dirty; the first background evaluation
    // re-bakes and pushes to the re-attached bindings.
    std::vector<std::shared_ptr<Graph_texture>> graph_textures;
    const auto graph_textures_it = payload.find("graph_textures");
    if ((graph_textures_it != payload.end()) && graph_textures_it->is_array()) {
        int index = 0;
        for (const nlohmann::json& entry : *graph_textures_it) {
            if (!entry.is_object() || !entry.contains("graph") || !entry["graph"].is_object()) {
                continue;
            }
            const std::string name = get_json_string(entry, "name", fmt::format("Graph Texture {}", index));
            const std::shared_ptr<Graph_texture> graph_texture = std::make_shared<Graph_texture>(name);
            if (!read_graph_texture_graph(*graph_texture, entry["graph"], context)) {
                log_parsers->warn("glTF editor state: Graph Texture '{}' graph failed to load", name);
            }
            graph_texture->on_loaded(); // doc/editor/graph_texture.md "Stored bakes"
            erhe::gltf::apply_item_user_flags(*graph_texture, read_user_flags(entry));
            graph_textures.push_back(graph_texture);
            operations.push_back(
                make_library_attach_operation(
                    context,
                    content_library,
                    graph_texture,
                    Gltf_source_reference{
                        .gltf_path  = gltf_path_str,
                        .item_name  = name,
                        .item_index = index,
                        .item_type  = "graph_texture",
                    }
                )
            );
            ++index;
        }
    }

    std::vector<std::shared_ptr<Graph_mesh>> graph_meshes;
    const auto graph_meshes_it = payload.find("graph_meshes");
    if ((graph_meshes_it != payload.end()) && graph_meshes_it->is_array()) {
        int index = 0;
        for (const nlohmann::json& entry : *graph_meshes_it) {
            if (!entry.is_object() || !entry.contains("graph") || !entry["graph"].is_object()) {
                continue;
            }
            const std::string name = get_json_string(entry, "name", fmt::format("Graph Mesh {}", index));
            const std::shared_ptr<Graph_mesh> graph_mesh = std::make_shared<Graph_mesh>(name);
            if (!read_graph_mesh_graph(*graph_mesh, entry["graph"], context)) {
                log_parsers->warn("glTF editor state: Graph Mesh '{}' graph failed to load", name);
            }
            erhe::gltf::apply_item_user_flags(*graph_mesh, read_user_flags(entry));
            graph_meshes.push_back(graph_mesh);
            operations.push_back(
                make_library_attach_operation(
                    context,
                    content_library,
                    graph_mesh,
                    Gltf_source_reference{
                        .gltf_path  = gltf_path_str,
                        .item_name  = name,
                        .item_index = index,
                        .item_type  = "graph_mesh",
                    }
                )
            );
            ++index;
        }
    }

    // Material slot bindings: mutate the freshly parsed materials directly
    // (they enter / leave the library with their own attach operations).
    const auto material_bindings_it = payload.find("material_bindings");
    if ((material_bindings_it != payload.end()) && material_bindings_it->is_array()) {
        for (const nlohmann::json& binding : *material_bindings_it) {
            if (!binding.is_object() || !binding.contains("material") || !binding["material"].is_number_unsigned()) {
                continue;
            }
            const std::size_t material_index     = binding["material"].get<std::size_t>();
            const std::string slot               = get_json_string(binding, "slot");
            const std::string graph_texture_name = get_json_string(binding, "graph_texture");
            std::shared_ptr<erhe::primitive::Material> material{};
            if (material_index < gltf_data.materials.size()) {
                material = gltf_data.materials[material_index];
            }
            std::shared_ptr<Graph_texture> graph_texture{};
            for (const std::shared_ptr<Graph_texture>& candidate : graph_textures) {
                if (candidate->get_name() == graph_texture_name) {
                    graph_texture = candidate;
                    break;
                }
            }
            if (!material || !graph_texture) {
                log_parsers->warn("glTF editor state: texture source binding {}.{} -> '{}' not resolved", material_index, slot, graph_texture_name);
                continue;
            }
            const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
            const erhe::primitive::Material_texture_sampler*  sampler  = nullptr;
            if      (slot == "base_color")         sampler = &samplers.base_color;
            else if (slot == "metallic_roughness") sampler = &samplers.metallic_roughness;
            else if (slot == "normal")             sampler = &samplers.normal;
            else if (slot == "occlusion")          sampler = &samplers.occlusion;
            else if (slot == "emissive")           sampler = &samplers.emissive;
            else if (slot == "detail_blend")       sampler = &samplers.detail_blend;
            if (sampler != nullptr) {
                material->set_slot_texture(*sampler, graph_texture);
                // Sampler state (wrap / filters): graph-texture slots export
                // no glTF texture, so this is the only carrier - without it
                // a wrap=repeat slot reloads as the clamp fallback.
                if (binding.contains("wrap")) {
                    const auto parse_address_mode = [](const nlohmann::json& value) -> erhe::graphics::Sampler_address_mode {
                        const std::string s = value.is_string() ? value.get<std::string>() : std::string{};
                        if (s == "repeat")          return erhe::graphics::Sampler_address_mode::repeat;
                        if (s == "mirrored_repeat") return erhe::graphics::Sampler_address_mode::mirrored_repeat;
                        return erhe::graphics::Sampler_address_mode::clamp_to_edge;
                    };
                    const auto parse_filter = [](const nlohmann::json& parent, const char* key) -> erhe::graphics::Filter {
                        return (parent.value(key, std::string{"linear"}) == "nearest")
                            ? erhe::graphics::Filter::nearest
                            : erhe::graphics::Filter::linear;
                    };
                    erhe::primitive::Material_sampler_state state{
                        .min_filter  = parse_filter(binding, "min_filter"),
                        .mag_filter  = parse_filter(binding, "mag_filter"),
                        .mipmap_mode = erhe::graphics::Sampler_mipmap_mode::linear // a graph bake has a mip chain
                    };
                    const nlohmann::json& wrap = binding["wrap"];
                    if (wrap.is_array() && (wrap.size() == 2)) {
                        state.wrap_u = parse_address_mode(wrap[0]);
                        state.wrap_v = parse_address_mode(wrap[1]);
                    }
                    material->set_slot_sampler(*sampler, state);
                }
            } else {
                log_parsers->warn("glTF editor state: texture source binding has unknown slot '{}'", slot);
            }
        }
    }

    // Node bindings: the Geometry_graph_mesh.graph_mesh value of each bound
    // node, written directly (the node enters the scene with the node insert
    // operation). A loaded graph is born dirty, so nothing is applied here -
    // the first evaluation pushes the baked products.
    const auto node_bindings_it = payload.find("node_bindings");
    if ((node_bindings_it != payload.end()) && node_bindings_it->is_array()) {
        for (const nlohmann::json& binding : *node_bindings_it) {
            if (!binding.is_object() || !binding.contains("node") || !binding["node"].is_number_unsigned()) {
                continue;
            }
            const std::size_t node_index      = binding["node"].get<std::size_t>();
            const std::string graph_mesh_name = get_json_string(binding, "graph_mesh");
            std::shared_ptr<Graph_mesh> graph_mesh{};
            for (const std::shared_ptr<Graph_mesh>& candidate : graph_meshes) {
                if (candidate->get_name() == graph_mesh_name) {
                    graph_mesh = candidate;
                    break;
                }
            }
            if ((node_index >= gltf_data.nodes.size()) || !gltf_data.nodes[node_index] || !graph_mesh) {
                log_parsers->warn("glTF editor state: graph mesh binding node {} -> '{}' not resolved", node_index, graph_mesh_name);
                continue;
            }
            set_geometry_graph_mesh(*gltf_data.nodes[node_index].get(), graph_mesh);
        }
    }
}

// One saved library folder (ERHE_scene library_folders,
// doc/editor/content_library_folders.md D5).
class Library_folder_record
{
public:
    std::string                                      path{};       // category-rooted, "Materials/Metals"
    std::vector<std::pair<std::string, std::string>> properties{}; // local values, name -> text
    std::vector<std::string>                         items{};      // names of the entries directly in the folder
    std::string                                      style{};      // the style item the folder uses, by name (empty: none)
    std::vector<std::string>                         user_flags{};
};

// The style item of that name in the library's Styles folder, or null.
// A saved style name is the style's reference path ("Styles/Brushed metal",
// the form every object reference is written in since the styles became
// prims of the library's Styles scope); a file written before that carries
// the bare name, and both resolve here.
[[nodiscard]] auto find_style_by_name(const Content_library& content_library, const std::string& name) -> std::shared_ptr<Style>
{
    for (const std::shared_ptr<Style>& style : content_library.get_all<Style>()) {
        if (style && ((style->get_reference_path() == name) || (style->get_name() == name))) {
            return style;
        }
    }
    return {};
}

// Recreates the saved folder scopes, applies their local property values and
// places the named resources under them (D6). Runs after every attach
// operation of the same import AND after the imported nodes enter the scene,
// because a saved path may name any prim of the tree (C5). Properties apply
// only to scopes this operation creates: an existing prim of the same path
// (an import into a scene that already has it) keeps its values, and its flags
// unless the scene is the file's own (Library_folder_scene::file). Undo moves
// the resources back and removes the created scopes.
class Content_library_folders_operation : public Operation
{
public:
    Content_library_folders_operation(
        std::shared_ptr<Scene_root>        scene_root,
        std::vector<Library_folder_record> folders,
        const Library_folder_scene         folder_scene
    )
        : m_scene_root  {std::move(scene_root)}
        , m_folders     {std::move(folders)}
        , m_folder_scene{folder_scene}
    {
        set_description(fmt::format("[{}] Content_library_folders ({} folders)", get_serial(), m_folders.size()));
    }

    void execute(App_context&) override
    {
        const std::shared_ptr<Content_library> content_library = m_scene_root->get_content_library();
        if (!content_library) {
            return;
        }
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        m_created_folders.clear();
        m_moves.clear();
        for (const Library_folder_record& record : m_folders) {
            std::shared_ptr<erhe::Hierarchy> destination{};
            bool created = false;
            resolve_destination(*content_library, record.path, destination, created);
            if (!destination) {
                log_parsers->warn("glTF editor state: library folder '{}' names no prim of the scene - dropped", record.path);
                continue;
            }
            if (created) {
                for (const std::pair<std::string, std::string>& property : record.properties) {
                    erhe::gltf::apply_item_local_property(*destination, property.first, property.second);
                }
                if (!record.style.empty()) {
                    const std::shared_ptr<Style> style = find_style_by_name(*content_library, record.style);
                    if (style) {
                        destination->set_style(style);
                    } else {
                        log_parsers->warn("glTF editor state: library folder '{}' names style '{}', which the scene does not hold", record.path, record.style);
                    }
                }
            } else if (!record.properties.empty()) {
                log_parsers->info("glTF editor state: library folder '{}' exists - its saved property values are not applied", record.path);
            }
            for (const std::string& item_name : record.items) {
                place_item(*content_library, destination, record.path, item_name);
            }
            if (created || (m_folder_scene == Library_folder_scene::file)) {
                erhe::gltf::apply_item_user_flags(*destination, record.user_flags);
            }
        }
    }

    void undo(App_context&) override
    {
        const std::shared_ptr<Content_library> content_library = m_scene_root->get_content_library();
        if (!content_library) {
            return;
        }
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};
        for (auto it = m_moves.rbegin(); it != m_moves.rend(); ++it) {
            it->node->set_parent(it->before_parent, it->before_index);
        }
        m_moves.clear();
        for (auto it = m_created_folders.rbegin(); it != m_created_folders.rend(); ++it) {
            if (!(*it)->get_children().empty()) {
                continue; // what a later operation placed here is not ours to take away
            }
            (*it)->set_parent(std::shared_ptr<erhe::Hierarchy>{});
        }
        m_created_folders.clear();
    }

private:
    class Move
    {
    public:
        std::shared_ptr<erhe::Hierarchy> node;
        std::shared_ptr<erhe::Hierarchy> before_parent;
        std::size_t                      before_index;
    };

    // A path whose first component names a resource kind's scope is a scope
    // path: the kind scope is taken (created when the scene has none yet) and
    // every missing scope below it is created, and every scope this call
    // creates - the kind scope included - is recorded for undo. Any other
    // path names a prim of the scene tree and is resolved against it - never
    // created, because a node the file did not carry is not this operation's
    // to invent. out_created is true when the last component was created by
    // this call.
    void resolve_destination(
        Content_library&                  content_library,
        const std::string&                path,
        std::shared_ptr<erhe::Hierarchy>& out_destination,
        bool&                             out_created
    )
    {
        out_destination.reset();
        out_created = false;
        const std::size_t first_slash = path.find('/');
        const std::string first_name  = (first_slash == std::string::npos) ? path : path.substr(0, first_slash);
        if (first_name.empty()) {
            return;
        }
        uint64_t kind_type_bit = 0;
        for (const uint64_t candidate : Content_library::get_kind_type_bits()) {
            if (Content_library::get_kind_scope_name(candidate) == first_name) {
                kind_type_bit = candidate;
                break;
            }
        }
        if (kind_type_bit == 0) {
            const std::shared_ptr<erhe::scene::Node> root_node = m_scene_root->get_scene().get_root_node();
            if (!root_node) {
                return;
            }
            erhe::Hierarchy* const found = erhe::find_by_path(*root_node, path);
            if (found != nullptr) {
                out_destination = found->shared_hierarchy_from_this();
            }
            return;
        }
        // The kind scope is lazy (U4): when the scene has none standing, this
        // operation is the one that brings it in and must take it back out on
        // undo, exactly as it does for the folders below it.
        const std::shared_ptr<erhe::Scope> found_scope = content_library.get_existing_scope(kind_type_bit);
        const bool placed_here = !found_scope || !found_scope->get_parent().lock();
        const std::shared_ptr<erhe::Scope> kind_scope = content_library.get_scope(kind_type_bit);
        if (!kind_scope) {
            return;
        }
        if (placed_here) {
            m_created_folders.push_back(kind_scope);
            out_created = true;
        }
        std::shared_ptr<erhe::Hierarchy> current = kind_scope;
        std::size_t start = (first_slash == std::string::npos) ? path.size() : first_slash + 1;
        while (current && (start < path.size())) {
            const std::size_t slash = path.find('/', start);
            const std::string name  = (slash == std::string::npos) ? path.substr(start) : path.substr(start, slash - start);
            start = (slash == std::string::npos) ? path.size() : slash + 1;
            if (name.empty()) {
                continue;
            }
            std::shared_ptr<erhe::Scope> found{};
            for (const std::shared_ptr<erhe::Hierarchy>& child : current->get_children()) {
                const std::shared_ptr<erhe::Scope> child_scope = std::dynamic_pointer_cast<erhe::Scope>(child);
                if (child_scope && (child_scope->get_name() == name)) {
                    found = child_scope;
                    break;
                }
            }
            out_created = false;
            if (!found) {
                found = std::make_shared<erhe::Scope>(name);
                found->enable_flag_bits(erhe::Item_flags::show_in_ui);
                found->set_parent(current);
                m_created_folders.push_back(found);
                out_created = true;
            }
            current = found;
        }
        out_destination = current;
    }

    void place_item(
        Content_library&                        content_library,
        const std::shared_ptr<erhe::Hierarchy>& destination,
        const std::string&                      folder_path,
        const std::string&                      item_name
    )
    {
        std::shared_ptr<erhe::Hierarchy> found{};
        std::size_t                      match_count = 0;
        for (const uint64_t kind_type_bit : Content_library::get_kind_type_bits()) {
            for (const std::shared_ptr<erhe::Item_base>& item : content_library.get_all_of_kind(kind_type_bit)) {
                if (item && (item->get_name() == item_name)) {
                    if (!found) {
                        found = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
                    }
                    ++match_count;
                }
            }
        }
        if (!found) {
            log_parsers->warn("glTF editor state: library folder '{}' lists '{}', which the scene does not hold - not placed", folder_path, item_name);
            return;
        }
        if (match_count > 1) {
            log_parsers->warn("glTF editor state: library folder '{}' lists '{}', which matches {} resources - the first is placed", folder_path, item_name, match_count);
        }
        const std::shared_ptr<erhe::Hierarchy> before_parent = found->get_parent().lock();
        if (before_parent == destination) {
            return;
        }
        m_moves.push_back(Move{.node = found, .before_parent = before_parent, .before_index = found->get_index_in_parent()});
        found->set_parent(destination);
    }

    std::shared_ptr<Scene_root>               m_scene_root;
    std::vector<Library_folder_record>        m_folders;
    Library_folder_scene                      m_folder_scene;
    std::vector<std::shared_ptr<erhe::Scope>> m_created_folders;
    std::vector<Move>                         m_moves;
};

} // anonymous namespace

void append_library_folders_operation(
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Scene_root>&       scene_root,
    const Library_folder_scene               folder_scene,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::string* extension_json = find_extension(gltf_data.scene_extensions, "ERHE_scene");
    if ((extension_json == nullptr) || !scene_root || !scene_root->get_content_library()) {
        return;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_scene", "scene");
    if (payload.is_null()) {
        return;
    }
    const auto folders_it = payload.find("library_folders");
    if ((folders_it == payload.end()) || !folders_it->is_array()) {
        return;
    }
    std::vector<Library_folder_record> records;
    for (const nlohmann::json& entry : *folders_it) {
        if (!entry.is_object() || !entry.contains("path") || !entry["path"].is_string()) {
            log_parsers->warn("glTF editor state: library_folders entry without a path - skipped");
            continue;
        }
        Library_folder_record record{.path = entry["path"].get<std::string>()};
        const auto properties_it = entry.find("properties");
        if ((properties_it != entry.end()) && properties_it->is_object()) {
            for (const auto& [name, value] : properties_it->items()) {
                if (value.is_string()) {
                    record.properties.emplace_back(name, value.get<std::string>());
                }
            }
        }
        const auto items_it = entry.find("items");
        if ((items_it != entry.end()) && items_it->is_array()) {
            for (const nlohmann::json& item : *items_it) {
                if (item.is_string()) {
                    record.items.push_back(item.get<std::string>());
                }
            }
        }
        record.style      = get_json_string(entry, "style");
        record.user_flags = read_user_flags(entry);
        records.push_back(std::move(record));
    }
    if (records.empty()) {
        return;
    }
    operations.push_back(std::make_shared<Content_library_folders_operation>(scene_root, std::move(records), folder_scene));
}

void apply_scene_item_style(
    const std::shared_ptr<Content_library>& content_library,
    erhe::Item_base&                        scene_item,
    const std::string&                      style_name
)
{
    if (style_name.empty() || !content_library) {
        return;
    }
    const std::shared_ptr<Style> style = find_style_by_name(*content_library, style_name);
    if (!style) {
        log_parsers->warn("scene state: the scene names style '{}', which the scene does not hold", style_name);
        return;
    }
    if (!scene_item.set_style(style)) {
        log_parsers->warn("scene state: the scene cannot use style '{}'", style_name);
    }
}

namespace {

// Assigns a material's ERHE_material style by name at execute time, when
// the style items of the same import exist (doc/editor/style_library.md D4).
// Assigns the style item of the named style to an item (a material from
// ERHE_material.style, a node from ERHE_node.style) once the styles exist.
class Item_style_by_name_operation : public Operation
{
public:
    Item_style_by_name_operation(std::shared_ptr<Content_library> content_library, std::shared_ptr<erhe::Item_base> item, std::string style_name)
        : m_content_library{std::move(content_library)}
        , m_item           {std::move(item)}
        , m_style_name     {std::move(style_name)}
    {
        set_description(fmt::format("[{}] {} '{}' style '{}'", get_serial(), m_item->get_type_name(), m_item->get_name(), m_style_name));
    }

    void execute(App_context&) override
    {
        m_before = m_item->get_style();
        const std::shared_ptr<Style> style = find_style_by_name(*m_content_library, m_style_name);
        if (!style) {
            log_parsers->warn("glTF editor state: {} '{}' names style '{}', which the scene does not hold", m_item->get_type_name(), m_item->get_name(), m_style_name);
            return;
        }
        if (!m_item->set_style(style)) {
            log_parsers->warn("glTF editor state: {} '{}' cannot use style '{}'", m_item->get_type_name(), m_item->get_name(), m_style_name);
        }
    }

    void undo(App_context&) override
    {
        m_item->set_style(m_before);
    }

private:
    std::shared_ptr<Content_library>                         m_content_library;
    std::shared_ptr<erhe::Item_base>                         m_item;
    std::string                                              m_style_name;
    std::shared_ptr<const erhe::property::Dependency_object> m_before;
};

// ERHE_scene styles (doc/editor/style_library.md D4): one attach operation per
// style item, run before anything that names a style, then one assignment
// operation per style that uses a style itself.
void import_styles(
    App_context&                             context,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Content_library>&  content_library,
    const std::string&                       gltf_path_str,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::string* extension_json = find_extension(gltf_data.scene_extensions, "ERHE_scene");
    if ((extension_json == nullptr) || !content_library) {
        return;
    }
    const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_scene", "scene");
    if (payload.is_null()) {
        return;
    }
    const auto styles_it = payload.find("styles");
    if ((styles_it == payload.end()) || !styles_it->is_array()) {
        return;
    }
    class Style_assignment
    {
    public:
        std::shared_ptr<Style> style;
        std::string            style_name;
    };
    std::vector<Style_assignment> style_assignments;
    std::size_t style_index = 0;
    for (const nlohmann::json& entry : *styles_it) {
        ++style_index;
        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) {
            log_parsers->warn("glTF editor state: styles entry {} without name - skipped", style_index);
            continue;
        }
        const std::string name = entry["name"].get<std::string>();
        std::shared_ptr<Style> style = std::make_shared<Style>(name);
        const auto properties_it = entry.find("properties");
        if ((properties_it != entry.end()) && properties_it->is_object()) {
            for (const auto& [property_name, value] : properties_it->items()) {
                if (value.is_string()) {
                    erhe::gltf::apply_item_local_property(*style, property_name, value.get<std::string>());
                }
            }
        }
        erhe::gltf::apply_item_user_flags(*style, read_user_flags(entry));
        operations.push_back(
            make_library_attach_operation(
                context,
                content_library,
                style,
                Gltf_source_reference{
                    .gltf_path  = gltf_path_str,
                    .item_name  = name,
                    .item_index = static_cast<int>(style_index - 1),
                    .item_type  = "style",
                }
            )
        );
        // A style entry may name the style that style uses itself (D25 style
        // chain). The assignment is by name, after every style of the array
        // exists, so the order inside the array does not matter.
        if (const auto style_it = entry.find("style"); (style_it != entry.end()) && style_it->is_string()) {
            style_assignments.push_back(Style_assignment{.style = style, .style_name = style_it->get<std::string>()});
        }
    }
    for (const Style_assignment& assignment : style_assignments) {
        operations.push_back(std::make_shared<Item_style_by_name_operation>(content_library, assignment.style, assignment.style_name));
    }
}


// An object-reference local value of a "properties" map that named an
// item the parse could not resolve (Gltf_data::unresolved_object_properties):
// resolved by name in the scene at execute time, when the items the import's
// earlier operations create (physics materials, filters, styles) exist and
// the imported nodes are in the scene; the local value set is undoable. A
// reference the file also carries as an ERHE_node "property_node_refs" glTF
// node index is resolved by the parse instead and never reaches here.
class Item_object_property_by_name_operation : public Operation
{
public:
    Item_object_property_by_name_operation(std::shared_ptr<Scene_root> scene_root, erhe::gltf::Unresolved_object_property entry)
        : m_scene_root{std::move(scene_root)}
        , m_entry     {std::move(entry)}
    {
        set_description(fmt::format("[{}] {} '{}' {} = '{}'", get_serial(), m_entry.item->get_type_name(), m_entry.item->get_name(), m_entry.property_name, m_entry.text));
    }

    void execute(App_context&) override
    {
        const erhe::property::Dependency_property* property = erhe::property::Property_registry::get().find_for_object(*m_entry.item, m_entry.property_name);
        if (property == nullptr) {
            return;
        }
        m_property = property;
        m_before   = m_entry.item->read_local_state(*property);
        const std::shared_ptr<erhe::Item_base> referenced = find_item_in_scene_by_reference(*m_scene_root, m_entry.text);
        if (!referenced) {
            log_parsers->warn("glTF: {} '{}' property '{}' names '{}', which the scene does not hold", m_entry.item->get_type_name(), m_entry.item->get_name(), m_entry.property_name, m_entry.text);
            return;
        }
        if (!m_entry.item->set_value(*property, erhe::property::make_object_reference(property->get_type(), referenced))) {
            log_parsers->warn("glTF: {} '{}' property '{}' cannot reference '{}'", m_entry.item->get_type_name(), m_entry.item->get_name(), m_entry.property_name, m_entry.text);
        }
    }

    void undo(App_context&) override
    {
        if (m_property != nullptr) {
            static_cast<void>(m_entry.item->apply_local_state(*m_property, m_before));
        }
    }

private:
    std::shared_ptr<Scene_root>                  m_scene_root;
    erhe::gltf::Unresolved_object_property       m_entry;
    const erhe::property::Dependency_property*   m_property{nullptr};
    std::optional<erhe::property::Local_state>   m_before;
};

// Gives the animations of one file the channels whose targets the parse could not resolve.
class Animation_channel_resolve_operation : public Operation
{
public:
    Animation_channel_resolve_operation(std::shared_ptr<Scene_root> scene_root, std::vector<erhe::gltf::Unresolved_animation_channel> entries)
        : m_scene_root{std::move(scene_root)}
        , m_entries   {std::move(entries)}
    {
        set_description(fmt::format("[{}] Resolve {} animation channel targets", get_serial(), m_entries.size()));
    }

    void execute(App_context&) override
    {
        m_made_count.assign(m_entries.size(), 0);
        Lost_animation_channels lost;
        for (std::size_t i = 0, end = m_entries.size(); i < end; ++i) {
            const erhe::gltf::Unresolved_animation_channel& entry = m_entries[i];
            const bool is_scene = (entry.target_kind == erhe::gltf::Animation_target_kind::scene);
            const std::shared_ptr<erhe::Item_base> target = is_scene
                ? std::static_pointer_cast<erhe::Item_base>(m_scene_root->get_scene_item())
                : find_item_in_scene_by_reference(*m_scene_root, entry.target_path);
            const std::string refusal = target
                ? erhe::gltf::append_property_channel(*entry.animation, target, entry.property_name, entry.sampler_index)
                : std::string{"the scene holds no such item"};
            if (refusal.empty()) {
                m_made_count[i] = 1;
                entry.animation->notify_keyframes_changed();
                continue;
            }
            lost.add(entry, is_scene ? m_scene_root->get_name() : entry.target_path, refusal);
        }
        for (const std::string& warning : lost.get_warnings()) {
            log_parsers->warn("{}", warning);
        }
        for (const erhe::gltf::Unresolved_animation_channel& entry : m_entries) {
            entry.animation->report_refused_channels();
        }
        m_scene_root->get_scene_exclusivity().mark_stale();
    }

    void undo(App_context&) override
    {
        for (std::size_t i = m_entries.size(); i > 0; --i) {
            if (m_made_count[i - 1] != 0) {
                m_entries[i - 1].animation->channels.pop_back();
                m_entries[i - 1].animation->notify_keyframes_changed();
            }
        }
        m_scene_root->get_scene_exclusivity().mark_stale();
    }

    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override
    {
        for (const erhe::gltf::Unresolved_animation_channel& entry : m_entries) {
            out_items.insert(entry.animation.get());
        }
    }

private:
    std::shared_ptr<Scene_root>                           m_scene_root;
    std::vector<erhe::gltf::Unresolved_animation_channel> m_entries;
    std::vector<std::size_t>                              m_made_count; // per entry, the channels execute() appended
};

// Arranges a loaded sequence once; after an undo it still has its clips.
class Sequence_arrangement_operation : public Operation
{
public:
    explicit Sequence_arrangement_operation(erhe::scene::Loaded_animation_sequence loaded)
        : m_loaded{std::move(loaded)}
    {
        set_description(fmt::format("[{}] Arrange the loaded sequence '{}'", get_serial(), m_loaded.sequence->get_name()));
    }

    void execute(App_context&) override
    {
        if (!m_is_arranged) {
            accept_loaded_arrangement(m_loaded);
            m_is_arranged = true;
        }
    }

    void undo(App_context&) override
    {
    }

    void collect_item_references(std::unordered_set<const erhe::Item_base*>& out_items) const override
    {
        out_items.insert(m_loaded.sequence.get());
    }

private:
    erhe::scene::Loaded_animation_sequence m_loaded;
    bool                                   m_is_arranged{false};
};

void import_material_styles(
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Content_library>&  content_library,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    if (!content_library) {
        return;
    }
    for (std::size_t i = 0; (i < gltf_data.material_style_names.size()) && (i < gltf_data.materials.size()); ++i) {
        const std::string& style_name = gltf_data.material_style_names[i];
        if (style_name.empty() || !gltf_data.materials[i]) {
            continue;
        }
        operations.push_back(std::make_shared<Item_style_by_name_operation>(content_library, gltf_data.materials[i], style_name));
    }
}

// ERHE_node.style (doc/editor/style_library.md D4): the node's style item by name.
void import_node_styles(
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Content_library>&  content_library,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    if (!content_library) {
        return;
    }
    for (std::size_t i = 0, end = gltf_data.node_extensions.size(); i < end; ++i) {
        if ((i >= gltf_data.nodes.size()) || !gltf_data.nodes[i]) {
            continue;
        }
        const std::string* extension_json = find_extension(gltf_data.node_extensions[i], "ERHE_node");
        if (extension_json == nullptr) {
            continue;
        }
        const nlohmann::json payload = parse_extension_object(*extension_json, "ERHE_node", gltf_data.nodes[i]->get_name());
        if (!payload.is_object()) {
            continue;
        }
        const std::string style_name = get_json_string(payload, "style");
        if (style_name.empty()) {
            continue;
        }
        operations.push_back(std::make_shared<Item_style_by_name_operation>(content_library, gltf_data.nodes[i], style_name));
    }
}

} // anonymous namespace

void import_gltf_editor_state(
    App_context&                             context,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Scene_root>&       scene_root,
    const std::filesystem::path&             path,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
    const std::string gltf_path_str = path.generic_string();

    import_collections(gltf_data);
    // Styles first: the material and folder assignments below name them.
    import_styles(context, gltf_data, content_library, gltf_path_str, operations);
    import_brushes(context, gltf_data, content_library, gltf_path_str, operations);
    import_node_graphs(context, gltf_data, content_library, gltf_path_str, operations);
    import_material_styles(gltf_data, content_library, operations);
    import_node_styles(gltf_data, content_library, operations);
}

void open_gltf_schematic(App_context& context, const erhe::gltf::Gltf_data& gltf_data, Scene_root& scene_root)
{
    const std::string* const extension_json = find_extension(gltf_data.asset_extensions, "ERHE_node_graphs");
    if (extension_json == nullptr) {
        return;
    }
    const nlohmann::json payload   = parse_extension_object(*extension_json, "ERHE_node_graphs", "asset");
    const auto           schematic = payload.find("schematic");
    if ((schematic != payload.end()) && !scene_root.get_schematic(context).read_graph(*schematic)) {
        log_parsers->warn("glTF editor state: the schematic of '{}' failed to load", scene_root.get_name());
    }
}

void append_unresolved_object_property_operations(
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Scene_root>&       scene_root,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    for (const erhe::gltf::Unresolved_object_property& entry : gltf_data.unresolved_object_properties) {
        if (entry.item) {
            operations.push_back(std::make_shared<Item_object_property_by_name_operation>(scene_root, entry));
        }
    }
}

void Lost_animation_channels::add(const erhe::gltf::Unresolved_animation_channel& channel, const std::string_view target_name, const std::string_view reason)
{
    std::vector<Entry>::iterator i = std::find_if(
        m_entries.begin(), m_entries.end(),
        [&channel](const Entry& entry) { return entry.animation == channel.animation; }
    );
    if (i == m_entries.end()) {
        i = m_entries.insert(i, Entry{.animation = channel.animation, .channels = {}});
    }
    i->channels += fmt::format("{}'{}' of '{}' ({})", i->channels.empty() ? "" : ", ", channel.property_name, target_name, reason);
}

auto Lost_animation_channels::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings;
    for (const Entry& entry : m_entries) {
        warnings.push_back(fmt::format("ERHE_animation: animation '{}' loads without the channels it cannot make: {}", entry.animation->get_name(), entry.channels));
    }
    return warnings;
}

void append_unresolved_animation_channel_operation(
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Scene_root>&       scene_root,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    if (!gltf_data.unresolved_animation_channels.empty()) {
        operations.push_back(std::make_shared<Animation_channel_resolve_operation>(scene_root, gltf_data.unresolved_animation_channels));
    }
}

void accept_loaded_arrangement(const erhe::scene::Loaded_animation_sequence& loaded)
{
    std::string text;
    for (const std::string& refusal : loaded.sequence->set_accepted_arrangement(loaded.arrangement)) {
        text += fmt::format("{}{}", text.empty() ? "" : "; ", refusal);
    }
    if (!text.empty()) {
        log_parsers->warn("sequence '{}' loads without the clips it may not have: {}", loaded.sequence->get_name(), text);
    }
}

void append_sequence_operations(
    App_context&                             context,
    const erhe::gltf::Gltf_data&             gltf_data,
    const std::shared_ptr<Scene_root>&       scene_root,
    const std::filesystem::path&             path,
    std::vector<std::shared_ptr<Operation>>& operations
)
{
    const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
    if (!content_library) {
        return;
    }
    for (std::size_t i = 0, end = gltf_data.sequences.size(); i < end; ++i) {
        const erhe::scene::Loaded_animation_sequence& loaded = gltf_data.sequences[i];
        operations.push_back(std::make_shared<Sequence_arrangement_operation>(loaded));
        operations.push_back(
            make_library_attach_operation(
                context, content_library, loaded.sequence,
                Gltf_source_reference{
                    .gltf_path  = path.generic_string(),
                    .item_name  = loaded.sequence->get_name(),
                    .item_index = static_cast<int>(i),
                    .item_type  = "sequence",
                }
            )
        );
        if (!loaded.style_path.empty()) {
            operations.push_back(std::make_shared<Item_style_by_name_operation>(content_library, loaded.sequence, loaded.style_path));
        }
    }
}

}
