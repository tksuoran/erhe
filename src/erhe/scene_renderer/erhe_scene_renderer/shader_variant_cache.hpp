#pragma once

#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_queue.hpp"
#include "erhe_scene_renderer/shader_variant_resolution.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/shader_dependency.hpp"
#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_primitive/enums.hpp"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace erhe::graphics {
    class Device;
    class Reloadable_shader_stages;
    class Shader_stages_create_info;
    class Shader_stages;
}
namespace tf {
    class Executor;
}

namespace erhe::scene_renderer {

class Program_interface;

// The OVERDRAW_WEIGHT of a cost counting variant (doc/plans/shader_cost.md B2),
// from the program name and variant defines of its OVERDRAW off twin.
using Overdraw_weight_provider = std::function<uint32_t(
    std::string_view                                        program,
    const std::vector<std::pair<std::string, std::string>>& variant_defines
)>;

// What build_request() builds for a collected key.
enum class Shader_variant_request_kind : uint8_t {
    specialized = 0, // the key's specialized variant
    generic     = 1  // the generic shader of the key (a generic path)
};

// What a collect records on generic_then_specialized (doc/erhe/shader_variants.md "Collect modes").
enum class Shader_variant_collect_mode : uint8_t {
    generic_keys     = 0, // each generic key once (the init walk)
    specialized_keys = 1  // every key specialized, except a key whose generic shader is built (a scene walk, a frame collect)
};

// A key a resolution would build, with the vertex format it was asked with.
class Shader_variant_request
{
public:
    Shader_key                             key{};
    const erhe::dataformat::Vertex_format* vertex_format{nullptr};
    Shader_variant_request_kind            kind{Shader_variant_request_kind::specialized};
};

// How keys resolve (doc/erhe/shader_variants.md "Resolution paths").
enum class Shader_variant_path : uint8_t {
    specialized_only         = 0,
    generic_then_specialized = 1,
    generic_only             = 2
};
[[nodiscard]] auto c_str(Shader_variant_path path) -> const char*;

enum class Shader_variant_state : uint8_t {
    unbuilt   = 0,
    queued    = 1,
    building  = 2,
    built     = 3, // ready, waiting for the frame boundary
    published = 4, // its draws use the specialized variant
    failed    = 5
};
inline constexpr std::size_t shader_variant_state_count = 6;
[[nodiscard]] auto c_str(Shader_variant_state state) -> const char*;

// The shader an entry's draws use now.
enum class Shader_variant_draw : uint8_t {
    specialized = 0,
    generic     = 1, // the stand-in
    error       = 2, // the generic shader failed to build
    none        = 3  // no draw shader until the next resolution
};
[[nodiscard]] auto c_str(Shader_variant_draw draw) -> const char*;

class Shader_variant_status
{
public:
    Shader_variant_state state{Shader_variant_state::unbuilt};
    Shader_variant_draw  draw {Shader_variant_draw::none};
};

// evaluate reads the draw stamps: only where no render phase runs.
enum class Shader_variant_need_report : uint8_t {
    omit     = 0,
    evaluate = 1
};

// The keys a pipeline use applies to, by its color blend state (doc/erhe/shader_variants.md "Background builds").
enum class Shader_variant_use_blend : uint8_t {
    any       = 0, // the base pipeline fixes the blend state: every key
    unblended = 1, // blending off on a base that takes the draw's state: opaque and alpha-tested keys
    blended   = 2  // blending on on such a base: translucent keys
};

[[nodiscard]] auto c_str(Shader_variant_use_blend blend) -> const char*;

// A pipeline state a generic shader was drawn with: its pipeline, the create info without stages.
class Shader_variant_pipeline_use
{
public:
    erhe::graphics::Base_render_pipeline*       base{nullptr};
    erhe::graphics::Render_pipeline_create_info create_info{};
    Shader_variant_use_blend                    blend{Shader_variant_use_blend::any};
    uint64_t                                    hash{0};

    // Whether a build of key creates this use's pipeline.
    [[nodiscard]] auto applies_to(const Shader_key& key) const -> bool;
};

class Shader_variant;
class Shader_variant_generic;

// One Shader_monitor watch of a dependency path set; never freed while the cache lives. Guarded by the cache mutex.
class Shader_variant_watch
{
private:
    friend class Shader_variant_cache;

