#include "terrain/terrain_texture_map_job.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_commit_queue.hpp"
#include "scene/scene_root.hpp"
#include "terrain/terrain.hpp"
#include "terrain/terrain_region_operation.hpp"
#include "terrain/terrain_settings.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"
#include "erhe_terrain/terrain_curvature.hpp"
#include "erhe_terrain/terrain_density.hpp"
#include "erhe_terrain/terrain_texture_map.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

namespace editor {

auto c_str(const Texture_map_job_state state) -> const char*
{
    switch (state) {
        case Texture_map_job_state::solving:  return "solving";
        case Texture_map_job_state::applying: return "applying";
        case Texture_map_job_state::finished: return "finished";
        default:                              return "?";
    }
}

auto c_str(const Texture_map_job_outcome outcome) -> const char*
{
    switch (outcome) {
        case Texture_map_job_outcome::none:      return "none";
        case Texture_map_job_outcome::applied:   return "applied";
        case Texture_map_job_outcome::cancelled: return "cancelled";
        case Texture_map_job_outcome::discarded: return "discarded";
        case Texture_map_job_outcome::refused:   return "refused";
        default:                                 return "?";
    }
}

Texture_map_job::Texture_map_job(
    const std::shared_ptr<Terrain>&   terrain,
    erhe::terrain::Height_grid&&      grid,
    const Texture_map_job_parameters& parameters,
    const Texture_map_job_hold        hold
)
    : m_terrain      {terrain}
    , m_terrain_name {terrain->get_name()}
    , m_host         {terrain->get_item_host()}
    , m_height_serial{terrain->get_height_serial()}
    , m_grid         {std::move(grid)}
    , m_parameters   {parameters}
    , m_hold         {hold}
{
    ERHE_VERIFY(!m_parameters.transport.cancel_requested && !m_parameters.isotropic.cancel_requested);
    ERHE_VERIFY(erhe::terrain::is_valid_height_grid(m_grid));
    ERHE_VERIFY(erhe::terrain::is_valid_isotropic_map_parameters(m_parameters.isotropic));
}

void Texture_map_job::solve()
{
    ERHE_PROFILE_FUNCTION();
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_progress.started = true;
    }
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    Texture_map_job_result result{};
    const std::optional<std::string> exception = erhe::task::run_caught([this, &result]() {
        switch (m_parameters.method) {
            case erhe::terrain::Texture_map_method::area_transport: solve_area_transport(result); break;
            case erhe::terrain::Texture_map_method::isotropic:      solve_isotropic_map (result); break;
            default: ERHE_FATAL("bad texture map method");
        }
    });
    if (exception.has_value()) {
        result       = Texture_map_job_result{};
        result.error = exception.value();
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_result        = std::move(result);
    m_solve_seconds = seconds;
    m_solved        = true;
    if (!m_result.cancelled && m_result.error.empty()) {
        m_progress.fraction = 1.0f;
    }
}

void Texture_map_job::solve_area_transport(Texture_map_job_result& result)
{
    erhe::terrain::Terrain_density density;
    erhe::terrain::make_terrain_density(m_grid, density);
    erhe::terrain::Transport_parameters parameters = m_parameters.transport;
    parameters.cancel_requested = [this](const erhe::terrain::Transport_progress& progress) -> bool {
        return on_iteration(progress);
    };
    result.transport = erhe::terrain::solve_area_transport(density.densities, density.cells_x, density.cells_z, parameters);
    result.cancelled = result.transport.cancelled;
    result.converged = result.transport.tolerance_reached;
    if (result.cancelled) {
        return;
    }
    density = erhe::terrain::Terrain_density{};
    // The common metric of both methods, against the true triangle shapes.
    erhe::terrain::Curvature_field curvature;
    erhe::terrain::compute_curvature(m_grid, m_parameters.isotropic.curvature, curvature);
    result.displacements  = std::move(result.transport.displacements);
    result.quality        = erhe::terrain::measure_texture_map(m_grid, curvature.flatness, result.displacements);
    const std::vector<glm::dvec2> zero(result.displacements.size(), glm::dvec2{0.0, 0.0});
    result.planar_quality = erhe::terrain::measure_texture_map(m_grid, curvature.flatness, zero);
}

void Texture_map_job::solve_isotropic_map(Texture_map_job_result& result)
{
    erhe::terrain::Isotropic_map_parameters parameters = m_parameters.isotropic;
    parameters.cancel_requested = [this](const erhe::terrain::Transport_progress& progress) -> bool {
        return on_iteration(progress);
    };
    result.isotropic = erhe::terrain::solve_isotropic_map(m_grid, parameters);
    result.cancelled = result.isotropic.cancelled;
    result.converged = result.isotropic.converged;
    if (result.cancelled) {
        return;
    }
    result.displacements       = std::move(result.isotropic.displacements);
    result.quality             = result.isotropic.quality;
    result.planar_quality      = result.isotropic.planar_quality;
    result.isotropic.curvature = erhe::terrain::Curvature_field{};
}

auto Texture_map_job::on_iteration(const erhe::terrain::Transport_progress& progress) -> bool
{
    // Level k weighs 4^k (its cells); within a level the share it / (it + 4) rises and stays under 1.
    const double level_weight = std::pow(4.0, static_cast<double>(progress.level_index));
    const double total        = (std::pow(4.0, static_cast<double>(progress.level_count)) - 1.0) / 3.0;
    const double done         = (level_weight - 1.0) / 3.0;
    const double within       = static_cast<double>(progress.iteration) / (static_cast<double>(progress.iteration) + 4.0);
    std::unique_lock<std::mutex> lock{m_mutex};
    m_progress.level_index = progress.level_index;
    m_progress.level_count = progress.level_count;
    m_progress.iteration   = progress.iteration;
    m_progress.fraction    = std::max(m_progress.fraction, static_cast<float>((done + (level_weight * within)) / total));
    if (m_hold == Texture_map_job_hold::before_first_iteration) {
        m_progress.held = true;
        m_hold_changed.wait(lock, [this]() { return (m_hold == Texture_map_job_hold::none) || m_cancel_reason.has_value(); });
        m_progress.held = false;
    }
    return m_cancel_reason.has_value();
}

void Texture_map_job::request_cancel(const std::string_view reason)
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        if (!m_cancel_reason.has_value()) {
            m_cancel_reason = std::string{reason};
        }
    }
    m_hold_changed.notify_all();
}

