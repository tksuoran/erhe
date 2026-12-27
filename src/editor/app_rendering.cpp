#include "app_rendering.hpp"
#include "editor_item_bits.hpp"
#include "grid/grid_frame.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "renderers/render_settings.hpp"
#include "config/generated/debug_visualizations_settings.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/navigation_mesh_visualization.hpp"
#include "config/generated/sky_config.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "editor_log.hpp"
#include "app_message_bus.hpp"
#include "app_settings.hpp"
#include "tools/tools.hpp"
#include "renderable.hpp"
#include "renderers/composer.hpp"
#include "renderers/id_renderer.hpp"
#include "erhe_renderer/text_renderer.hpp"
#include "erhe_scene_renderer/content_wide_line_renderer.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/scene_pass_resources.hpp"
#include "erhe_scene_renderer/joint_buffer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "renderers/programs.hpp"
#include "renderers/render_context.hpp"
#include "renderers/render_style.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "renderers/sky_renderer.hpp"
#include "renderers/viewport_config.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/scene_image_capture.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "tools/debug_visualizations.hpp"
#include "tools/hotbar.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/weight_display.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#endif

#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/scoped_gpu_zone.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_scene_renderer/draw_list_renderer.hpp"
#if defined(ERHE_GRAPHICS_API_OPENGL)
#   include "erhe_gl/wrapper_functions.hpp"
#   include "erhe_gl/enum_bit_mask_operators.hpp"
#endif
#include "erhe_graphics/swapchain.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/camera_snapshot.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/shadow_renderer.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"

namespace editor {

using erhe::graphics::Color_blend_state;

// Composition pass for the "Sky" slot. In gradient/checker mode, and in every
// orthographic view, it renders the fullscreen sky shader via the base
// Composition_pass; in atmosphere mode (sky.mode == 1, Vulkan only) it
// delegates to the dedicated Sky_renderer which ray-marches the
// physically-based atmosphere with its own pipeline + LUTs.
class Sky_composition_pass : public Composition_pass
{
public:
    explicit Sky_composition_pass(std::string_view name) : Composition_pass{name} {}

    void render(const Render_context& context, const Composition_pass_prepared& prepared) override
    {
        if (prepared.result == Composition_pass_result::disabled) {
            return;
        }
        if (uses_atmosphere(context)) {
            context.app_context.sky_renderer->render_atmosphere(context);
        } else {
            Composition_pass::render(context, prepared);
        }
    }

    // The atmosphere pipeline is created at its draw.
    void request_pipelines(const Render_context& context, const Composition_pass_prepared& prepared, erhe::scene_renderer::Render_pipeline_batch& batch) override
    {
        if ((prepared.result == Composition_pass_result::disabled) || uses_atmosphere(context)) {
            return;
        }
        Composition_pass::request_pipelines(context, prepared, batch);
    }

private:
    [[nodiscard]] static auto uses_atmosphere(const Render_context& context) -> bool
    {
        App_context&  app_context  = context.app_context;
        Sky_renderer* sky_renderer = app_context.sky_renderer;
        // Resolve sky mode per scene (#239), consistent with update_sky_parameters().
        const std::shared_ptr<Scene_root>& scene_root = context.scene_root;
        const int sky_mode = (scene_root != nullptr)
            ? scene_root->get_render_settings(app_context.graphics_device->get_frame_index()).sky.mode
            : app_context.render_settings->sky.mode;
        // Orthographic views draw the grid canvas of sky.frag in every mode.
        const bool orthographic =
            (context.camera_snapshot != nullptr) &&
            context.camera_snapshot->projection().is_orthographic();
        return
            !orthographic &&
            (sky_mode == 1) &&
            (sky_renderer != nullptr) &&
            sky_renderer->is_atmosphere_supported();
    }
};


// The SDF raymarch viewport preview (doc/editor/geometry_nodes.md "Viewport preview").
class Sdf_raymarch_composition_pass : public Composition_pass
{
public:
    Sdf_raymarch_composition_pass(const std::string_view name, const std::size_t frames_in_flight)
        : Composition_pass{name, frames_in_flight}
    {
    }

    void prepare(
        const Render_context&           context,
        const int64_t                   host_system_time_ns,
        Composition_pass_prepared&      out,
        const Composition_prepare_scope scope
    ) const override
    {
        Composition_pass::prepare(context, host_system_time_ns, out, scope);
        out.sdf_raymarch_draws.clear();
        if ((scope != Composition_prepare_scope::full) || (out.result != Composition_pass_result::submitted)) {
            return;
        }
        const Sdf_raymarch_renderer* renderer = context.app_context.sdf_raymarch_renderer;
        if ((renderer != nullptr) && context.scene_root) {
            context.scene_root->get_geometry_graph_mesh_system().collect_sdf_raymarch_draws(*renderer, out.sdf_raymarch_draws);
        }
        if (out.sdf_raymarch_draws.empty()) {
            out.result = Composition_pass_result::nothing_published;
        }
    }

    // The raymarch renderer creates its pipelines at its draw.
    void request_pipelines(const Render_context&, const Composition_pass_prepared&, erhe::scene_renderer::Render_pipeline_batch&) override
    {
    }

    void render(const Render_context& context, const Composition_pass_prepared& prepared) override
    {
        Sdf_raymarch_renderer* renderer = context.app_context.sdf_raymarch_renderer;
        if ((prepared.result != Composition_pass_result::submitted) || (renderer == nullptr)) {
            return;
        }
        // The lit variant has no view index: a multiview (headset) pass is left out.
        if ((context.encoder == nullptr) || (context.render_pass == nullptr) || (context.views.size() != 1) || !context.scene_root) {
            return;
        }
        Scene_root&                     scene_root  = *context.scene_root.get();
        const uint64_t                  frame_index = context.app_context.graphics_device->get_frame_index();
        const Scene_render_settings&    settings    = scene_root.get_render_settings(frame_index);
        const erhe::scene_renderer::Light_projections* light_projections = context.scene_view.get_light_projections();
        const float exposure = (!data.ignore_exposure && (context.camera_snapshot != nullptr)) ? context.camera_snapshot->get_exposure() : 1.0f;

        // The fill passes' environment (one preset read, get_color_pass_preset_axes()), with the axes the
        // lit SDF key forces off left off: specular anti-aliasing, flat draw color, overdraw.
        const Color_pass_preset_axes preset_axes = get_color_pass_preset_axes(context);
        const erhe::scene_renderer::Shader_key environment_key = erhe::scene_renderer::make_environment_key(
            erhe::scene_renderer::Color_pass_environment{
                .light_partition     = (light_projections != nullptr) ? light_projections->light_partition : erhe::scene_renderer::Light_layer_partition{},
                .shader_debug        = context.shader_debug,
                .shadow_filter       = preset_axes.shadow_filter,
                .shadow_bias         = preset_axes.shadow_bias,
                .shadow_technique    = preset_axes.shadow_technique,
                .shadow_depth_bits   = preset_axes.shadow_depth_bits,
                .fp16_paths          = preset_axes.fp16_paths,
                .ddgi_enabled        = erhe::scene_renderer::has_ddgi(context.indirect_light),
                .lightmap_enabled    = erhe::scene_renderer::has_lightmap(context.indirect_light),
                .shadow_tint_enabled = (light_projections != nullptr) && light_projections->has_shadow_tint()
            }
        );
        renderer->render_viewport(
            erhe::scene_renderer::Base_render_parameters{
                .render_encoder           = *context.encoder,
                .render_pass              = context.render_pass,
                .viewport                 = context.viewport,
                .views                    = context.views,
                .exposure                 = exposure,
                .ambient_light            = settings.ambient_light,
                .light_projections        = light_projections,
                .indirect_light           = context.indirect_light,
                .shadow_debug_light_index = context.shadow_debug_light_index,
                .shader_debug_range       = context.shader_debug_range,
                // The forward set, whose slots the draws carry, whichever path the fill passes take.
                .material_source          = &scene_root.get_material_set(),
                .reverse_depth            = context.scene_view.get_reverse_depth(),
                .depth_range              = context.scene_view.get_depth_range(),
                .conventions              = context.scene_view.get_conventions(),
                .wind_parameters          = settings.wind_parameters,
                .debug_label              = get_name()
            },
            environment_key,
            prepared.sdf_raymarch_draws
        );
    }
};

#pragma region Commands
Capture_frame_command::Capture_frame_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "editor.capture_frame"}
    , m_context{app_context}
{
}

auto Capture_frame_command::try_call() -> bool
{
    m_context.app_rendering->trigger_capture();
    return true;
}
#pragma endregion Commands