    const std::vector<std::filesystem::path>* paths{nullptr}; // the key of the cache's watch map
    uint64_t                                  watch_id{0};    // 0: not registered (or the monitor is not running)
    bool                                      registered{false}; // register_watch() is done
    std::vector<erhe::graphics::Shader_dependency> unregistered_reads; // of builds that attached before it
    std::vector<Shader_variant_generic*>      generics;       // every entry of these is stale on a change
    std::vector<Shader_variant*>              variants;       // entries whose generic is not in generics
};

// The generic shader of one generic key; never freed while the cache lives.
class Shader_variant_generic
{
public:
    Shader_variant_generic(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format);
    ~Shader_variant_generic() noexcept;

private:
    friend class Shader_variant_cache;

    Shader_key                                                key;
    const erhe::dataformat::Vertex_format*                    vertex_format{nullptr};
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages> stages; // null: the build failed
    std::vector<Shader_variant_pipeline_use>                  uses;
    std::size_t                                               created_use_count{0}; // of uses, the leading ones whose pipelines exist
    bool                                                      pipelines_queued{false}; // in the cache's generic pipeline work
    bool                                                      creating_pipeline{false}; // a worker reads stages
    bool                                                      reloading{false}; // Shader_monitor replaces stages in place
    std::vector<Shader_variant*>                              variants; // the entries standing in on this
    bool                                                      rebuild{false}; // failed, in the cache's generic rebuild list
};

// The entry of one full key; never freed while the cache lives. Members are guarded by the cache mutex.
class Shader_variant final : public Shader_variant_queue_entry
{
public:
    Shader_variant(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Shader_variant_generic* generic);
    ~Shader_variant() noexcept;

private:
    friend class Shader_variant_cache;

