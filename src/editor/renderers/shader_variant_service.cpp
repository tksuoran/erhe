#include "renderers/shader_variant_service.hpp"

#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <cstddef>

namespace editor {

using erhe::scene_renderer::Shader_variant_path;

Shader_variant_service::Shader_variant_service(
    erhe::scene_renderer::Shader_variant_cache& shader_variant_cache,
    erhe::graphics::Device&                     graphics_device,
    tf::Executor&                               background_executor,
    Executor_status&                            executor_status,
    App_message_bus&                            app_message_bus,
    const Shader_variant_path                   path
)
    : m_shader_variant_cache{shader_variant_cache}
    , m_graphics_device     {graphics_device}
    , m_path                {path}
    , m_background_work     {executor_status, "shader_variants", [this]() { return get_counts(); }}
{
    // Half the background executor, which other owners share; the M3 sweep sets the default
    // (doc/plans/shader_variant_fast_start_design.md D15.3).
    const std::size_t concurrency = std::max<std::size_t>(1, background_executor.num_workers() / 2);
    // The executor before the path: entries resolved after the path is applied are queued at once.
    m_shader_variant_cache.set_build_executor(background_executor, concurrency);
    m_shader_variant_cache.set_path(path);
    // Applies the path before the prewarm walk resolves, so the walk builds for it.
    m_shader_variant_cache.frame_boundary(m_graphics_device.get_frame_index(), erhe::scene_renderer::Shader_variant_pace::within_budget);
    log_startup->info("Shader variants: path {}, at most {} background builds", erhe::scene_renderer::c_str(path), concurrency);

    // The need walk's inputs change (doc/editor/prewarm.md "Need walk").
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message&) {
            m_shader_variant_cache.reset_walk_needs();
        }
    );
    // The startup selection is the preset the walk ran with; other preset fields do not change the walk's keys.
    m_graphics_settings_subscription = app_message_bus.graphics_settings.subscribe(
        [this](Graphics_settings_message& message) {
            if ((message.change == Graphics_preset_change::edit) && (message.environment == Graphics_preset_environment_change::changed)) {
                m_shader_variant_cache.reset_walk_needs();
            }
        }
    );
}

Shader_variant_service::~Shader_variant_service() noexcept = default;

void Shader_variant_service::set_path(const Shader_variant_path path)
{
    if (path == m_path) {
        return;
    }
    log_startup->info("Shader variants: path {} requested", erhe::scene_renderer::c_str(path));
    m_path = path;
    m_shader_variant_cache.set_path(path);
}

auto Shader_variant_service::get_path() const -> Shader_variant_path
{
    return m_path;
}

void Shader_variant_service::frame_boundary()
{
    // The frame pace measure (design D20.3) is not built: every frame counts as within budget.
    m_shader_variant_cache.frame_boundary(m_graphics_device.get_frame_index(), erhe::scene_renderer::Shader_variant_pace::within_budget);
}

void Shader_variant_service::stop_builds()
{
    m_shader_variant_cache.stop_builds();
}

auto Shader_variant_service::get_counts() const -> Background_work_counts
{
    const erhe::scene_renderer::Shader_variant_counts counts = m_shader_variant_cache.get_counts();
    // generic_only keeps its built entries for a later path; they wait for nothing.
    const bool publishes = (m_shader_variant_cache.get_path() != Shader_variant_path::generic_only);
    return Background_work_counts{
        .queued  = counts.queued,
        .running = counts.building,
        .ready   = publishes ? counts.built : 0
    };
}

} // namespace editor
