#pragma once

#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_queue.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_primitive/enums.hpp"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstddef>
#include <filesystem>
#include <functional>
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

// A key get() would build, with the vertex format it was asked with.
class Shader_variant_request
{
public:
    Shader_key                             key{};
    const erhe::dataformat::Vertex_format* vertex_format{nullptr};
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

// Whether the frame just joined exceeded its budget (the owner's measure).
enum class Shader_variant_pace : uint8_t {
    within_budget = 0,
    over_budget   = 1
};

// enabled: frame_boundary() starts no build on an over_budget frame.
enum class Shader_variant_pace_rule : uint8_t {
    disabled = 0,
    enabled  = 1
};

// A pipeline state a generic shader was drawn with: its pipeline, the create info without stages.
class Shader_variant_pipeline_use
{
public:
    erhe::graphics::Base_render_pipeline*       base{nullptr};
    erhe::graphics::Render_pipeline_create_info create_info{};
    erhe::primitive::Blending_class             blending_class{erhe::primitive::Blending_class::opaque};
    uint64_t                                    hash{0};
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
};

// The shader a key draws with now. stages is null when no shader could be built (draw the error shader).
class Shader_variant_resolution
{
public:
    erhe::graphics::Reloadable_shader_stages* stages  {nullptr};
    Shader_variant*                           variant {nullptr};
    bool                                      stand_in{false}; // stages is the generic shader
};

// An entry whose draw shader changed at a frame boundary.
class Shader_variant_change
{
public:
    Shader_variant*                           variant {nullptr};
    erhe::graphics::Reloadable_shader_stages* stages  {nullptr};
    bool                                      stand_in{false};
};

// Registered with Shader_variant_cache::add_listener() for its lifetime.
class IShader_variant_listener
{
public:
    virtual ~IShader_variant_listener() noexcept = default;

    // Main thread, in frame_boundary(); changes is valid during the call. Must not add or remove listeners.
    virtual void on_variants_changed(std::span<const Shader_variant_change> changes) = 0;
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
};

class Shader_variant_cache final : public erhe::graphics::IRender_pipeline_observer
{
public:
    static constexpr std::size_t default_switch_limit = 8;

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

    // Render phase: a draw whose resolution is a stand-in. No lock (read only by frame_boundary() after the join).
    void note_drawn(Shader_variant* variant, uint64_t frame_index);

    // Until end_collect(), a miss of get() on the calling thread records its key and returns null (doc/editor/prewarm.md).
    void begin_collect();
    // The distinct keys recorded since begin_collect(), in the order first asked.
    [[nodiscard]] auto end_collect() -> std::vector<Shader_variant_request>;

    // Replaces the weights of the cost counting variants; bumps get_overdraw_weight_serial().
    void set_overdraw_weight_provider(Overdraw_weight_provider provider);
    // Resolutions of OVERDRAW cost variants are current while this is unchanged.
    [[nodiscard]] auto get_overdraw_weight_serial() const -> uint64_t;

    // Main thread. Without an executor nothing is queued. A device without worker contexts keeps no executor.
    void set_build_executor(tf::Executor& executor, std::size_t concurrency);
    void set_switch_limit  (std::size_t switch_limit);
    void set_pace_rule     (Shader_variant_pace_rule pace_rule);

    // Any thread; the next frame_boundary() applies it.
    void set_path(Shader_variant_path path);
    [[nodiscard]] auto get_path() const -> Shader_variant_path; // in effect

    // Main thread, where no thread resolves or draws: publishes built entries, tells listeners, starts builds.
    void frame_boundary(uint64_t frame_index, Shader_variant_pace pace);

    // Main thread. Empties the queue, waits for the running builds and starts no build after.
    void stop_builds();
    // Main thread. Returns when no build task runs; the queue is kept.
    void wait_for_builds();

    void add_listener   (IShader_variant_listener& listener);
    void remove_listener(IShader_variant_listener& listener); // waits for a running notification

    [[nodiscard]] auto get_counts() const -> Shader_variant_counts;
    [[nodiscard]] auto get_state (const Shader_variant& variant) const -> Shader_variant_state;

    // Implements IRender_pipeline_observer
    void on_render_pipeline_created       (erhe::graphics::Base_render_pipeline& base, const erhe::graphics::Render_pipeline_create_info& create_info) override;
    void on_base_render_pipeline_destroyed(erhe::graphics::Base_render_pipeline& base) override;

private:
    enum class Resolve_use : uint8_t { get, acquire, request };

    class Stages_owner
    {
    public:
        Shader_variant_generic*         generic{nullptr};
        erhe::primitive::Blending_class blending_class{erhe::primitive::Blending_class::opaque};
    };

