#include "renderers/shader_variant_service.hpp"

#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include <taskflow/taskflow.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <string>

namespace editor {

using erhe::scene_renderer::Shader_variant_path;

namespace {

// Scope S3 of doc/plans/shader_variant_fast_start.md: OpenGL and classic Metal keep specialized_only.
#if defined(ERHE_GRAPHICS_API_METAL4)
constexpr Shader_variant_path c_backend_default_path = Shader_variant_path::generic_then_specialized;
#elif defined(ERHE_GRAPHICS_API_METAL) || defined(ERHE_GRAPHICS_API_OPENGL)
constexpr Shader_variant_path c_backend_default_path = Shader_variant_path::specialized_only;
#else
constexpr Shader_variant_path c_backend_default_path = Shader_variant_path::generic_then_specialized;
#endif

static_assert(static_cast<unsigned int>(Shader_variant_path_setting::specialized_only)         == static_cast<unsigned int>(Shader_variant_path::specialized_only));
static_assert(static_cast<unsigned int>(Shader_variant_path_setting::generic_then_specialized) == static_cast<unsigned int>(Shader_variant_path::generic_then_specialized));
static_assert(static_cast<unsigned int>(Shader_variant_path_setting::generic_only)             == static_cast<unsigned int>(Shader_variant_path::generic_only));

} // anonymous namespace

auto resolve_shader_variant_path(const Shader_variant_path_setting setting) -> Shader_variant_path
{
    switch (setting) {
        case Shader_variant_path_setting::specialized_only:         return Shader_variant_path::specialized_only;
        case Shader_variant_path_setting::generic_then_specialized: return Shader_variant_path::generic_then_specialized;
        case Shader_variant_path_setting::generic_only:             return Shader_variant_path::generic_only;
        case Shader_variant_path_setting::backend_default:          return c_backend_default_path;
        default:                                                    return c_backend_default_path;
    }
}

Shader_variant_service::Shader_variant_service(
    erhe::scene_renderer::Shader_variant_cache& shader_variant_cache,
    erhe::graphics::Device&                     graphics_device,
    tf::Executor&                               background_executor,
    Executor_status&                            executor_status,
    App_message_bus&                            app_message_bus,
    const Shader_variant_path                   path,
    const int                                   build_count_setting,
    const int                                   switch_limit_setting
)
    : m_shader_variant_cache{shader_variant_cache}
    , m_graphics_device     {graphics_device}
    , m_path                {path}
    , m_background_work     {executor_status, "shader_variants", [this]() { return get_counts(); }}
{
    const std::size_t workers     = std::max<std::size_t>(1, background_executor.num_workers());
    const std::size_t concurrency = ((build_count_setting <= 0) || (static_cast<std::size_t>(build_count_setting) > workers))
        ? workers
        : static_cast<std::size_t>(build_count_setting);
    const std::size_t switch_limit = (switch_limit_setting <= 0)
        ? std::numeric_limits<std::size_t>::max()
        : static_cast<std::size_t>(switch_limit_setting);
    // The executor before the path: entries resolved after the path is applied are queued at once.
    m_shader_variant_cache.set_build_executor(background_executor, concurrency);
    m_shader_variant_cache.set_switch_limit(switch_limit);
    m_shader_variant_cache.set_path(path);
    // Applies the path before the prewarm walk resolves, so the walk builds for it.
    m_shader_variant_cache.frame_boundary(m_graphics_device.get_frame_index());
    log_startup->info(
        "Shader variants: path {}, at most {} background builds, at most {} switches a frame",
        erhe::scene_renderer::c_str(path), concurrency, (switch_limit_setting <= 0) ? std::string{"unlimited"} : std::to_string(switch_limit)
    );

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
    m_shader_variant_cache.frame_boundary(m_graphics_device.get_frame_index());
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
        .queued  = counts.queued + counts.background_generic_queued,
        .running = counts.building + counts.background_generic_building,
        .ready   = publishes ? counts.built : 0
    };
}

} // namespace editor