App_rendering::App_rendering(
    erhe::commands::Commands&          commands,
    erhe::graphics::Device&            graphics_device,
    App_context&                       app_context,
    App_message_bus&                   app_message_bus,
    erhe::scene_renderer::Mesh_memory& mesh_memory,
    Programs&                          programs
)
    : m_context              {app_context}
    , m_frames_in_flight     {graphics_device.get_number_of_frames_in_flight()}
    , m_capture_frame_command{commands, app_context}
    , m_pipeline_passes      {graphics_device, mesh_memory, programs, graphics_device.get_reverse_depth()}
    , m_composer             {"Main Composer"}
    , m_lod_drawn_levels     {graphics_device.get_number_of_frames_in_flight()}
{
    ERHE_PROFILE_FUNCTION();

    commands.register_command(&m_capture_frame_command);
    commands.bind_command_to_key(&m_capture_frame_command, erhe::window::Key_f10);
    commands.bind_command_to_menu(&m_capture_frame_command, "View.Frame");

    using Item_filter = erhe::Item_filter;
    using Item_flags  = erhe::Item_flags;
    using namespace erhe::primitive;
    // Mirrored (negative determinant) meshes need no dedicated filters or
    // composition passes: bucket_primitives partitions buckets by the
    // negative-determinant flag and Forward_renderer selects the
    // front-face-flipped pipeline variant per bucket.
    // Rendertarget meshes (e.g. the hotbar) are no longer drawn by the content
    // fill passes: they are rendered by a dedicated overlay "Rendertarget" pass
    // (below) that ignores camera exposure and, when post-processing is enabled,
    // runs after it. See issue #230.
    // proxy_hidden: the item is visually replaced by a render_proxy (the
    // lightmap partitioner's piece meshes) - excluded from every visual
    // content pass, while staying ID-rendered / raytrace-pickable /
    // selectable (see Item_flags).
    const Item_filter filter_not_selected{
        .require_all_bits_set         = Item_flags::visible | Item_flags::active,
        .require_at_least_one_bit_set = Item_flags::content  | editor::Editor_item_flags::controller,
        .require_all_bits_clear       = Item_flags::selected | editor::Editor_item_flags::hovered_in_item_tree | Item_flags::proxy_hidden
    };
    const Item_filter filter_selected{
        .require_all_bits_set         = Item_flags::content | Item_flags::visible | Item_flags::active,
        .require_at_least_one_bit_set = Item_flags::selected,
        .require_all_bits_clear       = Item_flags::proxy_hidden
    };
    const Item_filter filter_selected_or_hovered{
        .require_all_bits_set         = Item_flags::content  | Item_flags::visible | Item_flags::active,
        .require_at_least_one_bit_set = Item_flags::selected | editor::Editor_item_flags::hovered_in_item_tree,
        .require_all_bits_clear       = Item_flags::proxy_hidden
    };
    // Selection silhouette for proxy_hidden items: the source draws no fill
    // (its render proxy does), but it must still get a selection OUTLINE.
    // This filter feeds a dedicated stencil-mask pass (below) that writes
    // silhouette bit 7 for selected/hovered proxy-hidden sources, and the
    // outline pass itself includes proxy_hidden items (its geometry matches
    // the proxies', so the outline lands exactly around the rendered surface).
    const Item_filter filter_selected_or_hovered_proxy_hidden{
        .require_all_bits_set         = Item_flags::content  | Item_flags::visible | Item_flags::active | Item_flags::proxy_hidden,
        .require_at_least_one_bit_set = Item_flags::selected | editor::Editor_item_flags::hovered_in_item_tree,
        .require_all_bits_clear       = 0
    };
    const Item_filter filter_selected_or_hovered_outline{
        .require_all_bits_set         = Item_flags::content  | Item_flags::visible | Item_flags::active,
        .require_at_least_one_bit_set = Item_flags::selected | editor::Editor_item_flags::hovered_in_item_tree,
        .require_all_bits_clear       = 0
    };

    const auto& render_style_not_selected = [](const Render_context& context) -> const Render_style_data& {
        return context.viewport_config.render_style_not_selected;
    };
    // Editor-global render-style appearance (colors / widths / color sources),
    // shared by all scene views. Selected to match the per-view render style
    // each pass gates on (Default vs Selection). See get_primitive_settings.
    const auto& appearance_not_selected = [](const Render_context& context) -> const Render_style_appearance& {
        return context.app_context.render_settings->render_style_appearance;
    };
    const auto& appearance_selected = [](const Render_context& context) -> const Render_style_appearance& {
        return context.app_context.render_settings->selected_render_style_appearance;
    };

    using namespace erhe::primitive;
    using namespace erhe::scene_renderer;
    using Blend_mode = erhe::renderer::Blend_mode;
    static constexpr bool selected = true;
    static constexpr bool not_selected = false;

    // The SOLID_WIREFRAME standard-shader variant may not link on every
    // device (historically the since-removed macOS OpenGL 4.1 path: too many
    // flat varyings at high explicit locations);
    // see Device_info::use_solid_wireframe. Where unsupported, the
    // solid-wireframe passes are disabled (and their variant is never forced,
    // so prewarm does not try to compile it) and the wide-line edge passes draw
    // instead.
    const bool solid_wireframe_supported = graphics_device.get_info().use_solid_wireframe;

    auto content_fill_not_selected = make_composition_pass(
        "Content fill opaque not selected",
        Composition_pass_data{
            .mesh_layers          {Mesh_layer_id::content, Mesh_layer_id::controller},
            .blending_mode_policy {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode       {Primitive_mode::polygon_fill},
            .filter               {filter_not_selected},
            .get_render_style     {render_style_not_selected},
            .get_appearance       {appearance_not_selected},
        },
        not_selected
    );

    const auto& render_style_selected = [](const Render_context& context) -> const Render_style_data& {
        return context.viewport_config.render_style_selected;
    };

    auto content_fill_selected_or_hovered = make_composition_pass(
        "Content fill selected",
        Composition_pass_data{
            .mesh_layers         {Mesh_layer_id::content, Mesh_layer_id::controller},
            .blending_mode_policy{Blending_mode_policy::opaque_primitives_only},
            .primitive_mode      {Primitive_mode::polygon_fill},
            .filter              {filter_selected_or_hovered},
            .get_render_style    {render_style_selected},
            .get_appearance      {appearance_selected},
        },
        selected
    );

    // Solid wireframe: draws the expanded fill geometry with the SOLID_WIREFRAME
    // standard-shader variant (real polygon edges blended over the lit fill,
    // sharing the fill's exact depth -> no z-fight). Drawn as a depth
    // less-or-equal overlay AFTER the normal polygon fill (same positions ->
    // equal depth -> passes), so meshes that have no expanded geometry simply
    // show the normal fill (no invisible content). Each pass no-ops unless its
    // render style enables solid_wireframe (is_primitive_mode_enabled in
    // Composition_pass::render) and the mesh has an expanded fill range.
    auto content_solid_wireframe_not_selected = make_composition_pass(
        "Content solid wireframe not selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode               {Primitive_mode::solid_wireframe},
            .filter                       {filter_not_selected},
            .shader_key_force_enable_mask {solid_wireframe_supported ? make_shader_bool_mask(Shader_bool::SOLID_WIREFRAME) : erhe::scene_renderer::Shader_bool_mask{0}},
            .get_render_style             {render_style_not_selected},
            .get_appearance               {appearance_not_selected},
            .is_enabled                   {
                [solid_wireframe_supported](const Render_context&) -> bool {
                    return solid_wireframe_supported;
                }
            },
        },
        not_selected
    );

    auto content_solid_wireframe_selected_or_hovered = make_composition_pass(
        "Content solid wireframe selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode               {Primitive_mode::solid_wireframe},
            .filter                       {filter_selected_or_hovered},
            .shader_key_force_enable_mask {solid_wireframe_supported ? make_shader_bool_mask(Shader_bool::SOLID_WIREFRAME) : erhe::scene_renderer::Shader_bool_mask{0}},
            .get_render_style             {render_style_selected},
            .get_appearance               {appearance_selected},
            .is_enabled                   {
                [solid_wireframe_supported](const Render_context&) -> bool {
                    return solid_wireframe_supported;
                }
            },
        },
        selected
    );

    // The alpha-tested and translucent passes, the content fills and the
    // masks alike, draw only while the session's content draws are all
    // (renderers/content_draws.hpp); opaque_only leaves them out in every
    // view to measure their cost.
    const auto all_content_draws = [](const Render_context& context) -> bool {
        return context.app_context.render_settings->content_draws == Content_draws::all;
    };

    // Corner points and polygon centroids. Both take the normal
    // Forward_renderer path (not Content_wide_line_renderer) and force the
    // VARIANT_POINTS standard-shader variant, which sizes each point from the
    // per-draw-primitive size and flat-shades it with the primitive color.
    // Each pass is a no-op until the viewport render style enables the
    // corresponding corner_points / polygon_centroids flag (checked by
    // is_primitive_mode_enabled in Composition_pass::render). Not exposed as
    // members: unlike the edge-line passes, nothing outside the Composer
    // references them.
    //
    // They write depth without discarding, so they come before the edge
    // lines, whose wide-line shader discards. Which of a point and a line
    // wins a pixel is the same in either order (the point's less test
    // after the line equals the line's less-or-equal test after the
    // point), and a point's depth bias (0.0005 * |N.V| in clip z,
    // standard.vert) is at least the line's (0.0005 * (N.V)^2, or the
    // ulp-sized tent lift), so a point stays on top of the lines meeting
    // at it. The one difference: where a line fragment is nearer than the
    // point's flat sprite depth, the line now blends over the point
    // instead of over the surface.
    const erhe::scene_renderer::Shader_bool_mask points_variant_mask = make_shader_bool_mask(Shader_bool::VARIANT_POINTS);

    auto corner_points_not_selected = make_composition_pass(
        "Content corner points not selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode               {Primitive_mode::corner_points},
            .filter                       {filter_not_selected},
            .shader_key_force_enable_mask {points_variant_mask},
            .get_render_style             {render_style_not_selected},
            .get_appearance               {appearance_not_selected}
        }, not_selected
    );

    auto corner_points_selected = make_composition_pass(
        "Content corner points selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode               {Primitive_mode::corner_points},
            .filter                       {filter_selected},
            .shader_key_force_enable_mask {points_variant_mask},
            .get_render_style             {render_style_selected},
            .get_appearance               {appearance_selected}
        }, selected
    );

    auto polygon_centroids_not_selected = make_composition_pass(
        "Content polygon centroids not selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode               {Primitive_mode::polygon_centroids},
            .filter                       {filter_not_selected},
            .shader_key_force_enable_mask {points_variant_mask},
            .get_render_style             {render_style_not_selected},
            .get_appearance               {appearance_not_selected}
        }, not_selected
    );

    auto polygon_centroids_selected = make_composition_pass(
        "Content polygon centroids selected",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::content},
            .blending_mode_policy         {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode               {Primitive_mode::polygon_centroids},
            .filter                       {filter_selected},
            .shader_key_force_enable_mask {points_variant_mask},
            .get_render_style             {render_style_selected},
            .get_appearance               {appearance_selected}
        }, selected
    );

    edge_lines_not_selected = make_composition_pass(
        "Content edge lines not selected",
        Composition_pass_data{
            .content_wide_line_group       {0},
            .mesh_layers                   {Mesh_layer_id::content},
            .blending_mode_policy          {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode                {Primitive_mode::edge_lines},
            .filter                        {filter_not_selected},
            .get_render_style              {render_style_not_selected},
            .get_appearance                {appearance_not_selected},
            .is_enabled                    {
                // Solid wireframe replaces the wide-line edge path: when it is
                // enabled, suppress the Content_wide_line_renderer edge lines so
                // the two do not both draw. Where solid wireframe is unsupported
                // its toggle is inert, so the wide-line edges must not be
                // suppressed by it.
                [solid_wireframe_supported](const Render_context& context) -> bool {
                    return !solid_wireframe_supported || !context.viewport_config.render_style_not_selected.solid_wireframe;
                }
            }
        }, not_selected
    );

    edge_lines_selected = make_composition_pass(
        "Content edge lines opaque selected",
        Composition_pass_data{
            .content_wide_line_group       {1},
            .mesh_layers                   {Mesh_layer_id::content},
            .blending_mode_policy          {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode                {Primitive_mode::edge_lines},
            .filter                        {filter_selected},
            .get_render_style              {render_style_selected},
            .get_appearance                {appearance_selected},
            .is_enabled                    {
                [solid_wireframe_supported](const Render_context& context) -> bool {
                    return !solid_wireframe_supported || !context.viewport_config.render_style_selected.solid_wireframe;
                }
            }
        }, selected
    );

    // Geometry graph ghost meshes (Houdini template flag): edge lines only,
    // always on (no get_render_style -> not gated by the per-viewport
    // edge-lines style; pattern: the corner-cap passes above). The filter
    // keys on the otherwise-unused render_wireframe flag; ghost meshes carry
    // no `content` flag, so every other pass skips them and this pass never
    // sees regular content.
    ghost_edge_lines = make_composition_pass(
        "Ghost edge lines",
        Composition_pass_data{
            .content_wide_line_group       {3},
            .mesh_layers                   {Mesh_layer_id::content},
            .blending_mode_policy          {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode                {Primitive_mode::edge_lines},
            .filter{
                .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::render_wireframe,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .primitive_settings{
                erhe::scene_renderer::Primitive_interface_settings{
                    .color_source    = erhe::scene_renderer::Primitive_color_source::constant_color,
                    .constant_color0 = glm::vec4{0.55f, 0.45f, 0.7f, 1.0f},
                    .constant_color1 = glm::vec4{0.55f, 0.45f, 0.7f, 1.0f},
                    .size_source     = erhe::scene_renderer::Primitive_size_source::constant_size,
                    .constant_size   = 1.5f,
                    .hovered_flag_bits = editor::Editor_item_flags::hovered,
                    .active_item_flag_bits = editor::Editor_item_flags::active_item
                }
            }
        },
        not_selected
    );

    // Alpha-tested content (Blending_class::alpha_tested: alpha_test and
    // screen_door materials). These draws write depth but discard, which
    // turns early depth testing / hidden surface removal off for the draws
    // that follow, so they come after every draw above that writes depth
    // without discarding - the opaque fills, the corner points and
    // centroids - and before the sky, which then skips
    // the pixels they cover. Blending is off (the shader writes alpha 1),
    // and the selected pass writes selection stencil bit 7 like the opaque
    // one, so the outline below masks against these meshes too. The edge
    // line passes above keep their place: content drawn after them covers
    // their pixels, as the translucent passes do.
    //
    // The alpha-tested and translucent content passes draw only while the
    // session's content draws are all (all_content_draws above).

    const std::shared_ptr<Composition_pass> alpha_tested_content_fill_not_selected = make_composition_pass(
        "Content fill alpha tested not selected",
        content_fill_not_selected,
        erhe::scene_renderer::Blending_mode_policy::alpha_tested_primitives_only
    );
    alpha_tested_content_fill_not_selected->data.is_enabled = all_content_draws;

    const std::shared_ptr<Composition_pass> alpha_tested_content_fill_selected_or_hovered = make_composition_pass(
        "Content fill alpha tested selected",
        content_fill_selected_or_hovered,
        erhe::scene_renderer::Blending_mode_policy::alpha_tested_primitives_only
    );
    alpha_tested_content_fill_selected_or_hovered->data.is_enabled = all_content_draws;

    // The SDF raymarch preview writes depth, so it follows the opaque and
    // alpha-tested fills and precedes the occlusion test and the sky.
    {
        std::shared_ptr<Sdf_raymarch_composition_pass> sdf_raymarch_pass = std::make_shared<Sdf_raymarch_composition_pass>("SDF raymarch", m_frames_in_flight);
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_composer.mutex};
        m_composer.composition_passes.push_back(sdf_raymarch_pass);
    }

    // The raster occlusion test (doc/plans/occlusion_culling.md): right
    // after the last passes that write depth (the opaque and alpha-tested
    // fills above; the outline, sky, grid and translucent passes below write
    // none that occludes content), so it tests against the view's final
    // opaque depth. Viewports (a render state) and the headset (its culling
    // view, Headset_view::add_render_cull_view()) only, with the gpu culling
    // classification and the draw lists; it writes no color and no depth.
    const std::shared_ptr<Composition_pass> occlusion_test = make_composition_pass("Occlusion test");
    occlusion_test->data.kind       = Composition_pass_kind::occlusion_test;
    occlusion_test->data.is_enabled = [](const Render_context& context) -> bool {
        const Render_settings& settings = *context.app_context.render_settings;
        return
            ((context.render_state != nullptr) || (context.immediate_cull_view != erhe::scene_renderer::Cull_view::none)) &&
            settings.occlusion_culling &&
            settings.use_draw_lists &&
            (settings.culling_classification == Culling_classification::gpu);
    };

    // Editor guides, not scene content: a Render_content::scene_only render
    // (MCP render_scene_image) leaves these passes out.
    ghost_edge_lines ->data.kind = Composition_pass_kind::editor_aid;

    {
        // Sky uses a Composition_pass subclass that switches between the
        // gradient/checker shader and the physically-based atmosphere renderer.
        auto sky_pass = std::make_shared<Sky_composition_pass>("Sky");
        sky_pass->data = Composition_pass_data{
            .non_mesh_vertex_count{3}, // Fullscreen quad
            .primitive_mode{erhe::primitive::Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = 0,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .shader_stages{&programs.sky.shader_stages}
        };
        sky_pass->data.base_render_pipelines = { &m_pipeline_passes.sky };
        // The orthographic canvas lies in the view's grid frame.
        sky_pass->data.view_grid_use = View_grid_use::parameters;
        // Fills the pixels no surface covers; Render_content::scene_surfaces
        // (render_scene_image linear debug renders) leaves it out.
        sky_pass->data.kind = Composition_pass_kind::background;
        {
            std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_composer.mutex};
            m_composer.composition_passes.push_back(sky_pass);
        }
        m_sky_composition_pass = sky_pass;
    }

    // Infinite plane with 4 triangles / 12 indices - https://stackoverflow.com/questions/12965161/rendering-infinitely-large-plane
    m_grid_composition_pass = make_composition_pass(
        "Grid",
        Composition_pass_data{
            .non_mesh_vertex_count{12},
            .primitive_mode{erhe::primitive::Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = 0,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .shader_stages{&programs.grid.shader_stages},
            .view_grid_use{View_grid_use::parameters_and_enable}
        },
        { &m_pipeline_passes.grid }
    );
    m_grid_composition_pass->data.kind = Composition_pass_kind::editor_aid;

    // The selection stencil masks: selection stencil bit 7 only, no depth
    // and no color (Composition_pass_output::depth_stencil, the
    // selection_stencil_mask base pipeline), for the meshes whose selection
    // fill does not draw, so the selection outline still has its silhouette.
    // They take the draw lists like the fills (the silhouette is the drawn
    // LOD level) and skip shader debug and overdraw counting; the
    // alpha-tested ones keep the material's discard. They run after the sky
    // and the grid, which read bit 7 as a selected surface, so both still
    // draw where a mask covers no drawn surface.
    //
    // Fill disabled: when the selection Polygon Fill is off,
    // content_fill_selected_or_hovered no-ops and never writes bit 7, so these
    // masks write it for the selected / hovered meshes instead (mutually
    // exclusive with the selected fills on render_style_selected.polygon_fill).
    const auto selection_fill_disabled = [](const Render_context& context) -> bool {
        return !context.viewport_config.render_style_selected.polygon_fill;
    };
    const std::shared_ptr<Composition_pass> selection_stencil_mask = make_composition_pass(
        "Selection stencil mask (fill disabled)",
        Composition_pass_data{
            .mesh_layers          {Mesh_layer_id::content},
            .blending_mode_policy {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode       {Primitive_mode::polygon_fill},
            .filter               {filter_selected_or_hovered},
            .output               {Composition_pass_output::depth_stencil},
            .is_enabled           {selection_fill_disabled}
        },
        { &m_pipeline_passes.selection_stencil_mask }
    );
    const auto selection_fill_disabled_all_content_draws = [selection_fill_disabled, all_content_draws](const Render_context& context) -> bool {
        return selection_fill_disabled(context) && all_content_draws(context);
    };
    const std::shared_ptr<Composition_pass> alpha_tested_selection_stencil_mask = make_composition_pass(
        "Selection stencil mask alpha tested (fill disabled)",
        selection_stencil_mask,
        Blending_mode_policy::alpha_tested_primitives_only
    );
    alpha_tested_selection_stencil_mask->data.is_enabled = selection_fill_disabled_all_content_draws;
    const std::shared_ptr<Composition_pass> translucent_selection_stencil_mask = make_composition_pass(
        "Selection stencil mask translucent (fill disabled)",
        selection_stencil_mask,
        Blending_mode_policy::translucent_primitives_only
    );
    translucent_selection_stencil_mask->data.is_enabled = selection_fill_disabled_all_content_draws;

    // Proxy hidden: the selection silhouette of proxy_hidden sources
    // (lightmap originals while their render proxies draw). The selection
    // fill excludes them, so bit 7 comes from these always-on masks instead.
    const std::shared_ptr<Composition_pass> selection_stencil_mask_proxy_hidden = make_composition_pass(
        "Selection stencil mask (proxy hidden)",
        Composition_pass_data{
            .mesh_layers          {Mesh_layer_id::content},
            .blending_mode_policy {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode       {Primitive_mode::polygon_fill},
            .filter               {filter_selected_or_hovered_proxy_hidden},
            .output               {Composition_pass_output::depth_stencil}
        },
        { &m_pipeline_passes.selection_stencil_mask }
    );
    const std::shared_ptr<Composition_pass> alpha_tested_selection_stencil_mask_proxy_hidden = make_composition_pass(
        "Selection stencil mask alpha tested (proxy hidden)",
        selection_stencil_mask_proxy_hidden,
        Blending_mode_policy::alpha_tested_primitives_only
    );
    alpha_tested_selection_stencil_mask_proxy_hidden->data.is_enabled = all_content_draws;
    const std::shared_ptr<Composition_pass> translucent_selection_stencil_mask_proxy_hidden = make_composition_pass(
        "Selection stencil mask translucent (proxy hidden)",
        selection_stencil_mask_proxy_hidden,
        Blending_mode_policy::translucent_primitives_only
    );
    translucent_selection_stencil_mask_proxy_hidden->data.is_enabled = all_content_draws;

    // After the selected opaque / alpha-tested fills and the masks, which
    // write bit 7, and after the sky and the grid, so the ring draws over them.
    selection_outline = make_composition_pass(
        "Content outline opaque selected",
        Composition_pass_data{
            .content_wide_line_group       {2},
            .mesh_layers                   {Mesh_layer_id::content},
            .blending_mode_policy          {Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode                {Primitive_mode::edge_lines},
            // Outline-inclusive filter: proxy_hidden sources get an outline
            // too (their silhouette stencil comes from the proxy-hidden masks
            // above; their edges coincide with the rendered proxies).
            .filter                        {filter_selected_or_hovered_outline}
        },
        { &m_pipeline_passes.outline }
    );
    selection_outline->data.kind = Composition_pass_kind::editor_aid;
    selection_outline->data.selection_outline_pulse = true;

    auto translucent_content_fill_not_selected = make_composition_pass(
        "Content fill translucent not selected",
        content_fill_not_selected,
        erhe::scene_renderer::Blending_mode_policy::translucent_primitives_only
    );
    translucent_content_fill_not_selected->data.is_enabled = all_content_draws;

    auto translucent_content_fill_selected_or_hovered = make_composition_pass(
        "Content fill translucent selected",
        content_fill_selected_or_hovered,
        erhe::scene_renderer::Blending_mode_policy::translucent_primitives_only
    );
    translucent_content_fill_selected_or_hovered->data.is_enabled = all_content_draws;

#if defined(ERHE_USE_DETOUR)
    // The navigation mesh visualization (doc/editor/navigation.md "Visualization"):
    // the navigation layer only, translucent unlit fills and constant color
    // borders, gated by the rendered view's Navigation Mesh setting. Scene
    // content kind, so a scene image that asks for it draws it.
    const auto navigation_shown = [](const Navigation_mesh_visualization shown_from) {
        return [shown_from](const Render_context& context) -> bool {
            const Navigation_mesh_visualization mode = context.scene_view.get_debug_visualizations_settings().navigation_mesh;
            return static_cast<unsigned int>(mode) >= static_cast<unsigned int>(shown_from);
        };
    };
    // The fills and their borders take the view's depth bias alike, so the borders stay on their fills.
    const auto navigation_depth_pull = [](const Render_context& context) -> float {
        return context.scene_view.get_debug_visualizations_settings().navigation_mesh_depth_bias;
    };
    const Item_filter filter_navigation_reachable{
        .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::navigation_mesh | editor::Editor_item_flags::navigation_reachable,
        .require_at_least_one_bit_set = 0,
        .require_all_bits_clear       = 0
    };
    const Item_filter filter_navigation_unreachable{
        .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::navigation_mesh,
        .require_at_least_one_bit_set = 0,
        .require_all_bits_clear       = editor::Editor_item_flags::navigation_reachable
    };
    const Item_filter filter_navigation_own_layer{
        .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::navigation_mesh,
        .require_at_least_one_bit_set = 0,
        .require_all_bits_clear       = editor::Editor_item_flags::navigation_reachable
    };
    const auto make_navigation_fill = [&](const std::string_view name, const erhe::scene::Layer_id layer, const Item_filter& filter, const Navigation_mesh_visualization shown_from) {
        return make_composition_pass(
            name,
            Composition_pass_data{
                .ignore_exposure      {true},
                .mesh_layers          {layer},
                .blending_mode_policy {Blending_mode_policy::translucent_primitives_only},
                .primitive_mode       {Primitive_mode::polygon_fill},
                .filter               {filter},
                .is_enabled           {navigation_shown(shown_from)},
                .get_depth_pull       {navigation_depth_pull}
            },
            not_selected
        );
    };
    const auto make_navigation_borders = [&](
        const std::string_view              name,
        const uint32_t                      group,
        const erhe::scene::Layer_id         layer,
        const Item_filter&                  filter,
        const glm::vec4&                    color,
        const Navigation_mesh_visualization shown_from
    ) {
        return make_composition_pass(
            name,
            Composition_pass_data{
                .content_wide_line_group {group},
                .mesh_layers             {layer},
                .blending_mode_policy    {Blending_mode_policy::override_with_base_render_pipeline},
                .primitive_mode          {Primitive_mode::edge_lines},
                .filter                  {filter},
                .primitive_settings{
                    erhe::scene_renderer::Primitive_interface_settings{
                        .color_source    = erhe::scene_renderer::Primitive_color_source::constant_color,
                        .constant_color0 = color,
                        .constant_color1 = color,
                        .size_source     = erhe::scene_renderer::Primitive_size_source::constant_size,
                        .constant_size   = 1.5f
                    }
                },
                .is_enabled              {navigation_shown(shown_from)},
                .get_depth_pull          {navigation_depth_pull}
            },
            not_selected
        );
    };
    // The kept span tops (doc/editor/navigation.md "Span tops"), before the polygon fills, which draw over them.
    make_composition_pass(
        "Navigation span tops",
        Composition_pass_data{
            .ignore_exposure      {true},
            .mesh_layers          {Mesh_layer_id::navigation_span_tops},
            .blending_mode_policy {Blending_mode_policy::translucent_primitives_only},
            .primitive_mode       {Primitive_mode::polygon_fill},
            .filter               {filter_navigation_own_layer},
            .is_enabled           {[](const Render_context& context) -> bool {
                return context.scene_view.get_debug_visualizations_settings().navigation_span_tops;
            }},
            .get_depth_pull       {navigation_depth_pull}
        },
        not_selected
    );
    make_navigation_fill("Navigation mesh reachable",   Mesh_layer_id::navigation,       filter_navigation_reachable,   Navigation_mesh_visualization::reachable);
    make_navigation_fill("Navigation mesh unreachable", Mesh_layer_id::navigation,       filter_navigation_unreachable, Navigation_mesh_visualization::all);
    make_navigation_fill("Navigation mesh steep",       Mesh_layer_id::navigation_steep, filter_navigation_own_layer,       Navigation_mesh_visualization::all);
    make_navigation_fill("Navigation mesh blocked",     Mesh_layer_id::navigation_blocked, filter_navigation_own_layer,     Navigation_mesh_visualization::all);
    navigation_borders_reachable   = make_navigation_borders("Navigation mesh reachable borders",   4, Mesh_layer_id::navigation,       filter_navigation_reachable,   glm::vec4{0.0f,  0.30f, 0.05f, 1.0f}, Navigation_mesh_visualization::reachable);
    navigation_borders_unreachable = make_navigation_borders("Navigation mesh unreachable borders", 5, Mesh_layer_id::navigation,       filter_navigation_unreachable, glm::vec4{0.35f, 0.0f,  0.20f, 1.0f}, Navigation_mesh_visualization::all);
    navigation_borders_steep       = make_navigation_borders("Navigation mesh steep borders",       6, Mesh_layer_id::navigation_steep, filter_navigation_own_layer,       glm::vec4{0.45f, 0.20f, 0.0f,  1.0f}, Navigation_mesh_visualization::all);
    navigation_borders_blocked     = make_navigation_borders("Navigation mesh blocked borders",     7, Mesh_layer_id::navigation_blocked, filter_navigation_own_layer,     glm::vec4{0.40f, 0.0f,  0.0f,  1.0f}, Navigation_mesh_visualization::all);
#endif

    auto brush = make_composition_pass(
        "Brush",
        Composition_pass_data{
            .mesh_layers         {Mesh_layer_id::brush},
            .blending_mode_policy{Blending_mode_policy::override_with_base_render_pipeline},
            .primitive_mode      {erhe::primitive::Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::brush,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .shader_key_force_enable_mask{
                erhe::scene_renderer::make_shader_bool_mask(erhe::scene_renderer::Shader_bool::VARIANT_BRUSH_PREVIEW)
            }
        },
        {
            &m_pipeline_passes.brush_back,
            &m_pipeline_passes.brush_front
        }
    );
    brush->data.kind = Composition_pass_kind::editor_aid;

    // Solid bone style: the pickable bone proxies rendered as N.V shaded
    // shapes (Rig.display_shape: octahedral, stick, box), using the stencil-assisted multi-pass method of the tool
    // handles (see the bone1..bone6 pipelines) so a bone reads as solid where it
    // is in front of content and dimmed where it is inside it. Before that, a
    // bone inside a skinned mesh was drawn but lost the depth test against the
    // mesh's own fill and looked simply missing.
    //
    // The N.V shading is the Shader_debug::vdotn_tinted variant - standard.frag
    // emits base_color * max(dot(V, N), 0.0) for it - through the per-pass
    // shader_debug override. The base color is the proxy's material: white for
    // a bone in the style colors (plain N.V grey), the bone's Rig.display_color
    // for a custom-colored one (skeleton_editing.md R17, Bone_visualization).
    // The override's own filter excludes the selected and hovered proxies, whose
    // selection / hover color is drawn flat; those use their plain unlit material
    // (Bone_visualization swaps in the selected / hover material and mirrors the
    // joint's flags onto the proxy mesh). One pass therefore covers all three
    // appearances - the earlier split into three passes existed only to drop the
    // override, which the filter now does per mesh.
    //
    // Ordered after every other content pass on purpose: passes one and two
    // leave their stencil tags behind in bits 0..6, and the edge-line pipelines
    // draw only where the stencil is 0 there. The selection bit (7) is preserved
    // by the write masks.
    const std::shared_ptr<Composition_pass> bone_solid = make_composition_pass(
        "Bone solid (N.V)",
        Composition_pass_data{
            .mesh_layers                  {Mesh_layer_id::bone},
            .blending_mode_policy         {Blending_mode_policy::opaque_primitives_only},
            .primitive_mode               {Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::bone_proxy,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .shader_debug_override        {erhe::scene_renderer::Shader_debug::vdotn_tinted},
            .shader_debug_override_filter {
                .require_all_bits_set         = editor::Editor_item_flags::bone_proxy,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = Item_flags::selected | editor::Editor_item_flags::hovered_in_viewport
            },
            // Proxy visibility cannot gate this: in bone selection mode the
            // proxies must stay visible to be pickable whether or not the solid
            // style is on. Without this the solid bones drew in bone mode
            // regardless of the setting, so the toggle looked dead.
            //
            // bone_solid selects only HOW bones render (solid octahedra vs
            // skeleton lines); WHETHER they render is the per-view Skins
            // visualization mode - plus always in bone selection mode, where
            // the proxies are pickable and you cannot click what you cannot
            // see. Without the Skins gate any skinned asset (e.g. the XR
            // controller render models) grew permanent bone spikes.
            .is_enabled                   {
                [](const Render_context& context) -> bool {
                    if (!context.app_context.render_settings->debug_visualizations_style.bone_solid) {
                        return false;
                    }
                    const bool bone_mode = (context.app_context.mesh_component_selection != nullptr) &&
                        (context.app_context.mesh_component_selection->get_mode() == Mesh_component_mode::bone);
                    if (bone_mode) {
                        return true;
                    }
                    if (!context.scene_root) {
                        return false;
                    }
                    return Debug_visualizations::skins_shown(context.scene_view.get_debug_visualizations_settings(), *context.scene_root);
                }
            }
        },
        {
            &m_pipeline_passes.bone1_hidden_stencil,  // tag_depth_hidden_with_stencil
            &m_pipeline_passes.bone2_visible_stencil, // tag_depth_visible_with_stencil
            &m_pipeline_passes.bone3_depth_clear,     // clear_depth
            &m_pipeline_passes.bone4_depth,           // depth_only
            &m_pipeline_passes.bone5_visible_color,   // require_stencil_tag_depth_visible
            &m_pipeline_passes.bone6_hidden_color     // require_stencil_tag_depth_hidden_and_blend
        }
    );
    bone_solid->data.kind = Composition_pass_kind::editor_aid;

    // Rendertarget meshes (the hotbar quad and any other rendertarget-mesh UI)
    // render in their own pass that ignores camera exposure and is marked as an
    // overlay so that, when post-processing is enabled, it runs after it (issue
    // #230). The hotbar material is unlit + alpha-blended, so allow_all selects
    // the translucent (alpha-blended) bucket here.
    rendertarget = make_composition_pass(
        "Rendertarget",
        Composition_pass_data{
            .ignore_exposure     {true},
            .overlay             {true},
            .mesh_layers         {Mesh_layer_id::rendertarget},
            .blending_mode_policy{Blending_mode_policy::allow_all},
            .primitive_mode      {erhe::primitive::Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::rendertarget,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = editor::Editor_item_flags::view_anchored
            }
        },
        not_selected
    );

    // View anchored rendertarget meshes (the hotbar quad) are drawn only in
    // the view they are anchored to. The decision is made here, per rendered
    // view, and not by toggling the mesh visibility from inside the
    // rendergraph: the draw lists mirror item flags once per frame (in
    // flush_pending()), so with several views a per-view toggle leaves only
    // the last toggle of the frame in effect for every view of the next one.
    // Two passes share the content: under OpenXR the quad is an object in the
    // world and is depth tested; on the desktop it is drawn on top, since
    // geometry nearer than its distance from the camera would hide it.
    const auto is_hotbar_view = [](const Render_context& context) -> bool {
        const Hotbar* const hotbar = context.app_context.hotbar;
        return (hotbar != nullptr) && (hotbar->get_hover_scene_view() == &context.scene_view);
    };
    rendertarget_view_anchored = make_composition_pass(
        "Rendertarget view anchored",
        Composition_pass_data{
            .ignore_exposure     {true},
            .overlay             {true},
            .mesh_layers         {Mesh_layer_id::rendertarget},
            .blending_mode_policy{Blending_mode_policy::allow_all},
            .primitive_mode      {erhe::primitive::Primitive_mode::polygon_fill},
            .filter{
                .require_all_bits_set         = Item_flags::visible | Item_flags::active | editor::Editor_item_flags::rendertarget | editor::Editor_item_flags::view_anchored,
                .require_at_least_one_bit_set = 0,
                .require_all_bits_clear       = 0
            },
            .is_enabled{
                [is_hotbar_view](const Render_context& context) -> bool {
                    return context.app_context.OpenXR && is_hotbar_view(context);
                }
            },
        },
        not_selected
    );
    rendertarget_view_anchored_on_top = make_composition_pass(
        "Rendertarget view anchored on top",
        rendertarget_view_anchored,
        Blending_mode_policy::allow_all
    );
    rendertarget_view_anchored_on_top->data.base_render_pipelines = { &m_pipeline_passes.polygon_fill_on_top };
    rendertarget_view_anchored_on_top->data.is_enabled            = [is_hotbar_view](const Render_context& context) -> bool {
        return !context.app_context.OpenXR && is_hotbar_view(context);
    };

    m_graphics_settings_subscription = app_message_bus.graphics_settings.subscribe(
        [&](Graphics_settings_message& message) {
            handle_graphics_settings_changed(message.graphics_preset);
        }
    );

    debug_joint_colors.push_back(glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}); //  0
    debug_joint_colors.push_back(glm::vec4{1.0f, 0.0f, 0.0f, 1.0f}); //  1
    debug_joint_colors.push_back(glm::vec4{0.0f, 1.0f, 0.0f, 1.0f}); //  2
    debug_joint_colors.push_back(glm::vec4{0.0f, 0.0f, 1.0f, 1.0f}); //  3
    debug_joint_colors.push_back(glm::vec4{1.0f, 1.0f, 0.0f, 1.0f}); //  4
    debug_joint_colors.push_back(glm::vec4{0.0f, 1.0f, 1.0f, 1.0f}); //  5
    debug_joint_colors.push_back(glm::vec4{1.0f, 0.0f, 1.0f, 1.0f}); //  6
    debug_joint_colors.push_back(glm::vec4{1.0f, 1.0f, 1.0f, 1.0f}); //  7
    debug_joint_colors.push_back(glm::vec4{0.5f, 0.0f, 0.0f, 1.0f}); //  8
    debug_joint_colors.push_back(glm::vec4{0.0f, 0.5f, 0.0f, 1.0f}); //  9
    debug_joint_colors.push_back(glm::vec4{0.0f, 0.0f, 0.5f, 1.0f}); // 10
    debug_joint_colors.push_back(glm::vec4{0.5f, 0.5f, 0.0f, 1.0f}); // 11
    debug_joint_colors.push_back(glm::vec4{0.0f, 0.5f, 0.5f, 1.0f}); // 12
    debug_joint_colors.push_back(glm::vec4{0.5f, 0.0f, 0.5f, 1.0f}); // 13
    debug_joint_colors.push_back(glm::vec4{0.5f, 0.5f, 0.5f, 1.0f}); // 14
    debug_joint_colors.push_back(glm::vec4{1.0f, 0.5f, 0.0f, 1.0f}); // 15
    debug_joint_colors.push_back(glm::vec4{1.0f, 0.0f, 0.5f, 1.0f}); // 16
    debug_joint_colors.push_back(glm::vec4{0.5f, 1.0f, 0.0f, 1.0f}); // 17
    debug_joint_colors.push_back(glm::vec4{0.0f, 1.0f, 0.5f, 1.0f}); // 18
    debug_joint_colors.push_back(glm::vec4{0.5f, 0.0f, 1.0f, 1.0f}); // 19
    debug_joint_colors.push_back(glm::vec4{0.0f, 0.5f, 1.0f, 1.0f}); // 20
    debug_joint_colors.push_back(glm::vec4{1.0f, 1.0f, 0.5f, 1.0f}); // 21
    debug_joint_colors.push_back(glm::vec4{0.5f, 1.0f, 1.0f, 1.0f}); // 22
    debug_joint_colors.push_back(glm::vec4{1.0f, 0.5f, 1.0f, 1.0f}); // 23
}

namespace {

// What a preset allocates for a shadow node: a new node starts with it, a preset change requests it.
[[nodiscard]] auto make_shadow_node_configuration(
    const Graphics_preset_entry& preset,
    const int                    max_light_count,
    erhe::graphics::Device&      graphics_device
) -> Shadow_node_configuration
{
    const erhe::scene_renderer::Light_count_limits limits = get_light_count_limits(preset, max_light_count);
    return Shadow_node_configuration{
        .resolution         = preset.shadow_enable ? preset.shadow_resolution : 1,
        .light_count        = static_cast<int>(limits.shadow_map_2d_layer_count()),
        .depth_bits         = preset.shadow_depth_bits,
        .distance_technique = (preset.shadow_technique == Shadow_technique_mode::distance),
        .tint               = get_shadow_tint(preset, graphics_device),
        .point_resolution   = preset.shadow_enable ? preset.point_shadow_resolution : 1,
        .point_light_count  = static_cast<int>(limits.point_shadow_cube_count())
    };
}

} // anonymous namespace

auto App_rendering::create_shadow_node_for_scene_view(
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    App_settings&                   app_settings,
    Scene_view&                     scene_view
) -> std::shared_ptr<Shadow_render_node>
{
    const Graphics_preset_entry&    preset        = app_settings.graphics.current_graphics_preset;
    const Shadow_node_configuration configuration = make_shadow_node_configuration(preset, app_settings.graphics.max_light_count, graphics_device);
    log_startup->info(
        "Creating shadow render node from preset '{}': shadow_enable={} -> light_count={} resolution={} depth_bits={} point_light_count={} point_resolution={}",
        preset.name, preset.shadow_enable, configuration.light_count, configuration.resolution, configuration.depth_bits, configuration.point_light_count, configuration.point_resolution
    );
    ERHE_VERIFY(m_context.current_command_buffer != nullptr);
    std::shared_ptr<Shadow_render_node> shadow_render_node = erhe::rendergraph::make_rendergraph_node<Shadow_render_node>(
        graphics_device,
        *m_context.current_command_buffer,
        rendergraph,
        m_context,
        scene_view,
        configuration
    );
    m_all_shadow_render_nodes.push_back(shadow_render_node);
    return shadow_render_node;
}

void App_rendering::handle_graphics_settings_changed(Graphics_preset_entry* graphics_preset)
{
    ERHE_VERIFY(graphics_preset != nullptr);
    const Shadow_node_configuration configuration = make_shadow_node_configuration(
        *graphics_preset,
        m_context.app_settings->graphics.max_light_count,
        *m_context.graphics_device
    );
    log_startup->info(
        "Reconfiguring {} shadow render node(s) from preset '{}': shadow_enable={} -> light_count={} resolution={} depth_bits={} point_light_count={} point_resolution={}",
        m_all_shadow_render_nodes.size(),
        graphics_preset->name, graphics_preset->shadow_enable, configuration.light_count, configuration.resolution, configuration.depth_bits, configuration.point_light_count, configuration.point_resolution
    );

    // Reverse-Z is a static device property (Device::get_reverse_depth()), not a
    // runtime-mutable setting, so depth state is baked at construction and there
    // is nothing to rebuild here. clip_control is likewise set once at device /
    // editor init to match native_depth_range (zero_to_one when supported); it
    // must not be toggled per preset.
    // A request per node: the render phase of the next prepared frame
    // reconfigures the node's maps (Shadow_render_node::prepare()).
    for (const std::shared_ptr<Shadow_render_node>& node : m_all_shadow_render_nodes) {
        node->request_configuration(configuration);
    }
    // The draw lists classify their shadow casters for the same maps.
    if (m_context.app_scenes != nullptr) {
        m_context.app_scenes->set_shadow_tint(configuration.tint ? erhe::scene_renderer::Shadow_tint::enabled : erhe::scene_renderer::Shadow_tint::disabled);
    }
}

void App_rendering::prepare_shadow_render_nodes()
{
    for (const std::shared_ptr<Shadow_render_node>& node : m_all_shadow_render_nodes) {
        node->prepare();
    }
}

void App_rendering::prepare_composition(const uint64_t frame_index, const std::size_t frames_in_flight, const int64_t host_system_time_ns)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    // The requested meshes' color entries in the lists published for this
    // frame, whose drawn levels the views record in the render phase.
    ERHE_VERIFY(m_context.app_scenes != nullptr);
    m_lod_drawn_levels.prepare(frame_index, *m_context.app_scenes);

    if (m_context.scene_views != nullptr) {
        for (const std::shared_ptr<Viewport_scene_view>& viewport_scene_view : m_context.scene_views->get_viewport_scene_views()) {
            if (viewport_scene_view) {
                viewport_scene_view->prepare_composition(frame_index, frames_in_flight, host_system_time_ns);
            }
        }
    }
    for (Scene_image_view* scene_image_view : m_scene_image_views) {
        scene_image_view->prepare_composition(frame_index, frames_in_flight, host_system_time_ns);
    }
    // Every shadow node's bucket path casters (the viewports', the scene
    // image captures' and the headset's).
    for (const std::shared_ptr<Shadow_render_node>& shadow_render_node : m_all_shadow_render_nodes) {
        shadow_render_node->prepare_casters(frame_index, frames_in_flight);
    }
}

void App_rendering::prepare_composer(const Render_context& context, const int64_t host_system_time_ns, Composer_prepared& out)
{
    update_sky_parameters(context);
    m_composer.prepare(context, host_system_time_ns, out);
}

void App_rendering::add_composer_cull_views(const Render_context& context, Composer_prepared& prepared)
{
    m_composer.add_cull_views(context, prepared);
}

void App_rendering::request_composer_pipelines(
    const Render_context&                        context,
    const Composer_pass_set                      pass_set,
    erhe::scene_renderer::Render_pipeline_batch& batch
)
{
    m_composer.request_pipelines(context, pass_set, batch);
}

void App_rendering::add_immediate_composer_cull_views(
    const Render_context&                  context,
    erhe::scene_renderer::Draw_list_scene& draw_list_scene,
    const erhe::scene_renderer::Cull_view  cull_view,
    const glm::vec4&                       occlusion_near_plane,
    const std::size_t                      view_count,
    std::vector<Composition_pass_views>&   out
)
{
    m_composer.add_immediate_cull_views(context, draw_list_scene, cull_view, occlusion_near_plane, view_count, out);
}

void App_rendering::register_scene_image_view(Scene_image_view* const scene_image_view)
{
    erhe::utility::Thread_roles::assert_main_thread();
    ERHE_VERIFY(scene_image_view != nullptr);
    m_scene_image_views.push_back(scene_image_view);
}

void App_rendering::unregister_scene_image_view(Scene_image_view* const scene_image_view)
{
    erhe::utility::Thread_roles::assert_main_thread();
    const auto i = std::find(m_scene_image_views.begin(), m_scene_image_views.end(), scene_image_view);
    ERHE_VERIFY(i != m_scene_image_views.end());
    m_scene_image_views.erase(i);
}

auto App_rendering::get_shadow_node_for_view(const Scene_view& scene_view) -> std::shared_ptr<Shadow_render_node>
{
    auto i = std::find_if(
        m_all_shadow_render_nodes.begin(),
        m_all_shadow_render_nodes.end(),
        [&scene_view](const auto& entry) {
            return &entry->get_scene_view() == &scene_view;
        }
    );
    if (i == m_all_shadow_render_nodes.end()) {
        return {};
    }
    return *i;
}

auto App_rendering::get_all_shadow_nodes() -> const std::vector<std::shared_ptr<Shadow_render_node>>&
{
    return m_all_shadow_render_nodes;
}

auto App_rendering::destroy_shadow_node(const std::shared_ptr<Shadow_render_node>& shadow_render_node) -> bool
{
    if (!shadow_render_node) {
        return false;
    }
    const auto i = std::find(m_all_shadow_render_nodes.begin(), m_all_shadow_render_nodes.end(), shadow_render_node);
    if (i == m_all_shadow_render_nodes.end()) {
        return false;
    }
    m_context.rendergraph->remove_node(*shadow_render_node);
    m_all_shadow_render_nodes.erase(i);
    return true;
}

auto App_rendering::get_render_pipeline_state(
    const Composition_pass& composition_pass,
    const bool              selected
) -> erhe::graphics::Base_render_pipeline*
{
    using namespace erhe::primitive;
    switch (composition_pass.data.primitive_mode) {
        case Primitive_mode::polygon_fill:
            return selected
                ? &m_pipeline_passes.polygon_fill_standard_selected
                : &m_pipeline_passes.polygon_fill_standard;

        case Primitive_mode::solid_wireframe:
            // Depth less-or-equal overlay over the normal fill (same pipeline
            // for selected / not -- the selection stencil is written by the
            // normal fill pass). No depth write, no stencil.
            return &m_pipeline_passes.solid_wireframe;

        case Primitive_mode::edge_lines:
            return &m_pipeline_passes.edge_lines;

        case Primitive_mode::corner_points    : return &m_pipeline_passes.corner_points;
        case Primitive_mode::corner_normals   : return &m_pipeline_passes.edge_lines;
        case Primitive_mode::polygon_centroids: return &m_pipeline_passes.polygon_centroids;
        default: return nullptr;
    }
}

auto App_rendering::make_composition_pass(const std::string_view name) -> std::shared_ptr<Composition_pass>
{
    auto renderpass = std::make_shared<Composition_pass>(name, m_frames_in_flight);
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_composer.mutex};
    m_composer.composition_passes.push_back(renderpass);
    return renderpass;
}

auto App_rendering::make_composition_pass(
    std::string_view        name,
    Composition_pass_data&& data,
    const bool              selected
) -> std::shared_ptr<Composition_pass>
{
    std::shared_ptr<Composition_pass> renderpass = make_composition_pass(name);
    renderpass->data = std::move(data);
    renderpass->data.base_render_pipelines.push_back(
        get_render_pipeline_state(*renderpass.get(), selected)
    );
    return renderpass;
}

auto App_rendering::make_composition_pass(
    std::string_view                                             name,
    Composition_pass_data&&                                      data,
    std::initializer_list<erhe::graphics::Base_render_pipeline*> pipelines
) -> std::shared_ptr<Composition_pass>
{
    std::shared_ptr<Composition_pass> renderpass = make_composition_pass(name);
    renderpass->data = std::move(data);
    renderpass->data.base_render_pipelines = pipelines;
    return renderpass;
}

auto App_rendering::make_composition_pass(
    std::string_view                           name,
    const std::shared_ptr<Composition_pass>&   base_pass,
    erhe::scene_renderer::Blending_mode_policy blending_mode_policy
) -> std::shared_ptr<Composition_pass>
{
    std::shared_ptr<Composition_pass> renderpass = make_composition_pass(name);
    renderpass->data = base_pass->data;
    renderpass->data.blending_mode_policy = blending_mode_policy;
    return renderpass;
}

void App_rendering::prepare_wide_line_feed(
    const Render_context&                         context,
    const int64_t                                 host_system_time_ns,
    erhe::scene_renderer::Content_wide_line_feed& out
) const
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    out.clear();
    if ((m_context.content_wide_line_renderer == nullptr) || !m_context.content_wide_line_renderer->is_enabled()) {
        return;
    }
    const std::shared_ptr<Scene_root>& content_scene_root = context.scene_root;
    if (!content_scene_root) {
        return;
    }
    erhe::scene::Scene* scene = content_scene_root->get_hosted_scene();
    if (scene == nullptr) {
        return;
    }
    // The forced levels as the draw lists registered them (flushed earlier
    // in this M2), and the color entries of the lists published for this
    // frame, whose level the render phase reads in the view's culling view
    // (Content_wide_line_renderer::add_feed()). Edge lines draw the level the
    // view's content fill draws: a fill on the bucket path (draw lists off)
    // draws level 0, and so do its edge lines.
    const bool content_fill_uses_draw_lists = m_context.render_settings->use_draw_lists;
    const erhe::scene_renderer::Draw_list_scene* draw_list_scene = content_fill_uses_draw_lists
        ? content_scene_root->get_draw_list_scene()
        : nullptr;
    const erhe::scene_renderer::Content_wide_line_draw_lists draw_lists{
        .draw_list_scene = draw_list_scene,
        .frame_index     = m_context.graphics_device->get_frame_index()
    };

    // Only the meshes whose world box meets a view's frustum are fed.
    constexpr std::size_t c_max_cull_views = 4;
    std::array<std::array<glm::vec4, 6>, c_max_cull_views> view_planes{};
    std::size_t view_plane_count = 0;
    bool        cull             = (context.views.size() > 0) && (context.views.size() <= c_max_cull_views);
    for (std::size_t i = 0; cull && (i < context.views.size()); ++i) {
        const std::optional<glm::mat4> clip_from_world = erhe::scene_renderer::Draw_list_renderer::get_color_clip_from_world(
            erhe::scene_renderer::Draw_list_renderer::Color_cull_view_parameters{
                .views         = context.views.subspan(i, 1),
                .reverse_depth = context.scene_view.get_reverse_depth(),
                .depth_range   = context.scene_view.get_depth_range(),
                .conventions   = context.scene_view.get_conventions()
            }
        );
        if (!clip_from_world.has_value()) {
            cull = false;
            break;
        }
        const float clip_z_min = (context.scene_view.get_depth_range() == erhe::math::Depth_range::zero_to_one) ? 0.0f : -1.0f;
        view_planes[view_plane_count++] = erhe::math::extract_frustum_planes(clip_from_world.value(), clip_z_min, 1.0f);
    }
    const auto in_any_view = [&](const erhe::scene::Mesh& mesh) -> bool {
        if (!cull) {
            return true;
        }
        const erhe::math::Aabb aabb = mesh.get_render_aabb_world();
        if (!aabb.is_valid_3d()) {
            return true;
        }
        for (std::size_t i = 0; i < view_plane_count; ++i) {
            if (erhe::math::aabb_in_convex_volume(std::span<const glm::vec4>{view_planes[i]}, aabb)) {
                return true;
            }
        }
        return false;
    };

    // Feeds the meshes of one composition pass.
    const auto feed_pass = [&](const Composition_pass* pass) {
        if (pass == nullptr) {
            return;
        }
        const Composition_pass_data& data = pass->data;
        if ((data.primitive_mode != erhe::primitive::Primitive_mode::edge_lines) || !data.enabled) {
            return;
        }
        // The pass's activation predicate and the render's content, as Composition_pass::prepare() and the Composer gate the draw.
        if ((data.is_enabled && !data.is_enabled(context)) || !is_drawn_for_content(*pass, context.content)) {
            return;
        }
        // Mirror Composition_pass::prepare's per-view Visual Style gate
        // (get_render_style + is_primitive_mode_enabled): when this view's
        // style disables the pass's edge lines, do not feed its meshes - they
        // would be queued and then never drawn.
        // Passes without a render style (selection / translucent outline,
        // ghost edge lines) stay ungated, matching the draw side.
        if (data.get_render_style && !is_primitive_mode_enabled(data.get_render_style(context), data.primitive_mode)) {
            return;
        }
        const erhe::scene_renderer::Primitive_interface_settings settings = get_pass_primitive_settings(data, context, host_system_time_ns);
        const float     line_width = settings.constant_size;
        const float     depth_pull = data.get_depth_pull ? data.get_depth_pull(context) : 0.0f;
        const auto&     filter     = data.filter;
        const uint32_t  group      = data.content_wide_line_group;

        for (const auto layer_id : data.mesh_layers) {
            const auto mesh_layer = scene->get_mesh_layer_by_id(layer_id);
            if (!mesh_layer) {
                continue;
            }
            for (const auto& mesh : mesh_layer->meshes) {
                if (filter(mesh->get_flag_bits()) && in_any_view(*mesh)) {
                    const std::size_t lod_level = (draw_list_scene != nullptr)
                        ? erhe::scene::get_forced_lod_level(draw_list_scene->get_mesh_lod(mesh.get()))
                        : std::size_t{0};
                    // The record color follows the pass's color source and
                    // the mesh's selected / hovered / active item flags like
                    // the fill records (Primitive_interface_settings::get_pass_color();
                    // the active item's outline color, doc/editor/active_item.md D5).
                    erhe::scene_renderer::Content_wide_line_renderer::prepare_mesh(
                        *m_context.mesh_memory,
                        *mesh,
                        lod_level,
                        settings,
                        line_width,
                        depth_pull,
                        group,
                        draw_lists,
                        out
                    );
                }
            }
        }
    };

    // The selection outline (its animated color / width come from
    // get_pass_primitive_settings, the pass's selection_outline_pulse), the
    // regular edge line passes, the translucent outline and the ghost edge
    // lines, in the order their dispatches were always queued.
    feed_pass(selection_outline.get());
    feed_pass(edge_lines_not_selected.get());
    feed_pass(edge_lines_selected.get());
    feed_pass(translucent_outline.get());
    feed_pass(ghost_edge_lines.get());
    feed_pass(navigation_borders_reachable.get());
    feed_pass(navigation_borders_unreachable.get());
    feed_pass(navigation_borders_steep.get());
    feed_pass(navigation_borders_blocked.get());
}

auto App_rendering::composition_passes() const -> const std::vector<std::shared_ptr<Composition_pass>>&
{
    return m_composer.composition_passes;
}

using Vertex_input_state         = erhe::graphics::Vertex_input_state;
using Input_assembly_state       = erhe::graphics::Input_assembly_state;
using Multisample_state          = erhe::graphics::Multisample_state;
using Viewport_depth_range_state = erhe::graphics::Viewport_depth_range_state;
using Rasterization_state        = erhe::graphics::Rasterization_state;
using Depth_stencil_state        = erhe::graphics::Depth_stencil_state;
using Color_blend_state          = erhe::graphics::Color_blend_state;

Pipeline_renderpasses::Pipeline_renderpasses(
    erhe::graphics::Device&            graphics_device,
    erhe::scene_renderer::Mesh_memory& /*mesh_memory*/,
    Programs&                          /*programs*/,
    const bool                         reverse_depth
)
    : m_y_flip{graphics_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled}
    , m_empty_vertex_input{graphics_device}
    , polygon_fill_standard{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Polygon Fill"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth)
        }
    }
    , polygon_fill_standard_selected{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Polygon Fill Selected"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = {
                .depth_test_enable   = true,
                .depth_write_enable  = true,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::replace,
                    .z_fail_op       = erhe::graphics::Stencil_op::replace,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b00000000u, // always does not use
                    .write_mask      = 0b10000000u  // = 0x80 = 128
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::replace,
                    .z_fail_op       = erhe::graphics::Stencil_op::replace,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b00000000u,
                    .write_mask      = 0b10000000u
                },
            }
        }
    }

    , polygon_fill_on_top{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Polygon Fill On Top"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = {
                .depth_test_enable   = false,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::Compare_operation::always,
                .stencil_test_enable = false
            }
        }
    }

    // The selection stencil masks (Composition_pass_output::depth_stencil):
    // stencil bit 7 only - no depth test or write, so a selected mesh whose
    // fill is off occludes nothing - and color writes disabled (this base
    // pipeline's color blend state takes precedence over the blending
    // class's, Base_render_pipeline::get_pipeline_for()).
    , selection_stencil_mask{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Selection Stencil Mask"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = {
                .depth_test_enable   = false,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::Compare_operation::always,
                .stencil_test_enable = true,
                .stencil_front       = polygon_fill_standard_selected.data.depth_stencil.stencil_front,
                .stencil_back        = polygon_fill_standard_selected.data.depth_stencil.stencil_back
            },
            .color_blend    = &Color_blend_state::color_writes_disabled
        }
    }

    , solid_wireframe{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Solid Wireframe"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
                .stencil_test_enable = false
            }
        }
    }

    // RGB factors use CONSTANT_COLOR rather than CONSTANT_ALPHA because
    // VK_KHR_portability_subset on MoltenVK rejects CONSTANT_ALPHA in the
    // color channel (VUID-...-04454). Blend constant's RGB is set equal to
    // its alpha so CONSTANT_COLOR yields the same result as CONSTANT_ALPHA.
    , line_hidden_blend_state{
        .enabled                = true,
        .rgb = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_color,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_color
        },
        .alpha = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_alpha,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_alpha
        },
        .constant = { 0.2f, 0.2f, 0.2f, 0.2f }
    }
    , line_hidden_blend{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label             = erhe::utility::Debug_label{"Hidden lines with blending"},
            .input_assembly          = Input_assembly_state::line,
            .multisample             = Multisample_state{
                .alpha_to_coverage_enable = true
            },
            .rasterization           = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::greater, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::incr,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = 0u,
                    .test_mask       = 0b11111111u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::incr,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = 0u,
                    .test_mask       = 0b11111111u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
            },
            .color_blend = &line_hidden_blend_state
        }
    }

    , brush_back{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Brush back faces"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_front_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            //.color_blend    = &Color_blend_state::color_blend_premultiplied
        }
    }
    , brush_front{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Brush front faces"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            //.color_blend    = &Color_blend_state::color_blend_premultiplied
        }
    }

    , edge_lines{graphics_device, erhe::graphics::Base_render_pipeline_create_info{
        .debug_label    = erhe::utility::Debug_label{"Edge Lines"},
        .input_assembly = Input_assembly_state::line,
        .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
        .depth_stencil = {
            .depth_test_enable   = true,
            .depth_write_enable  = true,
            .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
            .stencil_test_enable = true,
            .stencil_front = {
                .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                .z_fail_op       = erhe::graphics::Stencil_op::keep,
                .z_pass_op       = erhe::graphics::Stencil_op::incr,
                .function        = erhe::graphics::Compare_operation::equal,
                .reference       = 0u,
                .test_mask       = 0b01111111u,
                .write_mask      = 0b01111111u // ignore high bit (selection)
            },
            .stencil_back = {
                .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                .z_fail_op       = erhe::graphics::Stencil_op::keep,
                .z_pass_op       = erhe::graphics::Stencil_op::incr,
                .function        = erhe::graphics::Compare_operation::equal,
                .reference       = 0u,
                .test_mask       = 0b01111111u,
                .write_mask      = 0b01111111u // ignore high bit (selection)
            }
        },
        .color_blend    = &Color_blend_state::color_blend_premultiplied
    }}
    , outline{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Outline (selection/hover)"},
            .input_assembly = Input_assembly_state::line,
            .multisample    = Multisample_state{
                .alpha_to_coverage_enable = true
            },
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil = {
                .depth_test_enable   = false,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::Compare_operation::always,
                .stencil_test_enable = true, // If bit 7 in the stencil buffer is not set, draw and set it. Otherwise, skip drawing
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::not_equal,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b10000000u,
                    .write_mask      = 0b10000000u
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::not_equal,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b10000000u,
                    .write_mask      = 0b10000000u
                }
            },
            .color_blend    = &Color_blend_state::color_blend_premultiplied
        }
    }
    , corner_points{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Corner Points"},
            .input_assembly = Input_assembly_state::point,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            .color_blend    = &Color_blend_state::color_blend_disabled
        }
    }
    , polygon_centroids{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Polygon Centroids"},
            .input_assembly = Input_assembly_state::point,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            .color_blend    = &Color_blend_state::color_blend_disabled
        }
    }
    , sky{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label          = erhe::utility::Debug_label{"Sky"},
            .input_assembly       = Input_assembly_state::triangle,
            .viewport_depth_range = Viewport_depth_range_state{
                // Far-plane depth: 0.0 for reverse-Z, 1.0 for forward-Z. The sky
                // draws only where depth equals the (cleared) far plane.
                .min_depth = reverse_depth ? 0.0f : 1.0f,
                .max_depth = reverse_depth ? 0.0f : 1.0f
            },
            .rasterization  = Rasterization_state::cull_mode_none,
            .depth_stencil  = Depth_stencil_state{
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::Compare_operation::equal, // Depth buffer must be cleared to the far plane value
                .stencil_test_enable = true, // Require stencil clear value 0 (no edge line, no selected surface)
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = 0u,
                    .test_mask       = 0b11111111u,
                    .write_mask      = 0b00000000u
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = 0u,
                    .test_mask       = 0b11111111u,
                    .write_mask      = 0b00000000u
                },
            }
        }
    }
    // The grid is a blended overlay guide, not a surface: it composites its
    // line coverage over the content phase and leaves the depth buffer to the
    // content. Depth writes are therefore off - a partially covered, blended
    // fragment has no single depth to claim, and the grid's own depth does not
    // agree with the content's anyway (an infinite plane rendered through
    // clip_from_world_for_grid passes the depth test over opaque content at
    // every pixel below the horizon). With depth writes on, the grid stamped
    // that disagreeing depth across the whole plane and every pass ordered
    // after it - the translucent content fill first of all - was rejected by
    // it, so no alpha-blended or alpha-tested primitive reached the frame
    // while the grid was visible.
    , grid{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Grid"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_none_depth_clamp,
            .depth_stencil = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
                // Draw only where bit 7 is clear, without modifying the stencil
                // buffer: before the grid, only the selected opaque /
                // alpha-tested fills have written bit 7, so the grid stays off them.
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::not_equal,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b10000000u,
                    .write_mask      = 0b10000000u
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::not_equal,
                    .reference       = 0b10000000u,
                    .test_mask       = 0b10000000u,
                    .write_mask      = 0b10000000u
                }
            },
            .color_blend    = &Color_blend_state::color_blend_premultiplied
        }
    }

    // Solid bones, six pipelines: tag hidden / visible in the stencil, clear
    // depth under the bones and lay down their own, then draw the visible part
    // solid and the hidden part blended. The bone pass runs in the content
    // phase, so:
    //  - the stencil write / test masks exclude bit 7, the selection silhouette
    //    mask written by "Polygon Fill Selected" and read by the outline pass.
    //  - the tag values are the bone-specific s_stencil_bone_mesh_* ones.
    // The tags themselves are left behind in bits 0..6; the bone pass is
    // therefore ordered after every content pass that requires a zero stencil
    // there (the edge-line pipelines test `stencil == 0` with mask 0x7f).

    // Bone pass one: tag the parts of a bone that are BEHIND content with
    // s_stencil_bone_mesh_hidden. Reads depth, writes stencil only.
    , bone1_hidden_stencil{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label             = erhe::utility::Debug_label{"Bone pass 1: Tag depth hidden `s_stencil_bone_mesh_hidden`"},
            .input_assembly          = Input_assembly_state::triangle,
            .rasterization           = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::greater, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = s_stencil_bone_mesh_hidden,
                    .test_mask       = 0b00000000u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = s_stencil_bone_mesh_hidden,
                    .test_mask       = 0b00000000u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
            },
            .color_blend             = &Color_blend_state::color_writes_disabled
        }
    }

    // Bone pass two: tag the parts of a bone that are IN FRONT of content with
    // s_stencil_bone_mesh_visible. Reads depth, writes stencil only.
    , bone2_visible_stencil{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label             = erhe::utility::Debug_label{"Bone pass 2: Tag depth visible `s_stencil_bone_mesh_visible`"},
            .input_assembly          = Input_assembly_state::triangle,
            .rasterization           = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil = {
                .depth_test_enable   = true,
                .depth_write_enable  = false,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = s_stencil_bone_mesh_visible,
                    .test_mask       = 0b00000000u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::replace,
                    .function        = erhe::graphics::Compare_operation::always,
                    .reference       = s_stencil_bone_mesh_visible,
                    .test_mask       = 0b00000000u,
                    .write_mask      = 0b01111111u // ignore high bit (selection)
                },
            },
            .color_blend             = &Color_blend_state::color_writes_disabled
        }
    }

    // Bone pass three: push depth to the far plane under the bones. Without
    // this the hidden colour pass (six) has nothing to draw against - its
    // fragments are behind content by construction and would fail the depth
    // test. Depth only, no colour.
    , bone3_depth_clear{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label          = erhe::utility::Debug_label{"Bone pass 3: Set depth to fixed value"},
            .input_assembly       = Input_assembly_state::triangle,
            .viewport_depth_range = Viewport_depth_range_state{
                // Fixed depth at the far plane: 0.0 reverse-Z, 1.0 forward-Z.
                .min_depth = reverse_depth ? 0.0f : 1.0f,
                .max_depth = reverse_depth ? 0.0f : 1.0f
            },
            .rasterization        = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil        = Depth_stencil_state::depth_test_always_stencil_test_disabled,
            .color_blend          = &Color_blend_state::color_writes_disabled
        }
    }

    // Bone pass four: lay down the bones' own depth over the cleared range, so
    // passes five and six sort bone against bone correctly (a skeleton is a
    // pile of overlapping proxies) while the stencil tags from passes one and
    // two still say what is inside content and what is not.
    , bone4_depth{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label    = erhe::utility::Debug_label{"Bone pass 4: Set depth to proper bone depth"},
            .input_assembly = Input_assembly_state::triangle,
            .rasterization  = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil  = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
            .color_blend    = &Color_blend_state::color_writes_disabled
        }
    }

    // Bone pass five: the unoccluded part of each bone, drawn solid.
    , bone5_visible_color{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label             = erhe::utility::Debug_label{"Bone pass 5: Render visible bone parts, require `s_stencil_bone_mesh_visible`"},
            .input_assembly          = Input_assembly_state::triangle,
            .rasterization           = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil = {
                .depth_test_enable   = true,
                .depth_write_enable  = true,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = s_stencil_bone_mesh_visible,
                    .test_mask       = 0b01111111u, // ignore high bit (selection)
                    .write_mask      = 0b01111111u
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = s_stencil_bone_mesh_visible,
                    .test_mask       = 0b01111111u,
                    .write_mask      = 0b01111111u
                }
            }
        }
    }

    // Bone pass six: the part of each bone that is inside content, blended at
    // the same constant the tool handles use so the two read alike.
    // RGB factors use CONSTANT_COLOR rather than CONSTANT_ALPHA because
    // VK_KHR_portability_subset on MoltenVK rejects CONSTANT_ALPHA in the
    // color channel (VUID-...-04454). Blend constant's RGB is set equal to its
    // alpha so CONSTANT_COLOR yields the same result as CONSTANT_ALPHA.
    , bone6_hidden_color_blend{
        .enabled                = true,
        .rgb = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_color,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_color
        },
        .alpha = {
            .equation_mode      = erhe::graphics::Blend_equation_mode::func_add,
            .source_factor      = erhe::graphics::Blending_factor::constant_alpha,
            .destination_factor = erhe::graphics::Blending_factor::one_minus_constant_alpha
        },
        .constant               = { 0.6f, 0.6f, 0.6f, 0.6f }
    }

    , bone6_hidden_color{
        graphics_device,
        erhe::graphics::Base_render_pipeline_create_info{
            .debug_label             = erhe::utility::Debug_label{"Bone pass 6: Render hidden bone parts, require `s_stencil_bone_mesh_hidden`"},
            .input_assembly          = Input_assembly_state::triangle,
            .rasterization           = Rasterization_state::cull_mode_back_ccw.with_winding_flip_if(m_y_flip),
            .depth_stencil = {
                .depth_test_enable   = true,
                .depth_write_enable  = true,
                .depth_compare_op    = erhe::graphics::get_depth_function(erhe::graphics::Compare_operation::less_or_equal, reverse_depth),
                .stencil_test_enable = true,
                .stencil_front = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = s_stencil_bone_mesh_hidden,
                    .test_mask       = 0b01111111u, // ignore high bit (selection)
                    .write_mask      = 0b01111111u
                },
                .stencil_back = {
                    .stencil_fail_op = erhe::graphics::Stencil_op::keep,
                    .z_fail_op       = erhe::graphics::Stencil_op::keep,
                    .z_pass_op       = erhe::graphics::Stencil_op::keep,
                    .function        = erhe::graphics::Compare_operation::equal,
                    .reference       = s_stencil_bone_mesh_hidden,
                    .test_mask       = 0b01111111u,
                    .write_mask      = 0b01111111u
                }
            },
            .color_blend = &bone6_hidden_color_blend
        }
    }
{
}

