#pragma once

#include "gltf_animation.hpp"
#include "gltf_export_progress.hpp"
#include "gltf_item_flags.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_item/composition_arc.hpp"
#include "erhe_hash/content_hash.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/physics_description.hpp"

#include "erhe_graphics/image_encoder.hpp"
#include "erhe_graphics/image_loader.hpp"
#include "erhe_graphics/ktx2_container.hpp"
#include "erhe_graphics/sampler.hpp"
#include "erhe_graphics/texture_properties.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_scene/instance_override.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace erhe {
    class Typed;
}
namespace erhe::geometry {
    class Geometry;
}
namespace erhe::graphics {
    class Command_buffer;
    class Device;
    class Sampler;
    class Texture;
}
namespace erhe::dataformat {
    class Vertex_format;
}
namespace erhe::primitive {
    class Material;
    class Prepared_primitive_export;
    class Primitive;
    class Primitive_shape;
}
namespace erhe::raytrace {
    class Prebuilt_bvh;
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

// glTF 2.1 top-level "files" array entry (unified file references,
// KhronosGroup/glTF#2590). URI entries are resolved against the glTF
// directory into resolved_path; entries carried inside the asset (data
// URIs / GLB-packed payloads) have an empty resolved_path and embedded set.
class Gltf_file_reference
{
public:
    std::string           name;
    std::string           uid; // glTF 2.1 unique ID; empty when the file does not declare one
    std::string           mime_type;
    std::filesystem::path resolved_path;
    bool                  embedded{false};
};

// glTF 2.1 top-level "externalAssets" array entry (external assets,
// KhronosGroup/glTF#2586): a glTF asset referenced through the "files"
// array which nodes can instantiate. Neither fastgltf nor erhe::gltf
// parses the referenced asset or detects cross-file cycles; the caller
// (the editor's prefab layer) does.
class Gltf_external_asset
{
public:
    std::string name;
    std::string uid; // glTF 2.1 unique ID; empty when the file does not declare one
    std::size_t file_index{0};
};

// One composition arc of a carrier node, from the "arcs" of its ERHE_node extension (doc/gltf_extensions/ERHE_node.md).
class Gltf_instance_arc
{
public:
    std::size_t                                      external_asset_index{0};
    std::string                                      prim_path;
    erhe::Composition_arc_kind                       kind{erhe::Composition_arc_kind::reference};
    std::vector<erhe::Composition_variant_selection> variant_selections;
};

// Where an image's compressed source stream is, so residency can decode it
// and a later export can re-embed it verbatim, byte-exact
// (doc/editor/gltf_scene_roundtrip.md phase 0). Either the bytes themselves
// (a data URI, a parse from memory, a standalone image file a caller read)
// or a byte range of a file, read just in time by read() - parse_gltf keeps
// no image file bytes in memory (doc/erhe/gltf.md "Image source streams").
// GPU-only textures (e.g. editor graph-texture bakes) have no
// Gltf_image_source and are never exported as images.
class Gltf_buffer_reader;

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
    std::vector<std::byte> encoded_bytes; // the stream, when resident; empty when file-backed
    std::string            mime_type;     // "image/png", "image/jpeg", ...

    // File-backed stream: byte_length bytes at file_offset of file_path,
    // which had file_size and file_write_time when the range was recorded.
    std::filesystem::path           file_path;
    std::size_t                     file_offset    {0};
    std::size_t                     byte_length    {0};
    std::uintmax_t                  file_size      {0};
    std::filesystem::file_time_type file_write_time{};

    // Named-buffer stream (an item, doc/erhe/gltf.md "Image source streams"):
    // byte_length bytes at reader_offset of the reader.
    std::shared_ptr<const Gltf_buffer_reader> reader;
    std::uint64_t                             reader_offset{0};

    [[nodiscard]] auto is_file_backed  () const -> bool { return !file_path.empty(); }
    [[nodiscard]] auto is_reader_backed() const -> bool { return static_cast<bool>(reader); }
    // The stream's size, resident or not.
    [[nodiscard]] auto get_byte_count() const -> std::size_t { return (is_file_backed() || is_reader_backed()) ? byte_length : encoded_bytes.size(); }
    // The stream: the resident bytes, or the file or reader range read now. False,
    // with an error logged, when the range cannot be read or the file's size or
    // modification time differs from the recorded ones (it may hold other
    // bytes at the range). Thread-safe; opens and closes the file per call.
    [[nodiscard]] auto read(std::vector<std::byte>& out) const -> bool;
    // At most max_byte_count bytes from the start, with the checks of read().
    [[nodiscard]] auto read_prefix(std::size_t max_byte_count, std::vector<std::byte>& out) const -> bool;

    // XXH3-128 of the stream, set once by the load that reads it (Gltf_content_hash_load
    // compute) or by the editor; nullopt until then. Thread-safe.
    [[nodiscard]] auto get_content_hash() const -> std::optional<erhe::hash::Content_hash>;
    void set_content_hash(const erhe::hash::Content_hash& content_hash) const;

private:
    mutable std::mutex                              m_content_hash_mutex;
    mutable std::optional<erhe::hash::Content_hash> m_content_hash;
};

// Generic ERHE_* vendor-extension passthrough
// (doc/editor/gltf_scene_roundtrip.md phases 1 + 3): raw JSON payloads of
// extensions erhe::gltf has no typed support for, captured per object at
// parse time. Only `ERHE_`-prefixed extension names are captured; typed
// extensions (KHR_*, EXT_*) keep their typed paths.
class Gltf_raw_extensions
{
public:
    // (extension name, minified extension JSON value) pairs.
    std::vector<std::pair<std::string, std::string>> entries;
};

// One glTF image on its way to a Texture. parse_gltf records the encoded
// stream (`source`, the same bytes retained for export) and decodes NOTHING;
// Gltf_image_residency decodes / transcodes the pixels on executor workers
// ahead of the upload, bounded by a decoded-bytes budget, and creating the
// GPU texture from them is the residency step run by whoever owns a command
// buffer (doc/editor/async_asset_loading.md "Image residency").
class Gltf_decoded_image
{
public:
    bool                               requested{false}; // set by the parse, which prepares every image of the file
    bool                               linear   {false}; // color space of the first referencing slot
    bool                               decoded  {false}; // decode finished: info, pixels and ok are valid
    bool                               resident {false}; // texture created and upload recorded
    bool                               ok       {false}; // decode succeeded (valid once decoded)
    bool                               header_malformed{false}; // the texture plan's header probe rejected it (logged there); the decode skips the open
    erhe::graphics::Image_info         info{};
    erhe::graphics::Image_reduction    reduction{};      // from the texture plan, applied by the decode
    std::vector<std::uint8_t>          pixels;           // held from decode until resident
    std::shared_ptr<Gltf_image_source> source;           // encoded stream, decoded from; null when unreadable
    std::string                        name;
    std::string                        uid;              // glTF 2.1 uid, carried onto the Texture
    std::filesystem::path              source_path;
    // Set onto the Texture (doc/erhe/gltf.md "Texture properties"): the file's
    // ERHE_texture_properties, else derived from the first use at the parse.
    erhe::graphics::Texture_properties texture_properties{};
    bool                               texture_properties_stored{false};
    std::vector<std::string>           user_flags;       // of ERHE_item_flags, set onto the Texture last
};

