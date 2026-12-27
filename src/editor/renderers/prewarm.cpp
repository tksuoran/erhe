#include "renderers/prewarm.hpp"

#include "app_context.hpp"
#include "app_rendering.hpp"
#include "app_scenes.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "background_work.hpp"
#include "executor_status.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "preview/brush_preview.hpp"
#include "preview/material_preview.hpp"
#include "renderers/composer.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/indirect_diffuse.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "scene/scene_root.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_session.hpp"
#endif

#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_task/task.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"
#include "erhe_scene_renderer/shadow_renderer.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>

namespace editor {

namespace {

using clock_type      = std::chrono::steady_clock;
using milliseconds_d  = std::chrono::duration<double, std::milli>;

// OpenGL compiles in the driver on a thread with a current context: its builds stay on the calling thread.
[[nodiscard]] constexpr auto shader_builds_run_in_parallel() -> bool
{
#if defined(ERHE_GRAPHICS_API_OPENGL)
    return false;
#else
    return true;
#endif
}

[[nodiscard]] auto ms_since(const clock_type::time_point& start) -> double
{
    return std::chrono::duration_cast<milliseconds_d>(clock_type::now() - start).count();
}

enum class Walk_pass : unsigned int { collect = 0, resolve = 1 };
// init: every scene root's draws, with the pipeline warmups and the resolve pass. scene: one scene's draws only; its
// first draw makes the entries and pipelines (doc/editor/prewarm.md).
enum class Walk_scope : unsigned int { init = 0, scene = 1 };

// The preset values and view counts every key of the walk is made with.
class Walk_settings
{
public:
    uint32_t                                         shadow_filter{0};
    uint32_t                                         shadow_bias{1};
    uint32_t                                         shadow_technique{0};
    bool                                             shadow_tint{false};
    erhe::scene_renderer::Specular_anti_aliasing     specular_anti_aliasing{erhe::scene_renderer::Specular_anti_aliasing::normal_kernel};
    uint32_t                                         fp16_paths{0};
    bool                                             flat_draw_color{false};
    bool                                             ddgi{false};
    bool                                             lightmap{false};
    uint32_t                                         shadow_depth_bits{0};
    erhe::scene_renderer::Light_count_limits         light_count_limits{};
    erhe::scene_renderer::Shadow_cull_mode           shadow_cull_mode{erhe::scene_renderer::Shadow_cull_mode::cull_back};
    std::vector<uint32_t>                            multiview_view_counts{0u};
};

class Walk_stats
{
public:
    std::size_t forward_pipeline_warmups{0};
    std::size_t scenes_walked           {0};
    std::size_t shadow_calls            {0};
    std::size_t collected_keys          {0};
    double      forward_ms              {0.0};
    double      collect_ms              {0.0};
    double      build_ms                {0.0};
    double      resolve_ms              {0.0};
    double      total_ms                {0.0};
};

[[nodiscard]] auto make_walk_settings(App_context& context) -> Walk_settings
{
    Walk_settings settings{};
    if (context.app_settings != nullptr) {
        const Graphics_preset_entry& preset = context.app_settings->graphics.current_graphics_preset;
        // The runtime forward path's default shadow filter; switching modes compiles the other variant once, on demand.
        settings.shadow_filter          = static_cast<uint32_t>(preset.shadow_filter);
        settings.shadow_bias            = static_cast<uint32_t>(preset.shadow_bias);
        settings.shadow_technique       = static_cast<uint32_t>(preset.shadow_technique);
        settings.specular_anti_aliasing = static_cast<erhe::scene_renderer::Specular_anti_aliasing>(preset.specular_anti_aliasing);
        settings.fp16_paths             = static_cast<uint32_t>(preset.shader_fp16_paths);
        settings.flat_draw_color        = preset.flat_draw_color;
        // The runtime partitions lights with the preset's per light type limits (Shadow_render_node).
        settings.light_count_limits     = get_light_count_limits(preset, context.app_settings->graphics.max_light_count);
        // Only the active cull mode's caster pipelines; the other modes compile once, on demand.
        settings.shadow_cull_mode       = static_cast<erhe::scene_renderer::Shadow_cull_mode>(preset.shadow_cull_mode);
        if (context.graphics_device != nullptr) {
            settings.shadow_tint = get_shadow_tint(preset, *context.graphics_device);
            // The shadow map's actual format (choose_shadow_depth_format), not the requested bit count.
            settings.shadow_depth_bits = erhe::scene_renderer::get_shadow_depth_bits_axis(
                choose_shadow_depth_format(*context.graphics_device, preset.shadow_depth_bits)
            );
        }
    }
    settings.ddgi     = is_indirect_diffuse_field_selected(context);
    settings.lightmap = (context.app_rendering->get_lightmap_texture() != nullptr);

    // Single view (view_count 0) always; OpenXR multiview also walks the session's view count.
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (context.headset_view != nullptr) {
        erhe::xr::Headset* headset = context.headset_view->get_headset();
        if (headset != nullptr) {
            erhe::xr::Xr_session* xr_session = headset->get_xr_session();
            if ((xr_session != nullptr) && xr_session->is_multiview_enabled()) {
                const uint32_t xr_view_count = xr_session->get_view_count();
                if (xr_view_count > 1u) {
                    settings.multiview_view_counts.push_back(xr_view_count);
                }
            }
        }
    }
#endif
    return settings;
}

// Forward buckets and shadow casters of one scene root.
void walk_scene_root(
    App_context&         context,
    const Walk_settings& settings,
    const Walk_pass      walk_pass,
    const Walk_scope     walk_scope,
    Scene_root&          scene_root,
    Walk_stats&          stats
)
{
    const std::vector<std::shared_ptr<Composition_pass>>&   passes       = context.app_rendering->composition_passes();
    const std::vector<std::shared_ptr<Shadow_render_node>>& shadow_nodes = context.app_rendering->get_all_shadow_nodes();
    const std::span<const uint32_t> view_counts_span{settings.multiview_view_counts.data(), settings.multiview_view_counts.size()};

    erhe::scene::Scene&             scene       = scene_root.get_scene();
    const erhe::scene::Light_layer* light_layer = scene_root.layers().light();

    std::span<const std::shared_ptr<erhe::scene::Light>> lights_span{};
    if (light_layer != nullptr) {
        lights_span = light_layer->lights;
    }
    const erhe::scene_renderer::Light_layer_partition partition = erhe::scene_renderer::compute_light_layer_partition(lights_span, settings.light_count_limits, context.program_interface->light_interface.max_light_count);

    for (const std::shared_ptr<Composition_pass>& pass : passes) {
        if (!pass) {
            continue;
        }
        Composition_pass_data& data = pass->data;
        // Fullscreen passes (no mesh layers) draw with their own fixed stages, not the variant cache.
        if (data.mesh_layers.empty()) {
            continue;
        }
        if (data.base_render_pipelines.empty()) {
            continue;
        }
        // A scene walk takes the passes and meshes its first draw takes; the init walk takes all.
        if ((walk_scope == Walk_scope::scene) && !data.enabled) {
            continue;
        }

        std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>> mesh_spans;
        mesh_spans.reserve(data.mesh_layers.size());
        for (const erhe::scene::Layer_id layer_id : data.mesh_layers) {
            const std::shared_ptr<erhe::scene::Mesh_layer> mesh_layer = scene.get_mesh_layer_by_id(layer_id);
            if (mesh_layer) {
                mesh_spans.push_back(mesh_layer->meshes);
            }
        }

        erhe::scene_renderer::Forward_renderer::Prewarm_parameters params{
            .blending_mode_policy          = data.blending_mode_policy,
            .render_pipeline_states        = data.base_render_pipelines,
            .mesh_spans                    = mesh_spans,
            .multiview_view_counts         = view_counts_span,
            .mesh_memory                   = *context.mesh_memory,
            .primitive_mode                = data.primitive_mode,
            .warmup_targets                = {},
            .light_partition               = partition,
            .shader_key_force_enable_mask  = data.shader_key_force_enable_mask,
            .shader_key_force_disable_mask = data.shader_key_force_disable_mask,
            .shader_debug                  = erhe::scene_renderer::Shader_debug::none,
            .shadow_filter                 = settings.shadow_filter,
            .shadow_bias                   = settings.shadow_bias,
            .shadow_technique              = settings.shadow_technique,
            .shadow_depth_bits             = settings.shadow_depth_bits,
            .specular_anti_aliasing        = settings.specular_anti_aliasing,
            .fp16_paths                    = settings.fp16_paths,
            .ddgi                          = settings.ddgi,
            .lightmap                      = settings.lightmap,
            .flat_draw_color               = settings.flat_draw_color,
            .need                          = erhe::scene_renderer::Shader_variant_need::scene,
            .filter                        = (walk_scope == Walk_scope::scene) ? data.filter : erhe::Item_filter{}
        };
        stats.forward_pipeline_warmups += context.forward_renderer->prewarm_standard_variants(params);
        // With the shadow tint maps a pass also runs the USE_SHADOW_TINT receivers.
        if (settings.shadow_tint) {
            params.shadow_tint = true;
            stats.forward_pipeline_warmups += context.forward_renderer->prewarm_standard_variants(params);
        }
    }

    // The layers Shadow_renderer::render walks; with no shadow node yet the depth-only modules are still built.
    std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>> shadow_mesh_spans;
    if (const erhe::scene::Mesh_layer* content_layer = scene_root.layers().content(); content_layer != nullptr) {
        shadow_mesh_spans.push_back(content_layer->meshes);
    }
    if (const erhe::scene::Mesh_layer* controller_layer = scene_root.layers().controller(); controller_layer != nullptr) {
        shadow_mesh_spans.push_back(controller_layer->meshes);
    }

    const erhe::scene_renderer::Shadow_tint shadow_tint_casters = settings.shadow_tint
        ? erhe::scene_renderer::Shadow_tint::enabled
        : erhe::scene_renderer::Shadow_tint::disabled;
    // A scene walk takes the occluder keys of the scene's meshes; the init walk also those of formats no mesh has yet.
    const erhe::scene_renderer::Shadow_occluder_keys occluder_keys = (walk_scope == Walk_scope::scene)
        ? erhe::scene_renderer::Shadow_occluder_keys::given_meshes
        : erhe::scene_renderer::Shadow_occluder_keys::every_format;
    if (shadow_nodes.empty() || (walk_scope == Walk_scope::scene)) {
        context.shadow_renderer->prewarm_pipelines({}, shadow_mesh_spans, settings.shadow_cull_mode, shadow_tint_casters, occluder_keys);
        if (walk_pass == Walk_pass::collect) {
            ++stats.shadow_calls;
        }
    } else {
        for (const std::shared_ptr<Shadow_render_node>& shadow_node : shadow_nodes) {
            if (!shadow_node) {
                continue;
            }
            context.shadow_renderer->prewarm_pipelines(shadow_node->get_render_passes(), shadow_mesh_spans, settings.shadow_cull_mode, shadow_tint_casters, occluder_keys);
            if (walk_pass == Walk_pass::collect) {
                ++stats.shadow_calls;
            }
        }
    }
}

// The content library materials of one scene root: on no mesh yet, so no buckets and no shadow casters. One derive
// per material, format and environment; the passes differ only in their force masks (doc/editor/prewarm.md).
void walk_library_materials(App_context& context, const Walk_settings& settings, Scene_root& scene_root)
{
    const std::shared_ptr<Content_library> content_library = scene_root.get_content_library();
    if (!content_library) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = content_library->get_all<erhe::primitive::Material>();
    if (materials.empty()) {
        return;
    }

    using Force_masks = erhe::scene_renderer::Forward_renderer::Shader_bool_force_masks;
    std::vector<Force_masks> force_masks;
    for (const std::shared_ptr<Composition_pass>& pass : context.app_rendering->composition_passes()) {
        if (!pass) {
            continue;
        }
        const Composition_pass_data& data = pass->data;
        // The passes the scene walk takes, enabled or not: fullscreen passes draw with their own fixed stages.
        const bool has_pipeline = std::any_of(
            data.base_render_pipelines.begin(),
            data.base_render_pipelines.end(),
            [](const erhe::graphics::Base_render_pipeline* pipeline) { return pipeline != nullptr; }
        );
        if (data.mesh_layers.empty() || !has_pipeline) {
            continue;
        }
        const Force_masks masks{.enable = data.shader_key_force_enable_mask, .disable = data.shader_key_force_disable_mask};
        if (std::find(force_masks.begin(), force_masks.end(), masks) == force_masks.end()) {
            force_masks.push_back(masks);
        }
    }
    if (force_masks.empty()) {
        return;
    }

    std::span<const std::shared_ptr<erhe::scene::Light>> lights_span{};
    if (const erhe::scene::Light_layer* light_layer = scene_root.layers().light(); light_layer != nullptr) {
        lights_span = light_layer->lights;
    }
    const erhe::scene_renderer::Light_layer_partition partition = erhe::scene_renderer::compute_light_layer_partition(lights_span, settings.light_count_limits, context.program_interface->light_interface.max_light_count);

    // With the shadow tint maps a pass also runs the USE_SHADOW_TINT receivers.
    std::vector<erhe::scene_renderer::Color_pass_environment> environments;
    for (const uint32_t view_count : settings.multiview_view_counts) {
        for (const bool shadow_tint : {false, true}) {
            if (shadow_tint && !settings.shadow_tint) {
                continue;
            }
            environments.push_back(
                erhe::scene_renderer::Color_pass_environment{
                    .light_partition        = partition,
                    .shader_debug           = erhe::scene_renderer::Shader_debug::none,
                    .shadow_filter          = settings.shadow_filter,
                    .shadow_bias            = settings.shadow_bias,
                    .shadow_technique       = settings.shadow_technique,
                    .shadow_depth_bits      = settings.shadow_depth_bits,
                    .specular_anti_aliasing = settings.specular_anti_aliasing,
                    .fp16_paths             = settings.fp16_paths,
                    .multiview_count        = view_count,
                    .ddgi_enabled           = settings.ddgi,
                    .lightmap_enabled       = settings.lightmap,
                    .flat_draw_color        = settings.flat_draw_color,
                    .shadow_tint_enabled    = shadow_tint
                }
            );
        }
    }
    context.forward_renderer->prewarm_material_variants(
        erhe::scene_renderer::Forward_renderer::Material_prewarm_parameters{
            .materials    = materials,
            .environments = environments,
            .force_masks  = force_masks,
            .mesh_memory  = *context.mesh_memory
        }
    );
}

void walk_previews(App_context& context)
{
    if (context.material_preview != nullptr) {
        context.material_preview->prewarm_variants(*context.forward_renderer);
    }
    if (context.brush_preview != nullptr) {
        context.brush_preview->prewarm_variants(*context.forward_renderer);
    }
}

// Collect, parallel build, resolve (doc/editor/prewarm.md "Two passes") over the given scene roots.
[[nodiscard]] auto run_need_walk(
    App_context&                                       context,
    const std::span<const std::shared_ptr<Scene_root>> scene_roots,
    const Walk_scope                                   walk_scope,
    const std::function<void(std::string_view)>&       init_message
) -> Walk_stats
{
    const Walk_settings settings = make_walk_settings(context);
    const clock_type::time_point t_total_start = clock_type::now();
    Walk_stats stats{};

    auto walk = [&](const Walk_pass walk_pass) -> void {
        const clock_type::time_point t_forward_start = clock_type::now();
        for (const std::shared_ptr<Scene_root>& scene_root : scene_roots) {
            if (!scene_root) {
                continue;
            }
            if (walk_pass == Walk_pass::collect) {
                ++stats.scenes_walked;
                if (init_message) {
                    init_message(scene_root->get_name());
                }
            }
            walk_scene_root(context, settings, walk_pass, walk_scope, *scene_root, stats);
        }
        stats.forward_ms += ms_since(t_forward_start);
    };

    // Pass 1: collect the distinct keys the walk would build.
    const clock_type::time_point t_collect_start = clock_type::now();
    erhe::scene_renderer::Shader_variant_cache* const shader_variant_cache = context.shader_variant_cache;
    std::vector<erhe::scene_renderer::Shader_variant_request> requests;
    if (shader_variant_cache != nullptr) {
        // A scene's batch is short beside the pipelines of its generic stand-ins: every key is built specialized.
        shader_variant_cache->begin_collect(
            (walk_scope == Walk_scope::scene)
                ? erhe::scene_renderer::Shader_variant_collect_mode::specialized_keys
                : erhe::scene_renderer::Shader_variant_collect_mode::generic_keys
        );
        walk(Walk_pass::collect);
        requests = shader_variant_cache->end_collect();
    }
    stats.collected_keys = requests.size();
    stats.collect_ms     = ms_since(t_collect_start);

    // Pass 2: build them in parallel.
    const clock_type::time_point t_build_start = clock_type::now();
    if (!requests.empty()) {
        if (init_message) {
            init_message(fmt::format("Building {} shader variants", requests.size()));
        }
        const auto build = [shader_variant_cache, &requests](const std::size_t index) -> void {
            const erhe::scene_renderer::Shader_variant_request& request = requests[index];
            shader_variant_cache->build_request(request);
        };
        if (shader_builds_run_in_parallel() && (context.foreground_executor != nullptr)) {
            erhe::task::for_each_index(*context.foreground_executor, requests.size(), build);
        } else {
            for (std::size_t index = 0, end = requests.size(); index < end; ++index) {
                build(index);
            }
        }
    }
    stats.build_ms = ms_since(t_build_start);
    if ((walk_scope == Walk_scope::scene) && !requests.empty()) {
        // Before the scene's first frame, whose pipelines the background generics record.
        shader_variant_cache->queue_scene_walk_generics(requests);
    }

    // Pass 3: the walk again on the built keys. With nothing collected the collect pass resolved every key already.
    if ((walk_scope == Walk_scope::init) && (!requests.empty() || (shader_variant_cache == nullptr))) {
        stats.forward_ms = 0.0;
        const clock_type::time_point t_resolve_start = clock_type::now();
        walk(Walk_pass::resolve);
        stats.resolve_ms = ms_since(t_resolve_start);
    }

    stats.total_ms = ms_since(t_total_start);
    return stats;
}

[[nodiscard]] auto has_walk_parts(const App_context& context) -> bool
{
    return
        (context.app_scenes       != nullptr) &&
        (context.app_rendering    != nullptr) &&
        (context.forward_renderer != nullptr) &&
        (context.shadow_renderer  != nullptr) &&
        (context.mesh_memory      != nullptr);
}

[[nodiscard]] auto path_name(const App_context& context) -> const char*
{
    return (context.shader_variant_cache != nullptr) ? erhe::scene_renderer::c_str(context.shader_variant_cache->get_path()) : "no cache";
}

} // anonymous namespace

void prewarm_all(
    App_context&                                 context,
    const std::function<void(std::string_view)>& init_message
)
{
    ERHE_PROFILE_FUNCTION();

    if (!has_walk_parts(context)) {
        return;
    }

    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = context.app_scenes->get_scene_roots();
    const Walk_stats stats = run_need_walk(context, scene_roots, Walk_scope::init, init_message);

    log_startup->info(
        "prewarm ({}): walked {} scene root(s); forward warmed {} pipeline(s); "
        "shadow prewarm: {} call(s) over {} node(s); "
        "collected {} key(s) in {:.1f} ms; built them in {:.1f} ms; resolve walk {:.1f} ms "
        "(scene phase {:.1f} ms); total {:.1f} ms",
        path_name(context),
        stats.scenes_walked,
        stats.forward_pipeline_warmups,
        stats.shadow_calls,
        context.app_rendering->get_all_shadow_nodes().size(),
        stats.collected_keys,
        stats.collect_ms,
        stats.build_ms,
        stats.resolve_ms,
        stats.forward_ms,
        stats.total_ms
    );
}

Library_prewarm::Library_prewarm() = default;

Library_prewarm::~Library_prewarm() noexcept
{
    stop();
}

auto Library_prewarm::collect(
    App_context&                                       context,
    const std::span<const std::shared_ptr<Scene_root>> scene_roots,
    const Previews                                     previews
) -> std::vector<erhe::scene_renderer::Shader_variant_request>
{
    ERHE_PROFILE_FUNCTION();

    erhe::scene_renderer::Shader_variant_cache* const shader_variant_cache = context.shader_variant_cache;
    const Walk_settings settings = make_walk_settings(context);
    const clock_type::time_point t_collect_start = clock_type::now();
    shader_variant_cache->begin_collect(
        (shader_variant_cache->get_path() == erhe::scene_renderer::Shader_variant_path::specialized_only)
            ? erhe::scene_renderer::Shader_variant_collect_mode::specialized_keys
            : erhe::scene_renderer::Shader_variant_collect_mode::generic_keys
    );
    for (const std::shared_ptr<Scene_root>& scene_root : scene_roots) {
        if (scene_root) {
            walk_library_materials(context, settings, *scene_root);
        }
    }
    if (previews == Previews::include) {
        walk_previews(context);
    }
    std::vector<erhe::scene_renderer::Shader_variant_request> requests = shader_variant_cache->end_collect();
    log_startup->info(
        "prewarm library ({}): collected {} key(s) of {} scene(s) in {:.1f} ms",
        path_name(context),
        requests.size(),
        scene_roots.size(),
        ms_since(t_collect_start)
    );
    return requests;
}

void Library_prewarm::start(App_context& context, tf::Executor* const executor)
{
    if (!has_walk_parts(context) || (context.shader_variant_cache == nullptr)) {
        return;
    }
    // The collect pass alone, on the main thread before the main loop.
    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = context.app_scenes->get_scene_roots();
    std::vector<erhe::scene_renderer::Shader_variant_request> requests = collect(context, scene_roots, Previews::include);
    const bool background = shader_builds_run_in_parallel() && (executor != nullptr);
    if (!background) {
        for (const erhe::scene_renderer::Shader_variant_request& request : requests) {
            context.shader_variant_cache->build_request(request);
        }
        return;
    }
    if (context.executor_status != nullptr) {
        m_background_work = std::make_unique<Background_work_owner>(
            *context.executor_status,
            "library_prewarm",
            [this]() -> Background_work_counts {
                const std::lock_guard<std::mutex> lock{m_mutex};
                return Background_work_counts{.running = m_running_builds};
            }
        );
    }
    m_shader_variant_cache = context.shader_variant_cache;
    m_app_message_bus      = context.app_message_bus;
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_executor = executor;
    m_pending  = std::move(requests);
}

void Library_prewarm::add_scene(const std::shared_ptr<Scene_root>& scene_root)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if ((m_executor != nullptr) && scene_root) {
        m_added_scenes.push_back(scene_root);
    }
}