void App_rendering::trigger_capture()
{
    m_trigger_capture = true;
}

auto App_rendering::get_nsight_graphics() -> Nsight_graphics&
{
    return m_nsight_graphics;
}

auto App_rendering::width() const -> int
{
    return m_context.context_window->get_width();
}

auto App_rendering::height() const -> int
{
    return m_context.context_window->get_height();
}

void App_rendering::imgui()
{
    ERHE_PROFILE_FUNCTION();

    const ImGuiTreeNodeFlags flags{
        ImGuiTreeNodeFlags_Framed            |
        ImGuiTreeNodeFlags_OpenOnArrow       |
        ImGuiTreeNodeFlags_OpenOnDoubleClick |
        ImGuiTreeNodeFlags_SpanFullWidth
    };

    if (ImGui::TreeNodeEx("Skin Debug", flags)) {
        // Active joint / zero-black options for the Joint Weight Ramp mode.
        // Weight_display owns debug_joint_indices and debug_target_joint.
        if (m_context.weight_display != nullptr) {
            m_context.weight_display->imgui();
        }

        for (int joint_index = 0, end = static_cast<int>(debug_joint_colors.size()); joint_index < end; ++joint_index) {
            std::string label = fmt::format("Joint {}", joint_index);
            ImGui::ColorEdit4(label.c_str(), &debug_joint_colors[joint_index].x, ImGuiColorEditFlags_Float);
        }
        ImGui::TreePop();
    }

    m_composer.imgui();
}

