#pragma once

#include "erhe_dataformat/dataformat.hpp"

#include "erhe_texgen/shader_code.hpp"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace erhe::graphics {
    class Bind_group_layout;
    class Buffer;
    class Command_buffer;
    class Device;
    class Fragment_outputs;
    class Render_pipeline;
    class Sampler;
    class Shader_resource;
    class Shader_stages;
    class Texture;
    class Portable_program_source;
    class Shader_stages_create_info;
}
namespace tf {
    class Executor;
}
namespace editor {

// Options of a render target and of the sampler that reads it downstream
// (the buffer node's format, filter and mipmap; doc/editor/texture_graph.md "Buffer node").
// Graph values are sRGB-encoded where they are colors, as in Material Maker.
// srgb8 stores them unchanged in an sRGB format, so a sampler decodes them to
// linear: the target of a bake a material samples as a color
// (doc/editor/texture_graph.md "Color encoding").
enum class Texture_target_format : unsigned int
{
    unorm8      = 0,
    float16     = 1,
    float32     = 2,
    srgb8       = 3,
    // One channel: a grayscale buffer, stored as Material Maker stores one (doc/editor/texture_graph.md "Buffer node").
    unorm8_red  = 4,
    float16_red = 5,
    float32_red = 6
};
static constexpr std::size_t texture_target_format_count = 7;

// The one-channel form of a format; srgb8 has none and stays itself.
[[nodiscard]] auto red_target_format(Texture_target_format format) -> Texture_target_format;
[[nodiscard]] auto is_red_target_format(Texture_target_format format) -> bool;

enum class Texture_target_filter : unsigned int
{
    nearest = 0,
    linear  = 1
};

enum class Texture_target_mipmap : unsigned int
{
    none      = 0,
    generated = 1
};

class Texture_target_options
{
public:
    Texture_target_format format{Texture_target_format::unorm8};
    Texture_target_filter filter{Texture_target_filter::linear};
    Texture_target_mipmap mipmap{Texture_target_mipmap::none};
};

[[nodiscard]] auto to_dataformat(Texture_target_format format) -> erhe::dataformat::Format;

// What makes one target as good as another: size, resolved format and mip chain.
class Texture_target_shape
{
public:
    int                   width {0};
    int                   height{0};
    Texture_target_format format{Texture_target_format::unorm8};
    Texture_target_mipmap mipmap{Texture_target_mipmap::none};

    [[nodiscard]] auto operator==(const Texture_target_shape&) const -> bool = default;
    [[nodiscard]] auto get_byte_count() const -> std::size_t;
};

// Who the target of a render belongs to.
enum class Texture_target_owner : unsigned int
{
    node         = 0, // a bake, buffer or iteration target
    preview_pool = 1  // a display-scaled preview: a mipmapped texture of Preview_texture_pool
};

class Prepared_asset;
class Preview_texture_pool;
class Texture_target_pool;

// Whether a composition's program (its stages and the pipeline of one target format) can draw.
enum class Texture_program_state : unsigned int
{
    ready   = 0,
    pending = 1, // a compile task builds it (doc/editor/texture_graph.md "Program compilation")
    failed  = 2
};

// pending when either is pending, else failed when either failed, else ready.
[[nodiscard]] auto combine_program_states(Texture_program_state lhs, Texture_program_state rhs) -> Texture_program_state;

// One sampler2D input to bind for a render: the GLSL binding index / identifier
// (from the composition's Shader_code::get_samplers()) plus the texture to bind
// there (a buffer node's render or an image node's texture), one per sampler source.
class Texture_sample_binding
{
public:
    int                            binding{0};        // sampler namespace index, matches "tex_<binding>"
    std::string                    name   {};         // GLSL identifier "tex_<binding>"
    const erhe::graphics::Texture* texture{nullptr};  // bound at draw time
    Texture_target_options         options{};         // filter and mipmap select the sampler
};

// Shared render-to-texture helper for the texture graph.
//
// It takes an erhe::texgen-assembled fragment body plus the ordered uniform
// values (from Shader_code::get_uniforms()) and renders a fullscreen pass into
// a caller-owned color Texture, using the exact Vulkan recipe proven by
// src/erhe/graphics/test/test_texgen_render.cpp: a v_uv fullscreen triangle,
// Uniform_declaration_mode::none, and a std140 UBO block named "params" built
// from the uniform list.
//
// Compiled Shader_stages + Render_pipeline are cached keyed on a hash of the
// assembled source string, so a node whose composition text is unchanged never
// recompiles (only its live UBO values are re-uploaded). This one helper backs
// both the per-node preview thumbnails and the output node's bake, so the
// pipeline / bind-group layouts / sampler / fragment-output declarations are
// created once (in the constructor) and reused.
//
// Steady-state (no dirty nodes) performs no work and no allocation: render_into
// is only called for nodes that changed. begin_frame() recycles the per-frame
// UBO buffer bucket (clear-keep-capacity) so uniform uploads reuse capacity.
//
// A program it has not built is compiled by a task on executor, under a worker
// context (doc/editor/texture_graph.md "Program compilation"); with a null
// executor or a device without worker contexts it is compiled in place. A request
// names its requester, the target the program renders into: a newer request of a
// requester supersedes its job that has not started.
class Texture_renderer
{
public:
    Texture_renderer(erhe::graphics::Device& device, tf::Executor* executor, Preview_texture_pool& preview_texture_pool);
    // Waits for the compile tasks still running; their programs are destroyed undrained.
    ~Texture_renderer() noexcept;

