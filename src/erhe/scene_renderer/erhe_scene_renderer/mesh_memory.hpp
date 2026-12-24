#pragma once

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/buffer_transfer_queue.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/buffer_info.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene_renderer/buffer_pool.hpp"
#include "erhe_scene_renderer/generated/mesh_memory_config.hpp"
#include "erhe_scene_renderer/published_vector.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

namespace erhe::graphics {
    class Buffer;
    class Buffer_transfer_queue;
    class Device;
    class Shader_resource;
    class Vertex_format;
    class Vertex_input_state;
}
namespace erhe::graphics_buffer_sink {
    class Graphics_vertex_buffer_sink;
    class Graphics_index_buffer_sink;
}
namespace erhe::primitive {
    class Buffer_mesh;
    class Buffer_range;
    class Index_buffer_writer;
    class Vertex_buffer_writer;
}
namespace erhe::scene {
    class Mesh;
    class Mesh_primitive;
}

struct Mesh_memory_config;

namespace erhe::scene_renderer {

class Buffer_pool;
class Program_interface;

// Used to identify a specific buffer in specific pool - owned by Mesh_memory.
// User still needs to know whether it's from vertex buffer pool or index buffer pool.
class Pool_buffer_identity
{
public:
    std::size_t pool_id;
    std::size_t buffer_id;

    [[nodiscard]] auto operator==(const Pool_buffer_identity& other) const -> bool
    {
        return (pool_id == other.pool_id) && (buffer_id == other.buffer_id);
    }
    [[nodiscard]] auto operator!=(const Pool_buffer_identity& other) const -> bool
    {
        return !(*this == other);
    }
};

class Vertex_input_entry
{
public:
    size_t                                              key;
    std::unique_ptr<erhe::graphics::Vertex_input_state> vertex_input;
    erhe::dataformat::Vertex_format                     vertex_format;
};

// Which transfer queue a build path's vertex / index bytes go through
// (doc/editor/async_asset_loading_design.md 2.6).
enum class Mesh_memory_queue : unsigned int
{
    // Full drain once per frame, in Mesh_memory::flush. "Enqueued implies
    // uploaded by end of frame" holds, which is what lets callers build a
    // mesh and draw it in the SAME command buffer with no gate at all -
    // rendertarget meshes, brush previews, the scene builder, and the
    // init-command-buffer paths of example / rendering_test all rely on it.
    interactive = 0,

