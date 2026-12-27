#include "erhe_scene_renderer/draw_list_renderer.hpp"

#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/projection.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <cmath>

namespace erhe::scene_renderer {

Draw_list_renderer::Draw_list_renderer(
    erhe::graphics::Device& graphics_device,
    Program_interface&      program_interface,
    Scene_pass_resources&   pass_resources
)
    : m_graphics_device     {graphics_device}
    , m_pass_resources      {pass_resources}
    , m_draw_indirect_buffer{graphics_device, program_interface.config.max_draw_count}
    , m_primitive_buffer    {graphics_device, program_interface.primitive_interface}
{
}

Draw_list_renderer::~Draw_list_renderer() noexcept = default;

auto Draw_list_renderer::make_color_pass_environment(
    const Light_projections*      light_projections,
    const Indirect_light_binding* indirect_light,
    const Color_pass_environment& axes
) -> Color_pass_environment
{
    Color_pass_environment environment{};
    environment.light_partition        = (light_projections != nullptr) ? light_projections->light_partition : Light_layer_partition{};
    environment.shadow_filter          = axes.shadow_filter;
    environment.shadow_bias            = axes.shadow_bias;
    environment.shadow_technique       = axes.shadow_technique;
    environment.shadow_depth_bits      = axes.shadow_depth_bits;
    environment.specular_anti_aliasing = axes.specular_anti_aliasing;
    environment.fp16_paths             = axes.fp16_paths;
    environment.ddgi_enabled           = has_ddgi(indirect_light);
    environment.lightmap_enabled       = has_lightmap(indirect_light);
    environment.flat_draw_color        = axes.flat_draw_color;
    environment.shadow_tint_enabled    = (light_projections != nullptr) && light_projections->has_shadow_tint();
    return environment;
}

namespace {

// Same convention as the bucket path: 0 for single view, N for multiview.
[[nodiscard]] auto get_multiview_count(const std::size_t view_count) -> uint16_t
{
    return (view_count >= 2) ? static_cast<uint16_t>(view_count) : uint16_t{0};
}

[[nodiscard]] auto make_color_pipeline_selection(
    const Draw_list_renderer::Pass_selection& selection,
    erhe::graphics::Base_render_pipeline&     base_render_pipeline
) -> Color_pipeline_selection
{
    return Color_pipeline_selection{
        .render_pass          = selection.render_pass,
        .base_render_pipeline = &base_render_pipeline,
        .filter               = selection.filter,
        .layers               = selection.layers,
        .blending             = selection.blending,
        .multiview_count      = get_multiview_count(selection.view_count),
        .overdraw             = selection.overdraw,
        .shader_debug         = selection.shader_debug,
        .shader_debug_layers  = selection.shader_debug_layers,
        .sub_variant          = selection.sub_variant,
        .environment          = selection.environment
    };
}

}

void Draw_list_renderer::request_pipelines(
    Draw_list_scene&       draw_list_scene,
    const Pass_selection&  selection,
    const uint64_t         frame_index,
    Render_pipeline_batch& batch
)
{
    ERHE_PROFILE_FUNCTION();
    for (erhe::graphics::Base_render_pipeline* base_render_pipeline : selection.base_render_pipelines) {
        draw_list_scene.request_color_pipelines(make_color_pipeline_selection(selection, *base_render_pipeline), frame_index, batch);
    }
}

auto Draw_list_renderer::render(const Render_parameters& parameters) -> Draw_statistics
{
    ERHE_PROFILE_FUNCTION();

    const Base_render_parameters& base      = parameters.base;
    const Pass_selection&         selection = parameters.selection;

    // The set this pass binds and the set its cached records name have to be
    // the same one (D5). The caller picks both, so pin them together here
    // rather than trusting the two fields to stay in step.
    ERHE_VERIFY(base.material_source == &parameters.draw_list_scene.get_material_set());
    // The draws copy the lists' cached records (Primitive_buffer::update):
    // no per-mesh color or size source.
    ERHE_VERIFY(parameters.primitive_settings.color_source != Primitive_color_source::id_offset);
    ERHE_VERIFY(parameters.primitive_settings.size_source  == Primitive_size_source::constant_size);
    // The selection a request_pipelines() before the frame's draws may have been given.
    ERHE_VERIFY(selection.render_pass == base.render_pass);
    ERHE_VERIFY(selection.view_count  == base.views.size());

    // The render phase draws the lists published for its frame
    // (Draw_list_scene::publish); the device's frame index on the render
    // thread is the frame being rendered.
    const uint64_t frame_index = m_graphics_device.get_frame_index();

    // Early out before any upload / bind, mirroring the bucket path's empty
    // mesh-span check: nothing passes the filter for these layers.
    if (!parameters.draw_list_scene.has_drawable_entries(frame_index, Draw_purpose::color, selection.layers, selection.blending, selection.filter)) {
        return Draw_statistics{};
    }

    erhe::graphics::Render_command_encoder& render_encoder = base.render_encoder;

    // The draw-list keys take no force mask (resolve_color_stages()).
    Scene_pass_resources::Pass_state pass_state = m_pass_resources.begin_pass(
        base,
        parameters.debug_joint_indices,
        parameters.debug_joint_colors,
        parameters.debug_target_joint,
        make_environment_axis_words(make_environment_key(selection.environment), Shader_bool_mask{0}, Shader_bool_mask{0})
    );

    // Frustum culling of the entries (doc/erhe/draw_list_renderer.md Q6):
    // the view the caller added before the frame's classification
    // (add_color_cull_view()).
    const Cull_view cull_view = parameters.cull_view;

    Draw_statistics statistics{};
    for (erhe::graphics::Base_render_pipeline* base_render_pipeline : selection.base_render_pipelines) {
        erhe::graphics::Scoped_debug_group pipeline_scope{
            render_encoder.get_command_buffer(),
            base_render_pipeline->data.debug_label
        };
        const Draw_statistics pass_statistics = parameters.draw_list_scene.draw_color(
            Draw_color_parameters{
                .render_encoder       = render_encoder,
                .selection            = make_color_pipeline_selection(selection, *base_render_pipeline),
                .primitive_buffer     = m_primitive_buffer,
                .draw_indirect_buffer = m_draw_indirect_buffer,
                .primitive_settings   = parameters.primitive_settings,
                .cull_view            = cull_view,
                .command_selection    = parameters.command_selection,
                .debug_label          = base.debug_label,
                .frame_index          = frame_index
            }
        );
        statistics.draw_list_count += pass_statistics.draw_list_count;
        statistics.entry_count     += pass_statistics.entry_count;
        statistics.draw_call_count += pass_statistics.draw_call_count;
        statistics.culled_count    += pass_statistics.culled_count;
        statistics.lod_counts.add(pass_statistics.lod_counts);
        statistics.gpu_generated   = statistics.gpu_generated || pass_statistics.gpu_generated;
    }

    m_pass_resources.end_pass(pass_state, render_encoder);
    return statistics;
}

auto Draw_list_renderer::add_color_command_selection(
    Draw_list_scene&                             draw_list_scene,
    const uint64_t                               frame_index,
    const Cull_view                              cull_view,
    const erhe::Item_filter&                     filter,
    const std::span<const erhe::scene::Layer_id> layers,
    const Draw_blending_selection                blending,
    const Gpu_command_key&                       key
) -> Command_selection_id
{
    if (cull_view == Cull_view::none) {
        return Command_selection_id::none;
    }
    if (m_draw_indirect_buffer.is_index_count_clamped()) {
        if (!m_index_count_clamp_refusal_logged) {
            log_draw_list->warn("Draw_list_renderer: GPU color commands refused, the Draw_indirect_buffer index count clamp is enabled; the color passes write their commands on the CPU");
            m_index_count_clamp_refusal_logged = true;
        }
        return Command_selection_id::none;
    }
    return draw_list_scene.add_color_command_selection(
        frame_index,
        Color_command_selection{
            .cull_view        = cull_view,
            .filter           = filter,
            .layers           = layers,
            .blending         = blending,
            .primitive_buffer = &m_primitive_buffer,
            .key              = key
        }
    );
}

auto Draw_list_renderer::add_color_cull_view(
    Draw_list_scene&                  draw_list_scene,
    const uint64_t                    frame_index,
    const Color_cull_view_parameters& parameters
) -> Cull_view
{
    const std::optional<glm::mat4> clip_from_world = get_color_clip_from_world(parameters);
    if (!clip_from_world.has_value()) {
        return Cull_view::none;
    }
    const float                    clip_z_min      = (parameters.depth_range == erhe::math::Depth_range::zero_to_one) ? 0.0f : -1.0f;
    const std::array<glm::vec4, 6> view_frustum_planes = erhe::math::extract_frustum_planes(clip_from_world.value(), clip_z_min, 1.0f);
    return draw_list_scene.add_cull_view(
        frame_index,
        Draw_purpose::color,
        std::span<const glm::vec4>{view_frustum_planes},
        parameters.pvs_query_min,
        parameters.pvs_query_max,
        get_color_lod_view(parameters)
    );
}

auto Draw_list_renderer::get_color_lod_view(const Color_cull_view_parameters& parameters) -> std::optional<Lod_view>
{
    if ((parameters.lod_key == 0) || (parameters.views.size() != 1) || (parameters.views.front().camera == nullptr)) {
        return {};
    }
    const Camera_view_input&            view   = parameters.views.front();
    const erhe::scene::Camera_snapshot& camera = *view.camera;
    return get_projection_lod_view(camera.projection(), view.viewport, glm::vec3{camera.position_in_world()}, parameters.lod_key);
}

auto Draw_list_renderer::get_projection_lod_view(
    const erhe::scene::Projection& projection,
    const erhe::math::Viewport&    viewport,
    const glm::vec3&               origin,
    const uint64_t                 lod_key
) -> std::optional<Lod_view>
{
    if (viewport.height <= 0) {
        return {};
    }
    const erhe::scene::Projection::Fov_sides sides  = projection.get_fov_sides(viewport);
    const float                              height = static_cast<float>(viewport.height);
    Lod_view lod_view{
        .origin  = origin,
        .lod_key = lod_key
    };
    if (projection.is_orthographic()) {
        // Fov_sides of an orthographic projection are the view extents.
        const float view_height = sides.up - sides.down;
        if (!(view_height > 0.0f)) {
            return {};
        }
        lod_view.projection       = Lod_projection::orthographic;
        lod_view.projection_scale = height / view_height;
    } else {
        const float tan_span = std::tan(sides.up) - std::tan(sides.down);
        if (!(tan_span > 0.0f)) {
            return {};
        }
        lod_view.projection       = Lod_projection::perspective;
        lod_view.projection_scale = height / tan_span;
    }
    return lod_view;
}

auto Draw_list_renderer::get_color_clip_from_world(const Color_cull_view_parameters& parameters) -> std::optional<glm::mat4>
{
    if ((parameters.views.size() != 1) || (parameters.views.front().camera == nullptr)) {
        return {};
    }
    const Camera_view_input& view = parameters.views.front();
    return view.camera->projection().clip_from_node_transform(view.viewport, parameters.reverse_depth, parameters.depth_range, parameters.conventions).get_matrix() * view.camera->node_from_world();
}

auto Draw_list_renderer::get_color_view_eye(const Color_cull_view_parameters& parameters) -> std::optional<glm::vec4>
{
    if ((parameters.views.size() != 1) || (parameters.views.front().camera == nullptr)) {
        return {};
    }
    const erhe::scene::Camera_snapshot& camera = *parameters.views.front().camera;
    if (camera.projection().is_orthographic()) {
        return camera.world_from_node() * glm::vec4{0.0f, 0.0f, 1.0f, 0.0f};
    }
    return camera.position_in_world();
}

auto Draw_list_renderer::add_color_occlusion_view(
    Draw_list_scene&                  draw_list_scene,
    const uint64_t                    frame_index,
    const Cull_view                   cull_view,
    const Color_cull_view_parameters& parameters,
    const Gpu_command_key&            key
) -> Cull_view
{
    if (cull_view == Cull_view::none) {
        return Cull_view::none;
    }
    const std::optional<glm::mat4> clip_from_world = get_color_clip_from_world(parameters);
    if (!clip_from_world.has_value()) {
        return Cull_view::none;
    }
    // extract_frustum_planes() returns the clip_z_min plane at 4 and the
    // clip z = 1 plane at 5: the near plane is 4, or 5 with reverse depth.
    const float                    clip_z_min = (parameters.depth_range == erhe::math::Depth_range::zero_to_one) ? 0.0f : -1.0f;
    const std::array<glm::vec4, 6> planes     = erhe::math::extract_frustum_planes(clip_from_world.value(), clip_z_min, 1.0f);
    const glm::vec4&               near_plane = parameters.reverse_depth ? planes[5] : planes[4];
    return draw_list_scene.add_occlusion_view(frame_index, cull_view, near_plane, key, 1);
}

} // namespace erhe::scene_renderer