void App_rendering::process_start_capture()
{
    ERHE_PROFILE_FUNCTION();

    if (m_trigger_capture) {
        m_context.graphics_device->start_frame_capture();
    }
    m_nsight_graphics.on_frame_start();
}

void App_rendering::request_renderdoc_capture()
{
#if defined(ERHE_XR_LIBRARY_OPENXR)
    m_context.headset_view->request_renderdoc_capture();
#endif
}

void App_rendering::set_grid(const Grid_pass_state& grid)
{
    // TODO Consider using Item visibility flag and removing enabled
    if (m_grid_composition_pass != nullptr) {
        m_grid_composition_pass->data.enabled         = grid.enabled;
        m_grid_composition_pass->data.grid_parameters = grid.parameters;
    }
}

void App_rendering::set_lightmap_texture(const std::shared_ptr<erhe::graphics::Texture>& texture)
{
    erhe::utility::Thread_roles::assert_main_thread();
    m_lightmap_texture = texture;
}

auto App_rendering::get_lightmap_texture() const -> const std::shared_ptr<erhe::graphics::Texture>&
{
    erhe::utility::Thread_roles::assert_main_thread();
    return m_lightmap_texture;
}

void App_rendering::update_sky_parameters(const Render_context& context)
{
    if (m_sky_composition_pass == nullptr) {
        return;
    }
    // Resolve per scene (#239): each viewport's composition uses its own scene's
    // sky (override if engaged, else the editor-global default), from the
    // render settings copies M2 made.
    const std::shared_ptr<Scene_root>& scene_root = context.scene_root;
    const Sky_config& sky = (scene_root != nullptr)
        ? scene_root->get_render_settings(m_context.graphics_device->get_frame_index()).sky
        : m_context.render_settings->sky;
    // Applied every frame (render_composer() calls this) so the Settings
    // window checkbox takes effect immediately, as the grid tool records
    // the grid each frame. With the sky pass disabled the scene background
    // keeps the render pass clear value (transparent in the headset path, so
    // camera passthrough shows through; see Headset_view::render_headset()).
    // Graphics_settings::sky_enabled is the session-only capture override
    // (MCP set_graphics_settings); it hides the sky without touching the
    // stored Sky_config.
    const bool sky_enabled_for_session = m_context.render_settings->sky_enabled;
    m_sky_composition_pass->data.enabled = sky.enabled && sky_enabled_for_session;
    erhe::scene_renderer::Sky_parameters& parameters = m_sky_composition_pass->data.sky_parameters;
    parameters.sky_checker          = glm::vec4{sky.checker_frequency.x, sky.checker_frequency.y, sky.checker_intensity_a, sky.checker_intensity_b};
    parameters.sky_horizon_color    = glm::vec4{glm::vec3{sky.sky_horizon_color},    sky.sky_power};
    parameters.sky_zenith_color     = glm::vec4{glm::vec3{sky.sky_zenith_color},     0.0f};
    parameters.ground_horizon_color = glm::vec4{glm::vec3{sky.ground_horizon_color}, sky.ground_power};
    parameters.ground_nadir_color   = glm::vec4{glm::vec3{sky.ground_nadir_color},   0.0f};
    parameters.ortho_sky_color      = glm::vec4{glm::vec3{sky.ortho_sky_color},    sky.ortho_checker_intensity_a};
    parameters.ortho_ground_color   = glm::vec4{glm::vec3{sky.ortho_ground_color}, sky.ortho_checker_intensity_b};
}