class Gltf_image_decode_queue; // gltf_fastgltf.cpp: worker decode state shared with the tasks
class Gltf_prepared_statistics; // gltf_fastgltf.cpp: prepared mesh data counts shared with the soup sources
class Gltf_source_files;        // gltf_fastgltf.cpp: shared positional read handles of a load's buffer files
} // namespace erhe::gltf
namespace erhe::utility {
    class Memory_budget;
}
namespace erhe::gltf {

// The texture slots of erhe::primitive::Material_texture_samplers. The
// detail blend slot has no core glTF carrier: ERHE_material names its texture.
// Material texture slots cannot be filled during the parse any more (the
// Texture does not exist yet), so the parse records which image belongs in
// which slot and residency assigns them.
enum class Gltf_material_texture_slot : unsigned int {
    base_color         = 0,
    metallic_roughness = 1,
    normal             = 2,
    occlusion          = 3,
    emissive           = 4,
    detail_blend       = 5
};

class Gltf_material_texture_binding
{
public:
    // image_index value for a texture slot that names a sampler but no
    // usable image (a glTF texture whose source cannot be resolved).
    static constexpr std::size_t no_image = ~std::size_t{0};

    std::size_t                material_index{0};
    Gltf_material_texture_slot slot{Gltf_material_texture_slot::base_color};
    std::size_t                image_index{0};
    // Index into Gltf_image_residency::sampler_create_infos. The last entry
    // is the default sampler, used by textures that name none.
    std::size_t                sampler_index{0};
};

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

// One load's textures against its budget (doc/plans/memory_budget.md step 5).
class Gltf_texture_plan
{
public:
    bool        planned         {false}; // plan_textures() ran
    bool        reduced         {false}; // some image has a reduction
    bool        fits            {true};  // planned_byte_count <= budget_byte_count
    std::size_t budget_byte_count   {0};
    std::size_t estimated_byte_count{0}; // as loaded without reductions
    std::size_t planned_byte_count  {0};
    std::size_t image_count         {0}; // requested images with a readable header
    std::size_t encoded_count       {0};
    std::size_t downscaled_count    {0};
};

// The decode and GPU half of image loading, split out of the parse.
// parse_gltf leaves Gltf_data::images empty and every image's encoded stream
// here; nothing in Gltf_data holds a Texture until residency has run, so a
// caller that needs textures (everything today) must drain this before using
// the result.
//
// Decoding runs on executor workers, started by schedule_decodes() (and by
// the blocking entry points), and is bounded by a memory budget: each image's
// decoded pixels hold a lease of it from the start of the decode until the
// upload, and a decode starts only while its lease fits - except a single
// image larger than the budget, which decodes while nothing else holds it.
// So the peak is the budget, not the sum of every image
// (doc/editor/async_asset_loading.md "Image residency"). The budget is the
// one set_memory_budget() gives, shared with other users (the editor's load
// memory budget); without one, the residency uses a budget of its own sized
// by max_decoded_bytes_in_flight.
class Gltf_image_residency
{
public:
    static constexpr std::size_t default_max_decoded_bytes_in_flight = 128 * 1024 * 1024;

    std::vector<Gltf_decoded_image>            decoded_images;            // parallel to Gltf_data::images
    // Sampler descriptions built by the parse; bind_material_textures
    // writes them into the material slots as Material_sampler_state. One
    // entry per glTF sampler plus a trailing default.
    std::vector<erhe::graphics::Sampler_create_info> sampler_create_infos;
    std::vector<Gltf_material_texture_binding> material_texture_bindings;
    // Decode settings, filled by parse_gltf from its arguments. Without an
    // executor, or with parallel_decode false, images decode inline on the
    // residency thread, one per process_next_image* call.
    erhe::graphics::Transcode_format_preference transcode_format_preference{erhe::graphics::Transcode_format_preference::rgba8};
    erhe::graphics::Astc_support               astc_support{erhe::graphics::Astc_support::decode_to_rgba8};
    ::tf::Executor*                            decode_executor{nullptr};
    bool                                       parallel_decode{true};
    std::size_t                                texture_byte_budget{0}; // 0: no budget
    erhe::graphics::Block_encode_format        block_encode_format{erhe::graphics::Block_encode_format::none};
    std::filesystem::path                      reduction_cache_directory; // empty: reduced images are not cached
    erhe::graphics::Block_compressor*          block_compressor{nullptr}; // null: the CPU encodes; called from decode workers
    Gltf_content_hash_load                     content_hashes{Gltf_content_hash_load::none}; // the decode sets each image source's content hash

    // Sets each image's reduction once, before the first decode.
    void plan_textures();
    [[nodiscard]] auto get_texture_plan() const -> const Gltf_texture_plan& { return m_texture_plan; }

    // Share `budget` (the editor's load memory budget) for the decoded
    // pixels. Set before the first decode; without it the residency uses a
    // budget of its own of max_decoded_bytes_in_flight bytes.
    void set_memory_budget(std::shared_ptr<erhe::utility::Memory_budget> budget);

    [[nodiscard]] auto get_pending_image_count() const -> std::size_t;
    // Decoded pixel bytes held right now: decoded and waiting for upload,
    // plus reserved by decodes in progress.
    [[nodiscard]] auto get_pending_byte_count () const -> std::size_t;
    // Largest get_pending_byte_count() seen.
    [[nodiscard]] auto get_pending_byte_high_water() const -> std::size_t;
    // Decoded images so far, by the path that produced their pixels.
    [[nodiscard]] auto get_decode_path_counts() const -> const Gltf_image_decode_path_counts& { return m_decode_path_counts; }

    // Start decode tasks for pending images, in image order, while their
    // decoded bytes fit the memory budget (at most one task per executor
    // worker). max_decoded_bytes_in_flight sizes the residency's own budget
    // when set_memory_budget() gave none. Call it from the residency thread
    // whenever residency runs; a no-op without parallel decode.
    void schedule_decodes(std::size_t max_decoded_bytes_in_flight = default_max_decoded_bytes_in_flight);
    // True when no decode task is running (a task outlives nothing it
    // references, but owners that track their workers wait for this).
    [[nodiscard]] auto is_decode_idle() const -> bool;

