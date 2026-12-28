#pragma once

#include "erhe_hash/content_hash.hpp"

#include "gltf_animation.hpp"
#include "gltf_export_progress.hpp"
#include "gltf_item_flags.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_item/composition_arc.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/physics_description.hpp"

#include "erhe_graphics/image_encoder.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_scene/instance_override.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace erhe::geometry {
    class Geometry;
}
namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Sampler;
    class Texture;
}
namespace erhe::primitive {
    class Primitive;
    class Material;
}
namespace erhe::scene {
    class Animation;
    class Camera;
    class Light;
    class Mesh;
    class Pvs_database;
    class Xformable; using Node = Xformable;
    class Scene;
    class Skin;
    using Layer_id = uint64_t;
}

namespace tf { class Executor; }

namespace erhe::gltf {

class Image_transfer;

// See gltf_fastgltf.hpp for documentation; this header mirrors the API for
// the ERHE_GLTF_LIBRARY=none configuration.
class Gltf_file_reference
{
public:
    std::string           name;
    std::string           uid;
    std::string           mime_type;
    std::filesystem::path resolved_path;
    bool                  embedded{false};
};

class Gltf_external_asset
{
public:
    std::string name;
    std::string uid;
    std::size_t file_index{0};
};

class Gltf_instance_arc
{
public:
    std::size_t                                      external_asset_index{0};
    std::string                                      prim_path;
    erhe::Composition_arc_kind                       kind{erhe::Composition_arc_kind::reference};
    std::vector<erhe::Composition_variant_selection> variant_selections;
};

// Whether a parse sets the content hash (erhe::hash::Content_hash) of each
// soup primitive and image it reads, while the bytes are in memory
// (doc/erhe/gltf.md "Content hashes").
enum class Gltf_content_hash_load : unsigned int
{
    none = 0,
    compute
};

class Gltf_image_source
{
public:
    std::vector<std::byte> encoded_bytes;
    std::string            mime_type;

    [[nodiscard]] auto get_content_hash() const -> std::optional<erhe::hash::Content_hash> { return m_content_hash; }
    void set_content_hash(const erhe::hash::Content_hash& content_hash) const { m_content_hash = content_hash; }

private:
    mutable std::optional<erhe::hash::Content_hash> m_content_hash;
};

class Gltf_raw_extensions
{
public:
    std::vector<std::pair<std::string, std::string>> entries;
};

// Mirrors the fastgltf backend's residency split (see gltf_fastgltf.hpp):
// with no parser there is never anything to make resident, so every entry
// point is a no-op.
// Images by the path that produced their pixels (erhe::graphics::Image_decode_path),
// for the per-load summary.
class Gltf_image_decode_path_counts
{
public:
    std::size_t decoded           {0}; // PNG / JPEG / ... decode or DDS blocks
    std::size_t basis_transcoded  {0}; // Basis Universal KTX2 transcoded
    std::size_t raw_blocks        {0}; // raw block KTX2 uploaded as stored
    std::size_t raw_blocks_decoded{0}; // raw ASTC KTX2 decoded to RGBA8 on the CPU
    std::size_t failed            {0};
};

class Gltf_data;

class Gltf_texture_plan
{
public:
    bool        planned         {false};
    bool        reduced         {false};
    bool        fits            {true};
    std::size_t budget_byte_count   {0};
    std::size_t estimated_byte_count{0};
    std::size_t planned_byte_count  {0};
    std::size_t image_count         {0};
    std::size_t encoded_count       {0};
    std::size_t downscaled_count    {0};
};

class Gltf_image_residency
{
public:
    std::size_t                         texture_byte_budget{0};
    erhe::graphics::Block_encode_format block_encode_format{erhe::graphics::Block_encode_format::none};
    void plan_textures() {}
    [[nodiscard]] auto get_texture_plan() const -> const Gltf_texture_plan& { return m_texture_plan; }

    [[nodiscard]] auto get_decode_path_counts() const -> const Gltf_image_decode_path_counts& { return m_decode_path_counts; }
    [[nodiscard]] auto get_pending_image_count() const -> std::size_t { return 0; }
    static constexpr std::size_t default_max_decoded_bytes_in_flight = 128 * 1024 * 1024;