    // Budget-drained, only from Mesh_memory::flush_budgeted. Enqueued does
    // NOT imply uploaded, so the ONLY traffic allowed here is traffic whose
    // publish gates on the watermark:
    //     ticket_snapshot <= get_loader_transfer_queue().get_watermark()
    // Anything that publishes immediately must stay on the interactive
    // queue, or it will draw from buffers that are still trickling in.
    loader = 1
};

// How a bottom level acceleration structure must read the positions of one
// Buffer_mesh, and the transform that puts them back in object space.
//
// Both BLAS builders in the editor - the scene TLAS and the lightmap baker's own
// cache - go through this, so the build transform can never disagree with the
// dequantization affine the instance records carry for the fallback fetch.
class Blas_position_input
{
public:
    erhe::dataformat::Format vertex_format{erhe::dataformat::Format::format_32_vec3_float};
    // Applied at build time, so the structure stores object-space positions and
    // the instance transform (hence every normal derived from it) is unaffected.
    glm::mat4                transform    {1.0f};
    // False when the vertex format carries no position at all - nothing to build
    // from, and not a device limitation.
    bool                     has_position {true};
    // False when the positions are quantized but the device cannot use that format
    // as acceleration structure build input. Under the shipped configuration this
    // never happens: Mesh_memory refuses to quantize on such a device in the first
    // place, so this is a backstop rather than a path the editor relies on.
    bool                     supported    {true};
};

class Mesh_memory final
    : public erhe::primitive::Vertex_buffer_sink
    , public erhe::primitive::Index_buffer_sink
{
public:
    // Mesh_memory keeps a reference to the config and reads it at every
    // allocation (settings edits apply to later builds), so the config must
    // outlive it; a temporary is rejected at compile time.
    Mesh_memory(
        const Mesh_memory_config& mesh_memory_config,
        erhe::graphics::Device&   graphics_device
    );
    Mesh_memory(Mesh_memory_config&& mesh_memory_config, erhe::graphics::Device& graphics_device) = delete;
    ~Mesh_memory() noexcept;

    auto get_vertex_input_from_vertex_format(const erhe::dataformat::Vertex_format& vertex_format) -> const Vertex_input_entry&;
    // Every Vertex_format this Mesh_memory owns, in one place. Three separate
    // things need the complete list - repacking, lockstep block sizing and
    // vertex-input registration - and a format missing from any one of them
    // fails silently and differently, so they all read it from here.
    [[nodiscard]] auto get_all_vertex_formats() -> std::vector<erhe::dataformat::Vertex_format*>;
    auto get_empty_vertex_input() -> const Vertex_input_entry&;

    [[nodiscard]] auto get_vertex_input(size_t vertex_input_key) const -> const Vertex_input_entry&;

    // The queue selector is not a parameter on the queue but a choice of
    // SINK: Buffer_info holds a Vertex_buffer_sink& / Index_buffer_sink&,
    // and Mesh_memory itself is the interactive sink, so the loader queue
    // needs a second sink object (see m_loader_sink).
    [[nodiscard]] auto make_primitive_buffer_info        (Mesh_memory_queue queue = Mesh_memory_queue::interactive) -> erhe::primitive::Buffer_info;
    // Same as make_primitive_buffer_info but uses vertex_format_skinned, so
    // skinned meshes get joint_indices + joint_weights vertex attributes in
    // the GPU vertex buffer. Required for the standard.vert skinning path
    // (Shader_key::derive checks the vertex_format for joint attributes).
    [[nodiscard]] auto make_skinned_primitive_buffer_info(Mesh_memory_queue queue = Mesh_memory_queue::interactive) -> erhe::primitive::Buffer_info;
    // Same as make_primitive_buffer_info but uses vertex_format_wind, the unskinned streams plus the wind stream.
    [[nodiscard]] auto make_wind_primitive_buffer_info   (Mesh_memory_queue queue = Mesh_memory_queue::interactive) -> erhe::primitive::Buffer_info;
    // Same as make_primitive_buffer_info but uses vertex_format_layer_weights, the unskinned streams plus the layer
    // weight stream of a terrain chunk.
    [[nodiscard]] auto make_layer_weights_primitive_buffer_info(Mesh_memory_queue queue = Mesh_memory_queue::interactive) -> erhe::primitive::Buffer_info;

    // Main thread, once per frame, after the frame's last mesh build and before
    // its draws are prepared (doc/erhe/mesh_memory.md "Upload order"):
    // records the queued vertex / index uploads into command_buffer and
    // collects the pool ranges retired since the last call (Buffer_meshes
    // destroyed on any thread) into one device frame-completion handler,
    // which frees them once the GPU has finished the current frame. Until
    // then the ranges stay allocated, so no new mesh can be written into
    // memory a frame in flight may still read.
    void flush(erhe::graphics::Command_buffer& command_buffer);

    // Main thread: brackets the frame's draw prepare, from its flush() to the
    // last step that reads meshes for the frame's draws; a main-thread
    // interactive upload inside it is out of the frame order and is counted
    // (first one per frame logged) - doc/erhe/mesh_memory.md "Upload order".
    void begin_draw_prepare();
    void end_draw_prepare  ();
    [[nodiscard]] auto get_late_upload_count() const -> std::size_t;

    // Drains ONLY the loader queue, up to max_byte_count bytes, and returns
    // the bytes recorded. Called from the asset-load tick slot; never from
    // the per-frame flush above, which must keep its full-drain semantics.
    // Staging comes from the device's capped upload staging
    // (staging_capacity_byte_count, see Buffer_transfer_queue::flush_budgeted).
    auto flush_budgeted(erhe::graphics::Command_buffer& command_buffer, std::size_t max_byte_count, std::size_t staging_capacity_byte_count) -> std::size_t;

    // The loader queue, for tickets and the publish watermark (plan 2.5).
    [[nodiscard]] auto get_loader_transfer_queue() -> erhe::graphics::Buffer_transfer_queue&;

    // Aggregated pool byte accounting for memory reporting
    // (doc/editor/reloadable_asset_loads.md). `capacity` only ever grows - pool
    // blocks are never destroyed - so `used` is the figure that drops when
    // meshes are released. Note the release is frame-deferred: a caller
    // sampling this must advance several frames after a removal.
    class Pool_statistics
    {
    public:
        std::string            label;
        bool                   is_index_pool{false};
        Buffer_pool::Statistics statistics;
    };
    [[nodiscard]] auto get_pool_statistics() const -> std::vector<Pool_statistics>;

    [[nodiscard]] auto get_vertex_buffer(const erhe::primitive::Buffer_range& buffer_range) -> erhe::graphics::Buffer*;
    [[nodiscard]] auto get_vertex_buffer(const Pool_buffer_identity& buffer_identity) -> erhe::graphics::Buffer*;
    [[nodiscard]] auto get_index_buffer (const erhe::primitive::Buffer_range& buffer_range) -> erhe::graphics::Buffer*;
    [[nodiscard]] auto get_index_buffer (const Pool_buffer_identity& buffer_identity) -> erhe::graphics::Buffer*;

    [[nodiscard]] auto get_vertex_stream(const Pool_buffer_identity& buffer_identity) -> erhe::dataformat::Vertex_stream;
    [[nodiscard]] auto get_index_format (const Pool_buffer_identity& buffer_identity) -> erhe::dataformat::Format;

    // Implements erhe::primitive::Vertex_buffer_sink
    auto allocate_vertex_buffer_range(const erhe::dataformat::Vertex_stream& vertex_stream, std::size_t vertex_count) -> erhe::primitive::Buffer_sink_allocation override;
    void enqueue_vertex_data         (const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data) override;
    void vertex_writer_ready         (erhe::primitive::Vertex_buffer_writer& writer)                                  override;

    // One upload of scattered pieces into the pool buffer that `buffer_range` names; the regions' target offsets are
    // offsets into that buffer. Copies both spans, so the caller keeps its buffers.
    void enqueue_vertex_data_regions(
        const erhe::primitive::Buffer_range&                    buffer_range,
        std::span<const erhe::graphics::Buffer_upload_region>   regions,
        std::span<const uint8_t>                                data
    );

    // Implements erhe::primitive::Index_buffer_sink
    auto allocate_index_buffer_range(const erhe::dataformat::Format index_format, std::size_t index_count) -> erhe::primitive::Buffer_sink_allocation override;
    void enqueue_index_data         (const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data) override;
    void index_writer_ready         (erhe::primitive::Index_buffer_writer&  writer)                                  override;

    // Storage format of the stream-0 position in the two OPTIMIZED vertex
    // formats - the only formats position quantization applies to; the content
    // (base) formats always store float3 so in-place GPU edits can express any
    // position. format_16_vec3_snorm when
    // Mesh_memory_config::quantize_vertex_positions is set AND the device can
    // use that format as vertex input; format_32_vec3_float otherwise.
    //
    // Declared before the formats: member initialization order is declaration
    // order.
    erhe::dataformat::Format        optimized_position_format;

    erhe::dataformat::Vertex_format vertex_format_empty;
    erhe::dataformat::Vertex_format vertex_format_skinned;
    erhe::dataformat::Vertex_format vertex_format_not_skinned;

    // Expanded solid-wireframe fill formats: identical streams to
    // vertex_format_not_skinned / vertex_format_skinned, plus a dedicated
    // stream (binding 3) carrying the packed wireframe attribute
    // (custom_attribute_wireframe: corner index + real-edge mask). Used to
    // allocate Buffer_mesh::expanded_vertex_buffer_ranges; the extra stream
    // keeps streams 0..2 byte-identical to the base format so the shared
    // build's per-attribute offsets stay valid for the expanded build.
    erhe::dataformat::Vertex_format vertex_format_not_skinned_wireframe;
    erhe::dataformat::Vertex_format vertex_format_skinned_wireframe;

    // Single-stream vertex format used to allocate
    // Buffer_mesh::edge_line_vertex_buffer_range. The stream layout
    // matches the compute shader's input SSBO struct
    // (Content_wide_line_renderer reads it as
    //   struct edge_line_vertex { vec4 position; vec4 normal; }).
    // Each Buffer_pool keys on Vertex_stream, so this dedicated
    // stream naturally lives in its own pool independent of the
    // main mesh vertex pools.
    erhe::dataformat::Vertex_format vertex_format_edge_line;

    // Parallel single-stream format for the joint side buffer that
    // skinned edge lines need. Layout matches the compute shader's
    // skinned-variant SSBO struct
    //   struct edge_line_joint { uvec4 joint_indices; vec4 joint_weights; }.
    // Allocated only for meshes that carry joint attributes; lives in
    // its own Buffer_pool keyed on this stream.
    erhe::dataformat::Vertex_format vertex_format_edge_line_joints;

    // Single-stream format of the edge-line wind side buffer (three 8-bit unorm vec4 per endpoint, the wind vertex
    // stream's encoding; content_line_ribbon.vert reads it as uint words). Wind builds only.
    erhe::dataformat::Vertex_format vertex_format_edge_line_wind;

    // Single-stream format of indexed edge lists (one uvec4 per edge, erhe::primitive::Indexed_edge), read by
    // content_line_ribbon.vert's ERHE_USE_INDEXED_EDGES variant as a storage buffer.
    erhe::dataformat::Vertex_format vertex_format_indexed_edge_line;

    // Content formats with the per-corner facet id attribute REMOVED, used for
    // the meshoptimizer variant of a mesh.
    //
    // The id is per facet, and the optimized build is welded - corners from
    // different facets merge into one vertex, which no single facet id
    // describes. Dropping the attribute rather than keeping a meaningless value
    // in it makes the optimized build unusable for ID rendering BY
    // CONSTRUCTION: Id_renderer asks for Mesh_variant::original, and a variant
    // that lost the attribute could not answer even if something asked it.
    // It also takes the id bytes out of the weld compare, which is what lets
    // corners of different facets merge at all, and off the wire.
    //
    // Derived from vertex_format_not_skinned / vertex_format_skinned in the
    // constructor rather than written out again, so an edit to those cannot
    // leave these behind. A distinct Vertex_format means distinct Vertex_stream
    // objects, so these get their own Buffer_pools (is_compatible() is pointer
    // identity) - which is what keeps the lockstep invariant intact across the
    // two formats.
    erhe::dataformat::Vertex_format vertex_format_not_skinned_optimized;
    erhe::dataformat::Vertex_format vertex_format_skinned_optimized;

    // vertex_format_not_skinned plus the 12 byte wind stream (binding 3), and
    // its expanded (wireframe stream at binding 4) and optimized variants.
    erhe::dataformat::Vertex_format vertex_format_wind;
    erhe::dataformat::Vertex_format vertex_format_wind_wireframe;
    erhe::dataformat::Vertex_format vertex_format_wind_optimized;

    // vertex_format_not_skinned plus the 12 byte layer weight stream (binding 3, custom_attribute_layer_weights_* and
    // custom_attribute_terrain_walkability:
    // doc/erhe/mesh_memory.md "Layer weight vertex format"), and its expanded and optimized variants.
    erhe::dataformat::Vertex_format vertex_format_layer_weights;
    erhe::dataformat::Vertex_format vertex_format_layer_weights_wireframe;
    erhe::dataformat::Vertex_format vertex_format_layer_weights_optimized;

    // A retired-range batch whose frame has completed but which may still be
    // the target of a queued LOADER write: freeing it would let the range be
    // re-allocated and re-enqueued while the older write is still pending, so
    // the stale write would land last. Held until the loader watermark passes
    // the ticket high-water mark taken when the batch was collected (plan 2.5
    // free gate).
    class Pending_free
    {
    public:
        erhe::graphics::Buffer_transfer_queue::Ticket loader_ticket{0};
        std::vector<Retired_range>                    ranges;
    };

    // Second sink, so that Buffer_info can select the loader queue. Every
    // allocation delegates to Mesh_memory (the pools are SHARED between the
    // two queues - which is exactly why the free gate above is evaluated
    // against the loader watermark); only the enqueue target differs.
    class Loader_buffer_sink final
        : public erhe::primitive::Vertex_buffer_sink
        , public erhe::primitive::Index_buffer_sink
    {
    public:
        explicit Loader_buffer_sink(Mesh_memory& mesh_memory);

        auto allocate_vertex_buffer_range(const erhe::dataformat::Vertex_stream& vertex_stream, std::size_t vertex_count) -> erhe::primitive::Buffer_sink_allocation override;
        void enqueue_vertex_data         (const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data) override;
        void vertex_writer_ready         (erhe::primitive::Vertex_buffer_writer& writer)                                  override;

        auto allocate_index_buffer_range(erhe::dataformat::Format index_format, std::size_t index_count) -> erhe::primitive::Buffer_sink_allocation override;
        void enqueue_index_data         (const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data) override;
        void index_writer_ready         (erhe::primitive::Index_buffer_writer&  writer)                                  override;

    private:
        Mesh_memory& m_mesh_memory;
    };

private:
    friend class Loader_buffer_sink;

    void enqueue_vertex_data_to(erhe::graphics::Buffer_transfer_queue& queue, const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data);
    void enqueue_index_data_to (erhe::graphics::Buffer_transfer_queue& queue, const erhe::primitive::Buffer_range& buffer_range, std::vector<uint8_t>&& data);
    void vertex_writer_ready_to(erhe::graphics::Buffer_transfer_queue& queue, erhe::primitive::Vertex_buffer_writer& writer);
    void index_writer_ready_to (erhe::graphics::Buffer_transfer_queue& queue, erhe::primitive::Index_buffer_writer&  writer);

    // Applies every pending free whose loader ticket the watermark has now
    // passed. Called from flush().
    void apply_ready_pending_frees();

    // Counts an interactive upload enqueued on the main thread inside the draw prepare bracket.
    void check_interactive_upload_order(std::size_t byte_count);

    // The OWNER'S config instance, not a copy. Most of what is read from it -
    // pool block sizes, the position format - is consumed once while the pools
    // are being created, so a copy would have done. Mesh optimization is not:
    // the Settings window mutates the owner's instance, and
    // make_primitive_buffer_info() has to hand later builds the value it holds
    // NOW. A copy made those two the same name for different values, with the
    // toggle silently dead on one of them. The owner must therefore outlive the
    // Mesh_memory - declare the config before it.
    const Mesh_memory_config&             m_mesh_memory_config;
    erhe::graphics::Device&               m_graphics_device;
    std::vector<Vertex_input_entry>       m_vertex_input_entries;
    // get_vertex_input_from_vertex_format() is read from workers with nothing
    // preventing a concurrent emplace_back. That is safe only because the
    // constructor pre-registers every format on the owning thread and nothing
    // appends afterwards; these two members let the miss path assert exactly
    // that coupling instead of relying on it silently.
    std::thread::id                       m_owner_thread_id{std::this_thread::get_id()};
    bool                                  m_vertex_input_entries_frozen{false};
    // Appended by allocate_vertex_buffer_range() / allocate_index_buffer_range()
    // under buffer_mesh_allocation_mutex() (typically on a worker), read with no
    // lock by the main thread (flush, the get_*_buffer family, statistics) -
    // the concurrent append-vs-read shape Published_vector exists for.
    //
    // Capacities: a vertex pool exists per Vertex_stream INSTANCE, and every
    // stream handed to a pool is a member of one of the Vertex_formats this
    // Mesh_memory owns (get_all_vertex_formats(), at most 5 streams each),
    // so the bound is their total stream count, which 64 stays above. Index pools exist per index Format in use; 8 covers every
    // integer index format. Exceeding a capacity is a loud ERHE_VERIFY.
    static constexpr std::size_t          max_vertex_pool_count{64};
    static constexpr std::size_t          max_index_pool_count {8};
    Published_vector<Buffer_pool>         m_vertex_pools{max_vertex_pool_count};
    Published_vector<Buffer_pool>         m_index_pools {max_index_pool_count};
    erhe::graphics::Buffer_transfer_queue m_buffer_transfer_queue;
    erhe::graphics::Buffer_transfer_queue m_loader_transfer_queue;
    Loader_buffer_sink                    m_loader_sink;
    // Frame-completion handlers registered by flush() capture a weak_ptr to
    // this token; a handler that outlives the Mesh_memory (pools already
    // destroyed) then does nothing.
    std::shared_ptr<int>                  m_alive_token;
    ERHE_PROFILE_MUTEX(std::mutex, m_pending_free_mutex);
    std::vector<Pending_free>             m_pending_frees;
    // Main thread only (begin_draw_prepare(), end_draw_prepare(), main-thread enqueues).
    bool                                  m_in_draw_prepare         {false};
    std::size_t                           m_late_upload_count       {0};
    uint64_t                              m_late_upload_logged_frame{std::numeric_limits<uint64_t>::max()};
};

// Vertex input key / vertex buffer ranges of a Buffer_mesh for a primitive
// mode: solid_wireframe draws from the expanded vertex stream(s), everything
// else from the normal stream(s). Shared by Render_bucket and Draw_list_scene.
[[nodiscard]] auto bucket_vertex_input_key(const erhe::primitive::Buffer_mesh& buffer_mesh, erhe::primitive::Primitive_mode primitive_mode) -> std::size_t;
[[nodiscard]] auto bucket_vertex_ranges   (const erhe::primitive::Buffer_mesh& buffer_mesh, erhe::primitive::Primitive_mode primitive_mode) -> const std::vector<erhe::primitive::Buffer_range>&;

class Mesh_primitive_entry
{
public:
    erhe::scene::Mesh* mesh{nullptr};
    const uint16_t     mesh_primitive_index;
    // The Buffer_mesh variant bucketing chose for this primitive. Carried here
    // rather than re-derived downstream, so the record and draw fill sites
    // cannot disagree with the bucket about which variant is being drawn.
    const erhe::primitive::Buffer_mesh* buffer_mesh{nullptr};
};

// Identifies a specific vertex input state, specific index buffer, and specific vertex buffers.
class Buffer_set
{
public:
    size_t                            vertex_input_key;
    Pool_buffer_identity              index_buffer;
    std::vector<Pool_buffer_identity> vertex_buffers;