    // Create the Texture for the next pending image and record its upload
    // through a blocking_drain Image_transfer, decoding first (waiting for
    // the decode workers) when needed. Returns false when nothing is
    // pending. Must run on a thread that owns the image_transfer and may
    // touch the device. Does NOT flush: a caller driving this itself must
    // flush the Image_transfer before the frame ends (drain() does).
    auto process_next_image(
        Gltf_data&              data,
        erhe::graphics::Device& graphics_device,
        Image_transfer&         image_transfer,
        std::size_t             max_decoded_bytes_in_flight = default_max_decoded_bytes_in_flight
    ) -> bool;

    // Same, for a frame_recording Image_transfer, without ever waiting: the
    // next image whose decode has finished is uploaded, its copies go into
    // command_buffer and the staged bytes come out of
    // remaining_budget_bytes. Returns false when nothing is pending, when no
    // decode has finished yet, or when the budget or the staging ran out -
    // get_pending_image_count() tells "done" from "try again next frame".
    // Decodes are started by schedule_decodes(), not here.
    // The texture object is always created before its pixels are uploaded,
    // so callers see a real erhe::graphics::Texture in Gltf_data::images as
    // soon as an image is processed (plan 2.7 requires this by publish).
    auto process_next_image_into_frame(
        Gltf_data&                      data,
        erhe::graphics::Device&         graphics_device,
        Image_transfer&                 image_transfer,
        erhe::graphics::Command_buffer& command_buffer,
        std::size_t&                    remaining_budget_bytes
    ) -> bool;

    // Assign the parse-recorded image and sampler bindings into the material
    // texture slots. Requires every referenced image to be resident.
    void bind_material_textures(Gltf_data& data) const;

    // Blocking convenience: make every pending image resident and bind the
    // material slots - the behavior a synchronous caller had before the
    // split. Decodes in parallel under the same decoded-bytes budget.
    void drain(
        Gltf_data&              data,
        erhe::graphics::Device& graphics_device,
        Image_transfer&         image_transfer,
        std::size_t             max_decoded_bytes_in_flight = default_max_decoded_bytes_in_flight
    );

private:
    [[nodiscard]] auto get_decode_queue() -> const std::shared_ptr<Gltf_image_decode_queue>&;
    void collect_decoded();
    void decode_inline(std::size_t image_index);
    void release_decoded(std::size_t image_index);
    [[nodiscard]] auto find_next_decoded_image() const -> std::size_t;

    std::shared_ptr<Gltf_image_decode_queue> m_decode_queue;
    std::shared_ptr<erhe::utility::Memory_budget> m_memory_budget; // shared; null: the queue makes its own
    Gltf_image_decode_path_counts            m_decode_path_counts;
    // The image whose frame-recording upload found no budget or staging
    // room; it is retried first, so the staging cap's size mark (which makes
    // smaller requests wait behind it) is always honored by its owner.
    std::size_t                              m_retry_image_index{~std::size_t{0}};
    Gltf_texture_plan                        m_texture_plan;
};

// One KHR_materials_variants mapping, resolved to the objects the parse
// created (doc/erhe/usd_compatibility_design.md X4): the Mesh prim a node
// instantiated from the glTF mesh, which of that prim's primitives the
// mapping names, and the material the variant binds to it. The primitive
// index is the erhe one - a glTF primitive erhe cannot build is skipped, so
// it is not always the glTF primitive index.
class Gltf_material_variant_binding
{
public:
    std::shared_ptr<erhe::scene::Mesh>         mesh;
    std::size_t                                primitive_index{0};
    std::shared_ptr<erhe::primitive::Material> material;
};

// One entry of the asset's KHR_materials_variants "variants" array with the
// bindings its index selects. A primitive that maps no material for a
// variant keeps the material its own "material" names, so it contributes no
// binding to that variant.
class Gltf_material_variant
{
public:
    std::string                                name;
    std::vector<Gltf_material_variant_binding> bindings;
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
    // Parallel to nodes: every parsed prim, whatever its class
    // (doc/erhe/usd_compatibility_design.md C5). A glTF node whose ERHE_node
    // extension names a `prim_class` is a prim of a class that carries no
    // transform - a `Scope` or a `Typed` - so `nodes` holds null at its
    // index and this vector holds the prim; for every other node both hold
    // the same object.
    std::vector<std::shared_ptr<erhe::Typed>>               prims;
    std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
    // Parallel to materials (sized on first use): the ERHE_material "style"
    // name of each material, empty for none. The editor assigns the style
    // item of that name once its library holds it (doc/editor/style_library.md D4).
    std::vector<std::string>                                material_style_names;
    std::vector<std::shared_ptr<erhe::graphics::Texture>>   images;
    // Parallel to images: the retained encoded source stream of each loaded
    // image (null for images that failed to load or were never referenced).
    std::vector<std::shared_ptr<Gltf_image_source>>         image_sources;
    // Deferred GPU half of image loading (see Gltf_image_residency): after
    // parse_gltf every entry of `images` is null and the pixels live here.
    Gltf_image_residency                                    image_residency;
    std::vector<std::string>                                extensions;
    erhe::scene::Physics_description                         physics;
    // KHR_materials_variants (see Gltf_material_variant above), empty when
    // the asset declares no variants.
    std::vector<Gltf_material_variant>                      material_variants;
    // Object-reference local values of the ERHE_* "properties" maps whose
    // name did not resolve during the parse (see Unresolved_object_property);
    // the editor resolves them in its scene once its operations ran.
    std::vector<Unresolved_object_property>                 unresolved_object_properties;
    // ERHE_animation channels whose target is the scene item or an item of it the parse does not hold.
    std::vector<Unresolved_animation_channel>               unresolved_animation_channels;
    // ERHE_sequences, in file order. The caller makes the unresolved animation channels, then judges each arrangement.
    std::vector<erhe::scene::Loaded_animation_sequence>     sequences;

    // glTF 2.1 (see Gltf_file_reference / Gltf_external_asset above).
    // node_external_assets parallels nodes: entry i holds the index into
    // external_assets instantiated by node i, or nullopt. The carrier node
    // itself is parsed as an ordinary (empty) node with its transform;
    // instantiating the referenced asset under it is the caller's job.
    std::vector<Gltf_file_reference>        files;
    std::vector<Gltf_external_asset>        external_assets;
    std::vector<std::optional<std::size_t>> node_external_assets;
    // The arcs of a carrier node in their order, by node index. A carrier without an entry has the one arc of
    // node_external_assets.
    std::map<std::size_t, std::vector<Gltf_instance_arc>> node_instance_arcs;
    // The sparse overrides a carrier node's ERHE_node extension holds, by
    // node index (doc/erhe/usd_compatibility_design.md X2). The parse records them;
    // the caller applies them when it attaches the external asset's content.
    std::map<std::size_t, std::vector<erhe::scene::Instance_override>> node_instance_overrides;