    [[nodiscard]] auto get_pending_byte_count () const -> std::size_t { return 0; }
    [[nodiscard]] auto get_pending_byte_high_water() const -> std::size_t { return 0; }
    void schedule_decodes(std::size_t) {}
    [[nodiscard]] auto is_decode_idle() const -> bool { return true; }

    auto process_next_image(Gltf_data&, erhe::graphics::Device&, Image_transfer&, std::size_t = default_max_decoded_bytes_in_flight) -> bool { return false; }
    auto process_next_image_into_frame(Gltf_data&, erhe::graphics::Device&, Image_transfer&, erhe::graphics::Command_buffer&, std::size_t&) -> bool { return false; }
    void bind_material_textures(Gltf_data&) const {}
    void drain(Gltf_data&, erhe::graphics::Device&, Image_transfer&, std::size_t = default_max_decoded_bytes_in_flight) {}

private:
    Gltf_image_decode_path_counts m_decode_path_counts;
    Gltf_texture_plan             m_texture_plan;
};

// What the parse did with the prepared mesh data of a file
// (ERHE_mesh_optimized / ERHE_mesh_topology / ERHE_raytrace_bvh, see
// doc/plans/gltf_fast_load.md "Loader"). Counted per unique soup primitive
// carrying ERHE_mesh_optimized (primitives sharing accessors and extension
// payloads count once).
class Gltf_prepared_mesh_statistics
{
public:
    std::size_t                        used_count         {0}; // every extension the primitive carries was accepted
    std::size_t                        rejected_count     {0}; // at least one extension was rejected
    std::size_t                        topology_used_count{0}; // ERHE_mesh_topology accepted
    std::size_t                        bvh_used_count     {0}; // ERHE_raytrace_bvh accepted
    std::size_t                        lod_used_count     {0}; // ERHE_mesh_lod accepted
    std::size_t                        ignored_count      {0}; // glTF primitives of a Gltf_document::file parse carrying ERHE_mesh_optimized
    std::map<std::string, std::size_t> rejection_reasons;      // "<extension>: <reason>" -> count
};

class Gltf_data
{
public:
    // Why parse_gltf() produced nothing (the file could not be opened or
    // read, or fastgltf rejected it); empty after a successful parse.
    std::vector<std::string>                                errors;
    std::vector<std::shared_ptr<erhe::scene::Animation>>    animations;
    std::vector<std::shared_ptr<erhe::scene::Camera>>       cameras;
    std::vector<std::shared_ptr<erhe::scene::Light>>        lights;
    std::vector<std::shared_ptr<erhe::scene::Mesh>>         meshes;
    std::vector<std::shared_ptr<erhe::scene::Skin>>         skins;
    std::vector<std::shared_ptr<erhe::scene::Node>>         nodes;
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    std::vector<std::string>                                material_style_names;
    std::vector<std::shared_ptr<erhe::graphics::Texture>>   images;
    std::vector<std::shared_ptr<Gltf_image_source>>         image_sources;
    Gltf_image_residency                                    image_residency;
    std::vector<std::string>                                extensions;
    erhe::scene::Physics_description                         physics;
    // Object-reference local values of the ERHE_* "properties" maps whose
    // name did not resolve during the parse (see Unresolved_object_property);
    // the editor resolves them in its scene once its operations ran.
    std::vector<Unresolved_object_property>                 unresolved_object_properties;
    // ERHE_animation channels whose target is the scene item or an item of it the parse does not hold.
    std::vector<Unresolved_animation_channel>               unresolved_animation_channels;
    std::vector<erhe::scene::Loaded_animation_sequence>     sequences;

    std::vector<Gltf_file_reference>        files;
    std::vector<Gltf_external_asset>        external_assets;
    std::vector<std::optional<std::size_t>> node_external_assets;
    std::map<std::size_t, std::vector<Gltf_instance_arc>> node_instance_arcs;
    // The sparse overrides a carrier node's ERHE_node extension holds, by
    // node index (doc/erhe/usd_compatibility_design.md X2). The parse records them;
    // the caller applies them when it attaches the external asset's content.
    std::map<std::size_t, std::vector<erhe::scene::Instance_override>> node_instance_overrides;