void Texture_map_job::release_hold()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_hold = Texture_map_job_hold::none;
    }
    m_hold_changed.notify_all();
}

auto Texture_map_job::get_progress() const -> Texture_map_job_progress
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_progress;
}

auto Texture_map_job::get_cancel_reason() const -> std::optional<std::string>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_cancel_reason;
}

auto Texture_map_job::is_cancel_requested() const -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_cancel_reason.has_value();
}

auto Texture_map_job::get_counts() const -> Background_work_counts
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (m_solved) {
        return Background_work_counts{.queued = 0, .running = 0, .ready = 1};
    }
    if (m_progress.started) {
        return Background_work_counts{.queued = 0, .running = 1, .ready = 0};
    }
    return Background_work_counts{.queued = 1, .running = 0, .ready = 0};
}

auto Texture_map_job::get_terrain() const -> std::shared_ptr<Terrain>
{
    return m_terrain.lock();
}

auto Texture_map_job::get_host() const -> const erhe::Item_host*
{
    return m_host;
}

auto Texture_map_job::get_height_serial() const -> std::uint64_t
{
    return m_height_serial;
}

auto Texture_map_job::get_parameters() const -> const Texture_map_job_parameters&
{
    return m_parameters;
}

auto Texture_map_job::get_method() const -> erhe::terrain::Texture_map_method
{
    return m_parameters.method;
}

auto Texture_map_job::get_state() const -> Texture_map_job_state
{
    return m_state;
}

