#include "renderers/prewarm.hpp"

#include "app_context.hpp"
#include "app_rendering.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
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

} // anonymous namespace

void prewarm_all(
    App_context&                                 context,
    const std::function<void(std::string_view)>& init_message
)
{
    ERHE_PROFILE_FUNCTION();

    if (
        (context.app_scenes       == nullptr) ||
        (context.app_rendering    == nullptr) ||
        (context.forward_renderer == nullptr) ||
        (context.shadow_renderer  == nullptr) ||
        (context.mesh_memory      == nullptr)
    ) {
        return;
    }

    // Prewarm the shadow filtering variant the runtime forward path will use
    // by default (the active graphics preset's Shadow_filter_mode); switching
    // modes at runtime compiles the other variant once, on demand.
    const uint32_t shadow_filter = (context.app_settings != nullptr)
        ? static_cast<uint32_t>(context.app_settings->graphics.current_graphics_preset.shadow_filter)
        : 0u;
    const uint32_t shadow_bias = (context.app_settings != nullptr)
        ? static_cast<uint32_t>(context.app_settings->graphics.current_graphics_preset.shadow_bias)
        : 1u;
    const uint32_t shadow_technique = (context.app_settings != nullptr)
        ? static_cast<uint32_t>(context.app_settings->graphics.current_graphics_preset.shadow_technique)
        : 0u;
    const bool shadow_tint =
        (context.app_settings != nullptr) && (context.graphics_device != nullptr) &&
        get_shadow_tint(context.app_settings->graphics.current_graphics_preset, *context.graphics_device);
    const erhe::scene_renderer::Specular_anti_aliasing specular_anti_aliasing = (context.app_settings != nullptr)
        ? static_cast<erhe::scene_renderer::Specular_anti_aliasing>(context.app_settings->graphics.current_graphics_preset.specular_anti_aliasing)
        : erhe::scene_renderer::Specular_anti_aliasing::normal_kernel;
    const uint32_t fp16_paths = (context.app_settings != nullptr)
        ? static_cast<uint32_t>(context.app_settings->graphics.current_graphics_preset.shader_fp16_paths)
        : 0u;
    const bool flat_draw_color = (context.app_settings != nullptr) && context.app_settings->graphics.current_graphics_preset.flat_draw_color;
    const bool ddgi            = is_indirect_diffuse_field_selected(context);
    const bool lightmap        = (context.app_rendering->get_lightmap_texture() != nullptr);
    // ERHE_SHADOW_DEPTH_BITS follows the shadow map's actual format, which
    // is the format Shadow_render_node::reconfigure() creates for the preset's
    // requested bit count (choose_shadow_depth_format) - not the request.
    const uint32_t shadow_depth_bits = ((context.app_settings != nullptr) && (context.graphics_device != nullptr))
        ? erhe::scene_renderer::get_shadow_depth_bits_axis(
            choose_shadow_depth_format(*context.graphics_device, context.app_settings->graphics.current_graphics_preset.shadow_depth_bits)
        )
        : 0u;
    // Light count limits: the runtime partitions lights with the preset's per
    // light type limits (Shadow_render_node); use the same limits here so the
    // prewarmed light-count variants match when a scene has more lights than
    // the preset shades / shadow-maps.
    const erhe::scene_renderer::Light_count_limits light_count_limits = (context.app_settings != nullptr)
        ? get_light_count_limits(context.app_settings->graphics.current_graphics_preset, context.app_settings->graphics.max_light_count)
        : erhe::scene_renderer::Light_count_limits{};

    // Collect the view counts the runtime forward path will encounter.
    // Single-view (view_count = 0, matches base.views.size() == 1 at runtime) is
    // always present. OpenXR builds with multiview also walk
    // Xr_session::get_view_count() (typically 2 for stereo).
    std::vector<uint32_t> multiview_view_counts{ 0u };
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (context.headset_view != nullptr) {
        erhe::xr::Headset* headset = context.headset_view->get_headset();
        if (headset != nullptr) {
            erhe::xr::Xr_session* xr_session = headset->get_xr_session();
            if ((xr_session != nullptr) && xr_session->is_multiview_enabled()) {
                const uint32_t xr_view_count = xr_session->get_view_count();
                if (xr_view_count > 1u) {
                    multiview_view_counts.push_back(xr_view_count);
                }
            }
        }
    }
#endif

    const clock_type::time_point t_total_start = clock_type::now();

    const std::vector<std::shared_ptr<Composition_pass>>&   passes       = context.app_rendering->composition_passes();
    const std::vector<std::shared_ptr<Shadow_render_node>>& shadow_nodes = context.app_rendering->get_all_shadow_nodes();
    const std::span<const uint32_t> view_counts_span{multiview_view_counts.data(), multiview_view_counts.size()};

    std::size_t forward_pipeline_warmups = 0;
    std::size_t scenes_walked            = 0;
    std::size_t shadow_calls             = 0;
    double      forward_ms               = 0.0;
    double      preview_ms               = 0.0;

    // The walk runs twice: the collect pass records the keys it misses, the
    // resolve pass finds them built and warms the pipelines.
    enum class Walk_pass : unsigned int { collect = 0, resolve = 1 };
    auto walk = [&](const Walk_pass walk_pass) -> void {
        // ---------------------------------------------------------------------
        // Per-Scene_root walk: forward (Phase 1) + shadow (Phase 1 always,
        // Phase 2 when shadow nodes exist) + content-library extras.
        // ---------------------------------------------------------------------
        const clock_type::time_point t_forward_start = clock_type::now();

        for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
            if (!scene_root) {
                continue;
            }
            if (walk_pass == Walk_pass::collect) {
                ++scenes_walked;
            }

            if ((walk_pass == Walk_pass::collect) && init_message) {
                init_message(scene_root->get_name());
            }

            erhe::scene::Scene&             scene       = scene_root->get_scene();
            const erhe::scene::Light_layer* light_layer = scene_root->layers().light();

            std::span<const std::shared_ptr<erhe::scene::Light>> lights_span{};
            if (light_layer != nullptr) {
                lights_span = light_layer->lights;
            }
            const erhe::scene_renderer::Light_layer_partition partition = erhe::scene_renderer::compute_light_layer_partition(lights_span, light_count_limits, context.program_interface->light_interface.max_light_count);

            std::span<const std::shared_ptr<erhe::primitive::Material>> extra_materials{};
            const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
            if (content_library) {
                extra_materials = content_library->get_all<erhe::primitive::Material>();
            }

            for (const std::shared_ptr<Composition_pass>& pass : passes) {
                if (!pass) {
                    continue;
                }
                Composition_pass_data& data = pass->data;
                // Fullscreen passes (empty mesh_layers) take the
                // Forward_renderer::draw_primitives path with their own
                // fixed shader_stages; they do not consult the variant cache,
                // so prewarming them via prewarm_standard_variants would just
                // compile unrelated variants.
                if (data.mesh_layers.empty()) {
                    continue;
                }
                if (data.base_render_pipelines.empty()) {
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
                    .extra_materials               = extra_materials,
                    .multiview_view_counts         = view_counts_span,
                    .mesh_memory                   = *context.mesh_memory,
                    .primitive_mode                = data.primitive_mode,
                    .warmup_targets                = {},
                    .light_partition               = partition,
                    .shader_key_force_enable_mask  = data.shader_key_force_enable_mask,
                    .shader_key_force_disable_mask = data.shader_key_force_disable_mask,
                    .shader_debug                  = erhe::scene_renderer::Shader_debug::none,
                    .shadow_filter                 = shadow_filter,
                    .shadow_bias                   = shadow_bias,
                    .shadow_technique              = shadow_technique,
                    .shadow_depth_bits             = shadow_depth_bits,
                    .specular_anti_aliasing        = specular_anti_aliasing,
                    .fp16_paths                    = fp16_paths,
                    .ddgi                          = ddgi,
                    .lightmap                      = lightmap,
                    .flat_draw_color               = flat_draw_color
                };
                forward_pipeline_warmups += context.forward_renderer->prewarm_standard_variants(params);
                // With the shadow tint maps a pass also runs the USE_SHADOW_TINT
                // receivers, in the frames whose shadow lists hold a tint caster.
                if (shadow_tint) {
                    params.shadow_tint = true;
                    forward_pipeline_warmups += context.forward_renderer->prewarm_standard_variants(params);
                }
            }

            // Shadow variants the runtime would request for this scene's
            // content + controller meshes (the layers shadow_renderer::render
            // walks). Done per-scene_root so the depth-only shader modules
            // exist before first frame even when no Shadow_render_node has
            // been constructed yet (it's typically built lazily after init,
            // via a viewport-config message). When shadow nodes do exist,
            // each one's render_passes also drives Phase 2 pipeline cache
            // population; the redundant Phase 1 calls on the second+ pass
            // hit the variant cache.
            std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>> shadow_mesh_spans;
            if (const erhe::scene::Mesh_layer* content_layer = scene_root->layers().content(); content_layer != nullptr) {
                shadow_mesh_spans.push_back(content_layer->meshes);
            }
            if (const erhe::scene::Mesh_layer* controller_layer = scene_root->layers().controller(); controller_layer != nullptr) {
                shadow_mesh_spans.push_back(controller_layer->meshes);
            }

            // Warm only the shadow caster pipelines for the active cull mode (the
            // active graphics preset's Shadow_cull_mode); switching modes at
            // runtime compiles the other modes' pipelines once, on demand.
            const erhe::scene_renderer::Shadow_cull_mode shadow_cull_mode = (context.app_settings != nullptr)
                ? static_cast<erhe::scene_renderer::Shadow_cull_mode>(context.app_settings->graphics.current_graphics_preset.shadow_cull_mode)
                : erhe::scene_renderer::Shadow_cull_mode::cull_back;

            const erhe::scene_renderer::Shadow_tint shadow_tint_casters = shadow_tint
                ? erhe::scene_renderer::Shadow_tint::enabled
                : erhe::scene_renderer::Shadow_tint::disabled;
            if (shadow_nodes.empty()) {
                context.shadow_renderer->prewarm_pipelines({}, shadow_mesh_spans, shadow_cull_mode, shadow_tint_casters);
                if (walk_pass == Walk_pass::collect) {
                    ++shadow_calls;
                }
            } else {
                for (const std::shared_ptr<Shadow_render_node>& shadow_node : shadow_nodes) {
                    if (!shadow_node) {
                        continue;
                    }
                    context.shadow_renderer->prewarm_pipelines(shadow_node->get_render_passes(), shadow_mesh_spans, shadow_cull_mode, shadow_tint_casters);
                    if (walk_pass == Walk_pass::collect) {
                        ++shadow_calls;
                    }
                }
            }
        }
        forward_ms += ms_since(t_forward_start);

        // ---------------------------------------------------------------------
        // Previews
        // ---------------------------------------------------------------------
        const clock_type::time_point t_preview_start = clock_type::now();
        if (context.material_preview != nullptr) {
            context.material_preview->prewarm_variants(*context.forward_renderer);
        }
        if (context.brush_preview != nullptr) {
            context.brush_preview->prewarm_variants(*context.forward_renderer);
        }
        preview_ms += ms_since(t_preview_start);
    };

    // Pass 1: collect the distinct keys the walk would build: specialized keys under
    // specialized_only, generic keys on a generic path (doc/editor/prewarm.md "Two passes").
    const clock_type::time_point t_collect_start = clock_type::now();
    erhe::scene_renderer::Shader_variant_cache* const shader_variant_cache = context.shader_variant_cache;
    std::vector<erhe::scene_renderer::Shader_variant_request> requests;
    if (shader_variant_cache != nullptr) {
        shader_variant_cache->begin_collect();
        walk(Walk_pass::collect);
        requests = shader_variant_cache->end_collect();
    }
    const double collect_ms = ms_since(t_collect_start);

    // Pass 2: build them in parallel (doc/editor/prewarm.md "Two passes").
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
    const double build_ms = ms_since(t_build_start);

    // Pass 3: the walk again; every key is built, the pipelines are warmed, and on a
    // generic path each entry is made, tagged with its need and queued.
    forward_ms = 0.0;
    preview_ms = 0.0;
    const clock_type::time_point t_resolve_start = clock_type::now();
    walk(Walk_pass::resolve);
    const double resolve_ms = ms_since(t_resolve_start);

    const double total_ms = ms_since(t_total_start);

    log_startup->info(
        "prewarm ({}): walked {} scene root(s); forward warmed {} pipeline(s); "
        "shadow prewarm: {} call(s) over {} node(s); "
        "collected {} key(s) in {:.1f} ms; built them in {:.1f} ms; resolve walk {:.1f} ms "
        "(scene phase {:.1f} ms; previews {:.1f} ms); total {:.1f} ms",
        (shader_variant_cache != nullptr) ? erhe::scene_renderer::c_str(shader_variant_cache->get_path()) : "no cache",
        scenes_walked,
        forward_pipeline_warmups,
        shadow_calls,
        shadow_nodes.size(),
        requests.size(),
        collect_ms,
        build_ms,
        resolve_ms,
        forward_ms,
        preview_ms,
        total_ms
    );
}

} // namespace editor