    Texture_renderer (const Texture_renderer&) = delete;
    void operator=   (const Texture_renderer&) = delete;
    Texture_renderer (Texture_renderer&&)      = delete;
    void operator=   (Texture_renderer&&)      = delete;

    // Recycles the UBO buffer bucket for the current frame-in-flight slot.
    // Call once per frame before any render_into() calls.
    void begin_frame();

    // Main thread, once per frame: the hand-off of finished compile tasks. Installs
    // their programs and returns the program generation, which grows when any arrives.
    auto take_finished_programs() -> std::uint64_t;

    // Compile tasks whose programs are not installed yet. Any thread.
    [[nodiscard]] auto get_pending_program_count() const -> std::size_t;
    // Programs in the cache, built or failed; main thread. A value edit adds none.
    [[nodiscard]] auto get_program_count() const -> std::size_t;
    // Those of them whose SPIR-V came from a prepared asset; main thread.
    [[nodiscard]] auto get_prepared_program_count() const -> std::size_t;

    // Main thread. Where the programs requested from now on look for their SPIR-V before they are
    // compiled; null for a graph of no prepared run.
    void set_prepared_asset(const std::shared_ptr<const Prepared_asset>& prepared_asset);

    // Main thread. Grows each time a render or request found its program pending, or
    // note_deferred_render() was called: a caller compares it around a render.
    [[nodiscard]] auto get_deferred_render_count() const -> std::uint64_t;
    void note_deferred_render();

    // Main thread. An iteration zone notes each render after which its run continues on the next frame;
    // take returns the count since the last take and resets it.
    void note_continuing_iteration_run();
    [[nodiscard]] auto take_continuing_iteration_runs() -> std::size_t;

    // Main thread. The state of the composition's program for a target with target_options;
    // starts its compile when it is neither built nor pending. requester is the target
    // variable a render_into() of the program writes; its address names the requester.
    [[nodiscard]] auto request_program(
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
        const Texture_target_options&                     target_options,
        const std::shared_ptr<erhe::graphics::Texture>&   requester
    ) -> Texture_program_state;