auto Texture_map_job::get_outcome() const -> Texture_map_job_outcome
{
    return m_outcome;
}

auto Texture_map_job::get_reason() const -> const std::string&
{
    return m_reason;
}

auto Texture_map_job::get_rebuilt_chunks() const -> std::size_t
{
    return m_rebuilt_chunks;
}

auto Texture_map_job::get_grid() const -> const erhe::terrain::Height_grid&
{
    return m_grid;
}

auto Texture_map_job::get_result() const -> const Texture_map_job_result&
{
    ERHE_VERIFY(m_state != Texture_map_job_state::solving);
    return m_result;
}

auto Texture_map_job::get_solve_seconds() const -> double
{
    ERHE_VERIFY(m_state != Texture_map_job_state::solving);
    return m_solve_seconds;
}

void Texture_map_job::release_result_data()
{
    // The report stays for MCP and Properties; the grids go.
    m_result.displacements = std::vector<glm::dvec2>{};
    m_grid.heights         = std::vector<double>{};
    m_grid.drawn           = std::vector<std::uint8_t>{};
}

void Texture_map_job::set_applying()
{
    m_state = Texture_map_job_state::applying;
}

void Texture_map_job::finish(const Texture_map_job_outcome outcome, const std::string_view reason, const std::size_t rebuilt_chunks)
{
    m_state          = Texture_map_job_state::finished;
    m_outcome        = outcome;
    m_reason         = std::string{reason};
    m_rebuilt_chunks = rebuilt_chunks;
    release_result_data();
    log_terrain->info("Texture coordinate job of '{}': {}{}{}", m_terrain_name, c_str(outcome), reason.empty() ? "" : ": ", reason);
}

Terrain_texture_map_jobs::Terrain_texture_map_jobs(
    App_context&     context,
    App_message_bus& app_message_bus,
    Executor_status& executor_status,
    tf::Executor&    background_executor
)
    : m_context        {context}
    , m_executor       {background_executor}
    , m_background_work{executor_status, "terrain_texture_coordinates", [this]() { return get_counts(); }}
{
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<const erhe::Item_host*>(message.scene_root.get()));
        }
    );
}

Terrain_texture_map_jobs::~Terrain_texture_map_jobs() noexcept = default;

auto Terrain_texture_map_jobs::start(
    const std::shared_ptr<Terrain>&   terrain,
    const Texture_map_job_parameters& parameters,
    const Texture_map_job_hold        hold
) -> std::optional<std::string>
{
    ERHE_VERIFY(terrain);
    if (m_stopped) {
        return std::string{"the editor is shutting down"};
    }
    if (find_terrain_system(*terrain) == nullptr) {
        return fmt::format("terrain '{}' is not in a scene", terrain->get_name());
    }
    // Its result would be recorded after the play's end.
    constexpr std::string_view action{"Generate texture coordinates"};
    if (m_context.operation_stack->refuse_during_play(action)) {
        return m_context.operation_stack->get_play_refusal(action);
    }
    const std::optional<std::string> refusal = terrain_texture_coordinates_generate_refusal(*terrain, parameters.method);
    if (refusal.has_value()) {
        return refusal;
    }
    // The snapshot: the worker reads no Terrain_data, which the main thread keeps editing.
    erhe::terrain::Height_grid grid;
    erhe::terrain::make_height_grid(terrain->get_data(), grid);
    const std::shared_ptr<Texture_map_job> job = std::make_shared<Texture_map_job>(terrain, std::move(grid), parameters, hold);
    terrain->set_texture_map_job(job);
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_jobs.push_back(job);
    }
    log_terrain->info(
        "Texture coordinate job of '{}' started: {}, {} x {} cells",
        terrain->get_name(), erhe::terrain::c_str(parameters.method), job->get_grid().cells_x, job->get_grid().cells_z
    );
    Scene_commit_queue* const commit_queue = m_context.scene_commit_queue;
    ERHE_VERIFY(commit_queue != nullptr);
    // The worker touches the job only; the commit runs on the main thread, where this object outlives the queue's clear.
    erhe::task::spawn(
        m_executor,
        [this, job, commit_queue]() -> void {
            job->solve();
            commit_queue->enqueue([this, job]() { on_solved(job); });
        }
    );
    return {};
}

