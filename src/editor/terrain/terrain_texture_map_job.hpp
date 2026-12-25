#pragma once

#include "app_message.hpp"
#include "background_work.hpp"

#include "erhe_message_bus/message_bus.hpp"
#include "erhe_terrain/area_transport.hpp"
#include "erhe_terrain/height_grid.hpp"
#include "erhe_terrain/isotropic_map.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe { class Item_host; }
namespace tf   { class Executor; }

namespace editor {

class App_context;
class App_message_bus;
class Executor_status;
class Terrain;

// A test hook (MCP hold): the worker waits at the solver's first iteration until release_hold() or a cancel.
enum class Texture_map_job_hold : unsigned int
{
    none = 0,
    before_first_iteration
};

enum class Texture_map_job_state : unsigned int
{
    solving = 0, // queued or running on the background executor
    applying,    // the result is queued as a Terrain_texture_coordinates_operation
    finished     // the outcome is set
};

enum class Texture_map_job_outcome : unsigned int
{
    none = 0,
    applied,
    cancelled,
    discarded, // the heights or the regions changed while it solved (R6)
    refused    // the solve failed, or the apply refused: the terrain left its scene, the regions changed
};

[[nodiscard]] auto c_str(Texture_map_job_state state) -> const char*;
[[nodiscard]] auto c_str(Texture_map_job_outcome outcome) -> const char*;

// The method a generate uses when none is named (doc/editor/terrain.md "Texture coordinates").
static constexpr erhe::terrain::Texture_map_method default_texture_map_method = erhe::terrain::Texture_map_method::isotropic;

// What a generate solves with: the method and the parameters of each solver.
class Texture_map_job_parameters
{
public:
    erhe::terrain::Texture_map_method       method{default_texture_map_method};
    erhe::terrain::Transport_parameters     transport;
    // Of the isotropic solve; its curvature also gives the flatness the figures of a transport map are weighted by.
    erhe::terrain::Isotropic_map_parameters isotropic;
};

// What the worker hands to the commit.
class Texture_map_job_result
{
public:
    std::vector<glm::dvec2>             displacements;  // per grid point in sample spacings; empty once taken
    erhe::terrain::Texture_map_quality  quality;        // measure_texture_map() of the map
    erhe::terrain::Texture_map_quality  planar_quality; // and of the planar map
    erhe::terrain::Transport_result     transport;      // area_transport: the solver's report without its displacements
    erhe::terrain::Isotropic_map_result isotropic;      // isotropic: the solver's report without its grids
    bool                                cancelled{false};
    std::string                         error;            // why the solve failed; empty otherwise
    bool                                converged{false}; // the transport tolerance, or isotropic convergence on every level
};

class Texture_map_job_progress
{
public:
    int   level_index{0}; // 0 is the coarsest
    int   level_count{0};
    int   iteration  {0};
    float fraction   {0.0f}; // monotone estimate in 0 .. 1
    bool  started    {false}; // a worker runs the solve
    bool  held       {false}; // waiting at the hold
};

// One generate of one terrain (doc/editor/terrain.md "Texture coordinates"): the height grid snapshot, the solve of
// either method on a worker and the outcome. The worker reads the snapshot and writes the shared members only.
class Texture_map_job
{
public:
    Texture_map_job(
        const std::shared_ptr<Terrain>&   terrain,
        erhe::terrain::Height_grid&&      grid,
        const Texture_map_job_parameters& parameters,
        Texture_map_job_hold              hold
    );

    // Worker, once.
    void solve();

    // Any thread.
    void request_cancel(std::string_view reason); // the first reason is kept
    void release_hold();
    [[nodiscard]] auto get_progress     () const -> Texture_map_job_progress;
    [[nodiscard]] auto get_cancel_reason() const -> std::optional<std::string>;
    [[nodiscard]] auto is_cancel_requested() const -> bool;
    [[nodiscard]] auto get_counts       () const -> Background_work_counts;

