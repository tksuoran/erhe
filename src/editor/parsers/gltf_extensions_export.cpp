#include "parsers/gltf_extensions_export.hpp"
#include "editor_item_bits.hpp"

#include "parsers/gltf_extensions_names.hpp"

#include "assets/asset_key.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_paths.hpp"
#include "brushes/brush.hpp"
#include "content_library/content_library.hpp"
#include "content_library/style.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/graph_mesh_serialization.hpp"
#include "parsers/gltf.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/scene_root.hpp"
#include "schematic/scene_schematic.hpp"
#include "scene/variant_table.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_system.hpp"
#include "texture_graph/graph_bake_export.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/graph_texture_serialization.hpp"

#include "scene/generated/scene_settings_serialization.hpp"
#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"

#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_item_flags.hpp"
#include "scene/joint.hpp"
#include "erhe_scene/physics_description.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/hierarchy.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_set>
#include <map>
#include <set>

namespace editor {

namespace {

// Shortest-round-trip float for JSON payloads: fmt "{}" prints the shortest
// form that reparses to the same float; routing it through json::parse
// preserves that text through nlohmann's dump (which would otherwise print
// the shortest DOUBLE form of the widened value, e.g. 0.05f ->
// "0.05000000074505806").
[[nodiscard]] auto json_float(const float value) -> nlohmann::json
{
    if (!std::isfinite(value)) {
        return nlohmann::json(0.0);
    }
    return nlohmann::json::parse(fmt::format("{}", value));
}

[[nodiscard]] auto json_vec3(const glm::vec3& value) -> nlohmann::json
{
    return nlohmann::json::array({json_float(value.x), json_float(value.y), json_float(value.z)});
}

[[nodiscard]] auto json_vec4(const glm::vec4& value) -> nlohmann::json
{
    return nlohmann::json::array({json_float(value.x), json_float(value.y), json_float(value.z), json_float(value.w)});
}

[[nodiscard]] auto json_ivec3(const glm::ivec3& value) -> nlohmann::json
{
    return nlohmann::json::array({value.x, value.y, value.z});
}

[[nodiscard]] auto json_float_array(const std::vector<float>& values) -> nlohmann::json
{
    nlohmann::json out = nlohmann::json::array();
    for (const float value : values) {
        out.push_back(json_float(value));
    }
    return out;
}

// Persistent Item flags as a JSON array of names (shared name table with
// the erhe::gltf exporter-internal ERHE_node / ERHE_camera / ERHE_light
// writers).
[[nodiscard]] auto json_flags(const erhe::Item_base& item) -> nlohmann::json
{
    return nlohmann::json::parse(erhe::gltf::persistent_item_flags_to_json(item.get_flag_bits()));
}

// Local property values next to the flags (D23; the erhe::gltf writers do
// the same for ERHE_node / ERHE_camera / ERHE_light).
[[nodiscard]] auto json_properties(const erhe::Item_base& item) -> nlohmann::json
{
    return nlohmann::json::parse(erhe::gltf::item_local_properties_to_json(item));
}

// The user flags of an item in its own entry (doc/gltf_extensions/flags.md "User flags").
void add_user_flags(erhe::gltf::Gltf_export_arguments& arguments, const erhe::Item_base& item, nlohmann::json& entry)
{
    if (arguments.user_flags != erhe::gltf::User_flag_export::all_items) {
        return;
    }
    arguments.items_with_written_flags.insert(&item);
    const std::vector<std::string> names = erhe::gltf::get_item_user_flags(item);
    if (!names.empty()) {
        entry["user_flags"] = names;
    }
}

// Same guard as the scene.json save passes: nodes inside a prefab instance
// subtree are not exported (the instance root exports as an externalAsset
// reference), so no payloads may be built for them.
[[nodiscard]] auto is_inside_prefab_instance(const erhe::scene::Node* node) -> bool
{
    for (
        std::shared_ptr<erhe::scene::Node> ancestor = node->get_parent_node();
        ancestor;
        ancestor = ancestor->get_parent_node()
    ) {
        if (is_instance_carrier(*ancestor.get())) {
            return true;
        }
    }
    return false;
}

// Appends extension members to a payload slot ("member" form, no
// surrounding braces; see Gltf_export_extension_payloads).
void append_members(std::string& slot, const std::string& members)
{
    if (!slot.empty()) {
        slot += ",";
    }
    slot += members;
}

// Payload data collected up front and captured by the
// asset_extensions_builder callback, which runs inside export_gltf() once
// the glTF indices exist.
class Brush_record
{
public:
    std::string                      name;
    std::size_t                      extra_mesh; // index into Gltf_export_arguments::extra_meshes
    const erhe::primitive::Material* material{nullptr};
    float                            density{1.0f};
    erhe::primitive::Normal_style    normal_style{erhe::primitive::Normal_style::corner_normals};
    nlohmann::json                   user_flags = nlohmann::json::object(); // the member alone, or empty
};

class Material_binding_record
{
public:
    const erhe::primitive::Material* material{nullptr};
    std::string                      material_name;
    std::string                      slot;
    std::string                      graph_texture_name;
    // Slot sampler state snapshot (graph-texture slots export no glTF
    // texture, so no glTF sampler carries it - without this a wrap=repeat
    // slot reloads as the clamp fallback). Absent when the slot has no
    // explicit sampler.
    bool                                has_sampler{false};
    erhe::graphics::Sampler_address_mode wrap_u{erhe::graphics::Sampler_address_mode::clamp_to_edge};
    erhe::graphics::Sampler_address_mode wrap_v{erhe::graphics::Sampler_address_mode::clamp_to_edge};
    erhe::graphics::Filter               min_filter{erhe::graphics::Filter::linear};
    erhe::graphics::Filter               mag_filter{erhe::graphics::Filter::linear};
};

[[nodiscard]] auto address_mode_name(const erhe::graphics::Sampler_address_mode mode) -> const char*
{
    switch (mode) {
        case erhe::graphics::Sampler_address_mode::repeat:          return "repeat";
        case erhe::graphics::Sampler_address_mode::clamp_to_edge:   return "clamp_to_edge";
        case erhe::graphics::Sampler_address_mode::mirrored_repeat: return "mirrored_repeat";
        default:                                                    return "clamp_to_edge";
    }
}

[[nodiscard]] auto filter_name(const erhe::graphics::Filter filter) -> const char*
{
    return (filter == erhe::graphics::Filter::linear) ? "linear" : "nearest";
}

class Node_binding_record
{
public:
    const erhe::scene::Node* node{nullptr};
    std::string              node_name;
    std::string              graph_mesh_name;
};

class Tagged_node_record
{
public:
    const erhe::scene::Node* node{nullptr};
    std::string              name;
};

class Asset_payload_data
{
public:
    std::vector<Brush_record>                                 brushes;
    nlohmann::json                                            graph_textures = nlohmann::json::array();
    nlohmann::json                                            graph_meshes   = nlohmann::json::array();
    nlohmann::json                                            schematic; // null: none is written
    std::vector<Material_binding_record>                      material_bindings;
    std::vector<Node_binding_record>                          node_bindings;
    // tag -> tagged nodes; std::map keeps collections sorted by name for
    // deterministic output.
    std::map<std::string, std::vector<Tagged_node_record>>    tag_nodes;
};

} // anonymous namespace

namespace {

// ERHE_asset_reference proxies (asset-manager plan phase R6, plan decision
// 3: a reference is never embedded): every library material REFERENCE entry
// with a durable file-scope key exports as a name-only stub + {file, uid}.
// Entries without such a key (scene_local, key-less legacy listings) fall
// back to full-data export with a warning - no data is ever lost, but the
// re-imported file then holds an independent definition. A key pointing at
// the file being written would be a self-reference (prohibited by the
// extension, extending the External Assets cycle rule) and falls back the
// same way.
void add_material_asset_references(
    erhe::gltf::Gltf_export_arguments&      arguments,
    Scene_root&                             scene_root,
    const std::shared_ptr<Content_library>& content_library,
    const std::filesystem::path&            export_path
)
{
    if (!content_library) {
        return;
    }
    const std::filesystem::path export_directory = export_path.parent_path();
    const std::filesystem::path canonical_export_path = make_asset_path_key(export_path);
    Asset_manager* const asset_manager = content_library->get_asset_manager();
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{content_library->mutex};

    // The candidates are every material the written file can name: the
    // resources this scene lists, plus the materials its meshes bind. A
    // material another container defines need not be listed - the mesh
    // binding is what puts it in the file (doc/erhe/usd_compatibility_design.md U4).
    std::vector<std::shared_ptr<erhe::primitive::Material>> candidates =
        content_library->get_all<erhe::primitive::Material>();
    const auto consider_material = [&candidates](const std::shared_ptr<erhe::primitive::Material>& material) {
        if (!material) {
            return;
        }
        if (std::find(candidates.begin(), candidates.end(), material) == candidates.end()) {
            candidates.push_back(material);
        }
    };
    scene_root.get_scene().for_each_node(
        [&consider_material, &arguments](const std::shared_ptr<erhe::scene::Node>& node) {
            const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
            // A mesh the exporter does not write (session_only, no content, rendertarget) offers no candidates.
            const uint64_t flags = mesh ? mesh->get_flag_bits() : uint64_t{0};
            const bool written =
                ((flags & erhe::Item_flags::session_only) == 0) &&
                ((flags & erhe::Item_flags::content) != 0) &&
                ((flags & arguments.excluded_item_flag_bits) == 0);
            if (mesh && written) {
                for (const erhe::scene::Mesh_primitive& primitive : mesh->get_primitives()) {
                    consider_material(primitive.material);
                }
            }
            return true;
        }
    );

    for (const std::shared_ptr<erhe::primitive::Material>& material : candidates) {
        {
            // An R6 asset reference: a material the file names but another
            // container DEFINES (the manager's record is the authority,
            // Scene_root::is_asset_definition).
            if (scene_root.is_asset_definition(*material)) {
                continue;
            }
            // The recorded key when the library has one, else the manager's
            // live answer (file scope + uid self-heal).
            const Resource_metadata* const metadata = content_library->find_metadata(*material);
            Resource_metadata live{};
            if ((metadata != nullptr) && metadata->asset_key.has_value()) {
                live.asset_key = metadata->asset_key;
            } else if (asset_manager != nullptr) {
                Asset_key key = asset_manager->make_key(*material);
                if (key.scope == Asset_scope::file) {
                    live.asset_key = std::move(key);
                }
            }
            const Resource_metadata& node = live;
            if (!node.asset_key.has_value() || (node.asset_key->scope != Asset_scope::file) || node.asset_key->path.empty()) {
                log_parsers->warn(
                    "glTF export: reference material '{}' has no file-scope asset key - exporting full data (an independent definition)",
                    material->get_name()
                );
                continue;
            }
            const Asset_key& key = node.asset_key.value();
            const std::filesystem::path container_path{key.path};
            if (make_asset_path_key(container_path) == canonical_export_path) {
                log_parsers->warn(
                    "glTF export: reference material '{}' points at the file being written ('{}') - self-reference prohibited, exporting full data",
                    material->get_name(), key.path
                );
                continue;
            }
            const std::filesystem::path file_path = make_stored_path(container_path, export_directory);
            const bool is_binary = container_path.extension() == std::filesystem::path{".glb"};
            // Self-heal upward: the container's object gives its live uid,
            // so name-resolved references migrate to uid addressing on save;
            // an unresolved stub keeps the key's uid (its own is not the target's).
            std::string uid = key.uid;
            if (asset_manager != nullptr) {
                const Asset_key live_key = asset_manager->make_key(*material);
                const bool is_container_object =
                    (live_key.scope == Asset_scope::file) &&
                    (make_asset_path_key(std::filesystem::path{live_key.path}) == make_asset_path_key(container_path));
                if (is_container_object && !material->get_gltf_uid().empty()) {
                    uid = material->get_gltf_uid();
                }
            }
            arguments.material_asset_references.emplace(
                material.get(),
                erhe::gltf::Gltf_export_asset_reference{
                    .path      = file_path,
                    .mime_type = is_binary ? "model/gltf-binary" : "model/gltf+json",
                    .uid       = uid,
                }
            );
        }
    }
}

// The variant set the file gets: a glTF asset holds ONE list of variant
// names, so the set written is the one the file's own root carries - the
// scene's root prim, or an `import_root` child of it, whose children the
// writer writes in the root's place, giving the same paths in the file. Any
// other set (a USD-born per-prim set, a second imported asset's) belongs to
// no glTF root and is lost content.
[[nodiscard]] auto find_exported_variant_set(
    Scene_root&              scene_root,
    std::vector<std::string>& out_lost_content
) -> const Variant_set*
{
    Variant_table& variant_table = scene_root.get_variant_table();
    variant_table.drop_expired_sets();
    const erhe::scene::Scene& scene = scene_root.get_scene();
    const std::shared_ptr<erhe::scene::Node> scene_root_node = scene.get_root_node();
    const Variant_set* exported = nullptr;
    for (const Variant_set& set : variant_table.get_sets()) {
        const std::shared_ptr<erhe::Item_base> prim = set.prim.lock();
        const bool is_root = (prim == scene_root_node);
        const bool is_import_root_of_scene =
            !is_root &&
            (prim != nullptr) &&
            ((prim->get_flag_bits() & erhe::Item_flags::import_root) != 0) &&
            (std::dynamic_pointer_cast<erhe::Hierarchy>(prim) != nullptr) &&
            (std::dynamic_pointer_cast<erhe::Hierarchy>(prim)->get_parent().lock() == scene_root_node);
        if ((set.set_name == c_gltf_variant_set_name) && (is_root || is_import_root_of_scene) && (exported == nullptr)) {
            exported = &set;
            continue;
        }
        out_lost_content.push_back(
            fmt::format("the variant set '{}' of '{}' is not the one that a glTF file can hold - it is not written", set.set_name, set.get_prim_path())
        );
    }
    return exported;
}

// The written set's variants as the writer's list: the material each binding
// assigns, per mesh primitive the binding names.
void collect_gltf_material_variants(
    erhe::gltf::Gltf_export_arguments& arguments,
    const Variant_set&                 set,
    const std::filesystem::path&       export_path
)
{
    for (const Variant& variant : set.variants) {
        erhe::gltf::Gltf_export_material_variant export_variant{};
        export_variant.name = variant.name;
        for (const Variant_binding& binding : variant.bindings) {
            const std::shared_ptr<erhe::primitive::Material> material = binding.material.lock();
            if (!material) {
                log_parsers->warn(
                    "save glTF '{}': variant '{}' binds a material that is no longer in the editor - the binding is not written",
                    erhe::file::to_string(export_path), variant.name
                );
                continue;
            }
            const Variant_binding_target target = resolve_variant_binding(set, variant, binding);
            if (!target.mesh || target.primitive_indices.empty()) {
                log_parsers->warn(
                    "save glTF '{}': variant '{}' binds '{}', which names no mesh primitive of the scene - the binding is not written",
                    erhe::file::to_string(export_path), variant.name, binding.relative_path
                );
                continue;
            }
            for (const std::size_t primitive_index : target.primitive_indices) {
                export_variant.bindings.push_back(
                    erhe::gltf::Gltf_export_material_variant_binding{
                        .mesh            = target.mesh.get(),
                        .primitive_index = primitive_index,
                        .material        = material
                    }
                );
            }
        }
        arguments.material_variants.push_back(std::move(export_variant));
    }
}

} // anonymous namespace

auto collect_scene_folders(Scene_root& scene_root) -> std::unordered_set<const erhe::Hierarchy*>
{
    std::unordered_set<const erhe::Hierarchy*> folders;
    const std::shared_ptr<Content_library>&    library = scene_root.get_content_library();
    const std::function<void(const erhe::Hierarchy&)> visit = [&](const erhe::Hierarchy& parent) -> void {
        for (const std::shared_ptr<erhe::Hierarchy>& child : parent.get_children()) {
            if (library && (library->has_item(*child) || (library->find_scope_kind(*child) != 0))) {
                continue;
            }
            const uint64_t flag_bits = child->get_flag_bits();
            if ((dynamic_cast<const erhe::Scope*>(child.get()) != nullptr) && ((flag_bits & (erhe::Item_flags::content | erhe::Item_flags::session_only)) == 0)) {
                folders.insert(child.get());
            }
            visit(*child);
        }
    };
    visit(*scene_root.get_scene().get_root_node());
    return folders;
}

void add_gltf_editor_state(
    erhe::gltf::Gltf_export_arguments& arguments,
    Scene_root&                        scene_root,
    const std::filesystem::path&       export_path,
    const Physics_description_items&   physics_items,
    const Gltf_editor_state_scope      scope,
    const std::unordered_set<const Graph_texture*>* const exported_graphs,
    const std::string_view             editor_asset_record,
    const std::unordered_set<const Graph_mesh*>& exported_mesh_graphs
)
{
    const bool scene_file = (scope == Gltf_editor_state_scope::scene_file);
    const auto is_exported = [exported_graphs](const Graph_texture* const graph_texture) -> bool {
        return (exported_graphs == nullptr) || exported_graphs->contains(graph_texture);
    };
    const bool texture_graphs = (exported_graphs == nullptr) || !exported_graphs->empty();
    // A Scene item is flat (R10.3): a material another container defines is written in full.
    if (scene_file) {
        add_material_asset_references(arguments, scene_root, scene_root.get_content_library(), export_path);
        arguments.user_flags = erhe::gltf::User_flag_export::all_items;
        for (auto& [node, instance] : arguments.external_assets) {
            instance.flag_overrides = is_sealed_instance_carrier(*node)
                ? erhe::scene::Instance_flag_overrides::ignore
                : erhe::scene::Instance_flag_overrides::collect;
        }
    }

    const erhe::scene::Scene& scene = scene_root.get_scene();
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    const std::shared_ptr<erhe::scene::Node> scene_root_node = scene.get_root_node();

    // KHR_materials_variants (doc/erhe/usd_compatibility_design.md X4): the scene's
    // variant set goes back into the file it came from, and its selection
    // into the ERHE_scene settings below.
    const Variant_set* const exported_variant_set = find_exported_variant_set(scene_root, arguments.lost_content);
    if (exported_variant_set != nullptr) {
        collect_gltf_material_variants(arguments, *exported_variant_set, export_path);
    }

    const std::shared_ptr<Asset_payload_data> data = std::make_shared<Asset_payload_data>();

    scene.for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
        if (node == scene_root_node) {
            return true; // the scene root itself is not a glTF node
        }
        if (erhe::gltf::is_transparent_import_root(node->get_flag_bits())) {
            return true; // written as no node: the exporter writes its children in its place
        }
        if (is_inside_prefab_instance(node.get())) {
            return true;
        }

        // Exclusion hook + ERHE_node_graphs node bindings: the products a
        // node's geometry graph controls are baked artifacts the graph
        // rebuilds on load.
        const Geometry_graph_mesh_entry* const graph_mesh_entry =
            scene_root.get_geometry_graph_mesh_system().find_entry(*node.get());
        const std::optional<Geometry_graph_mesh_data> graph_mesh_data = read_geometry_graph_mesh(*node.get());
        const Graph_mesh* graph_mesh = graph_mesh_data.has_value() ? graph_mesh_data->graph_mesh.get() : nullptr;
        const bool exports_binding = (graph_mesh != nullptr) && (scene_file || exported_mesh_graphs.contains(graph_mesh));
        if (graph_mesh_entry != nullptr) {
            if (graph_mesh_entry->mesh && exports_binding) {
                if (graph_mesh_entry->mesh.get() == node.get()) {
                    arguments.excluded_mesh_data.insert(graph_mesh_entry->mesh.get());
                } else {
                    arguments.excluded_meshes.insert(graph_mesh_entry->mesh.get());
                }
            }
            if (graph_mesh_entry->ghost_mesh) {
                arguments.excluded_meshes.insert(graph_mesh_entry->ghost_mesh.get());
            }
        }
        if (exports_binding) {
            data->node_bindings.push_back(
                Node_binding_record{
                    .node            = node.get(),
                    .node_name       = std::string{node->get_name()},
                    .graph_mesh_name = graph_mesh->get_name(),
                }
            );
        }

        // ERHE_collections: item tags (runtime-only Item_base state; never
        // persisted before).
        for (const std::string& tag : node->get_tags()) {
            data->tag_nodes[tag].push_back(Tagged_node_record{.node = node.get(), .name = std::string{node->get_name()}});
        }
        return true;
    });

    // ERHE_scene: per-scene settings (#239), ambient light (#237),
    // enable_physics. Always emitted - its presence in extensionsUsed marks
    // the file as an erhe-authored scene.
    {
        nlohmann::json scene_json{
            {"ambient_light",  json_vec4(glm::vec4{scene.get_animation_base_value(erhe::scene::Scene::ambient_light_property), 0.0f})},
            {"enable_physics", scene_root.has_physics_world()},
        };
        if (!editor_asset_record.empty()) {
            scene_json["editor_asset"] = std::string{editor_asset_record};
        }
        // The scene item's own local values next to the explicit field, and
        // the style it uses (doc/erhe/property_system.md section 4.20): the
        // map is the item's complete local set, so an ambient color a style
        // holds is still style-held after a reload.
        {
            nlohmann::json scene_properties = json_properties(scene);
            if (scene_properties.is_object()) {
                scene_properties.erase(std::string{erhe::scene::Scene::sequence_property.get().get_name()}); // named by its index below
                scene_json["properties"] = scene_properties;
            }
            const std::shared_ptr<erhe::property::Dependency_object> scene_sequence = scene.get_value(erhe::scene::Scene::sequence_property).object.lock();
            for (std::size_t i = 0, end = arguments.sequences.size(); i < end; ++i) {
                if (arguments.sequences[i] == scene_sequence) {
                    scene_json["sequence"] = i; // index in ERHE_sequences
                }
            }
            if (scene.get_style()) {
                scene_json["style"] = scene.get_style()->get_reference_path();
            }
            add_user_flags(arguments, scene, scene_json);
        }
        // A COPY: the file records the selection of the set it writes, under
        // the path the reloaded scene carries that set on - the file's own
        // root, whose path is empty. Selections of sets this file does not
        // write name nothing in it, so they are left out.
        Scene_settings scene_settings = scene_root.get_scene_settings();
        scene_settings.variant_selections.clear();
        // No prepared run reads the navigation settings (doc/editor/navigation.md "Export").
        if (!scene_file && scene_settings.export_settings.has_value()) {
            scene_settings.export_settings->navigation = Navigation_settings{};
        }
        if (exported_variant_set != nullptr) {
            const Variant_set_key exported_key = exported_variant_set->get_key();
            for (const Variant_selection& selection : scene_root.get_scene_settings().variant_selections) {
                if ((selection.set_name               == exported_key.set_name) &&
                    (selection.prim_path              == exported_key.prim_path) &&
                    (selection.enclosing_set_name     == exported_key.enclosing_set_name) &&
                    (selection.enclosing_variant_name == exported_key.enclosing_variant_name))
                {
                    Variant_selection written = selection;
                    written.prim_path.clear();
                    scene_settings.variant_selections.push_back(std::move(written));
                }
            }
        }
        // Always written: a file that states none would read as the editor's defaults of that time.
        // The codegen serializer pretty-prints; minify through nlohmann.
        const nlohmann::json settings_json = nlohmann::json::parse(serialize(scene_settings, 0), nullptr, false);
        if (!settings_json.is_discarded()) {
            scene_json["settings"] = settings_json;
        } else {
            log_parsers->error("add_gltf_editor_state: Scene_settings serialization did not parse - settings not exported");
        }
        // styles (doc/editor/style_library.md D4): every style item with its local
        // values and the style it uses itself, before the folders that may
        // name them.
        if (content_library) {
            nlohmann::json styles = nlohmann::json::array();
            for (const std::shared_ptr<Style>& style : content_library->get_all<Style>()) {
                if (!style) {
                    continue;
                }
                nlohmann::json entry{{"name", style->get_name()}};
                const nlohmann::json properties = json_properties(*style);
                if (properties.is_object() && !properties.empty()) {
                    entry["properties"] = properties;
                }
                // A style may use a style itself (D25 style chain): the name
                // of the style it uses, resolved on load once every style of
                // the array exists.
                if (style->get_style()) {
                    entry["style"] = style->get_style()->get_reference_path();
                }
                add_user_flags(arguments, *style, entry);
                styles.push_back(std::move(entry));
            }
            if (!styles.empty()) {
                scene_json["styles"] = std::move(styles);
            }
        }
        // physics_materials / physics_joints / collision_filter_names: the
        // KHR_physics_rigid_bodies entries by index (the KHR entries carry no
        // name), so the library items keep their names across a reload; a
        // physics material and a joint-settings entry also carry the item's
        // local property values, which is the item's complete local set on
        // reload - the KHR entries state effective values, so this is what
        // lets a value a folder or a style supplies stay supplied by it.
        if (arguments.physics_data != nullptr) {
            if (!arguments.physics_data->materials.empty()) {
                nlohmann::json materials = nlohmann::json::array();
                const std::vector<erhe::scene::Physics_material_description>& descriptions = arguments.physics_data->materials;
                for (std::size_t i = 0; i < descriptions.size(); ++i) {
                    nlohmann::json entry{{"name", descriptions[i].name}};
                    if ((i < physics_items.materials.size()) && physics_items.materials[i]) {
                        entry["properties"] = json_properties(*physics_items.materials[i]);
                        add_user_flags(arguments, *physics_items.materials[i], entry);
                    }
                    materials.push_back(std::move(entry));
                }
                scene_json["physics_materials"] = std::move(materials);
            }
            if (!arguments.physics_data->joints.empty()) {
                nlohmann::json joints = nlohmann::json::array();
                const std::vector<erhe::scene::Physics_joint_description>& descriptions = arguments.physics_data->joints;
                for (std::size_t i = 0; i < descriptions.size(); ++i) {
                    nlohmann::json entry{{"name", descriptions[i].name}};
                    if ((i < physics_items.joint_settings.size()) && physics_items.joint_settings[i]) {
                        entry["properties"] = json_properties(*physics_items.joint_settings[i]);
                        add_user_flags(arguments, *physics_items.joint_settings[i], entry);
                    }
                    joints.push_back(std::move(entry));
                }
                scene_json["physics_joints"] = std::move(joints);
            }
            if (!arguments.physics_data->collision_filters.empty()) {
                nlohmann::json names = nlohmann::json::array();
                for (const erhe::scene::Physics_collision_filter_description& filter : arguments.physics_data->collision_filters) {
                    names.push_back(filter.name);
                }
                scene_json["collision_filter_names"] = std::move(names);
                nlohmann::json filter_flags = nlohmann::json::array();
                bool           any_flag     = false;
                for (const std::shared_ptr<erhe::physics::Collision_filter>& filter : physics_items.collision_filters) {
                    nlohmann::json entry = nlohmann::json::object();
                    if (filter) {
                        add_user_flags(arguments, *filter, entry);
                    }
                    any_flag = any_flag || !entry.empty();
                    filter_flags.push_back(entry.value("user_flags", nlohmann::json::array()));
                }
                if (any_flag) {
                    scene_json["collision_filter_user_flags"] = std::move(filter_flags);
                }
            }
        }
        // library_folders (doc/editor/content_library_folders.md D5): the tree
        // position of every resource that does not sit directly under its
        // kind scope, plus every folder scope (empty ones included). `path`
        // is the prim's path in the file, whose nodes leave out an import root, so
        // it names a folder scope ("Materials/Metals") or any other prim of
        // the tree ("Holder/Panel"); a resource under its own kind scope
        // needs no entry, which is where a load puts the ones no entry names.
        if (content_library) {
            nlohmann::json library_folders = nlohmann::json::array();
            std::unordered_set<const erhe::Hierarchy*> kind_scopes;
            for (const uint64_t kind_type_bit : Content_library::get_kind_type_bits()) {
                const std::shared_ptr<erhe::Scope> kind_scope = content_library->find_scope(kind_type_bit);
                if (kind_scope) {
                    kind_scopes.insert(kind_scope.get());
                }
            }
            const auto is_session_only = [](const erhe::Hierarchy& prim) -> bool {
                return (prim.get_flag_bits() & erhe::Item_flags::session_only) != 0;
            };
            // A prim that is a node of the file has its values, style and flags in ERHE_node.
            enum class Place : unsigned int {
                node    = 0,
                library = 1
            };
            const std::function<void(const erhe::Hierarchy&, const std::string&, Place)> collect_prim =
                [&](const erhe::Hierarchy& prim, const std::string& path, const Place place) -> void
                {
                    const bool is_kind_scope     = kind_scopes.contains(&prim);
                    const bool is_library_folder = (place == Place::library) && !is_kind_scope && (dynamic_cast<const erhe::Scope*>(&prim) != nullptr);
                    if (is_kind_scope && (place == Place::library)) {
                        nlohmann::json entry{{"path", path}};
                        add_user_flags(arguments, prim, entry);
                        if (entry.contains("user_flags")) {
                            library_folders.push_back(std::move(entry));
                        }
                    }
                    if (!is_kind_scope) {
                        nlohmann::json items = nlohmann::json::array();
                        for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
                            if (content_library->has_item(*child) && !is_session_only(*child)) {
                                items.push_back(child->get_name());
                            }
                        }
                        // A folder scope is listed even when empty (its local
                        // values and its very existence are the payload); any
                        // other prim only when it holds a resource.
                        if (is_library_folder || !items.empty()) {
                            nlohmann::json entry{{"path", path}};
                            if (is_library_folder) {
                                const nlohmann::json properties = json_properties(prim);
                                if (properties.is_object() && !properties.empty()) {
                                    entry["properties"] = properties;
                                }
                                if (prim.get_style()) {
                                    entry["style"] = prim.get_style()->get_reference_path();
                                }
                            }
                            if (!items.empty()) {
                                entry["items"] = items;
                            }
                            if (is_library_folder) {
                                add_user_flags(arguments, prim, entry);
                            }
                            library_folders.push_back(std::move(entry));
                        }
                    }
                    const bool is_carrier = is_instance_carrier(prim);
                    for (const std::shared_ptr<erhe::Hierarchy>& child : prim.get_children()) {
                        if (is_carrier && child->get_reference()) {
                            continue; // the content of an arc is in its own file
                        }
                        // A resource prim's children are not saved (a Graph Texture's bakes bake again at load); nor is a session-only subtree.
                        if (!content_library->has_item(*child) && !is_session_only(*child)) {
                            const uint64_t flag_bits   = child->get_flag_bits();
                            const bool     is_node     = (place == Place::node) && (((flag_bits & erhe::Item_flags::content) != 0) || arguments.folders.contains(child.get()));
                            const bool     is_no_level = erhe::gltf::is_transparent_import_root(flag_bits);
                            collect_prim(
                                *child,
                                is_no_level ? path : path.empty() ? child->get_name() : fmt::format("{}/{}", path, child->get_name()),
                                is_node ? Place::node : Place::library
                            );
                        }
                    }
                };
            const std::shared_ptr<erhe::scene::Node> library_root_node = scene.get_root_node();
            if (library_root_node) {
                collect_prim(*library_root_node, std::string{}, Place::node);
            }
            if (!library_folders.empty()) {
                scene_json["library_folders"] = std::move(library_folders);
            }
        }
        append_members(arguments.extension_payloads.scene, fmt::format("\"ERHE_scene\":{}", scene_json.dump()));
        arguments.extensions_used.push_back("ERHE_scene");
    }

    // ERHE_physics_joint (doc/gltf_extensions/ERHE_physics_joint.md): the
    // Joint prim's own state on the node its KHR_physics_rigid_bodies joint
    // rides - the KHR joint entry has no name and no prim state. The values
    // the KHR entry carries (the frame nodes, the settings, enable_collision)
    // are left out of the property map: the KHR entry states them.
    bool any_joint_payload = false;
    for (const auto& [joint_node, joint] : physics_items.node_joints) {
        if ((joint_node == nullptr) || !joint) {
            continue;
        }
        nlohmann::json properties = json_properties(*joint);
        for (const erhe::property::Dependency_property* const carried : {
            Joint::body_0_property.get_ptr(),
            Joint::body_1_property.get_ptr(),
            Joint::joint_settings_property.get_ptr(),
            Joint::enable_collision_property.get_ptr()
        }) {
            properties.erase(std::string{carried->get_name()});
        }
        const nlohmann::json payload{
            {"name",       joint->get_name()},
            {"flags",      json_flags(*joint)},
            {"properties", std::move(properties)}
        };
        append_members(arguments.extension_payloads.nodes[joint_node], fmt::format("\"ERHE_physics_joint\":{}", payload.dump()));
        arguments.items_with_written_flags.insert(joint.get());
        any_joint_payload = true;
    }
    if (any_joint_payload) {
        arguments.extensions_used.push_back("ERHE_physics_joint");
    }

    // ERHE_brushes: brush geometry exports as extra unreferenced glTF
    // meshes (ERHE_geometry path); the brush metadata references them by
    // mesh index via the builder below. The collision shape is rebuilt at
    // first instantiation (Brush::late_initialize), as today.
    if (content_library && scene_file) {
        // Depth-first walk preserving the content-library folder hierarchy
        // (same traversal as save_scene's brush pass).
        const std::function<void(const erhe::Hierarchy&, const std::string&)> collect_brush_folder =
            [&](const erhe::Hierarchy& scope, const std::string& folder_path) -> void
            {
                for (const std::shared_ptr<erhe::Hierarchy>& child : scope.get_children()) {
                    const std::shared_ptr<Brush> brush = std::dynamic_pointer_cast<Brush>(child);
                    if (!brush) {
                        // A folder scope: recurse, extending the path.
                        const std::string child_path = folder_path.empty()
                            ? child->get_name()
                            : fmt::format("{}/{}", folder_path, child->get_name());
                        collect_brush_folder(*child, child_path);
                        continue;
                    }
                    const std::shared_ptr<erhe::geometry::Geometry> geometry = brush->get_geometry();
                    if (!geometry) {
                        log_parsers->warn("add_gltf_editor_state: brush '{}' has no geometry - not exported", brush->get_name());
                        continue;
                    }
                    nlohmann::json user_flags = nlohmann::json::object();
                    add_user_flags(arguments, *brush, user_flags);
                    data->brushes.push_back(
                        Brush_record{
                            .name         = brush->get_name(),
                            .extra_mesh   = arguments.extra_meshes.size(),
                            .material     = brush->get_material().get(),
                            .density      = brush->get_density(),
                            .normal_style = brush->get_normal_style(),
                            .user_flags   = std::move(user_flags),
                        }
                    );
                    arguments.extra_meshes.push_back(
                        erhe::gltf::Gltf_export_extra_mesh{
                            .name     = brush->get_name(),
                            .geometry = geometry,
                            .material = brush->get_material(),
                        }
                    );
                }
            };
        const std::shared_ptr<erhe::Scope> brushes_scope = content_library->find_scope(editor::Editor_item_types::brush);
        if (brushes_scope) {
            collect_brush_folder(*brushes_scope, std::string{});
        }
    }

    // ERHE_node_graphs: graph assets embed their node-graph JSON natively
    // (no string-in-string escaping, unlike scene.json).
    if (content_library && texture_graphs) {
        for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
            if (!is_exported(graph_texture.get())) {
                continue;
            }
            std::string    refusal;
            nlohmann::json graph = write_graph_texture_graph(*graph_texture, refusal);
            if (graph.is_null()) {
                log_parsers->error("glTF export: Graph Texture '{}' is not written: {}", graph_texture->get_name(), refusal);
                continue;
            }
            nlohmann::json entry{
                {"name",  graph_texture->get_name()},
                {"graph", std::move(graph)},
            };
            add_user_flags(arguments, *graph_texture, entry);
            data->graph_textures.push_back(std::move(entry));
        }
    }
    if (content_library) {
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
            if (!scene_file && !exported_mesh_graphs.contains(graph_mesh.get())) {
                continue;
            }
            std::string    refusal;
            nlohmann::json graph = write_graph_mesh_graph(*graph_mesh, refusal);
            if (graph.is_null()) {
                log_parsers->error("glTF export: Graph Mesh '{}' is not written: {}", graph_mesh->get_name(), refusal);
                continue;
            }
            nlohmann::json entry{
                {"name",  graph_mesh->get_name()},
                {"graph", std::move(graph)},
            };
            add_user_flags(arguments, *graph_mesh, entry);
            data->graph_meshes.push_back(std::move(entry));
        }
    }
    // A Scene item holds what is drawn; the schematic is authoring state.
    if (Scene_schematic* const schematic = scene_file ? scene_root.find_schematic() : nullptr; schematic != nullptr) {
        data->schematic = schematic->write_graph();
    }
    // Materials referenced only through graphs must be exported explicitly:
    // graph-controlled meshes are excluded from export and the exporter's
    // material pass is lazy (only mesh-referenced materials are written), so
    // without this the graph output node's by-name material reference (and
    // the material_bindings side table below) resolved nothing on load and
    // reloaded graph meshes rendered with the default white material.
    const auto add_extra_material = [&arguments](const std::shared_ptr<erhe::primitive::Material>& material) {
        const auto it = std::find(arguments.extra_materials.begin(), arguments.extra_materials.end(), material);
        if (it == arguments.extra_materials.end()) {
            arguments.extra_materials.push_back(material);
        }
    };

    if (content_library && texture_graphs) {
        const auto add_binding = [&data, &is_exported](const erhe::primitive::Material& material, const char* slot, const erhe::primitive::Material_texture_sampler& sampler) {
            const Graph_texture* graph_texture = dynamic_cast<const Graph_texture*>(sampler.texture_reference.get());
            if ((graph_texture != nullptr) && is_exported(graph_texture)) {
                Material_binding_record record{
                    .material           = &material,
                    .material_name      = std::string{material.get_name()},
                    .slot               = slot,
                    .graph_texture_name = graph_texture->get_name(),
                };
                if (sampler.sampler != erhe::primitive::Material_sampler_state{}) {
                    record.has_sampler = true;
                    record.wrap_u      = sampler.sampler.wrap_u;
                    record.wrap_v      = sampler.sampler.wrap_v;
                    record.min_filter  = sampler.sampler.min_filter;
                    record.mag_filter  = sampler.sampler.mag_filter;
                }
                data->material_bindings.push_back(record);
            }
        };
        for (const std::shared_ptr<erhe::primitive::Material>& material : content_library->get_all<erhe::primitive::Material>()) {
            const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
            const std::size_t bindings_before = data->material_bindings.size();
            add_binding(*material, "base_color",         samplers.base_color);
            add_binding(*material, "metallic_roughness", samplers.metallic_roughness);
            add_binding(*material, "normal",             samplers.normal);
            add_binding(*material, "occlusion",          samplers.occlusion);
            add_binding(*material, "emissive",           samplers.emissive);
            add_binding(*material, "detail_blend",       samplers.detail_blend);
            if (data->material_bindings.size() != bindings_before) {
                add_extra_material(material);
            }
        }

        // A graph bake has no image: its slots are written empty, the graph bakes again at load.
        using Override_map = std::unordered_map<const erhe::primitive::Material*, erhe::gltf::Gltf_material_override>;
        const std::shared_ptr<Override_map> overrides = std::make_shared<Override_map>();
        const std::vector<std::shared_ptr<Graph_texture>> graph_textures = content_library->get_all<Graph_texture>();
        std::vector<Graph_bake_slot> graph_slots;
        erhe::primitive::Material_values source_values;
        for (const std::shared_ptr<erhe::primitive::Material>& material : content_library->get_all<erhe::primitive::Material>()) {
            graph_slots.clear();
            collect_graph_bake_slots(*material, graph_textures, graph_slots, source_values);
            if (graph_slots.empty()) {
                continue;
            }
            erhe::gltf::Gltf_material_override& material_override = (*overrides)[material.get()];
            material_override.normalmap_encoding = source_values.normalmap_encoding;
            material_override.metallic_channel   = source_values.metallic_channel;
            material_override.roughness_channel  = source_values.roughness_channel;
            material_override.occlusion_channel  = source_values.occlusion_channel;
            for (const Graph_bake_slot& graph_slot : graph_slots) {
                get_gltf_override_slot(material_override, graph_slot.use.slot) = erhe::gltf::Gltf_slot_texture_item{};
            }
        }
        if (!overrides->empty()) {
            arguments.material_override = [overrides](const erhe::primitive::Material& material) -> std::optional<erhe::gltf::Gltf_material_override> {
                const Override_map::const_iterator i = overrides->find(&material);
                return (i != overrides->end()) ? std::optional<erhe::gltf::Gltf_material_override>{i->second} : std::nullopt;
            };
        }
    }

    if (content_library) {
        const auto add_named_material = [&content_library, &add_extra_material](const std::string& material_name, const nlohmann::json& graph_entry, const char* asset_kind) {
            if (material_name.empty()) {
                return;
            }
            for (const std::shared_ptr<erhe::primitive::Material>& candidate : content_library->get_all<erhe::primitive::Material>()) {
                if (candidate->get_name() == material_name) {
                    add_extra_material(candidate);
                    return;
                }
            }
            log_parsers->warn(
                "glTF editor state: {} '{}' references material '{}' not found in the content library - reference will not resolve on load",
                asset_kind, graph_entry.value("name", std::string{}), material_name
            );
        };
        // Walk the just-serialized graph JSON for output-node material
        // references (texture graph output nodes write
        // parameters.material as a content-library material name).
        const auto add_graph_output_materials = [&add_named_material](const nlohmann::json& graph_entries, const char* asset_kind) {
            for (const nlohmann::json& entry : graph_entries) {
                const auto graph_it = entry.find("graph");
                if ((graph_it == entry.end()) || !graph_it->is_object()) {
                    continue;
                }
                const auto nodes_it = graph_it->find("nodes");
                if ((nodes_it == graph_it->end()) || !nodes_it->is_array()) {
                    continue;
                }
                for (const nlohmann::json& node_entry : *nodes_it) {
                    const auto parameters_it = node_entry.find("parameters");
                    if ((parameters_it == node_entry.end()) || !parameters_it->is_object()) {
                        continue;
                    }
                    const auto material_it = parameters_it->find("material");
                    if ((material_it == parameters_it->end()) || !material_it->is_string()) {
                        continue;
                    }
                    add_named_material(material_it->get<std::string>(), entry, asset_kind);
                }
            }
        };
        // Of the nodes of geometry graphs and their group definitions, of instance values and of input defaults.
        for (const nlohmann::json& entry : data->graph_meshes) {
            std::set<std::string> names;
            collect_geometry_group_material_names(entry["graph"], names);
            for (const std::string& name : names) {
                add_named_material(name, entry, "Graph Mesh");
            }
        }
        add_graph_output_materials(data->graph_textures, "Graph Texture");
    }

    // A scene file keeps its library: every library material and texture, used or not (doc/editor/scene_serialization.md).
    if (scene_file && content_library) {
        for (const std::shared_ptr<erhe::primitive::Material>& material : content_library->get_all<erhe::primitive::Material>()) {
            if (!is_instance_content(*material) || !material->get_reference()) { // the file of the instance has it
                add_extra_material(material);
            }
        }
        for (const std::shared_ptr<erhe::graphics::Texture>& texture : content_library->get_all<erhe::graphics::Texture>()) {
            arguments.extra_textures.push_back(texture);
        }
    }
    // A Scene item holds the images its texture graphs sample.
    if (!scene_file && content_library) {
        for (const std::shared_ptr<Graph_texture>& graph_texture : content_library->get_all<Graph_texture>()) {
            if (is_exported(graph_texture.get())) {
                collect_graph_images(*graph_texture, arguments.extra_textures);
            }
        }
    }
    // A terrain names its palette materials and height map by name, and they stay its content when deleted from the
    // library (doc/editor/terrain.md "Storage"): the open finds them only when the file writes them.
    if (scene_file) {
        for (const Terrain* const terrain : scene_root.get_terrain_system().get_terrains()) {
            for (const std::shared_ptr<erhe::primitive::Material>& material : terrain->get_palette()) {
                if (material) {
                    add_extra_material(material);
                }
            }
            const std::shared_ptr<erhe::graphics::Texture>& height_map = terrain->get_height_map().texture;
            if (height_map) {
                arguments.extra_textures.push_back(height_map);
            }
        }
    }

    // Asset-root payloads are resolved against glTF indices inside
    // export_gltf() (nodes / materials / extra meshes are only numbered
    // once the export passes have run).
    arguments.asset_extensions_builder =
        [data](const erhe::gltf::Gltf_export_index_lookup& lookup) -> std::vector<std::pair<std::string, std::string>>
        {
            std::vector<std::pair<std::string, std::string>> result;

            if (!data->brushes.empty()) {
                nlohmann::json brushes = nlohmann::json::array();
                for (const Brush_record& record : data->brushes) {
                    if ((record.extra_mesh >= lookup.extra_mesh_indices.size()) || !lookup.extra_mesh_indices[record.extra_mesh].has_value()) {
                        log_parsers->warn("glTF editor state: brush '{}' geometry was not exported - brush dropped", record.name);
                        continue;
                    }
                    nlohmann::json entry{
                        {"name",         record.name},
                        {"mesh",         lookup.extra_mesh_indices[record.extra_mesh].value()},
                        {"density",      json_float(record.density)},
                        {"normal_style", normal_style_name(record.normal_style)},
                    };
                    if (record.material != nullptr) {
                        const auto material_it = lookup.material_indices.find(record.material);
                        if (material_it != lookup.material_indices.end()) {
                            entry["material"] = material_it->second;
                        } else {
                            log_parsers->warn("glTF editor state: brush '{}' material was not exported - reference dropped", record.name);
                        }
                    }
                    entry.update(record.user_flags);
                    brushes.push_back(std::move(entry));
                }
                if (!brushes.empty()) {
                    result.emplace_back("ERHE_brushes", nlohmann::json{{"brushes", brushes}}.dump());
                }
            }

            {
                nlohmann::json node_graphs = nlohmann::json::object();
                if (!data->graph_textures.empty()) {
                    node_graphs["graph_textures"] = data->graph_textures;
                }
                if (!data->graph_meshes.empty()) {
                    node_graphs["graph_meshes"] = data->graph_meshes;
                }
                if (!data->schematic.is_null()) {
                    node_graphs["schematic"] = data->schematic;
                }
                nlohmann::json material_bindings = nlohmann::json::array();
                for (const Material_binding_record& record : data->material_bindings) {
                    const auto material_it = lookup.material_indices.find(record.material);
                    if (material_it == lookup.material_indices.end()) {
                        log_parsers->warn(
                            "glTF editor state: material '{}' bound to graph texture '{}' was not exported (referenced by no mesh) - binding dropped",
                            record.material_name, record.graph_texture_name
                        );
                        continue;
                    }
                    nlohmann::json binding_entry{
                        {"material",      material_it->second},
                        {"slot",          record.slot},
                        {"graph_texture", record.graph_texture_name},
                    };
                    if (record.has_sampler) {
                        binding_entry["wrap"]       = {address_mode_name(record.wrap_u), address_mode_name(record.wrap_v)};
                        binding_entry["min_filter"] = filter_name(record.min_filter);
                        binding_entry["mag_filter"] = filter_name(record.mag_filter);
                    }
                    material_bindings.push_back(std::move(binding_entry));
                }
                if (!material_bindings.empty()) {
                    node_graphs["material_bindings"] = std::move(material_bindings);
                }
                nlohmann::json node_bindings = nlohmann::json::array();
                for (const Node_binding_record& record : data->node_bindings) {
                    const auto node_it = lookup.node_indices.find(record.node);
                    if (node_it == lookup.node_indices.end()) {
                        log_parsers->warn(
                            "glTF editor state: node '{}' bound to graph mesh '{}' was not exported - binding dropped",
                            record.node_name, record.graph_mesh_name
                        );
                        continue;
                    }
                    node_bindings.push_back(
                        nlohmann::json{
                            {"node",       node_it->second},
                            {"graph_mesh", record.graph_mesh_name},
                        }
                    );
                }
                if (!node_bindings.empty()) {
                    node_graphs["node_bindings"] = std::move(node_bindings);
                }
                if (!node_graphs.empty()) {
                    result.emplace_back("ERHE_node_graphs", node_graphs.dump());
                }
            }

            if (!data->tag_nodes.empty()) {
                nlohmann::json collections = nlohmann::json::array();
                for (const auto& [tag, nodes] : data->tag_nodes) {
                    nlohmann::json items = nlohmann::json::array();
                    for (const Tagged_node_record& record : nodes) {
                        const auto node_it = lookup.node_indices.find(record.node);
                        if (node_it == lookup.node_indices.end()) {
                            log_parsers->warn("glTF editor state: tagged node '{}' was not exported - dropped from collection '{}'", record.name, tag);
                            continue;
                        }
                        items.push_back(node_it->second);
                    }
                    if (!items.empty()) {
                        std::sort(items.begin(), items.end());
                        collections.push_back(nlohmann::json{{"name", tag}, {"items", std::move(items)}});
                    }
                }
                if (!collections.empty()) {
                    result.emplace_back("ERHE_collections", nlohmann::json{{"collections", collections}}.dump());
                }
            }

            return result;
        };
}

}