    // Renders the assembled fragment body into target (re-creating it when its
    // size, format or mip chain differs from width x height and target_options),
    // generates its mip levels when target_options asks for them, and leaves it
    // in shader_read_only layout. Returns false on shader compile failure and
    // while the program is pending, leaving target unchanged (the caller keeps
    // the previous good texture). target is the requester of the program.
    // A target of another owner than target_owner is replaced; one of the preview
    // pool is assigned once its picture is recorded.
    [[nodiscard]] auto render_into(
        erhe::graphics::Command_buffer&                   command_buffer,
        std::shared_ptr<erhe::graphics::Texture>&         target,
        int                                               width,
        int                                               height,
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls = {},
        const std::vector<Texture_sample_binding>&        sampler_bindings = {},
        const Texture_target_options&                     target_options = {},
        Texture_target_owner                              target_owner = Texture_target_owner::node
    ) -> bool;
    // The renders render_into() recorded; main thread.
    [[nodiscard]] auto get_render_count() const -> std::uint64_t;

    // Renders the assembled fragment into a width x height texture and reads it
    // back to host memory as tightly packed texels of to_dataformat(format), using
    // a self-contained command buffer that is submitted and waited on before
    // returning. Unlike render_into(), this does NOT record into a frame command
    // buffer: it owns its own submit + wait_idle, so it must be called on the
    // main thread while NOT inside an open render pass (e.g. from the MCP
    // dispatch, which runs mid-frame with the frame cb merely recording). Intended
    // for infrequent diagnostic export (texture_graph_export_png), not the hot
    // path. A pending program is waited for, an absent one is compiled in place.
    // A caller sampling frame-rendered targets first calls App_context::join_render_phase.
    // Returns true on success; false on shader compile failure or when format is not renderable.
    [[nodiscard]] auto render_and_read(
        int                                               width,
        int                                               height,
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        std::vector<std::uint8_t>&                        out_pixels,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls = {},
        const std::vector<Texture_sample_binding>&        sampler_bindings = {},
        Texture_target_format                             format = Texture_target_format::unorm8
    ) -> bool;

    // Level 0 of a submitted uncompressed texture, tightly packed (doc/editor/graph_texture.md "Compressed bakes").
    [[nodiscard]] auto read_level_0(const erhe::graphics::Texture& texture, std::vector<std::uint8_t>& out_pixels) -> bool;

    // A new sampled texture of level_count levels holding data (each level's tightly
    // packed rows or blocks, largest first), uploaded with a self-contained submit + wait.
    [[nodiscard]] auto make_texture(
        erhe::dataformat::Format      format,
        int                           width,
        int                           height,
        int                           level_count,
        std::span<const std::uint8_t> data,
        const std::string&            name
    ) -> std::shared_ptr<erhe::graphics::Texture>;

    // A bake target holding level_0 (RGBA8 codes in the format of target_options), its mip levels
    // generated as render_into() does; uploaded with a self-contained submit + wait.
    [[nodiscard]] auto make_bake_target(
        int                           width,
        int                           height,
        const Texture_target_options& target_options,
        std::span<const std::uint8_t> level_0
    ) -> std::shared_ptr<erhe::graphics::Texture>;

    // The compiler's message for a composition whose program failed to build;
    // empty when it built or was never rendered.
    [[nodiscard]] auto get_compile_error(
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls = {},
        Texture_target_format                             format        = Texture_target_format::unorm8
    ) const -> std::string;

    // Format of the exported pixels and of the default preview and bake targets (rgba8, values as stored).
    [[nodiscard]] static auto color_format() -> erhe::dataformat::Format;

    // The options a target gets on this device: a format without linear
    // filtering is sampled nearest and gets no mip levels.
    [[nodiscard]] auto resolve_target_options(const Texture_target_options& options) const -> Texture_target_options;
    [[nodiscard]] auto get_target_shape(int width, int height, const Texture_target_options& options) const -> Texture_target_shape;

    // While it lives, render_into() takes its targets from the pool and gives the ones it replaces back; main thread.
    class Scoped_target_pool
    {
    public:
        Scoped_target_pool(Texture_renderer& renderer, Texture_target_pool* pool);
        ~Scoped_target_pool() noexcept;
        Scoped_target_pool(const Scoped_target_pool&) = delete;
        void operator=    (const Scoped_target_pool&) = delete;