void App_rendering::process_end_capture()
{
    ERHE_PROFILE_FUNCTION();

    if (m_trigger_capture) {
        m_context.graphics_device->end_frame_capture();
        m_trigger_capture = false;
    }
}

void App_rendering::add(Renderable* renderable)
{
    ERHE_VERIFY(renderable != nullptr);

    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_renderables_mutex};

#if !defined(NDEBUG)
    const auto i = std::find_if(
        m_renderables.begin(),
        m_renderables.end(),
        [renderable](Renderable* entry) {
            return entry == renderable;
        }
    );
    if (i != m_renderables.end()) {
        log_render->error("App_rendering::add(Renderable*): renderable is already registered");
        return;
    }
#endif

    m_renderables.push_back(renderable);
}

void App_rendering::remove(Renderable* renderable)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_renderables_mutex};

    const auto i = std::find_if(
        m_renderables.begin(),
        m_renderables.end(),
        [renderable](Renderable* entry) {
            return entry == renderable;
        }
    );
    if (i == m_renderables.end()) {
        log_render->error("App_rendering::remove(Renderable*): renderable is not registered");
        return;
    }
    m_renderables.erase(i);
}

void App_rendering::render_viewport_main(const Render_context& context, const bool include_overlay)
{
    ERHE_PROFILE_FUNCTION();

    render_composer(context, true, include_overlay);
}