    Gltf_raw_extensions                           asset_extensions;
    Gltf_raw_extensions                           scene_extensions;
    std::vector<Gltf_raw_extensions>              node_extensions;
    std::vector<Gltf_raw_extensions>              camera_extensions;
    std::vector<Gltf_raw_extensions>              material_extensions;
    std::vector<Gltf_raw_extensions>              mesh_extensions;
    std::vector<std::vector<Gltf_raw_extensions>> mesh_primitive_extensions;

    // Prepared mesh data outcome of the parse (see Gltf_prepared_mesh_statistics).
    Gltf_prepared_mesh_statistics                 prepared_mesh_statistics;
    std::shared_ptr<erhe::scene::Pvs_database>    pvs_database;
};

class Gltf_scan
{
public:
    std::vector<std::string> animations;
    std::vector<std::string> cameras;
    std::vector<std::string> directional_lights;
    std::vector<std::string> point_lights;
    std::vector<std::string> spot_lights;
    std::vector<std::string> meshes;
    std::vector<std::string> skins;
    std::vector<std::string> nodes;
    std::vector<std::string> materials;
    std::vector<std::string> images;
    std::vector<std::string> samplers;
    std::vector<std::string> scenes;
    std::vector<std::string> files;
    std::vector<std::string> external_assets;
    std::vector<std::string> extensions_used;
    std::vector<std::string> extensions_required;
    std::vector<std::string> errors;

    std::vector<std::string> animation_uids;
    std::vector<std::string> camera_uids;
    std::vector<std::string> mesh_uids;
    std::vector<std::string> skin_uids;
    std::vector<std::string> node_uids;
    std::vector<std::string> material_uids;
    std::vector<std::string> image_uids;
    std::vector<std::string> sampler_uids;
    std::vector<std::string> scene_uids;
    std::vector<std::string> file_uids;
    std::vector<std::string> external_asset_uids;