    class Built_stages
    {
    public:
        std::unique_ptr<erhe::graphics::Reloadable_shader_stages> stages; // null: failed
        std::vector<std::filesystem::path>                        dependency_paths;
    };

    [[nodiscard]] auto get_overdraw_weight(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> uint32_t;
    [[nodiscard]] auto normalize_key      (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Shader_key;
    [[nodiscard]] auto resolve            (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto resolve_specialized(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    [[nodiscard]] auto resolve_generic    (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;

    // m_mutex held
    [[nodiscard]] auto uses_generic_locked(const Shader_key& key) const -> bool;
    [[nodiscard]] auto resolution_locked  (Shader_variant& variant, Resolve_use use, Shader_variant_need need) -> Shader_variant_resolution;
    void set_state_locked      (Shader_variant& variant, Shader_variant_state state);
    void queue_locked          (Shader_variant& variant);
    void publish_locked        (Shader_variant& variant);
    void apply_path_locked     (std::unique_lock<std::mutex>& lock, Shader_variant_path path);
    void publish_built_locked  ();
    void start_builds_locked   (uint64_t frame_index, Shader_variant_pace pace);
    void check_drain_locked    ();
    void wait_for_builds_locked(std::unique_lock<std::mutex>& lock);
    void register_observer     ();

    // shader_variant_build.cpp
    [[nodiscard]] auto make_create_info(const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) const -> erhe::graphics::Shader_stages_create_info;
    [[nodiscard]] auto build_stages    (const Shader_key& key, const erhe::dataformat::Vertex_format* vertex_format) -> Built_stages;
    void run_build_task();
    void build_variant (Shader_variant& variant, uint64_t source_generation, std::vector<Shader_variant_pipeline_use>& uses);

    erhe::graphics::Device& m_graphics_device;
    Program_interface&      m_program_interface;

    mutable std::mutex      m_mutex; // guards every member below unless noted; not held while building or calling out
    std::condition_variable m_tasks_changed; // m_running_task_count or m_bases_in_build changed

    std::unordered_map<Shader_key, std::unique_ptr<Shader_variant>,         Shader_key_hash> m_variants;
    std::unordered_map<Shader_key, std::unique_ptr<Shader_variant_generic>, Shader_key_hash> m_generics;
    std::unordered_map<const erhe::graphics::Shader_stages*, Stages_owner>                   m_stages_owners;
    std::vector<erhe::graphics::Reloadable_shader_stages*>                                   m_monitored;
    std::vector<std::unique_ptr<erhe::graphics::Reloadable_shader_stages>>                   m_retired; // addresses stay unused

    Shader_variant_queue                                m_queue;
    std::vector<Shader_variant*>                        m_built;
    std::vector<erhe::graphics::Base_render_pipeline*>  m_bases_in_build; // one element per pipeline being created
    std::array<std::size_t, shader_variant_state_count> m_state_counts{};
    std::size_t                                         m_generic_variant_count  {0};
    std::size_t                                         m_generic_published_count{0};

    Shader_variant_path                                 m_path{Shader_variant_path::specialized_only};
    std::optional<Shader_variant_path>                  m_pending_path;
    tf::Executor*                                       m_executor        {nullptr};
    std::size_t                                         m_concurrency     {0};
    std::size_t                                         m_switch_limit    {default_switch_limit};
    Shader_variant_pace_rule                            m_pace_rule       {Shader_variant_pace_rule::enabled};
    std::size_t                                         m_running_task_count{0};
    bool                                                m_stopped         {false};
    uint64_t                                            m_frame_index     {0};

    bool                                                  m_drain_active{false};
    std::chrono::steady_clock::time_point                 m_drain_start{};
    std::size_t                                           m_drain_built {0};
    std::size_t                                           m_drain_failed{0};

    std::thread::id                                       m_collect_thread{}; // default id: not collecting
    std::vector<Shader_variant_request>                   m_collected;
    std::unordered_set<Shader_key, Shader_key_hash>       m_collected_keys;

    Overdraw_weight_provider                                  m_overdraw_weight_provider;
    uint64_t                                                  m_overdraw_weight_serial{0};
    std::unordered_map<Shader_key, uint32_t, Shader_key_hash> m_overdraw_weights; // by cost key, weight 0

    // Main thread only (frame_boundary()).
    std::vector<Shader_variant_change> m_changes;
    bool                               m_observer_registered{false};

    std::mutex                             m_listener_mutex; // held while listeners are called
    std::vector<IShader_variant_listener*> m_listeners;
};

} // namespace erhe::scene_renderer