void App_rendering::render_overlay(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    render_composer(context, false, true);
}

void App_rendering::render_viewport_renderables(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(context.command_buffer != nullptr);
    erhe::graphics::Scoped_debug_group debug_group{*context.command_buffer, "Viewport Renderables"};

    for (auto* renderable : m_renderables) {
        renderable->render(context);
    }

    // Per-view renderables: each Scene_view owns its own Debug_visualizations
    // instance, so it is dispatched through the view named in the context
    // instead of the global m_renderables registry.
    context.scene_view.render_debug_visualizations(context);
}

void App_rendering::render_composer(const Render_context& context, const bool include_content, const bool include_overlay)
{
    ERHE_VERIFY(context.command_buffer != nullptr);
    const char* const zone_label = include_content ? "Main" : "Overlay";
    erhe::graphics::Scoped_debug_group pass_scope{*context.command_buffer, "Composer"};
    erhe::graphics::Scoped_gpu_zone   gpu_zone  {*context.command_buffer, zone_label};

    // A prepared composition took the sky parameters in the prepare phase
    // (prepare_composer()); the headset prepares where it renders.
    if (include_content && (context.composer_prepared == nullptr)) {
        update_sky_parameters(context);
    }

    m_composer.render(context, include_content, include_overlay);

    ///// TODO Check m_context.graphics_device->opengl_state_tracker.depth_stencil.reset(); // workaround issue in stencil state tracking
}