    std::optional<erhe::math::Aabb> bounding_box;
};

class Gltf_device_options
{
public:
    unsigned int transcode_format_preference{0};
    float        max_sampler_anisotropy{1.0f};
    erhe::graphics::Block_encode_format block_encode_format{erhe::graphics::Block_encode_format::none};
    std::size_t                         texture_byte_budget{0};
    std::filesystem::path               texture_cache_directory;
    erhe::graphics::Block_compressor*   block_compressor{nullptr};
};

[[nodiscard]] auto query_gltf_device_options(erhe::graphics::Device& graphics_device) -> Gltf_device_options;

// What a parse reads (R1.1, R12.2). file: a glTF file, which holds authoring
// data alone - the derived-data extensions (ERHE_mesh_optimized,
// ERHE_mesh_topology, ERHE_raytrace_bvh, ERHE_gpu_vertex_streams, the chain of
// ERHE_mesh_lod, ERHE_texture_ktx2, ERHE_pvs) are not read (logged once), so
// the primitives build from their soups. item: a document of derived data (a
// Scene item, a mesh item document), which reads and validates them.
enum class Gltf_document : unsigned int {
    file = 0,
    item = 1
};

// Whether parse_gltf records, per soup primitive, where its accessors' bytes
// are in the source file (erhe::primitive::Triangle_soup_source), so the
// primitive may release its CPU soup after upload and read it back on demand
// (Primitive::release_triangle_soup(); the load.cpu_mesh_data editor
// setting). Only a parse from a file records; see doc/erhe/gltf.md
// "Triangle soup reload".
enum class Triangle_soup_reload : unsigned int {
    none   = 0,
    record = 1
};

struct Gltf_parse_arguments
{
    ::tf::Executor&                           executor;
    Gltf_device_options                       device_options{};
    const std::shared_ptr<erhe::scene::Node>& root_node;
    erhe::scene::Layer_id                     mesh_layer_id{};
    std::filesystem::path                     path;
    bool                                      parallel{true};
    bool                                      fix_spot_lights{false};
    std::span<const std::byte>                glb_data{};
    // item: read and validate the derived-data extensions and attach the
    // accepted payloads to the soup primitives' render shapes
    // (erhe::primitive::Primitive_shape::get_prepared_data()).
    Gltf_document                             document{Gltf_document::file};
    // R3.5: compute the content hashes of the soups and images the parse reads.
    Gltf_content_hash_load                    content_hashes{Gltf_content_hash_load::none};
    Triangle_soup_reload                      triangle_soup_reload{Triangle_soup_reload::none};
};

[[nodiscard]] auto parse_gltf(const Gltf_parse_arguments& arguments) -> Gltf_data;

[[nodiscard]] auto scan_gltf(std::filesystem::path path) -> Gltf_scan;

[[nodiscard]] auto sniff_image_mime_type(const std::vector<std::byte>& bytes) -> std::string;

class Gltf_export_external_asset
{
public:
    std::filesystem::path                            path;
    std::string                                      mime_type;
    std::string                                      name;
    std::string                                      prim_path{};
    erhe::Composition_arc_kind                       kind{erhe::Composition_arc_kind::reference};
    std::vector<erhe::Composition_variant_selection> variant_selections{};
};

class Gltf_export_instance
{
public:
    std::vector<Gltf_export_external_asset> arcs;
    erhe::scene::Instance_flag_overrides    flag_overrides{erhe::scene::Instance_flag_overrides::ignore};
};

enum class User_flag_export : unsigned int {
    nodes     = 0,
    all_items = 1
};

class Gltf_export_asset_reference
{
public:
    std::filesystem::path path;
    std::string           mime_type;
    std::string           uid;
};

class Gltf_export_extension_payloads
{
public:
    std::string                                                             asset;
    std::string                                                             scene;
    std::map<const erhe::scene::Node*, std::string>                         nodes;
    std::map<const erhe::scene::Camera*, std::string>                       cameras;
    std::map<const erhe::primitive::Material*, std::string>                 materials;
    std::map<const erhe::scene::Mesh*, std::string>                         meshes;
    std::map<std::pair<const erhe::scene::Mesh*, std::size_t>, std::string> mesh_primitives;
};

class Gltf_export_extra_mesh
{
public:
    std::string                                name;
    std::shared_ptr<erhe::geometry::Geometry>  geometry;
    std::shared_ptr<erhe::primitive::Material> material;
};

class Gltf_export_index_lookup
{
public:
    std::unordered_map<const erhe::scene::Node*, std::size_t>         node_indices;
    std::unordered_map<const erhe::primitive::Material*, std::size_t> material_indices;
    std::unordered_map<const erhe::scene::Mesh*, std::size_t>         mesh_indices;
    std::vector<std::optional<std::size_t>>                           extra_mesh_indices;
};

// How the exporter writes texture images.
// - source: the retained encoded stream as loaded (PNG / JPEG / Basis KTX2
//   via KHR_texture_basisu). A raw block KTX2 source is written through
//   ERHE_texture_ktx2 and exists only in a document of derived data
//   (Prepared_mesh_data::write): a file parse refuses it as a source (R1.1).
// - ktx2_astc_4x4: the quest Scene item (doc/erhe/gltf.md "Texture items"):
//   every Basis Universal KTX2 image is transcoded to a raw ASTC 4x4 KTX2
//   (all mip levels, SRGB or UNORM from the texture's format, each level
//   Zstandard supercompressed, or not: _uncompressed) on the executor and
//   referenced through ERHE_texture_ktx2; PNG / JPEG images are written as
//   they are. Only with Prepared_mesh_data::write.
enum class Gltf_texture_export : unsigned int {
    source                     = 0,
    ktx2_astc_4x4              = 1,
    ktx2_astc_4x4_uncompressed = 2
};

// What the texture pass of one export did.
class Gltf_export_texture_statistics
{
public:
    std::size_t image_count          {0}; // images written
    std::size_t transcoded_count     {0}; // Basis KTX2 transcoded to raw ASTC 4x4
    std::size_t transcode_failed_count{0}; // transcode failed: written as the Basis source
    std::size_t raw_ktx2_count       {0}; // raw block KTX2 written (transcoded or retained)
    std::size_t source_byte_count    {0}; // encoded bytes of the transcoded sources
    std::size_t transcoded_byte_count{0}; // bytes of the KTX2 files they became
    double      transcode_ms         {0.0}; // wall time of the parallel transcode
};

// What kind of document an export writes (R1.1). none: authoring data alone -
// raw soups, LOD requests (ERHE_mesh_lod settings), source images that core
// glTF or KHR_texture_basisu carries; a scene file. write: derived data -
// triangle-soup primitives as prepared cores with the ERHE_mesh_optimized,
// ERHE_mesh_topology and ERHE_raytrace_bvh extensions, raw block images;
// a prepared asset's Scene item (doc/erhe/gltf.md "Authoring data").
enum class Prepared_mesh_data : unsigned int {
    none  = 0,
    write = 1
};

// What the prepared-mesh-data pass of one export did (filled when
// Gltf_export_arguments::prepared_mesh_data is write).
class Gltf_export_prepared_statistics
{
public:
    std::size_t                        prepared_count             {0}; // unique soup primitives written as prepared cores
    std::size_t                        skipped_count              {0}; // unique soup primitives written as raw soups
    std::map<std::string, std::size_t> skip_reasons;                   // reason -> count
    std::size_t                        bvh_reused_count           {0}; // committed raytrace BVH remapped onto the core
    std::size_t                        bvh_rebuilt_count          {0}; // BVH built over the core
    std::size_t                        bvh_stored_count           {0}; // retained primitive: the BVH its raytrace loaded with
    std::size_t                        bvh_none_count             {0}; // no ERHE_raytrace_bvh written
    std::size_t                        retained_count             {0}; // prepared primitives written back unchanged (subset of prepared_count)
    std::size_t                        dropped_degenerate_triangles{0};
    double                             preparation_ms             {0.0}; // wall time of the parallel preparation
    std::size_t                        world_bake_mesh_count       {0}; // meshes written under the world space node
    std::size_t                        world_bake_placeholder_count{0}; // transform-only nodes left in a baked mesh's place (a child stays there)
    std::size_t                        world_bake_primitive_count  {0}; // soup primitives written in world space
    std::size_t                        world_bake_failed_count     {0}; // planned meshes written unbaked (a primitive did not prepare)
};

// The world-space bake of an export; the editor plans it (doc/editor/world_space_bake.md).
class Gltf_export_world_bake
{
public:
    std::unordered_map<const erhe::scene::Mesh*, glm::mat4> baked_meshes; // world_from_node, relative to the root node
    std::string                                             world_space_node_name{"World Space"};
};


class Gltf_export_arguments
{
public:
    const erhe::scene::Node&                root_node;
    bool                                    binary{true};
    const erhe::scene::Physics_description* physics_data{nullptr};
    std::map<const erhe::scene::Node*, Gltf_export_instance> external_assets;
    std::unordered_set<const erhe::Hierarchy*> folders;
    std::vector<std::string> lost_content;
    std::map<const erhe::primitive::Material*, Gltf_export_asset_reference> material_asset_references;
    std::function<std::shared_ptr<const Gltf_image_source>(const erhe::graphics::Texture*)> image_source_provider;
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations;
    std::vector<std::shared_ptr<erhe::scene::Animation_sequence>> sequences;
    Gltf_export_extension_payloads extension_payloads;
    std::vector<std::string> extensions_used;
    User_flag_export user_flags{User_flag_export::nodes};
    std::unordered_set<const erhe::Item_base*> items_with_written_flags;
    std::unordered_set<const erhe::scene::Mesh*> excluded_meshes;
    uint64_t excluded_item_flag_bits{0};
    uint64_t excluded_item_type_bits{0};
    std::vector<Gltf_export_extra_mesh> extra_meshes;
    std::vector<std::shared_ptr<erhe::primitive::Material>> extra_materials;
    std::vector<std::shared_ptr<erhe::graphics::Texture>>   extra_textures;
    std::function<std::vector<std::pair<std::string, std::string>>(const Gltf_export_index_lookup&)> asset_extensions_builder;
    // The kind of document (Prepared_mesh_data): none (the default) for a
    // scene file, write for a Scene item.
    Prepared_mesh_data prepared_mesh_data{Prepared_mesh_data::none};
    // Executor the per-primitive preparation runs on (one task per unique
    // soup); serial on the calling thread when null.
    ::tf::Executor* executor{nullptr};
    // Receives the prepared-mesh-data statistics when non-null.
    Gltf_export_prepared_statistics* prepared_statistics{nullptr};
    // Texture image form (Gltf_texture_export); source unless a quest Scene
    // item. The transcodes run on 'executor' (serial when null).
    Gltf_texture_export texture_export{Gltf_texture_export::source};
    // Receives the texture statistics when non-null.
    Gltf_export_texture_statistics* texture_statistics{nullptr};
    // Receives the stage and per-stage counts when non-null.
    Gltf_export_progress* progress{nullptr};
    // LOD request of every prepared soup whose primitives carry none
    // (Primitive::lod_settings); its chain is generated over the export core.
    std::optional<erhe::primitive::Lod_settings> default_lod_settings{};
    // Prepare's world-space bake; null for none.
    const Gltf_export_world_bake* world_bake{nullptr};
};

[[nodiscard]] auto export_gltf(const Gltf_export_arguments& arguments) -> std::string;

// The buffer file a text (.gltf) export references.
class Gltf_export_file
{
public:
    std::string            uri;       // relative to the .gltf, percent-encoded
    std::string            file_name; // UTF-8, next to the .gltf
    std::vector<std::byte> bytes;
};

// The files of one export (doc/erhe/gltf.md "Text glTF files"): the .glb or
// .gltf bytes, and for a .gltf the buffer files its JSON references.
class Gltf_export_document
{
public:
    std::string                   bytes;
    std::vector<Gltf_export_file> external_files{};
    std::string                   error{}; // why the document is empty, when it is
    std::vector<std::string>      lost_content{}; // content of the scene that the file does not have, one entry each