void Terrain_texture_map_jobs::on_solved(const std::shared_ptr<Texture_map_job>& job)
{
    ERHE_PROFILE_FUNCTION();
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        std::erase(m_jobs, job);
    }
    job->set_applying();
    const std::optional<std::string>       cancel_reason = job->get_cancel_reason();
    const std::shared_ptr<Terrain>         terrain       = job->get_terrain();
    const Texture_map_job_result&          result        = job->get_result();
    if (cancel_reason.has_value() || result.cancelled) {
        job->finish(Texture_map_job_outcome::cancelled, cancel_reason.value_or(std::string{"cancelled"}), 0);
        return;
    }
    if (!result.error.empty()) {
        job->finish(Texture_map_job_outcome::refused, fmt::format("the solve failed: {}", result.error), 0);
        return;
    }
    if (!terrain || (find_terrain_system(*terrain) == nullptr)) {
        job->finish(Texture_map_job_outcome::cancelled, "the terrain left its scene", 0);
        return;
    }
    if (terrain->get_height_serial() != job->get_height_serial()) {
        job->finish(Texture_map_job_outcome::discarded, fmt::format("the heights or the regions of terrain '{}' changed while the solve ran", terrain->get_name()), 0);
        return;
    }
    const erhe::terrain::Texture_map_record record = erhe::terrain::make_texture_map_record(job->get_method(), result.quality, result.planar_quality);
    // The heights and regions are those of the snapshot (same serial), so the grid matches get_allocated_bounds().
    erhe::terrain::Texture_displacements displacements = erhe::terrain::make_texture_displacements(terrain->get_data(), result.displacements, record);
    job->release_result_data();
    log_terrain->info(
        "Texture coordinate job of '{}' solved ({}{}): area error {} / {} (planar {} / {}), flat anisotropy {} / {} (planar {} / {}), {:.3f} s",
        terrain->get_name(), erhe::terrain::c_str(job->get_method()), result.converged ? "" : ", not converged",
        record.max_abs_log, record.rms_log, record.planar->max_abs_log, record.planar->rms_log,
        record.anisotropy->flat_max_log, record.anisotropy->flat_rms_log, record.planar->anisotropy.flat_max_log, record.planar->anisotropy.flat_rms_log,
        job->get_solve_seconds()
    );
    // It waits behind a live edit, a save hold or a play; its first execute sets the outcome.
    m_context.operation_stack->queue_from_thread(std::make_shared<Terrain_texture_coordinates_operation>(terrain, std::move(displacements), job));
}

void Terrain_texture_map_jobs::on_close_scene(const erhe::Item_host* const closing_host)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    for (const std::shared_ptr<Texture_map_job>& job : m_jobs) {
        if (job->get_host() == closing_host) {
            job->request_cancel("the scene closed");
        }
    }
}

void Terrain_texture_map_jobs::stop()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_stopped = true;
    for (const std::shared_ptr<Texture_map_job>& job : m_jobs) {
        job->request_cancel("the editor exits");
    }
    if (!m_jobs.empty()) {
        log_terrain->info("Texture coordinate jobs: {} cancelled at shutdown", m_jobs.size());
    }
}

auto Terrain_texture_map_jobs::get_counts() const -> Background_work_counts
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    Background_work_counts counts{};
    for (const std::shared_ptr<Texture_map_job>& job : m_jobs) {
        const Background_work_counts job_counts = job->get_counts();
        counts.queued  += job_counts.queued;
        counts.running += job_counts.running;
        counts.ready   += job_counts.ready;
    }
    return counts;
}

} // namespace editor