void App_rendering::prepare_id(const Render_context& context, Id_pass_prepared& out)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);

    out.prepared = false;
    if (m_context.id_renderer == nullptr) {
        return;
    }

    // The gates render_id() renders under: a scene, a pointer position or a
    // pending region scan, and the render camera.
    const std::shared_ptr<Scene_root>& scene_root = context.scene_root;
    if (!scene_root){
        return;
    }
    ERHE_VERIFY(context.render_state != nullptr);
    const std::optional<glm::vec2> position_opt = context.render_state->position_in_viewport;
    const bool scan_pending = m_context.id_renderer->has_frame_scan();
    if (!position_opt.has_value() && !scan_pending) {
        return;
    }
    if (context.camera_snapshot == nullptr) {
        return;
    }

    // id_renderer.enabled is repurposed under the hybrid picker: false
    // (the default) means the ID pass covers only deformed meshes and the
    // raytrace path covers static meshes; true means the ID pass covers
    // everything (legacy "all-id" behaviour) and the raytrace path's
    // contribution becomes whichever per-slot hit it returns sooner. The
    // viewport_scene_view merge picks the closer hit per slot either way.
    // This view's pass carries the frame's region scan unless a view
    // prepared before it claimed the scan; the render phase reads the scan
    // from the prepared pass (Id_pass_prepared::scan), never from the
    // renderer.
    // A region selection scan (box / paint) reads only the ID color texture,
    // so static meshes -- normally picked by the raytrace BVH and left out of
    // the ID pass -- must be rasterized into it for that frame, or the scan
    // would select nothing on them. Force the all-meshes filter whenever this
    // pass carries a scan.
    std::optional<Id_renderer::Scan_request> scan = m_context.id_renderer->take_frame_scan();
    const Id_renderer::Mesh_filter mesh_filter = (m_context.id_renderer->covers_all_meshes() || scan.has_value())
        ? Id_renderer::Mesh_filter::all
        : Id_renderer::Mesh_filter::deformed_only;

    // Bone proxies only carry Item_flags::id while bone mode is active, so
    // outside it they are rasterized into no id at all.
    const auto& layers = scene_root->layers();
    const std::span<const std::shared_ptr<erhe::scene::Mesh>> mesh_spans[] = {
        layers.content()->meshes,
        layers.rendertarget()->meshes,
        layers.bone()->meshes
    };
    // The SDFs, whatever the mesh filter: the raytrace BVH has no SDF shape.
    Sdf_raymarch_renderer* const sdf_renderer = m_context.sdf_raymarch_renderer;
    m_sdf_id_draws.clear();
    if (sdf_renderer != nullptr) {
        scene_root->get_geometry_graph_mesh_system().collect_sdf_id_draws(*sdf_renderer, m_sdf_id_draws);
    }
    m_context.id_renderer->prepare(
        Id_renderer::Prepare_parameters{
            .mesh_spans      = mesh_spans,
            .material_set    = &scene_root->get_material_set(),
            .mesh_filter     = mesh_filter,
            .scan            = scan,
            .sdf_draws       = m_sdf_id_draws,
            .sdf_renderer    = sdf_renderer
        },
        out
    );
    m_sdf_id_draws.clear();
}