    [[nodiscard]] auto empty         () const -> bool { return bytes.empty(); }
    [[nodiscard]] auto get_byte_count() const -> std::size_t;
};

// The export to be written at `path`: a text export (binary false) names its
// buffer file "<stem of path>.bin". Empty when the export failed, as export_gltf().
[[nodiscard]] auto export_gltf_document(const Gltf_export_arguments& arguments, const std::filesystem::path& path) -> Gltf_export_document;

// The export in two steps, for a caller that writes on a worker thread (doc/erhe/gltf.md "Exporting on a worker thread").
class Gltf_export
{
public:
    // Reads every item the document is written from; on the thread that owns the scene. `arguments` outlives this object.
    Gltf_export(const Gltf_export_arguments& arguments, const std::filesystem::path& path);
    ~Gltf_export() noexcept;

    Gltf_export(const Gltf_export&)            = delete;
    Gltf_export& operator=(const Gltf_export&) = delete;

    // export_gltf_document() of what was read; once, on any thread, while the scene may change.
    [[nodiscard]] auto write_document() -> Gltf_export_document;

private:
    class Impl;
    std::unique_ptr<Impl> m_impl;
};

// Writes `document` at `path` and its external files next to it, every file
// through a temporary (erhe::file::write_files_via_temp()); false writes nothing.
[[nodiscard]] auto write_gltf_document(const std::filesystem::path& path, const Gltf_export_document& document) -> bool;

// The buffer file a text export to `path` writes; empty for a .glb.
[[nodiscard]] auto get_gltf_buffer_file_path(const std::filesystem::path& path) -> std::filesystem::path;


[[nodiscard]] auto export_gltf(
    const erhe::scene::Node&                root_node,
    bool                                    binary,
    const erhe::scene::Physics_description* physics_data = nullptr
) -> std::string;

}