void Library_prewarm::collect_added_scenes(App_context& context)
{
    std::vector<std::shared_ptr<Scene_root>> scene_roots;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_collect_queued = false;
        for (const std::weak_ptr<Scene_root>& scene_root : m_added_scenes) {
            std::shared_ptr<Scene_root> locked = scene_root.lock();
            if (locked) {
                scene_roots.push_back(std::move(locked));
            }
        }
        m_added_scenes.clear();
    }
    if (scene_roots.empty() || !has_walk_parts(context)) {
        return;
    }
    std::vector<erhe::scene_renderer::Shader_variant_request> requests = collect(context, scene_roots, Previews::skip);
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_pending.insert(m_pending.end(), requests.begin(), requests.end());
    start_pending_locked(); // the scenes drew already
}

void Library_prewarm::on_scene_content_pipelines()
{
    m_content_pipelines = true;
}

void Library_prewarm::after_frame_pipelines()
{
    if (!m_content_pipelines) {
        return;
    }
    m_content_pipelines = false;
    const std::lock_guard<std::mutex> lock{m_mutex};
    start_pending_locked();
    if (!m_added_scenes.empty() && !m_collect_queued && (m_app_message_bus != nullptr)) {
        m_collect_queued = true;
        m_app_message_bus->library_prewarm_collect.queue_message(Library_prewarm_collect_message{});
    }
}