    Shader_key                                                key;
    const erhe::dataformat::Vertex_format*                    vertex_format{nullptr};
    Shader_variant_generic*                                   generic{nullptr}; // null: resolves as under specialized_only
    std::unique_ptr<erhe::graphics::Reloadable_shader_stages> specialized;
    Shader_variant_state                                      state{Shader_variant_state::unbuilt};
    uint64_t                                                  source_generation{0};
    float                                                     build_ms{0.0f};
    Shader_variant_watch*                                     watch{nullptr}; // of its last background build
    bool                                                      stale{false};   // in the cache's stale list
    bool                                                      monitored{false}; // built synchronously, reloads in place
};

class Shader_variant_counts
{
public:
    std::size_t queued   {0};
    std::size_t building {0};
    std::size_t built    {0};
    std::size_t published{0};
    std::size_t failed   {0};
    std::size_t generic  {0}; // generic shaders
    std::size_t stand_in {0}; // entries drawing their generic shader
    std::size_t background_generic_queued  {0}; // generic shaders of specialized keys, waiting to build
    std::size_t background_generic_building{0};
};

// One entry of for_each_variant(); the pointers are valid during the visit, variant while the cache lives.
class Shader_variant_info
{
public:
    const Shader_variant*                  variant         {nullptr};
    const Shader_key*                      key             {nullptr};
    const erhe::dataformat::Vertex_format* vertex_format   {nullptr};
    uint64_t                               key_hash        {0};
    std::optional<uint64_t>                generic_key_hash{};
    Shader_variant_status                  status          {};
    std::optional<Shader_variant_need>     need            {};
    std::optional<uint64_t>                used_frame      {}; // the latest frame a draw or resolution stamped; with need
    float                                  build_ms        {0.0f}; // of the specialized variant; 0: not built
};

// One generic entry of for_each_generic(); the pointers are valid during the visit.
class Shader_variant_generic_info
{
public:
    const Shader_key*                            key          {nullptr};
    const erhe::dataformat::Vertex_format*       vertex_format{nullptr};
    uint64_t                                     key_hash     {0};
    bool                                         built        {false}; // false: the build failed
    std::size_t                                  variant_count{0};     // the entries of this generic key
    std::span<const Shader_variant_pipeline_use> pipeline_uses{};
};

class Shader_variant_cache final
    : public erhe::graphics::IRender_pipeline_observer
    , public erhe::graphics::IShader_reload_observer
{
public:
    static constexpr std::size_t default_switch_limit = 64;

    Shader_variant_cache(
        erhe::graphics::Device& graphics_device,
        Program_interface&      program_interface
    );
    ~Shader_variant_cache() noexcept override;

    Shader_variant_cache(const Shader_variant_cache&)            = delete;
    Shader_variant_cache(Shader_variant_cache&&)                 = delete;
    Shader_variant_cache& operator=(const Shader_variant_cache&) = delete;
    Shader_variant_cache& operator=(Shader_variant_cache&&)      = delete;

    // Any thread; for callers that resolve every frame. A miss builds outside the lock; of two builds of a key the
    // first stored stays.
    [[nodiscard]] auto get(
        const Shader_key&                      key,
        const erhe::dataformat::Vertex_format* vertex_format // = nullptr
    ) -> erhe::graphics::Reloadable_shader_stages*;

    // Any thread; resolves as get() for a caller that caches the result, and counts a holder until release().
    [[nodiscard]] auto acquire(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_variant_resolution;
    void release(Shader_variant* variant);

    // The need walk (doc/editor/prewarm.md): resolves as get() and tags the entry with need (scene or library).
    [[nodiscard]] auto request(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Shader_variant_need need) -> Shader_variant_resolution;

    // Render phase, on the one render thread: a draw of a stand-in. No lock (read by frame_boundary() after the join).
    void note_drawn(Shader_variant* variant, uint64_t frame_index);

    // Until end_collect(), a resolution on the calling thread that would build records its key and returns null
    // (doc/editor/prewarm.md); on a generic path each generic key is recorded once, unless mode says otherwise.
    // Other threads may collect at the same time, each into its own requests.
    void begin_collect(Shader_variant_collect_mode mode = Shader_variant_collect_mode::generic_keys);
    // As begin_collect(); false, collecting nothing, while another thread collects.
    [[nodiscard]] auto try_begin_collect(Shader_variant_collect_mode mode) -> bool;
    // Whether the calling thread collects: its resolutions that would build return null.
    [[nodiscard]] auto is_collecting() const -> bool;
    // The distinct requests recorded since begin_collect(), in the order first asked.
    [[nodiscard]] auto end_collect() -> std::vector<Shader_variant_request>;
    // Any thread (OpenGL: a worker thread needs the device's worker contexts): builds what the request names; a
    // generic shader is built without an entry for its key, a specialized request makes an entry without a generic
    // shader, whatever the path.
    void build_request(const Shader_variant_request& request);

    // Render thread (Render_pipeline_batch), before a frame's pipelines: the generic shaders of the specialized
    // requests' keys that are not built become background generics, which record the pipelines their draws create.
    void queue_background_generics(std::span<const Shader_variant_request> requests);
    // Render thread (Render_pipeline_batch), after the frame's pipelines: builds the background generics and their
    // pipelines on the build executor (doc/erhe/shader_variants.md "Edit frames").
    void start_background_generics();
    // Main thread, after a scene walk's builds: its keys' generic shaders become background generics that start
    // once the scene has drawn (doc/erhe/shader_variants.md "Drain follow-up").
    void queue_scene_walk_generics(std::span<const Shader_variant_request> requests);

    // Any thread: ends the currency of the need walk's tags (doc/erhe/shader_variants.md "Build queue").
    void reset_walk_needs();

    // Replaces the weights of the cost counting variants; bumps get_overdraw_weight_serial().
    void set_overdraw_weight_provider(Overdraw_weight_provider provider);
    // Resolutions of OVERDRAW cost variants are current while this is unchanged.
    [[nodiscard]] auto get_overdraw_weight_serial() const -> uint64_t;

    // Main thread; concurrency > 0. Queues the needed entries resolved before. A device without worker contexts
    // keeps no executor, and without an executor nothing is queued.
    void set_build_executor(tf::Executor& executor, std::size_t concurrency);
    void set_switch_limit  (std::size_t switch_limit);

    // Any thread; the next frame_boundary() applies it.
    void set_path(Shader_variant_path path);
    [[nodiscard]] auto get_path() const -> Shader_variant_path; // in effect

    // Main thread, where no thread resolves or draws: publishes built entries, tells listeners, starts builds.
    void frame_boundary(uint64_t frame_index);

    // Main thread. Empties the queue, waits for the running builds and starts no build after.
    void stop_builds();
    // Main thread. Returns when no build task runs; the queue is kept.
    void wait_for_builds();

    void add_listener   (IShader_variant_listener& listener);
    void remove_listener(IShader_variant_listener& listener); // waits for a running notification

    [[nodiscard]] auto get_counts() const -> Shader_variant_counts;
    [[nodiscard]] auto get_state (const Shader_variant& variant) const -> Shader_variant_state;
    [[nodiscard]] auto get_status(const Shader_variant& variant) const -> Shader_variant_status;

    // Cold paths (observation). The visitor runs under the cache mutex and calls nothing of the cache.
    void for_each_variant(Shader_variant_need_report need_report, const std::function<void(const Shader_variant_info&)>& visitor) const;
    void for_each_generic(const std::function<void(const Shader_variant_generic_info&)>& visitor) const;

    // Shader_stages_create_info::get_variant_defines() of the program of a key, as the program observer sees it.
    [[nodiscard]] auto get_variant_defines(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) const -> std::vector<std::pair<std::string, std::string>>;

    // Implements IRender_pipeline_observer
    void on_render_pipeline_created       (erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Render_pipeline_create_info& create_info) override;
    void on_base_render_pipeline_destroyed(erhe::graphics::Base_render_pipeline& base) override;

    // Implements IShader_reload_observer
    void begin_reload(const erhe::graphics::Shader_stages& shader_stages) override;
    void end_reload  (const erhe::graphics::Shader_stages& shader_stages) override;

private:
    enum class Resolve_use : uint8_t { get, acquire, request };

    class Stages_owner
    {
    public:
        Shader_variant_generic* generic{nullptr};
        Shader_variant*         variant{nullptr}; // an entry without a generic shader, with generic null
    };

    // A generic shader to build in the background, with the pipeline states its keys were drawn with.
    class Background_generic
    {
    public:
        const erhe::dataformat::Vertex_format*   vertex_format{nullptr};
        std::vector<Shader_variant_pipeline_use> uses;
        std::vector<Shader_variant_pipeline_use> created; // of uses, the pipelines its build created
        bool                                     started{false};
        bool                                     held{false}; // a scene walk's, until the scene drew
    };

    class Built_stages
    {
    public:
        std::unique_ptr<erhe::graphics::Reloadable_shader_stages> stages; // null: failed
        std::vector<erhe::graphics::Shader_dependency>            dependencies;
        std::vector<std::filesystem::path>                        dependency_paths; // of dependencies, sorted: the watch key
        std::string                                               errors; // the captured shader errors of the build
    };

    [[nodiscard]] auto get_overdraw_weight(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> uint32_t;
    [[nodiscard]] auto normalize_key      (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_key;
    [[nodiscard]] auto resolve            (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto resolve_specialized(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto resolve_generic    (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    // Returns the generic entry of generic_key, building its shader first when the entry is new.
    [[nodiscard]] auto ensure_generic     (const Shader_key& generic_key, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_variant_generic*;
    // Stores a built generic shader unless the key has one, with the pipelines of its background generic, which it
    // ends; returns the key's entry and whether it stored.
    enum class Generic_origin : unsigned int { synchronous_build, background_build };
    [[nodiscard]] auto store_generic(
        const Shader_key&                      generic_key,
        const erhe::dataformat::Vertex_format* vertex_format,
        Built_stages                           built,
        Generic_origin                         origin
    ) -> std::pair<Shader_variant_generic*, bool>;

    // m_mutex held
    [[nodiscard]] auto uses_generic_locked(const Shader_key& key) const -> bool;
    [[nodiscard]] auto resolution_locked  (Shader_variant& variant, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto failed_resolution_locked(Shader_variant& variant, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto status_locked(const Shader_variant& variant) const -> Shader_variant_status;
    void set_state_locked      (Shader_variant& variant, Shader_variant_state state);
    void queue_locked          (Shader_variant& variant);
    void queue_needed_locked   ();
    void publish_locked        (Shader_variant& variant);
    void apply_path_locked     (std::unique_lock<std::mutex>& lock, Shader_variant_path path);
    void publish_built_locked  ();
    void start_builds_locked   (uint64_t frame_index);
    void check_drain_locked    ();
    void wait_for_builds_locked(std::unique_lock<std::mutex>& lock);
    void register_observer     ();
    void apply_stale_locked    ();
    void retire_specialized_locked(Shader_variant& variant);
    void mark_stale_locked     (Shader_variant& variant);
    // Returns the watch of paths and whether this call inserted it; the caller then registers it.
    [[nodiscard]] auto get_watch_locked(const std::vector<std::filesystem::path>& paths) -> std::pair<Shader_variant_watch*, bool>;
    // Adds generic to the watch of paths; returns what get_watch_locked() does.
    [[nodiscard]] auto add_generic_watch_locked(Shader_variant_generic& generic, const std::vector<std::filesystem::path>& paths) -> std::pair<Shader_variant_watch*, bool>;
    // Moves variant to the watch of paths unless its generic's watch covers them; returns what get_watch_locked() does.
    [[nodiscard]] auto set_variant_watch_locked(Shader_variant& variant, const std::vector<std::filesystem::path>& paths) -> std::pair<Shader_variant_watch*, bool>;
    void store_generic_stages_locked(Shader_variant_generic& generic, std::unique_ptr<erhe::graphics::Reloadable_shader_stages> stages);

    // Outside m_mutex
    void register_watch    (Shader_variant_watch& watch, std::span<const erhe::graphics::Shader_dependency> dependencies);
    // For a build that attached to a watch another build inserted.
    void note_watch_reads  (Shader_variant_watch& watch, std::span<const erhe::graphics::Shader_dependency> dependencies);
    void on_sources_changed(Shader_variant_watch& watch); // a Shader_monitor watch callback (update_once_per_frame())
    void rebuild_failed_generics(std::unique_lock<std::mutex>& frame_lock); // frame_boundary(), unlocks while it builds

    // shader_variant_build.cpp
    [[nodiscard]] auto make_create_info(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) const -> erhe::graphics::Shader_stages_create_info;
    // Marks an unbuilt entry of key failed after its synchronous build, logs D13.2, and returns no stages.
    [[nodiscard]] auto fail_specialized(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need, const Built_stages& built) -> Shader_variant_resolution;
    [[nodiscard]] auto build_stages    (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Built_stages;
    void run_build_task();
    void build_variant (Shader_variant& variant, uint64_t source_generation, std::vector<Shader_variant_pipeline_use>& uses);
    // Marks use.base in build when the use is still recorded, so its destruction waits; false: the base is gone.
    [[nodiscard]] auto begin_pipeline_use(const Shader_variant& variant, const Shader_variant_pipeline_use& use) -> bool;
    void end_pipeline_use(erhe::graphics::Base_render_pipeline* base);
    [[nodiscard]] auto is_base_destroying_locked(const erhe::graphics::Base_render_pipeline* base) const -> bool;
    void run_background_generics_task();
    // Takes the next unstarted background generic; false: none, or the builds stop.
    [[nodiscard]] auto take_background_generic_locked(Shader_key& generic_key, const erhe::dataformat::Vertex_format*& vertex_format) -> bool;
    void build_background_generic(const Shader_key& generic_key, const erhe::dataformat::Vertex_format* vertex_format);
    // At the end of a drain: the drawn generics' missing pipelines and their other light shading twins
    // (doc/erhe/shader_variants.md "Drain follow-up").
    void queue_drawn_generics_locked();
    void start_background_task_locked();
    // A pipeline state drawn after its generic was queued or stored: recorded on it, its pipeline created in the
    // background (doc/erhe/shader_variants.md "Drain follow-up"). Returns whether the use is new to it.
    auto record_generic_use_locked(const Shader_key& generic_key, const Shader_variant_pipeline_use& use) -> bool;
    // Records the use on the other light shading twin of a lit generic key.
    void record_twin_use_locked(const Shader_key& generic_key, const Shader_variant_pipeline_use& use);
    // Whether uses holds a use of the same hash.
    [[nodiscard]] static auto is_use_known(const std::vector<Shader_variant_pipeline_use>& uses, const Shader_variant_pipeline_use& use) -> bool;
    // The generic key with the other LIGHT_SHADING_CLUSTERED value.
    [[nodiscard]] static auto make_light_shading_twin_key(const Shader_key& generic_key) -> Shader_key;
    void queue_generic_pipelines_locked(Shader_variant_generic& generic);
    // At the first frame boundary after the walked scene drew: drops its undrawn generics, adds the lit ones' twins.
    void start_scene_walk_generics_locked();
    // Takes the next generic of the pipeline work; null: none, or the builds stop.
    [[nodiscard]] auto take_generic_pipelines_locked() -> Shader_variant_generic*;
    void create_generic_pipelines(Shader_variant_generic& generic);

    erhe::graphics::Device& m_graphics_device;
    Program_interface&      m_program_interface;

    mutable std::mutex      m_mutex; // guards every member below unless noted; not held while building or calling out
    std::condition_variable m_tasks_changed; // m_running_task_count or m_bases_in_build changed

    std::unordered_map<Shader_key, std::unique_ptr<Shader_variant>,         Shader_key_hash> m_variants;
    std::unordered_map<Shader_key, std::unique_ptr<Shader_variant_generic>, Shader_key_hash> m_generics;
    std::unordered_map<const erhe::graphics::Shader_stages*, Stages_owner>                   m_stages_owners;
    std::vector<erhe::graphics::Reloadable_shader_stages*>                                   m_monitored;
    std::vector<std::unique_ptr<erhe::graphics::Reloadable_shader_stages>>                   m_retired; // addresses stay unused
    std::map<std::vector<std::filesystem::path>, Shader_variant_watch>                       m_watches; // by sorted path set
    std::vector<Shader_variant*>                                                             m_stale;   // until the next frame_boundary()
    std::vector<Shader_variant_generic*>                                                     m_generic_rebuilds; // failed, sources changed
    std::unordered_map<Shader_key, Background_generic, Shader_key_hash>                       m_background_generics; // by generic key
    bool                                                                                     m_background_generics_running{false};
    std::vector<Shader_variant_generic*>                                                     m_generic_pipeline_work; // drawn generics missing pipelines
    Shader_variant_generic*                                                                  m_generic_pipelines_in_build{nullptr};
    std::vector<Shader_key>                                                                  m_scene_walk_generics; // background generics waiting for the scene's draws
    std::optional<uint64_t>                                                                  m_scene_walk_frame; // m_frame_index of the walk

    Shader_variant_queue                                m_queue;
    std::vector<Shader_variant*>                        m_built;
    std::vector<erhe::graphics::Base_render_pipeline*>  m_bases_in_build; // one element per pipeline being created
    std::vector<erhe::graphics::Base_render_pipeline*>  m_bases_destroying; // builds create no new pipeline on these
    std::array<std::size_t, shader_variant_state_count> m_state_counts{};
    std::size_t                                         m_generic_variant_count  {0};
    std::size_t                                         m_generic_published_count{0};

    Shader_variant_path                                 m_path{Shader_variant_path::specialized_only};
    std::optional<Shader_variant_path>                  m_pending_path;
    tf::Executor*                                       m_executor        {nullptr};
    std::size_t                                         m_concurrency     {0};
    std::size_t                                         m_switch_limit    {default_switch_limit};
    std::size_t                                         m_running_task_count{0};
    bool                                                m_stopped         {false};
    uint64_t                                            m_frame_index     {0};

    bool                                                  m_drain_active{false};
    std::chrono::steady_clock::time_point                 m_drain_start{};
    uint64_t                                              m_drain_start_frame{0};
    std::size_t                                           m_drain_built {0};
    std::size_t                                           m_drain_failed{0};

    // The collect of one thread; a slot with the default thread id is free and keeps its capacity.
    class Collect
    {
    public:
        std::thread::id                                 thread{};
        Shader_variant_collect_mode                     mode{Shader_variant_collect_mode::generic_keys};
        std::vector<Shader_variant_request>             requests;
        std::unordered_set<Shader_key, Shader_key_hash> keys;
    };
    [[nodiscard]] auto find_collect_locked(std::thread::id thread) -> Collect*;
    void start_collect_locked(Shader_variant_collect_mode mode);
    std::vector<Collect>                                  m_collects;

    Overdraw_weight_provider                                  m_overdraw_weight_provider;
    uint64_t                                                  m_overdraw_weight_serial{0};
    std::unordered_map<Shader_key, uint32_t, Shader_key_hash> m_overdraw_weights; // by cost key, weight 0

    // Main thread only (frame_boundary()).
    std::vector<Shader_variant_change>   m_changes;
    std::vector<Shader_variant_generic*> m_generic_rebuild_scratch;
    bool                               m_observer_registered{false};

    std::mutex                             m_listener_mutex; // held while listeners are called
    std::vector<IShader_variant_listener*> m_listeners;
};

} // namespace erhe::scene_renderer