    [[nodiscard]] auto valid() const -> bool
    {
        return !vertex_buffers.empty();
    }

    [[nodiscard]] auto operator==(const Buffer_set& other) const -> bool
    {
        return
            (vertex_input_key == other.vertex_input_key) &&
            (index_buffer     == other.index_buffer) &&
            (vertex_buffers   == other.vertex_buffers);
    }

    [[nodiscard]] auto operator!=(const Buffer_set& other) const -> bool
    {
        return !(*this == other);
    }
};

// Each bucket is a group of Mesh_primitives that can be rendered using same render pipeline
// state - they share the same vertex input state, index buffer, and vertex buffers.
// Buckets are also partitioned by the negative-determinant flag of the mesh world
// transform: mirrored geometry has reversed apparent triangle winding and must be
// drawn with a front-face-flipped pipeline variant (see
// Base_render_pipeline::get_pipeline_for front_face_flip), and by the
// material's double_sided flag (glTF material.doubleSided), which selects a
// face-culling-disabled pipeline variant.
class Render_bucket
{
public:
    Render_bucket();
    ~Render_bucket() noexcept;

    Render_bucket(
        erhe::scene::Mesh&                  mesh,
        const std::size_t                   mesh_primitive_index,
        const erhe::primitive::Buffer_mesh& buffer_mesh,
        const Shader_key&                   shader_key,
        const uint64_t                      shader_key_hash,
        const bool                          negative_determinant,
        const bool                          double_sided,
        const erhe::primitive::Primitive_mode primitive_mode
    );