    // Main thread.
    [[nodiscard]] auto get_terrain       () const -> std::shared_ptr<Terrain>;
    [[nodiscard]] auto get_host          () const -> const erhe::Item_host*; // compared only, never dereferenced
    [[nodiscard]] auto get_height_serial () const -> std::uint64_t;
    [[nodiscard]] auto get_parameters    () const -> const Texture_map_job_parameters&;
    [[nodiscard]] auto get_method        () const -> erhe::terrain::Texture_map_method;
    [[nodiscard]] auto get_state         () const -> Texture_map_job_state;
    [[nodiscard]] auto get_outcome       () const -> Texture_map_job_outcome;
    [[nodiscard]] auto get_reason        () const -> const std::string&;
    [[nodiscard]] auto get_rebuilt_chunks() const -> std::size_t;
    [[nodiscard]] auto get_grid          () const -> const erhe::terrain::Height_grid&;
    // From the commit on (the worker wrote it before queuing the commit): the report; its displacements until taken.
    [[nodiscard]] auto get_result        () const -> const Texture_map_job_result&;
    [[nodiscard]] auto get_solve_seconds () const -> double;
    void release_result_data();
    void set_applying();
    void finish(Texture_map_job_outcome outcome, std::string_view reason, std::size_t rebuilt_chunks);

private:
    [[nodiscard]] auto on_iteration(const erhe::terrain::Transport_progress& progress) -> bool;
    void solve_area_transport(Texture_map_job_result& result);
    void solve_isotropic_map (Texture_map_job_result& result);

    // Main thread, and the snapshot the worker reads (written before the spawn, read-only after).
    std::weak_ptr<Terrain>              m_terrain;
    std::string                         m_terrain_name;
    const erhe::Item_host*              m_host{nullptr};
    std::uint64_t                       m_height_serial{0};
    erhe::terrain::Height_grid          m_grid;
    Texture_map_job_parameters          m_parameters;
    Texture_map_job_state               m_state{Texture_map_job_state::solving};
    Texture_map_job_outcome             m_outcome{Texture_map_job_outcome::none};
    std::string                         m_reason;
    std::size_t                         m_rebuilt_chunks{0};

    // Shared with the worker.
    mutable std::mutex                  m_mutex;
    std::condition_variable             m_hold_changed;
    Texture_map_job_hold                m_hold{Texture_map_job_hold::none};
    std::optional<std::string>          m_cancel_reason;
    Texture_map_job_progress            m_progress;
    bool                                m_solved{false};
    Texture_map_job_result              m_result;
    double                              m_solve_seconds{0.0};
};

// The texture coordinate jobs of every terrain (doc/editor/terrain.md "Texture coordinates"): starts them on the
// background executor, takes their results on the main thread through the scene commit queue and cancels them at a
// scene close and at the shutdown.
class Terrain_texture_map_jobs
{
public:
    Terrain_texture_map_jobs(App_context& context, App_message_bus& app_message_bus, Executor_status& executor_status, tf::Executor& background_executor);
    ~Terrain_texture_map_jobs() noexcept;
    Terrain_texture_map_jobs(const Terrain_texture_map_jobs&) = delete;
    auto operator=(const Terrain_texture_map_jobs&) -> Terrain_texture_map_jobs& = delete;
    Terrain_texture_map_jobs(Terrain_texture_map_jobs&&) = delete;
    auto operator=(Terrain_texture_map_jobs&&) -> Terrain_texture_map_jobs& = delete;

    // Main thread: the height grid of the current heights, then the solve on a worker; the reason when none starts.
    auto start(
        const std::shared_ptr<Terrain>&   terrain,
        const Texture_map_job_parameters& parameters,
        Texture_map_job_hold              hold
    ) -> std::optional<std::string>;
    // Shutdown, before the executors drain: cancels every job and refuses later starts.
    void stop();

private:
    void on_solved     (const std::shared_ptr<Texture_map_job>& job);
    void on_close_scene(const erhe::Item_host* closing_host);
    [[nodiscard]] auto get_counts() const -> Background_work_counts;

    App_context&                                         m_context;
    tf::Executor&                                        m_executor;
    mutable std::mutex                                   m_mutex;
    std::vector<std::shared_ptr<Texture_map_job>>        m_jobs; // spawned, not yet taken by on_solved()
    bool                                                 m_stopped{false};
    erhe::message_bus::Subscription<Close_scene_message> m_close_scene_subscription;
    Background_work_owner                                m_background_work;
};

} // namespace editor