    // Captured ERHE_* extension payloads (see Gltf_raw_extensions). The
    // per-object vectors parallel the object vectors above;
    // mesh_primitive_extensions is indexed [mesh][primitive].
    Gltf_raw_extensions                           asset_extensions;
    Gltf_raw_extensions                           scene_extensions; // first scene (only one is parsed)
    std::vector<Gltf_raw_extensions>              node_extensions;
    std::vector<Gltf_raw_extensions>              camera_extensions;
    std::vector<Gltf_raw_extensions>              material_extensions;
    std::vector<Gltf_raw_extensions>              mesh_extensions;
    std::vector<std::vector<Gltf_raw_extensions>> mesh_primitive_extensions;

    // Prepared mesh data outcome of the parse (see Gltf_prepared_mesh_statistics).
    // With Mesh_payload_load::deferred the payloads are validated by the
    // build jobs; finish_prepared_mesh_statistics() fills this afterwards.
    Gltf_prepared_mesh_statistics                 prepared_mesh_statistics;
    // The statistics the payload validations record into (shared with the
    // soup sources of a deferred load).
    std::shared_ptr<Gltf_prepared_statistics>     prepared_statistics;
    // The buffer files of a parse from a file, held open for positional
    // reads while the load reads the primitives' payloads; closed by
    // close_source_files() (doc/erhe/gltf.md "Reading buffers by range").
    std::shared_ptr<Gltf_source_files>            source_files;
    // The asset-root ERHE_pvs extension (doc/erhe/gltf.md "PVS items"):
    // the scene's potentially visible set database, ready, its columns
    // naming the parsed nodes' glTF uids; null when the file has none or
    // the extension was rejected.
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

    // glTF 2.1 unique IDs (KhronosGroup/glTF#2597), parallel to the name
    // vectors above; empty string when the object declares no uid. Lights
    // are extension-hosted (KHR_lights_punctual) and cannot carry uids.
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