    // Re-initializes the bucket for a first primitive like the constructor,
    // keeping the capacity of entries and buffer_set.vertex_buffers.
    void reset(
        erhe::scene::Mesh&                    mesh,
        std::size_t                           mesh_primitive_index,
        const erhe::primitive::Buffer_mesh&   buffer_mesh,
        const Shader_key&                     shader_key,
        uint64_t                              shader_key_hash,
        bool                                  negative_determinant,
        bool                                  double_sided,
        erhe::primitive::Primitive_mode       primitive_mode
    );

    [[nodiscard]] auto accept(
        erhe::scene::Mesh&                  mesh,
        const std::size_t                   mesh_primitive_index,
        const erhe::primitive::Buffer_mesh& buffer_mesh,
        const uint64_t                      primitive_shader_key_hash,
        const bool                          primitive_negative_determinant,
        const bool                          primitive_double_sided
    ) -> bool;

    Buffer_set                        buffer_set;
    std::vector<Mesh_primitive_entry> entries;
    Shader_key                        shader_key{};
    uint64_t                          shader_key_hash;
    bool                              negative_determinant{false};
    bool                              double_sided{false};
    // The primitive mode this bucket draws. solid_wireframe selects the
    // expanded vertex input key + expanded vertex buffer ranges of each
    // Buffer_mesh (the index buffer is shared with the normal ranges).
    erhe::primitive::Primitive_mode   primitive_mode{erhe::primitive::Primitive_mode::polygon_fill};
};

// Bucket storage a renderer keeps across frames: clear() drops the buckets
// but keeps them (and their entry vectors) for reuse, so steady-state
// bucketing performs no heap allocations.
class Render_bucket_list
{
public:
    void clear();
    [[nodiscard]] auto get_buckets() const -> std::span<const Render_bucket>;
    [[nodiscard]] auto get_buckets()       -> std::span<Render_bucket>;
    [[nodiscard]] auto size       () const -> std::size_t { return m_count; }
    [[nodiscard]] auto empty      () const -> bool        { return m_count == 0; }