void Library_prewarm::start_pending_locked()
{
    if (m_pending.empty() || (m_executor == nullptr) || (m_shader_variant_cache == nullptr)) {
        return;
    }
    if (m_running_builds == 0) {
        m_batches.clear(); // every earlier batch returned
    }
    std::unique_ptr<erhe::task::Parallel_batch> batch = std::make_unique<erhe::task::Parallel_batch>();
    erhe::scene_renderer::Shader_variant_cache* const shader_variant_cache = m_shader_variant_cache;
    for (const erhe::scene_renderer::Shader_variant_request& request : m_pending) {
        batch->add(
            [this, shader_variant_cache, request]() {
                shader_variant_cache->build_request(request);
                const std::lock_guard<std::mutex> build_lock{m_mutex};
                --m_running_builds;
            }
        );
    }
    m_running_builds += m_pending.size();
    m_pending.clear();
    batch->start(*m_executor, "Library shader variants");
    m_batches.push_back(std::move(batch));
}

void Library_prewarm::stop()
{
    std::vector<std::unique_ptr<erhe::task::Parallel_batch>> batches;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_executor = nullptr;
        m_pending.clear();
        m_added_scenes.clear();
        batches.swap(m_batches);
    }
    // Outside the lock: a running build takes it when it returns, Executor_status takes it inside its own.
    for (const std::unique_ptr<erhe::task::Parallel_batch>& batch : batches) {
        batch->stop();
    }
    m_background_work.reset();
}

void prewarm_scene(App_context& context, const std::shared_ptr<Scene_root>& scene_root)
{
    ERHE_PROFILE_FUNCTION();

    if (!has_walk_parts(context) || !scene_root) {
        return;
    }

    const Walk_stats stats = run_need_walk(context, std::span<const std::shared_ptr<Scene_root>>{&scene_root, 1}, Walk_scope::scene, {});

    log_startup->info(
        "prewarm scene '{}' ({}): collected {} key(s) in {:.1f} ms; built them in {:.1f} ms; total {:.1f} ms",
        scene_root->get_name(),
        path_name(context),
        stats.collected_keys,
        stats.collect_ms,
        stats.build_ms,
        stats.total_ms
    );
}

} // namespace editor