    // Combined default-scene AABB computed from POSITION accessor min/max
    // (required by the glTF spec) transformed through the node hierarchy;
    // no buffer data is read. Bind-pose bounds: skinning, morph targets and
    // GPU instancing are not applied, and quantized (KHR_mesh_quantization)
    // positions are read as stored. nullopt when the file declares no
    // usable position bounds.
    std::optional<erhe::math::Aabb> bounding_box;
};

// The two device-derived values the parse needs. Queried by the caller on
// the main thread and passed in by value, so parse_gltf itself never touches
// an erhe::graphics::Device - which is what makes it safe to run on a worker
// (doc/editor/async_asset_loading_design.md 2.3 invariant 1). See
// query_gltf_device_options().
class Gltf_device_options
{
public:
    erhe::graphics::Transcode_format_preference transcode_format_preference{
        erhe::graphics::Transcode_format_preference::rgba8
    };
    // native when the device samples ASTC 4x4 (UNORM and SRGB): raw ASTC
    // KTX2 images then upload as stored, else they are decoded to RGBA8.
    erhe::graphics::Astc_support astc_support{erhe::graphics::Astc_support::decode_to_rgba8};
    float max_sampler_anisotropy{1.0f};
    // Forwarded to Gltf_image_residency.
    erhe::graphics::Block_encode_format block_encode_format{erhe::graphics::Block_encode_format::none};
    std::size_t                         texture_byte_budget{0};
    std::filesystem::path               texture_cache_directory;
    // Encodes the reduction's levels on the GPU; outlives the load and its decode workers. Null: CPU encoders.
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

// Whether parse_gltf offers a primitive's ERHE_raytrace_bvh to its raytrace.
// ignore reads the primitive as one without it: the BVH is built in memory
// (a prepared run whose BVH items carry another stamp, R11.4).
enum class Stored_bvh_use : unsigned int {
    ignore = 0,
    use    = 1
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

// When a soup primitive's payload (its triangle soup and the validation of
// its prepared mesh data) is read. in_parse: parse_gltf reads it, every soup
// primitive is complete when the parse returns. deferred: a primitive whose
// bytes are in the file gets a source and its counts only
// (erhe::primitive::Primitive(source, counts)); the caller reads the
// payload per primitive with Primitive::load_payload(), one job each
// (doc/editor/async_asset_loading.md "Mesh build jobs"), and calls
// finish_prepared_mesh_statistics() after the last one. A parse from memory
// always reads in the parse.
enum class Mesh_payload_load : unsigned int {
    in_parse = 0,
    deferred = 1
};

// The bytes of a named external glTF buffer (doc/erhe/gltf.md "Mesh items").
// read_at() runs on any thread, in parallel.
class Gltf_buffer_reader
{
public:
    virtual ~Gltf_buffer_reader() noexcept = default;
    // Fills `out` with the bytes at `offset`; false when the range is not there.
    [[nodiscard]] virtual auto read_at(std::uint64_t offset, std::span<std::byte> out) const -> bool = 0;
    // close_source_files(): the load's reads are done; release what they hold open (read_at() still works).
    virtual void close() const {}
};

// The reader of a buffer uri; null for a uri it does not know (read as a file path).
using Gltf_buffer_resolver = std::function<std::shared_ptr<const Gltf_buffer_reader>(std::string_view uri)>;

struct Gltf_parse_arguments
{
    ::tf::Executor&                           executor;
    Gltf_device_options                       device_options{};
    const std::shared_ptr<erhe::scene::Node>& root_node;
    erhe::scene::Layer_id                     mesh_layer_id{};
    std::filesystem::path                     path;
    // Run image decode, mesh parsing and animation parsing as parallel
    // executor tasks (GPU uploads always stay on the calling thread). When
    // false every parse step runs inline, serially.
    bool                                      parallel{true};
    // Workaround for broken glTF exports of spot lights (--fix-spot-lights):
    // when true, every parsed spot light gets its color value pushed to
    // 1.0 (hue and saturation kept), its intensity forced to 1000 and
    // its inner cone made half as wide as the outer one. Other light types are untouched.
    bool                                      fix_spot_lights{false};
    // When non-empty, parse this in-memory GLB instead of reading `path`
    // (`path` is then used only for logging and base-directory resolution).
    // All buffers and images must be embedded in the GLB, as with assets
    // delivered by OpenXR XR_FB_render_model / XR_EXT_render_model.
    std::span<const std::byte>                glb_data{};
    // When set, read the GLB through this reader instead of the file at `path`
    // (a GLB held in a container item): the JSON chunk for the parse, the BIN
    // chunk by range, as a file's (`path` names it in logs and resolves URIs).
    std::shared_ptr<const Gltf_buffer_reader> glb_reader{};
    std::uint64_t                             glb_size{0};
    // item: read and validate the derived-data extensions and attach the
    // accepted payloads to the soup primitives' render shapes
    // (erhe::primitive::Primitive_shape::get_prepared_data()).
    Gltf_document                             document{Gltf_document::file};
    // R3.5: compute the content hashes of the soups and images the parse reads.
    Gltf_content_hash_load                    content_hashes{Gltf_content_hash_load::none};
    Triangle_soup_reload                      triangle_soup_reload{Triangle_soup_reload::none};
    Mesh_payload_load                         mesh_payload{Mesh_payload_load::in_parse};
    // Named external buffers (mesh items); empty: every buffer uri is a file.
    Gltf_buffer_resolver                      buffer_resolver{};
    Stored_bvh_use                            stored_bvh_use{Stored_bvh_use::use};
};

[[nodiscard]] auto parse_gltf(const Gltf_parse_arguments& arguments) -> Gltf_data;

// Copies the prepared mesh data statistics the payload validations recorded
// into Gltf_data::prepared_mesh_statistics and logs the per-file summary
// line. parse_gltf calls it itself unless the payloads are deferred; then
// the caller calls it once every payload is loaded.
void finish_prepared_mesh_statistics(Gltf_data& data, const std::filesystem::path& path);

// Closes the buffer file handles the load read the primitive payloads
// through. parse_gltf closes them itself unless the payloads are deferred;
// then the caller closes them once every payload is loaded. Later reads (a
// released soup read back) open the file for that read only, so no handle
// stays open and a save may replace the file.
void close_source_files(Gltf_data& data);

[[nodiscard]] auto scan_gltf(std::filesystem::path path) -> Gltf_scan;

// Sniff the media type of an encoded image stream from its magic bytes
// ("image/png", "image/jpeg", ...); empty when unrecognized. Used for
// Gltf_image_source retention and export-side fallbacks.
[[nodiscard]] auto sniff_image_mime_type(const std::vector<std::byte>& bytes) -> std::string;

// One arc of an instance to write: a glTF 2.1 external-asset reference in the
// deduplicated "files" / "externalAssets" entries. What the glTF 2.1 entry
// cannot state is in the ERHE_node "arcs" (doc/gltf_extensions/ERHE_node.md).
class Gltf_export_external_asset
{
public:
    std::filesystem::path                            path;      // relative to the exported file, or absolute; written percent-encoded (doc/erhe/gltf.md "File uris")
    std::string                                      mime_type; // "model/gltf+json" or "model/gltf-binary"
    std::string                                      name;      // externalAssets entry name
    std::string                                      prim_path{}; // the prim of a USD file, empty for its default prim and for a glTF file
    erhe::Composition_arc_kind                       kind{erhe::Composition_arc_kind::reference};
    std::vector<erhe::Composition_variant_selection> variant_selections{};
};

// A node to write as an instance: its arcs in their order, at least one. The
// content of the arcs is not written, the referenced files supply it.
class Gltf_export_instance
{
public:
    std::vector<Gltf_export_external_asset> arcs;
    // Whether ERHE_node "overrides" has the user flags that the instance's items have of their own.
    erhe::scene::Instance_flag_overrides    flag_overrides{erhe::scene::Instance_flag_overrides::ignore};
};

// Which items keep the user flags (doc/gltf_extensions/flags.md "User flags"), such as lock_edit.
enum class User_flag_export : unsigned int {
    nodes     = 0, // a plain export: the nodes alone, in ERHE_node
    all_items = 1  // a scene file: every item; one without a place for its flags is in Gltf_export_document::lost_content
};

// A cross-container asset reference to write on export
// (doc/gltf_extensions/ERHE_asset_reference.md, asset-manager plan phase
// R6): the mapped material exports as a name-only stub carrying an
// ERHE_asset_reference extension {file: <files array index>, uid}, with the
// defining container listed in the glTF 2.1 "files" array. The stub's own
// name doubles as the 2.1 conforming-name fallback identifier, so no
// name/type fields exist here. Proxy materials are NOT uid-stamped: their
// identity lives in the defining container, and stamping would mutate the
// shared item's uid.
class Gltf_export_asset_reference
{
public:
    std::filesystem::path path;      // relative to the exported file, or absolute; written percent-encoded (doc/erhe/gltf.md "File uris")
    std::string           mime_type; // "model/gltf+json" or "model/gltf-binary"
    std::string           uid;       // target uid within the container; empty = name fallback
};

// Raw JSON members to splice into exported objects' "extensions" objects
// (doc/editor/gltf_scene_roundtrip.md phase 3). Each string holds one or more
// comma-separated members, e.g. R"("ERHE_node":{"flags":["hidden"]})" - no
// surrounding braces. Keyed by the erhe objects the exporter maps to glTF
// indices; payloads for objects that do not end up in the export are
// skipped with a warning.
class Gltf_export_extension_payloads
{
public:
    std::string                                                             asset;
    std::string                                                             scene;
    std::map<const erhe::scene::Node*, std::string>                         nodes;
    std::map<const erhe::scene::Camera*, std::string>                       cameras;
    std::map<const erhe::primitive::Material*, std::string>                 materials;
    std::map<const erhe::scene::Mesh*, std::string>                         meshes;
    std::map<std::pair<const erhe::scene::Mesh*, std::size_t>, std::string> mesh_primitives; // (mesh, primitive index)
};

// One material binding to write into an exported primitive's
// KHR_materials_variants "mappings" (doc/erhe/usd_compatibility_design.md X4). A
// binding whose mesh or primitive is not in the export is skipped with a
// warning; the primitive's own "material" stays what it is either way.
class Gltf_export_material_variant_binding
{
public:
    const erhe::scene::Mesh*                   mesh{nullptr};
    std::size_t                                primitive_index{0};
    std::shared_ptr<erhe::primitive::Material> material;
};

// One entry of the exported asset's KHR_materials_variants "variants" array.
class Gltf_export_material_variant
{
public:
    std::string                                       name;
    std::vector<Gltf_export_material_variant_binding> bindings;
};

// An extra glTF mesh to export that no node references, carrying one
// geometry-normative primitive (the ERHE_geometry accessor/dump path).
// Used by the editor for brush geometry (doc/editor/gltf_scene_roundtrip.md
// phase 3, ERHE_brushes).
class Gltf_export_extra_mesh
{
public:
    std::string                                name;
    std::shared_ptr<erhe::geometry::Geometry>  geometry;
    std::shared_ptr<erhe::primitive::Material> material; // optional primitive material
};

// glTF indices assigned during export, handed to asset_extensions_builder
// so asset-root extension payloads (ERHE_brushes, ERHE_node_graphs,
// ERHE_collections) can reference exported objects by index - the indices
// only exist once the export passes have run.
class Gltf_export_index_lookup
{
public:
    std::unordered_map<const erhe::scene::Node*, std::size_t>         node_indices;
    std::unordered_map<const erhe::primitive::Material*, std::size_t> material_indices;
    std::unordered_map<const erhe::scene::Mesh*, std::size_t>         mesh_indices;
    // Parallels Gltf_export_arguments::extra_meshes; nullopt for entries
    // that could not be exported (missing geometry).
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
[[nodiscard]] constexpr auto is_raw_block_texture_export(const Gltf_texture_export texture_export) -> bool
{
    return (texture_export == Gltf_texture_export::ktx2_astc_4x4) || (texture_export == Gltf_texture_export::ktx2_astc_4x4_uncompressed);
}
[[nodiscard]] constexpr auto is_uncompressed_texture_export(const Gltf_texture_export texture_export) -> bool
{
    return texture_export == Gltf_texture_export::ktx2_astc_4x4_uncompressed;
}

// Which soup the file holds a primitive's accessors as.
enum class Gltf_written_soup : unsigned int
{
    retained_core = 0, // the shape's soup, its retained prepared core
    soup,              // the shape's soup, raw
    authoring          // the shape's authoring soup, raw (doc/erhe/primitive.md "Authoring soup")
};
class Gltf_export_written_primitive
{
public:
    std::shared_ptr<erhe::primitive::Primitive> primitive;
    std::size_t                                 mesh_index     {0};
    std::size_t                                 primitive_index{0};
    Gltf_written_soup                           soup{Gltf_written_soup::retained_core};
};
class Gltf_export_written_image
{
public:
    const erhe::graphics::Texture* texture    {nullptr};
    std::size_t                    image_index{0};
};
// Where an export wrote data a later rebind can point sources at
// (rebind_sources_to_written_file()): the primitives whose soup the file holds
// as it is (a retained prepared core, a raw soup, an authoring soup), and the
// images written from their source stream unchanged.
class Gltf_export_written_layout
{
public:
    std::vector<Gltf_export_written_primitive> retained_primitives;
    std::vector<Gltf_export_written_image>     source_images;
};

// What rebind_sources_to_written_file() did.
class Gltf_rebind_result
{
public:
    std::size_t primitive_count{0}; // render shapes given a source in the written file
    std::size_t failed_count   {0}; // retained primitives the written file could not describe
    // New file-backed sources of the images written unchanged, for the
    // owner of the texture's source to install.
    std::vector<std::pair<const erhe::graphics::Texture*, std::shared_ptr<Gltf_image_source>>> image_sources;
};

// After a save of `layout` into `path` that replaced the file sources read
// from (doc/erhe/gltf.md "Rebinding after a save"): reads the written file's
// JSON and gives every retained primitive whose soup source references
// `path` a new source over its accessors in the new file, and makes a
// file-backed source for each image written unchanged. Main thread, with no
// load reading the primitives.
[[nodiscard]] auto rebind_sources_to_written_file(const std::filesystem::path& path, const Gltf_export_written_layout& layout) -> Gltf_rebind_result;

// The two paths name the same existing file.
[[nodiscard]] auto is_same_file(const std::filesystem::path& lhs, const std::filesystem::path& rhs) -> bool;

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
    std::size_t texture_item_count   {0}; // images written against Texture items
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
    std::size_t                        gpu_vertex_stream_count    {0}; // prepared primitives written with ERHE_gpu_vertex_streams
    std::size_t                        gpu_vertex_stream_skipped  {0}; // prepared primitives the GPU formats cannot express
    double                             gpu_vertex_stream_ms       {0.0}; // packing time of the GPU vertex streams, summed over the parallel preparation tasks
    // ERHE_mesh_lod, over the unique prepared soups whose primitive has a LOD
    // request (Primitive::lod_settings, else Gltf_export_arguments::
    // default_lod_settings); soups without either get no chain.
    std::size_t                        lod_stored_count           {0}; // retained core: its stored chain written back
    std::size_t                        lod_generated_count        {0}; // chain generated over the export core with the request's settings
    std::size_t                        lod_none_count             {0}; // request, but the core does not simplify: no chain written
    double                             lod_ms                     {0.0}; // chain time, summed over the parallel preparation tasks
    std::size_t                        world_bake_mesh_count       {0}; // meshes written under the world space node
    std::size_t                        world_bake_placeholder_count{0}; // transform-only nodes left in a baked mesh's place (a child stays there)
    std::size_t                        world_bake_primitive_count  {0}; // soup primitives written in world space
    std::size_t                        world_bake_failed_count     {0}; // planned meshes written unbaked (a primitive did not prepare)
    std::size_t                        mesh_item_count             {0}; // unique primitives written against a mesh item (Gltf_export_arguments::mesh_item_provider)
    std::size_t                        world_mesh_item_count       {0}; // baked mesh primitives written against a World-space mesh item (world_mesh_item_provider)
};

// The world-space bake of an export; the editor plans it (doc/editor/world_space_bake.md).
class Gltf_export_world_bake
{
public:
    std::unordered_map<const erhe::scene::Mesh*, glm::mat4> baked_meshes; // world_from_node, relative to the root node
    std::string                                             world_space_node_name{"World Space"};
};


// The running device's vertex layouts, for an export that writes each
// prepared primitive's GPU-ready vertex streams (ERHE_gpu_vertex_streams,
// doc/erhe/gltf.md "GPU vertex streams on export"; mesh items): the
// base and optimized formats, skinned or not (a primitive whose soup has
// joint attributes uses the skinned pair), the index format and the encoder
// version. The editor fills it from its Mesh_memory.
class Gltf_gpu_vertex_formats
{
public:
    const erhe::dataformat::Vertex_format* base             {nullptr};
    const erhe::dataformat::Vertex_format* base_skinned     {nullptr};
    const erhe::dataformat::Vertex_format* optimized        {nullptr};
    const erhe::dataformat::Vertex_format* optimized_skinned{nullptr};
    erhe::dataformat::Format               index_type       {erhe::dataformat::Format::format_32_scalar_uint};
    int                                    encoding_version {0};
};

// What a prepared export writes for one primitive: one payload and its
// self-contained JSON meta (doc/erhe/gltf.md "Mesh items").
class Gltf_mesh_item
{
public:
    std::vector<std::byte> payload;
    std::string            meta;
};

// Writes the item of one prepared primitive, without its BVH; with
// gpu_vertex_formats (null for none) its GPU vertex streams too. Thread-safe.
[[nodiscard]] auto write_mesh_item(
    const erhe::primitive::Prepared_primitive_export& prepared,
    const Gltf_gpu_vertex_formats*                    gpu_vertex_formats
) -> Gltf_mesh_item;

// The Raytrace BVH of a prepared primitive as an item of its own: the
// ERHE_raytrace_bvh views as one payload and the extension as its meta
// (doc/erhe/gltf.md "Raytrace BVH items").
class Gltf_raytrace_bvh_item
{
public:
    std::vector<std::byte> payload;
    std::string            meta;
};

// Thread-safe.
[[nodiscard]] auto write_raytrace_bvh_item(const erhe::raytrace::Prebuilt_bvh& bvh) -> Gltf_raytrace_bvh_item;

// A scene's potentially visible set database as an item: the three ERHE_pvs
// payloads as one payload and a meta naming its columns by node uid
// (doc/erhe/gltf.md "PVS items").
class Gltf_pvs_item
{
public:
    std::vector<std::byte> payload;
    std::string            meta;
};

// Nullopt when the database is not ready (logged). Thread-safe.
[[nodiscard]] auto write_pvs_item(const erhe::scene::Pvs_database& database) -> std::optional<Gltf_pvs_item>;

// An item an export writes against: its buffer uri and meta.
class Gltf_item_reference
{
public:
    std::string uri;
    std::string meta;
};

// A material slot written against a Texture item in place of the texture the
// slot holds (doc/erhe/gltf.md "Material overrides"); an empty uri writes the slot empty.
class Gltf_slot_texture_item
{
public:
    Gltf_item_reference                               item;
    std::string                                       image_name;
    erhe::graphics::Texture_properties                properties;  // its image's ERHE_texture_properties
    std::optional<erhe::graphics::Sampler_mipmap_mode> mipmap_mode; // replaces the slot sampler's
};

// What an export writes for a material in place of its own channel layout and
// slot textures; a slot without a value is written as the material holds it.
class Gltf_material_override
{
public:
    erhe::primitive::Normalmap_encoding   normalmap_encoding{erhe::primitive::Normalmap_encoding::right_handed_three_channel};
    erhe::primitive::Texture_channel      metallic_channel  {erhe::primitive::Texture_channel::b};
    erhe::primitive::Texture_channel      roughness_channel {erhe::primitive::Texture_channel::g};
    erhe::primitive::Texture_channel      occlusion_channel {erhe::primitive::Texture_channel::r};
    std::optional<Gltf_slot_texture_item> base_color;
    std::optional<Gltf_slot_texture_item> metallic_roughness;
    std::optional<Gltf_slot_texture_item> normal;
    std::optional<Gltf_slot_texture_item> occlusion;
    std::optional<Gltf_slot_texture_item> emissive;
};

// A mesh item an export writes a primitive against, with the BVH item its
// ERHE_raytrace_bvh reads (none: the primitive is written without one).
class Gltf_mesh_item_reference
{
public:
    std::string                        uri;
    std::string                        meta;
    std::optional<Gltf_item_reference> raytrace_bvh{};
};

// What load_mesh_item_primitive() loads: one mesh item, with its BVH item when
// the reference names one, through a resolver that knows both uris.
class Gltf_mesh_item_load_arguments
{
public:
    ::tf::Executor&          executor; // the parse runs serially; nothing is spawned
    Gltf_mesh_item_reference reference;
    Gltf_buffer_resolver     buffer_resolver;
    std::filesystem::path    path;     // names the store in logs
    Triangle_soup_reload     triangle_soup_reload{Triangle_soup_reload::record};
    Mesh_payload_load        mesh_payload{Mesh_payload_load::in_parse};
};

// The primitive of one mesh item as a parse of a mesh item document of that
// item makes it (doc/erhe/gltf.md "Mesh item documents"): a prepared soup
// primitive whose soup is the item's core, read through the resolver; null
// with out_error set when the item does not parse. Any thread.
[[nodiscard]] auto load_mesh_item_primitive(const Gltf_mesh_item_load_arguments& arguments, std::string& out_error) -> std::shared_ptr<erhe::primitive::Primitive>;

class Gltf_export_arguments
{
public:
    const erhe::scene::Node& root_node;
    bool                     binary{true};
    // Optional KHR_implicit_shapes + KHR_physics_rigid_bodies content built
    // by the editor (see editor parsers/gltf_physics_export.hpp).
    const erhe::scene::Physics_description* physics_data{nullptr};
    // Nodes to export as glTF 2.1 externalAsset instances. When any entry
    // is emitted, the asset is written with version + minVersion "2.1";
    // otherwise the exporter keeps writing plain glTF 2.0.
    std::map<const erhe::scene::Node*, Gltf_export_instance> external_assets{};
    // Prims without Item_flags::content that are content of the scene all the same: the folders outside the content library.
    std::unordered_set<const erhe::Hierarchy*> folders{};
    // What the caller knows that the file cannot hold: the first entries of Gltf_export_document::lost_content.
    std::vector<std::string> lost_content{};
    // Materials to export as ERHE_asset_reference proxies (stub + key)
    // instead of full data (see Gltf_export_asset_reference above): library
    // reference entries whose definition lives in another container.
    // Emitting any proxy declares ERHE_asset_reference and, via the files
    // array, glTF 2.1.
    std::map<const erhe::primitive::Material*, Gltf_export_asset_reference> material_asset_references{};
    // Returns the retained encoded source stream for a texture (see
    // Gltf_image_source), or null when the texture has no exportable
    // source - such texture slots are skipped on export. When the provider
    // itself is empty, no images / textures / samplers are exported at all
    // (pre-phase-0 behavior). Asked once per texture, on the thread that
    // makes the Gltf_export.
    std::function<std::shared_ptr<const Gltf_image_source>(const erhe::graphics::Texture*)> image_source_provider{};
    // Animations to export (the editor passes the content-library
    // animations). Channels core glTF cannot carry are written in
    // ERHE_animation (doc/gltf_extensions/ERHE_animation.md); channels
    // targeting content outside the export are named in one warning per animation.
    std::vector<std::shared_ptr<erhe::scene::Animation>> animations{};
    // Sequences to export, written to ERHE_sequences in this order (doc/gltf_extensions/ERHE_sequences.md). An animation
    // one of them places is written even when no channel of it can be.
    std::vector<std::shared_ptr<erhe::scene::Animation_sequence>> sequences{};
    // ERHE_* extension payloads to attach to exported objects; the caller
    // must also list each extension name in extensions_used.
    Gltf_export_extension_payloads extension_payloads{};
    // Extension names to declare in the asset's extensionsUsed (for the
    // extension_payloads above).
    std::vector<std::string> extensions_used{};
    User_flag_export user_flags{User_flag_export::nodes};
    // Items whose user flags the caller's own payloads hold.
    std::unordered_set<const erhe::Item_base*> items_with_written_flags{};
    // Mesh prims to skip in the node pass (the node exports without
    // its mesh): baked artifacts that are rebuilt on load, e.g. graph-mesh
    // controlled meshes (doc/editor/gltf_scene_roundtrip.md phase 3
    // exclusion hook).
    std::unordered_set<const erhe::scene::Mesh*> excluded_meshes{};
    // Keep the node and its children, with its mesh data omitted.
    std::unordered_set<const erhe::scene::Mesh*> excluded_mesh_data{};
    // Items the application keeps out of the file: a prim whose flag bits
    // meet excluded_item_flag_bits (the editor's rendertarget meshes, UI
    // quads rendered into every frame with no serializable source image)
    // exports without its mesh, and a prim whose type bits meet
    // excluded_item_type_bits (the editor's joint prims, written from the
    // physics description instead) is skipped in the node pass.
    uint64_t excluded_item_flag_bits{0};
    uint64_t excluded_item_type_bits{0};
    // Extra unreferenced meshes to export (see Gltf_export_extra_mesh).
    std::vector<Gltf_export_extra_mesh> extra_meshes{};
    // KHR_materials_variants to write (see Gltf_export_material_variant):
    // the asset's variant names and, per variant, the material each mapped
    // primitive binds. Emitting any variant declares the extension.
    std::vector<Gltf_export_material_variant> material_variants{};
    // Materials to export even when no exported mesh references them (the
    // exporter is otherwise lazy: process_material only runs for referenced
    // materials): a scene's library materials, and R7 make-external's
    // single-material asset container files.
    std::vector<std::shared_ptr<erhe::primitive::Material>> extra_materials{};
    // Textures to export even when no exported material references them (a scene's library textures); a parse loads
    // every image of a file, so each comes back as a texture.
    std::vector<std::shared_ptr<erhe::graphics::Texture>> extra_textures{};
    // Called after all objects are emitted (glTF indices known); returns
    // (extension name, extension JSON value) pairs to attach to the asset
    // root, e.g. ("ERHE_brushes", "{\"brushes\":[...]}"). Each returned
    // name is declared in extensionsUsed automatically.
    std::function<std::vector<std::pair<std::string, std::string>>(const Gltf_export_index_lookup&)> asset_extensions_builder{};
    // Called in the same place as asset_extensions_builder, for per-node
    // payloads that name a glTF index (an extension field naming another
    // node): returns (node, extension members) pairs, in the "member" form
    // extension_payloads uses, merged into that node's payload. A node
    // outside the export is skipped with a warning. The caller lists the
    // extension names in extensions_used, as it does for extension_payloads.
    std::function<std::vector<std::pair<const erhe::scene::Node*, std::string>>(const Gltf_export_index_lookup&)> node_extensions_builder{};
    // The kind of document (Prepared_mesh_data): none (the default) for a
    // scene file, write for a Scene item. Geometry-normative primitives
    // (ERHE_geometry) are written the same in both.
    Prepared_mesh_data prepared_mesh_data{Prepared_mesh_data::none};
    // Executor the per-primitive preparation runs on (one task per unique
    // soup); serial on the calling thread when null.
    ::tf::Executor* executor{nullptr};
    // Receives the prepared-mesh-data statistics when non-null.
    Gltf_export_prepared_statistics* prepared_statistics{nullptr};
    // Texture image form (Gltf_texture_export); source unless a quest Scene
    // item. The transcodes run on 'executor' (serial when null).
    Gltf_texture_export texture_export{Gltf_texture_export::source};
    // When non-null (and prepared_mesh_data is write), each prepared
    // primitive is written with GPU-ready vertex streams in these layouts:
    // the base streams are its core accessors, the optimized ones are named
    // by ERHE_gpu_vertex_streams.
    const Gltf_gpu_vertex_formats* gpu_vertex_formats{nullptr};
    // Receives the texture statistics when non-null.
    Gltf_export_texture_statistics* texture_statistics{nullptr};
    // Receives where the retained primitives and the unchanged images were
    // written when non-null (rebind_sources_to_written_file()).
    Gltf_export_written_layout*     written_layout{nullptr};
    // A PVS item (write_pvs_item()) the asset-root ERHE_pvs extension is
    // written against, with no bytes; a column uid that names no exported
    // node skips the extension (logged).
    std::optional<Gltf_item_reference> pvs_item{};
    // Receives the stage and per-stage counts when non-null.
    Gltf_export_progress* progress{nullptr};
    // LOD request of every prepared soup whose primitives carry none
    // (Primitive::lod_settings); its chain is generated over the export core.
    std::optional<erhe::primitive::Lod_settings> default_lod_settings{};
    // Prepare's world-space bake; null for none.
    const Gltf_export_world_bake* world_bake{nullptr};
    // Per primitive shape, soup or geometry-normative, the mesh item to write
    // it against (no bytes, no preparation, no ERHE_geometry), or nullopt;
    // baked meshes do not use it.
    std::function<std::optional<Gltf_mesh_item_reference>(const erhe::primitive::Primitive_shape&)> mesh_item_provider{};
    // Per texture, the Texture item (a raw block KTX2 image or a PNG / JPEG
    // source image, doc/erhe/gltf.md "Texture items") its image is written
    // against, with no bytes; nullopt writes the image as texture_export says.
    // Asked while the document is written: the texture is a key, not read.
    std::function<std::optional<Gltf_item_reference>(const erhe::graphics::Texture&)> texture_item_provider{};
    // Per material, what is written in place of its channel layout and slot textures, or nullopt.
    std::function<std::optional<Gltf_material_override>(const erhe::primitive::Material&)> material_override{};
    // Per primitive of a world_bake mesh, the World-space mesh item to write it
    // against, or nullopt; a baked mesh with an item for every primitive is
    // written from them and prepares nothing (doc/erhe/gltf.md "Mesh items").
    std::function<std::optional<Gltf_mesh_item_reference>(const erhe::scene::Mesh&, std::size_t primitive_index)> world_mesh_item_provider{};
    // Not empty: the document holds one node and one mesh per reference, in
    // order, each mesh one primitive written against its item; root_node's
    // tree is not written (doc/erhe/gltf.md "Mesh item documents").
    std::vector<Gltf_mesh_item_reference> mesh_item_document{};
};

// What a Texture item's meta holds (doc/erhe/gltf.md "Texture items"); the
// payload is a raw block KTX2 file or a PNG / JPEG source image.
class Gltf_texture_item_meta
{
public:
    std::uint64_t byte_length{0};
    std::string   mime_type; // "image/ktx2", "image/png" or "image/jpeg"
};
// The meta JSON of a raw block KTX2 file; empty when the bytes do not parse.
[[nodiscard]] auto make_texture_item_meta(std::span<const std::uint8_t> ktx2) -> std::string;
// The meta JSON of a PNG / JPEG source image held as it is; empty for any other bytes.
[[nodiscard]] auto make_source_image_item_meta(std::span<const std::uint8_t> image) -> std::string;
[[nodiscard]] auto parse_texture_item_meta(std::string_view meta) -> std::optional<Gltf_texture_item_meta>;

// The file's bytes, or an empty string when the export failed: a texture
// source the file must carry could not be read (Gltf_image_source::read(),
// its file changed since the load). Callers write nothing then. A text
// export holding buffer data fails here: it needs export_gltf_document().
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

    // export_gltf_document() of what was read; on any thread, while the scene may change. A second call is refused with an error.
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


// Convenience wrapper without glTF 2.1 external assets.
[[nodiscard]] auto export_gltf(
    const erhe::scene::Node&                root_node,
    bool                                    binary,
    const erhe::scene::Physics_description* physics_data = nullptr
) -> std::string;

}