    // A new bucket holding the given first primitive (bucket_primitives()).
    void add(
        erhe::scene::Mesh&                    mesh,
        std::size_t                           mesh_primitive_index,
        const erhe::primitive::Buffer_mesh&   buffer_mesh,
        const Shader_key&                     shader_key,
        uint64_t                              shader_key_hash,
        bool                                  negative_determinant,
        bool                                  double_sided,
        erhe::primitive::Primitive_mode       primitive_mode
    );

private:
    std::vector<Render_bucket> m_buckets;
    std::size_t                m_count{0};
};

// Which primitives a pass buckets, by the erhe::primitive::Blending_class of
// their blending mode (erhe::primitive::get_blending_class()).
enum class Blending_mode_policy : uint32_t
{
    not_set                            = 0, // error
    opaque_primitives_only             = 1, // Keep Blending_class::opaque primitives only
    translucent_primitives_only        = 2, // Keep Blending_class::translucent primitives only
    allow_all                          = 3, // unique buckets for each blending mode, drawn in Blending_class order
    override_with_base_render_pipeline = 4, // override primitive blending mode from base render pipeline
    alpha_tested_primitives_only       = 5, // Keep Blending_class::alpha_tested primitives only
    // The shadow passes with Shadow_tint::enabled (get_shadow_caster_class()):
    shadow_occluder_primitives_only    = 6, // Keep Shadow_caster_class::occluder primitives only
    shadow_tint_primitives_only        = 7  // Keep Shadow_caster_class::tint primitives only
};

void bucket_primitives(
    Render_bucket_list&                                        buckets,
    Shader_bool_mask                                           boolean_mask_force_enable,
    Shader_bool_mask                                           boolean_mask_force_disable,
    const Mesh_memory&                                         mesh_memory,
    const Shader_key&                                          environment_shader_key,
    const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes,
    const erhe::Item_filter&                                   filter,
    erhe::primitive::Primitive_mode                            primitive_mode,
    Blending_mode_policy                                       blending_mode_policy,
    // Which mesh variant to bucket. Content passes pass `optimized` (which
    // falls back to `original` per primitive when no optimized build is live);
    // the ID renderer MUST pass `original` - it is the only variant with valid
    // facet ids, and welding makes the optimized one meaningless for picking.
    // The resolved Buffer_mesh travels on each bucket entry from here on.
    erhe::primitive::Mesh_variant                              variant_preference,
    const erhe::Item_filter&                                   shader_debug_filter = {},
    // Skip primitives whose material is unlit (KHR_materials_unlit). Used by
    // the shadow pass: unlit geometry (sky domes, backdrops, emissive decals)
    // is not part of the lit scene and should not occlude it.
    bool                                                       exclude_unlit_primitives = false
);

[[nodiscard]] auto get_blas_position_input(
    const erhe::graphics::Device&       graphics_device,
    const Mesh_memory&                  mesh_memory,
    const erhe::primitive::Buffer_mesh& buffer_mesh
) -> Blas_position_input;

}