    private:
        Texture_renderer& m_renderer;
    };

    // While it lives, request_program() compiles nothing: it appends the sources of the program to
    // sources (equal programs once each) and reports it ready. Main thread.
    class Scoped_program_collection
    {
    public:
        Scoped_program_collection(Texture_renderer& renderer, std::vector<erhe::graphics::Portable_program_source>& sources);
        ~Scoped_program_collection() noexcept;
        Scoped_program_collection(const Scoped_program_collection&) = delete;
        void operator=           (const Scoped_program_collection&) = delete;

    private:
        Texture_renderer& m_renderer;
    };

private:
    // One compiled composition: shader stages, the format-matched pipelines and
    // the std140 UBO layout. A cache entry whose shader_stages is null marks a
    // known compile failure so the same bad source is not retried every frame.
    class Compiled
    {
    public:
        std::unique_ptr<erhe::graphics::Shader_stages>    shader_stages;
        // One pipeline per target format, created when a target of that format is first rendered.
        std::array<std::unique_ptr<erhe::graphics::Render_pipeline>, texture_target_format_count> pipelines;
        // Per-composition layout, built only when the composition samples
        // buffers (UBO at binding 0 + one combined_image_sampler per buffer).
        // Null when the composition has no samplers - the shared m_ubo_layout /
        // m_empty_layout is used instead.
        std::unique_ptr<erhe::graphics::Bind_group_layout> sampler_layout;
        const erhe::graphics::Bind_group_layout*          layout{nullptr}; // sampler_layout or a shared layout
        std::vector<std::size_t>                          member_offsets; // parallel to the uniform list
        std::vector<int>                                  sampler_binding_points; // parallel to sampler_decls
        std::size_t                                       ubo_bytes{0};
        bool                                              has_ubo     {false};
        bool                                              has_samplers{false};
        bool                                              valid       {false};
        bool                                              is_prepared {false}; // its SPIR-V is a prepared asset's
        std::string                                       error;
    };

    enum class Compile_job_state : unsigned int
    {
        deferred = 0, // not spawned: its requester's previous job runs
        queued   = 1, // spawned, not started: a newer request of its requester replaces its inputs
        running  = 2,
        done     = 3
    };

    // A compile of the stages and one pipeline (stages set), or of one pipeline
    // of an installed program (stages null). The task reads the inputs and
    // writes the results; state and superseded change under m_job_mutex.
    class Compile_job
    {
    public:
        // Moves the inputs of a newer job of the same requester into this one.
        void take_inputs(Compile_job& newer);

        std::size_t                                       key   {0};
        Texture_target_format                             format{Texture_target_format::unorm8};
        const void*                                       requester{nullptr}; // null: never superseded
        // Inputs of a stages job, made on the main thread.
        std::string                                       fragment_source;
        std::unique_ptr<erhe::graphics::Shader_resource>  ubo_block;
        std::shared_ptr<const Prepared_asset>             prepared_asset; // may hold the program's SPIR-V
        // A stages job's program, built by the task; null for a pipeline job.
        std::unique_ptr<Compiled>                         stages;
        // A pipeline job's installed program, whose stages and layout the task reads.
        const Compiled*                                   installed{nullptr};
        std::unique_ptr<erhe::graphics::Render_pipeline>  pipeline;
        std::string                                       pipeline_error;
        Compile_job_state                                 state{Compile_job_state::queued};
        bool                                              superseded{false}; // the task builds nothing, nothing is installed
    };

    enum class Compile_site : unsigned int
    {
        task     = 0,
        in_place = 1
    };