void App_rendering::render_id(const Render_context& context)
{
    ERHE_PROFILE_FUNCTION();

    const std::shared_ptr<Scene_root>& scene_root = context.scene_root;
    if (!scene_root){
        return;
    }

    // A region selection scan must render the ID pass even when the pointer
    // is not over the viewport (e.g. a programmatic scan), so fall back to the
    // viewport centre for the pointer-pick rect in that case. The scan is the
    // one the prepare phase put in this view's prepared pass.
    ERHE_VERIFY(context.render_state != nullptr);
    ERHE_VERIFY(context.composer_prepared != nullptr);
    const std::optional<glm::vec2> position_opt = context.render_state->position_in_viewport;
    const bool scan_pending = context.composer_prepared->id_pass.scan.has_value();
    if (!position_opt.has_value() && !scan_pending) {
        return;
    }
    const glm::vec2 position = position_opt.has_value()
        ? position_opt.value()
        : glm::vec2{static_cast<float>(context.viewport.width) * 0.5f, static_cast<float>(context.viewport.height) * 0.5f};

    if (context.camera_snapshot == nullptr) {
        return;
    }

    // Joint UBO/SSBO: the id pass shares standard.{vert,frag} with
    // Forward_renderer and takes the same GPU skinning branch off
    // primitive.skinning_factor, so it needs the joint buffer bound when
    // a skinned mesh is in any of its buckets. Pass the same Joint_buffer
    // Forward_renderer uses; both updates allocate disjoint ring ranges.
    erhe::scene_renderer::Joint_buffer*               joint_buffer{nullptr};
    std::span<const erhe::scene_renderer::Joint_pose> joint_poses = scene_root->get_render_joint_poses(m_context.graphics_device->get_frame_index());
    if ((m_context.forward_renderer != nullptr) && !joint_poses.empty()) {
        joint_buffer = &m_context.forward_renderer->get_joint_buffer();
    }

    // TODO listen to viewport changes in msg bus?
    ERHE_VERIFY(context.command_buffer != nullptr);
    // The pass the prepare phase bucketed for this view and frame
    // (prepare_id(); the skinning filter and the scan were decided there).
    m_context.id_renderer->render(
        Id_renderer::Render_parameters{
            .command_buffer     = *context.command_buffer,
            .viewport           = context.viewport,
            .camera             = *context.camera_snapshot,
            .x                  = static_cast<int>(position.x),
            .y                  = static_cast<int>(position.y),
            .reverse_depth      = context.scene_view.get_reverse_depth(),
            .depth_range        = context.scene_view.get_depth_range(),
            .conventions        = context.scene_view.get_conventions(),
            .wind_parameters    = scene_root->get_render_settings(m_context.graphics_device->get_frame_index()).wind_parameters,
            .joint_buffer       = joint_buffer,
            .joint_poses        = joint_poses,
        },
        context.composer_prepared->id_pass
    );
}

}  // namespace editor