    [[nodiscard]] auto request_compiled(
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls,
        Texture_target_format                             format,
        Compile_site                                      site,
        const void*                                       requester,
        Compiled*&                                        out_compiled
    ) -> Texture_program_state;
    [[nodiscard]] auto make_stages_job(
        std::size_t                                       key,
        Texture_target_format                             format,
        const std::string&                                fragment_body,
        const std::vector<erhe::texgen::Uniform>&         uniforms,
        const std::vector<erhe::texgen::Sampler_binding>& sampler_decls
    ) -> std::unique_ptr<Compile_job>;
    [[nodiscard]] auto has_job(std::size_t key) const -> bool;
    [[nodiscard]] auto has_pipeline_job(std::size_t key, Texture_target_format format) const -> bool;
    // Runs on a worker thread (under a worker context) or in place.
    void build(Compile_job& job) const;
    void build_stages  (Compile_job& job) const;
    [[nodiscard]] auto make_stages_create_info(const Compile_job& job) const -> erhe::graphics::Shader_stages_create_info;
    void build_pipeline(Compile_job& job, const Compiled& compiled) const;
    // Spawns job, or hands its inputs to its requester's job that has not started, or
    // defers it while its requester's job runs.
    void submit(std::unique_ptr<Compile_job>&& job);
    void spawn(Compile_job& job);
    // Drops requester's jobs that have not started and build another program or format.
    void drop_stale_jobs(const void* requester, std::size_t key, Texture_target_format format);
    void install(Compile_job& job);
    // Main thread: spawns the deferred jobs of key, blocks until every job of key is done, then installs the finished jobs.
    void wait_for_jobs(std::size_t key);
    [[nodiscard]] auto make_target (int width, int height, const Texture_target_options& options) -> std::shared_ptr<erhe::graphics::Texture>;
    [[nodiscard]] auto get_sampler (const Texture_sample_binding& binding) const -> const erhe::graphics::Sampler&;

    static constexpr std::size_t s_frame_ring = 4; // safely more than frames in flight

    erhe::graphics::Device&                                          m_device;
    Preview_texture_pool&                                           m_preview_texture_pool;
    // Fullscreen-triangle vertex shader, built once from the device's
    // texture-origin convention (see make_vertex_source).
    std::string                                                      m_vertex_source;
    std::unique_ptr<erhe::graphics::Bind_group_layout>              m_empty_layout;
    std::unique_ptr<erhe::graphics::Bind_group_layout>              m_ubo_layout;
    std::unique_ptr<erhe::graphics::Fragment_outputs>              m_fragment_outputs;
    // Indexed by (filter * 2) + mipmap.
    std::array<std::unique_ptr<erhe::graphics::Sampler>, 4>        m_samplers;
    std::array<bool, texture_target_format_count>                   m_format_filterable{};
    std::array<bool, texture_target_format_count>                   m_format_renderable{};
    tf::Executor*                                                   m_executor{nullptr};
    // Main thread only; entries are never erased, so a Compiled* stays valid for the renderer's life.
    std::unordered_map<std::size_t, Compiled>                       m_cache;
    // Added and removed on the main thread under m_job_mutex; a task writes its job's state under it.
    mutable std::mutex                                              m_job_mutex;
    std::condition_variable                                         m_job_done;
    std::vector<std::unique_ptr<Compile_job>>                       m_jobs;
    std::vector<std::unique_ptr<Compile_job>>                       m_finished_scratch; // main thread
    std::vector<Compile_job*>                                       m_spawn_scratch;    // main thread
    std::uint64_t                                                   m_program_generation{0};
    std::uint64_t                                                   m_deferred_render_count{0};
    std::size_t                                                     m_continuing_iteration_runs{0};
    std::array<std::vector<std::shared_ptr<erhe::graphics::Buffer>>, s_frame_ring> m_ubo_ring;
    std::size_t                                                     m_current_slot{0};
    Texture_target_pool*                                            m_target_pool{nullptr}; // Scoped_target_pool
    std::uint64_t                                                   m_render_count{0};
    std::shared_ptr<const Prepared_asset>                           m_prepared_asset;
    std::size_t                                                     m_prepared_program_count{0};
    std::vector<erhe::graphics::Portable_program_source>*           m_collected_programs{nullptr}; // Scoped_program_collection
    std::unordered_set<std::size_t>                                 m_collected_program_keys;
};

} // namespace editor
