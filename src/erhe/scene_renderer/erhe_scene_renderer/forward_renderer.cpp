#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/render_pipeline.hpp"
#include "erhe_graphics/render_pipeline_state.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <iterator>

#include <functional>
#include <unordered_set>

namespace erhe::scene_renderer {

const std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>> Forward_renderer::empty_mesh_spans{};

Forward_renderer::Forward_renderer(
    erhe::graphics::Device& graphics_device,
    Mesh_memory&            mesh_memory,
    Program_interface&      program_interface,
    Shader_variant_cache&   shader_variant_cache,
    Scene_pass_resources&   pass_resources
)
    : m_graphics_device     {graphics_device}
    , m_mesh_memory         {mesh_memory}
    , m_program_interface   {program_interface}
    , m_shader_variant_cache{shader_variant_cache}
    , m_pass_resources      {pass_resources}
    , m_draw_indirect_buffer{graphics_device, program_interface.config.max_draw_count}
    , m_primitive_buffer    {graphics_device, program_interface.primitive_interface}
{
}

Forward_renderer::~Forward_renderer() noexcept = default;

static constexpr std::string_view c_forward_renderer_render{"Forward_renderer::render()"};

namespace {

const char* safe_str(const char* str)
{
    return str != nullptr ? str : "";
}

// The light layer partition the shading variant is selected with: the
// resolved light set's partition carried by the Light_projections (which
// lights got a UBO slot and a shadow layer, see Light_set), so the shader's
// shadow-mapped / non-shadow loop bounds match the UBO slot layout
// Light_buffer::update() writes. Without light projections no light is shaded
// (Light_buffer::update() writes no light data then either).
[[nodiscard]] auto get_light_layer_partition(const Forward_renderer::Base_render_parameters& base) -> Light_layer_partition
{
    if (base.light_projections != nullptr) {
        return base.light_projections->light_partition;
    }
    return Light_layer_partition{};
}

}

namespace {

// The shader-key axes the render phase owns (and LIGHT_SHADING_CLUSTERED,
// copied in apply_render_environment()): Forward_renderer::prepare()
// derives the keys with these zero (Shader_key::derive copies them from the
// environment key and sets none of them itself), and drawing a snapshot sets
// them from the draw's own environment, so the key equals the one a single
// derive with the full environment produced.
constexpr Shader_int c_render_environment_int_axes[] = {
    Shader_int::LIGHT_COUNT_DIRECTIONAL_NOT_SHADOWMAPPED,
    Shader_int::LIGHT_COUNT_DIRECTIONAL_SHADOWMAPPED,
    Shader_int::LIGHT_COUNT_SPOT_NOT_SHADOWMAPPED,
    Shader_int::LIGHT_COUNT_SPOT_SHADOWMAPPED,
    Shader_int::LIGHT_COUNT_POINT_NOT_SHADOWMAPPED,
    Shader_int::LIGHT_COUNT_POINT_SHADOWMAPPED,
    Shader_int::SHADOW_FILTER,
    Shader_int::SHADOW_BIAS,
    Shader_int::SHADOW_TECHNIQUE,
    Shader_int::SHADOW_DEPTH_BITS,
    Shader_int::SHADER_MULTIVIEW_COUNT
};

void apply_render_environment(Shader_key& key, const Shader_key& environment, const Shader_bool_mask force_disable_mask)
{
    for (const Shader_int axis : c_render_environment_int_axes) {
        key.set(axis, environment.get(axis));
    }
    key.set(Shader_bool::LIGHT_SHADING_CLUSTERED, environment.get(Shader_bool::LIGHT_SHADING_CLUSTERED));
    // Scoped to the keys whose shader calls anisotropic_brdf(), as derive()
    // scopes it.
    set_specular_anti_aliasing_axis(key, get_specular_anti_aliasing(environment));
    set_fp16_paths_axis(key, get_fp16_paths(environment));
    // derive() ORs the environment bits in before the pass's forced bits are
    // applied, so a pass that forces USE_DDGI, USE_LIGHTMAP or FLAT_DRAW_COLOR
    // off keeps it off.
    for (const Shader_bool axis : {Shader_bool::USE_DDGI, Shader_bool::USE_LIGHTMAP, Shader_bool::FLAT_DRAW_COLOR, Shader_bool::USE_SHADOW_TINT}) {
        if (environment.get(axis) && ((force_disable_mask & make_shader_bool_mask(axis)) == 0u)) {
            key.set(axis, true);
        }
    }
}

} // anonymous namespace

void Forward_renderer::prepare(const Prepare_parameters& parameters, Render_bucket_snapshot& out) const
{
    ERHE_PROFILE_FUNCTION();

    out.clear();
    out.force_disable_mask = parameters.shader_key_boolean_mask_force_disable;
    out.force_enable_mask  = parameters.shader_key_boolean_mask_force_enable;
    for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : parameters.mesh_spans) {
        if (!meshes.empty()) {
            out.has_meshes = true;
            break;
        }
    }
    if (!out.has_meshes) {
        return;
    }

    // Only SHADER_DEBUG and OVERDRAW of the environment change what
    // derive() produces beyond copying the axes; the render-phase axes are
    // applied when the snapshot is drawn (apply_render_environment()).
    const Shader_key environment_key = make_environment_key(
        Color_pass_environment{
            .shader_debug = parameters.shader_debug,
            .overdraw     = parameters.overdraw
        }
    );

    // Leaf-function scratch (AGENTS.md: function-local thread_local buffers):
    // nothing below re-enters prepare(). The entries hold raw Mesh pointers
    // only while this call runs.
    static thread_local Render_bucket_list s_buckets;
    s_buckets.clear();
    for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : parameters.mesh_spans) {
        bucket_primitives(
            s_buckets,
            parameters.shader_key_boolean_mask_force_enable,
            parameters.shader_key_boolean_mask_force_disable,
            m_mesh_memory,
            environment_key,
            meshes,
            parameters.filter,
            parameters.primitive_mode,
            parameters.blending_mode_policy,
            erhe::primitive::Mesh_variant::optimized,
            parameters.shader_debug_filter
        );
    }

    for (const Render_bucket& bucket : s_buckets.get_buckets()) {
        ERHE_VERIFY(!bucket.entries.empty());
        Prepared_bucket& prepared = out.add_bucket();
        prepared.buffer_set.vertex_input_key = bucket.buffer_set.vertex_input_key;
        prepared.buffer_set.index_buffer     = bucket.buffer_set.index_buffer;
        prepared.buffer_set.vertex_buffers.insert(
            prepared.buffer_set.vertex_buffers.end(),
            bucket.buffer_set.vertex_buffers.begin(),
            bucket.buffer_set.vertex_buffers.end()
        );
        prepared.shader_key           = bucket.shader_key;
        prepared.negative_determinant = bucket.negative_determinant;
        prepared.double_sided         = bucket.double_sided;
        prepared.primitive_mode       = parameters.primitive_mode;
        prepared.first_entry          = out.draw_commands.size();
        prepared.entry_count          = bucket.entries.size();
        m_primitive_buffer.append_records(bucket, parameters.material_source, parameters.primitive_mode, parameters.primitive_settings, out.primitive_records);
        m_draw_indirect_buffer.append_commands(bucket, parameters.primitive_mode, out.draw_commands);
        ERHE_VERIFY(out.draw_commands.size() == prepared.first_entry + prepared.entry_count);
    }
    s_buckets.clear();
}

void Forward_renderer::render(const Render_parameters& parameters)
{
    ERHE_PROFILE_FUNCTION();

    prepare(
        Prepare_parameters{
            .mesh_spans                            = parameters.mesh_spans,
            .material_source                       = parameters.base.material_source,
            .shader_key_boolean_mask_force_enable  = parameters.base.shader_key_boolean_mask_force_enable,
            .shader_key_boolean_mask_force_disable = parameters.base.shader_key_boolean_mask_force_disable,
            .blending_mode_policy                  = parameters.blending_mode_policy,
            .primitive_mode                        = parameters.primitive_mode,
            .primitive_settings                    = parameters.primitive_settings,
            .filter                                = parameters.filter,
            .shader_debug                          = parameters.shader_debug,
            .shader_debug_filter                   = parameters.shader_debug_filter,
            .overdraw                              = parameters.overdraw
        },
        m_immediate_snapshot
    );
    render(
        Draw_parameters{
            .base                   = parameters.base,
            .base_render_pipelines  = parameters.base_render_pipelines,
            .shadow_filter          = parameters.shadow_filter,
            .shadow_bias            = parameters.shadow_bias,
            .shadow_technique       = parameters.shadow_technique,
            .shadow_depth_bits      = parameters.shadow_depth_bits,
            .specular_anti_aliasing = parameters.specular_anti_aliasing,
            .fp16_paths             = parameters.fp16_paths,
            .debug_joint_indices    = parameters.debug_joint_indices,
            .debug_joint_colors     = parameters.debug_joint_colors,
            .debug_target_joint     = parameters.debug_target_joint,
            .shader_stages_override = parameters.shader_stages_override
        },
        m_immediate_snapshot
    );
}

void Forward_renderer::render(const Draw_parameters& parameters, const Render_bucket_snapshot& snapshot)
{
    ERHE_PROFILE_FUNCTION();

    // Same early out as before the bucketing moved to prepare(): no meshes in
    // any span, no pass.
    if (!snapshot.has_meshes) {
        return;
    }

    const Base_render_parameters& base = parameters.base;

    erhe::graphics::Render_command_encoder& render_encoder = base.render_encoder;

    using Ring_buffer_range = erhe::graphics::Ring_buffer_range;

    const Light_layer_partition partition = get_light_layer_partition(base);

    // SHADER_MULTIVIEW_COUNT: 0 for single-view (views.size() == 1),
    // N for multiview (views.size() >= 2). This matches the prewarm
    // convention (multiview_view_counts uses 0u for the single-view
    // bucket) so the runtime get() lookup hits the prewarmed entry.
    const uint32_t shader_multiview_count = (base.views.size() >= 2) ? static_cast<uint32_t>(base.views.size()) : 0u;
    const Shader_key environment_key = make_environment_key(
        Color_pass_environment{
            .light_partition        = partition,
            .shadow_filter          = parameters.shadow_filter,
            .shadow_bias            = parameters.shadow_bias,
            .shadow_technique       = parameters.shadow_technique,
            .shadow_depth_bits      = parameters.shadow_depth_bits,
            .specular_anti_aliasing = parameters.specular_anti_aliasing,
            .fp16_paths             = parameters.fp16_paths,
            .multiview_count        = shader_multiview_count,
            .ddgi_enabled           = has_ddgi(base.indirect_light),
            .lightmap_enabled       = has_lightmap(base.indirect_light),
            .flat_draw_color        = parameters.flat_draw_color,
            .shadow_tint_enabled    = (base.light_projections != nullptr) && base.light_projections->has_shadow_tint()
        }
    );

    // The bucket keys took the pass's force masks in prepare() (bucket_primitives()).
    Scene_pass_resources::Pass_state pass_state = m_pass_resources.begin_pass(
        base,
        parameters.debug_joint_indices,
        parameters.debug_joint_colors,
        parameters.debug_target_joint,
        make_environment_axis_words(environment_key, snapshot.force_enable_mask, snapshot.force_disable_mask)
    );

    const std::size_t                           record_size = m_program_interface.primitive_interface.primitive_struct.get_size_bytes();
    const std::span<const Prepared_bucket> buckets     = snapshot.get_buckets();

    for (auto* render_pipeline_state : parameters.base_render_pipelines) {
        erhe::graphics::Scoped_debug_group pipeline_scope{
            render_encoder.get_command_buffer(),
            render_pipeline_state->data.debug_label
        };

        // Buckets draw in Blending_class order (opaque, alpha tested,
        // translucent), so a pass taking several classes (allow_all) draws
        // every discarding bucket after every opaque one; a pass taking one
        // class walks the list once per class and skips the others.
        for (const erhe::primitive::Blending_class blending_class : erhe::primitive::blending_class_draw_order) {
            for (std::size_t bucket_index = 0, end = buckets.size(); bucket_index < end; ++bucket_index) {
                const Prepared_bucket&    bucket       = buckets[bucket_index];
                if (bucket.shader_key.get_blending_class() != blending_class) {
                    continue;
                }
                const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(bucket.buffer_set.vertex_input_key);

                ERHE_VERIFY(bucket.entry_count > 0);

                Shader_key shader_key = bucket.shader_key;
                apply_render_environment(shader_key, environment_key, snapshot.force_disable_mask);

                const erhe::graphics::Shader_stages* shader_stages = parameters.shader_stages_override;
                if (shader_stages == nullptr) {
                    const erhe::graphics::Reloadable_shader_stages* reloadable_shader_stages = m_shader_variant_cache.get(
                        shader_key,
                        &vertex_input.vertex_format
                    );
                    if (reloadable_shader_stages == nullptr) {
                        log_draw->warn(
                            "No shader variant for bucket {} ({} primitives, {} vertex streams): {}",
                            bucket_index,
                            bucket.entry_count,
                            bucket.buffer_set.vertex_buffers.size(),
                            shader_key.describe()
                        );
                        continue;
                    }
                    shader_stages = &reloadable_shader_stages->shader_stages;
                }

                // TODO Implement other blending modes
                // Mirrored (negative determinant) buckets get the front-face-
                // flipped pipeline variant so face culling keeps the same
                // visible faces as for non-mirrored meshes.
                // The color blend state follows the bucket's blend mode; a base
                // pipeline with a color blend state of its own (the selection
                // stencil mask: color writes disabled) takes precedence
                // (Base_render_pipeline::get_pipeline_for()).
                const erhe::graphics::Color_blend_state* color_blend = (blending_class == erhe::primitive::Blending_class::translucent)
                    ? &erhe::graphics::Color_blend_state::color_blend_premultiplied
                    : &erhe::graphics::Color_blend_state::color_blend_disabled;
                erhe::graphics::Render_pipeline* render_pipeline = render_pipeline_state->get_pipeline_for(
                    base.render_pass->get_descriptor(),
                    color_blend,
                    shader_stages,
                    vertex_input.vertex_input.get(),
                    &vertex_input.vertex_format,
                    bucket.negative_determinant,
                    bucket.double_sided
                );
                if (render_pipeline == nullptr) {
                    log_draw->warn(
                        "No render pipeline for bucket {} ({} primitives, {} vertex streams): {}",
                        bucket_index,
                        bucket.entry_count,
                        bucket.buffer_set.vertex_buffers.size(),
                        shader_key.describe()
                    );
                    continue;
                }

                // A preview (main thread) and the render phase can be here at the same time: no member scratch.
                std::array<char, 160> bucket_label;
                const auto bucket_label_result = fmt::format_to_n(
                    bucket_label.data(),
                    bucket_label.size(),
                    "bucket {}/{} prims={} streams={} shader key {:016x}",
                    bucket_index,
                    buckets.size(),
                    bucket.entry_count,
                    bucket.buffer_set.vertex_buffers.size(),
                    shader_key.get_hash()
                );
                erhe::graphics::Scoped_debug_group bucket_scope{render_encoder.get_command_buffer(), std::string_view{bucket_label.data(), std::min(bucket_label_result.size, bucket_label.size())}};

                base.render_encoder.set_render_pipeline(*render_pipeline);

                erhe::graphics::Buffer* index_buffer = m_mesh_memory.get_index_buffer(bucket.buffer_set.index_buffer);
                render_encoder.set_index_buffer(index_buffer);
                for (std::size_t stream_index = 0; stream_index < bucket.buffer_set.vertex_buffers.size(); ++stream_index) {
                    erhe::graphics::Buffer* vertex_buffer = m_mesh_memory.get_vertex_buffer(bucket.buffer_set.vertex_buffers[stream_index]);
                    render_encoder.set_vertex_buffer(
                        vertex_buffer,
                        0,
                        static_cast<uint32_t>(stream_index)
                    );
                }

                // The records were written against the set this pass binds (D5).
                Ring_buffer_range          primitive_range            = m_primitive_buffer.update(snapshot.get_records(bucket, record_size));
                Draw_indirect_buffer_range draw_indirect_buffer_range = m_draw_indirect_buffer.update(snapshot.get_draw_commands(bucket));
                ERHE_VERIFY(draw_indirect_buffer_range.draw_indirect_count == bucket.entry_count);
                m_primitive_buffer.bind(render_encoder, primitive_range);
                m_draw_indirect_buffer.bind(render_encoder, draw_indirect_buffer_range.range); // Draw indirect buffer is not indexed, this binds the whole buffer

                render_encoder.multi_draw_indexed_primitives_indirect(
                    render_pipeline_state->data.input_assembly.primitive_topology,
                    m_mesh_memory.get_index_format(bucket.buffer_set.index_buffer),
                    draw_indirect_buffer_range.range.get_byte_start_offset_in_buffer(),
                    draw_indirect_buffer_range.draw_indirect_count,
                    sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command)
                );

                primitive_range.release();
                draw_indirect_buffer_range.range.release();
            }
        }
    }

    m_pass_resources.end_pass(pass_state, render_encoder);
}

auto Forward_renderer::get_primitive_pipeline_arguments(
    const erhe::graphics::Render_pass&       render_pass,
    const erhe::graphics::Color_blend_state* color_blend,
    const erhe::graphics::Shader_stages*     shader_stages
) const -> erhe::graphics::Render_pipeline_variant_arguments
{
    const Vertex_input_entry& empty_vertex_input = m_mesh_memory.get_empty_vertex_input();
    return erhe::graphics::Render_pipeline_variant_arguments{
        .render_pass_desc = &render_pass.get_descriptor(),
        .color_blend      = color_blend,
        .shader_stages    = shader_stages,
        .vertex_input     = empty_vertex_input.vertex_input.get(),
        .vertex_format    = &empty_vertex_input.vertex_format
    };
}

void Forward_renderer::draw_primitives(
    const Primitive_render_parameters& parameters,
    const erhe::scene::Light_snapshot* light
)
{
    ERHE_PROFILE_FUNCTION();

    const Base_render_parameters& base = parameters.base;
    erhe::graphics::Render_command_encoder& render_encoder = base.render_encoder;
    render_encoder.set_bind_group_layout(m_program_interface.bind_group_layout.get());

    // Static glyph curve data (grid axis labels); bound unconditionally
    // so the shared bind group is always complete.
    m_pass_resources.get_glyph_buffer().bind(render_encoder);

    using Ring_buffer_range = erhe::graphics::Ring_buffer_range;

    // Already updated for this frame (D6); this pass binds it and resets
    // nothing. Bound after the light buffer's sampled-image binds below, as
    // the heap bind has always been.
    Material_set& material_set = m_pass_resources.resolve_material_source(base.material_source);

    // draw_primitives() is used for both scene-camera passes (composer
    // fullscreen passes with a Render_context camera) and bare full-
    // screen passes that do not source any state from the Camera UBO
    // (BRDF slice preview, depth-visualization window). The latter
    // group has no camera at all, so we skip the camera buffer bind
    // when views is empty -- the descriptor that came in from a prior
    // pass remains in place, and the shader does not read it.
    std::optional<Ring_buffer_range> camera_range;
    if (base.views.size() >= 2) {
        camera_range = m_pass_resources.get_camera_buffer().update_views(
            base.views,
            base.exposure,
            base.grid_parameters,
            base.sky_parameters,
            base.wind_parameters,
            base.frame_number,
            base.reverse_depth,
            base.depth_range,
            base.conventions,
            base.depth_pull
        );
        m_pass_resources.get_camera_buffer().bind(render_encoder, camera_range.value());
    } else if (!base.views.empty()) {
        const Camera_view_input& view = base.views[0];
        ERHE_VERIFY(view.camera != nullptr);
        camera_range = m_pass_resources.get_camera_buffer().update(
            *view.camera,
            view.viewport,
            base.exposure,
            base.grid_parameters,
            base.sky_parameters,
            base.wind_parameters,
            base.frame_number,
            base.reverse_depth,
            base.depth_range,
            base.conventions,
            base.depth_pull
        );
        m_pass_resources.get_camera_buffer().bind(render_encoder, camera_range.value());
    }

    std::optional<Ring_buffer_range> light_control_range{};
    if (light != nullptr) {
        const auto* light_projection_transforms = base.light_projections->get_light_projection_transforms_for_light_id(light->get_id());
        if (light_projection_transforms != nullptr) {
            light_control_range = m_pass_resources.get_light_buffer().update_control(light_projection_transforms->index);
            m_pass_resources.get_light_buffer().bind_control_buffer(render_encoder, light_control_range.value());
        } else {
            //// log_render->warn("Light {} has no light projection transforms", light->name());
        }
    }

    // A fullscreen pass draws no key of the standard shader.
    Light_buffer_ranges light_range = m_pass_resources.update_and_bind_lights(base, Environment_axis_words{});

    material_set.bind(render_encoder);

    const erhe::graphics::Base_render_pipeline_create_info& pipeline = parameters.base_render_pipeline.data;
    erhe::graphics::Scoped_debug_group pass_scope{
        render_encoder.get_command_buffer(),
        pipeline.debug_label
    };

    ERHE_VERIFY(base.render_pass != nullptr);
    erhe::graphics::Render_pipeline* render_pipeline = parameters.base_render_pipeline.get_pipeline_for(
        get_primitive_pipeline_arguments(*base.render_pass, parameters.color_blend, parameters.shader_stages)
    );
    if (render_pipeline != nullptr) {
        render_encoder.set_render_pipeline(*render_pipeline);
        render_encoder.set_viewport_rect  (base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
        render_encoder.set_scissor_rect   (base.viewport.x, base.viewport.y, base.viewport.width, base.viewport.height);
        render_encoder.draw_primitives    (pipeline.input_assembly.primitive_topology, 0, parameters.vertex_count);
    }

    light_range.release();

    if (light_control_range.has_value()) {
        light_control_range.value().release();
    }
    if (camera_range.has_value()) {
        camera_range.value().release();
    }

    // R9: bind / unbind stay per pass.
    material_set.unbind(render_encoder.get_command_buffer());
}

auto Forward_renderer::prewarm_standard_variants(const Prewarm_parameters& parameters) -> std::size_t
{
    ERHE_PROFILE_FUNCTION();

    // Empty multiview_view_counts means "single view" (SHADER_MULTIVIEW_COUNT = 0),
    // which matches the runtime views.size() == 1 single-camera path.
    static constexpr uint32_t single_view_default[] = { 0u };
    const std::span<const uint32_t> view_counts = parameters.multiview_view_counts.empty()
        ? std::span<const uint32_t>{single_view_default}
        : parameters.multiview_view_counts;

    std::size_t pipeline_warmup_count = 0;

    for (erhe::graphics::Base_render_pipeline* render_pipeline_state : parameters.render_pipeline_states) {
        if (render_pipeline_state == nullptr) {
            continue;
        }

        for (const uint32_t view_count : view_counts) {
            // Mirrors the environment_key block in render() above so the
            // per-primitive Shader_key::derive sees the same light counts +
            // multiview width the runtime would.
            const Shader_key environment_key = make_environment_key(
                Color_pass_environment{
                    .light_partition        = parameters.light_partition,
                    .shader_debug           = parameters.shader_debug,
                    .shadow_filter          = parameters.shadow_filter,
                    .shadow_bias            = parameters.shadow_bias,
                    .shadow_technique       = parameters.shadow_technique,
                    .shadow_depth_bits      = parameters.shadow_depth_bits,
                    .specular_anti_aliasing = parameters.specular_anti_aliasing,
                    .fp16_paths             = parameters.fp16_paths,
                    .multiview_count        = view_count,
                    .ddgi_enabled           = parameters.ddgi,
                    .lightmap_enabled       = parameters.lightmap,
                    .flat_draw_color        = parameters.flat_draw_color,
                    .shadow_tint_enabled    = parameters.shadow_tint
                }
            );

            Render_bucket_list buckets;
            for (const auto& meshes : parameters.mesh_spans) {
                bucket_primitives(
                    buckets,
                    parameters.shader_key_force_enable_mask,
                    parameters.shader_key_force_disable_mask,
                    parameters.mesh_memory,
                    environment_key,
                    meshes,
                    parameters.filter,
                    parameters.primitive_mode,
                    parameters.blending_mode_policy,
                    erhe::primitive::Mesh_variant::optimized
                );
            }

            for (const Render_bucket& bucket : buckets.get_buckets()) {
                const Vertex_input_entry& vertex_input = parameters.mesh_memory.get_vertex_input(bucket.buffer_set.vertex_input_key);

                // Phase 1: force shader-module compile (glslang -> SPIR-V ->
                // vkCreateShaderModule) for this variant.
                // request(), not get(): a get() would stamp the entry as drawn this frame.
                const erhe::graphics::Reloadable_shader_stages* reloadable_shader_stages = m_shader_variant_cache.request(
                    bucket.shader_key,
                    &vertex_input.vertex_format,
                    parameters.need
                ).stages;
                if (reloadable_shader_stages == nullptr) {
                    continue;
                }

                if (parameters.warmup_targets.empty()) {
                    continue;
                }

                // Phase 2: populate the driver-level VkPipelineCache for every
                // (Render_pipeline_create_info, bucket-variant-key) tuple whose
                // view_count matches this iteration. Both winding variants are
                // warmed regardless of the bucket's determinant: mirroring a
                // mesh is an interactive editor operation, and warming the
                // flipped sibling avoids a first-mirrored-mesh pipeline-compile
                // hitch (see Base_render_pipeline::get_pipeline_for
                // front_face_flip).
                for (const Warmup_target& target : parameters.warmup_targets) {
                    if (target.view_count != view_count) {
                        continue;
                    }
                    for (const bool front_face_flip : { false, true }) {
                        erhe::graphics::Render_pipeline_create_info ci{
                            .base          = render_pipeline_state->data,
                            .shader_stages = &reloadable_shader_stages->shader_stages,
                            .vertex_input  = vertex_input.vertex_input.get(),
                            .vertex_format = &vertex_input.vertex_format
                        };
                        if (front_face_flip) {
                            ci.base.rasterization = ci.base.rasterization.with_winding_flip();
                        }
                        ci.color_attachment_count    = target.color_attachment_count;
                        ci.color_attachment_formats  = target.color_attachment_formats;
                        ci.depth_attachment_format   = target.depth_attachment_format;
                        ci.stencil_attachment_format = target.stencil_attachment_format;
                        ci.sample_count              = target.sample_count;
                        {
                            ERHE_PROFILE_SCOPE("warmup_render_pipeline");
                            m_graphics_device.warmup_render_pipeline(ci);
                        }
                        ++pipeline_warmup_count;
                    }
                }
            }
        }
    }

    // The extra materials, once per view count rather than per pipeline state.
    const bool has_pipeline_state = std::any_of(
        parameters.render_pipeline_states.begin(),
        parameters.render_pipeline_states.end(),
        [](const erhe::graphics::Base_render_pipeline* state) { return state != nullptr; }
    );
    if (has_pipeline_state && !parameters.extra_materials.empty()) {
        std::vector<Color_pass_environment> environments;
        environments.reserve(view_counts.size());
        for (const uint32_t view_count : view_counts) {
            environments.push_back(
                Color_pass_environment{
                    .light_partition        = parameters.light_partition,
                    .shader_debug           = parameters.shader_debug,
                    .shadow_filter          = parameters.shadow_filter,
                    .shadow_bias            = parameters.shadow_bias,
                    .shadow_technique       = parameters.shadow_technique,
                    .shadow_depth_bits      = parameters.shadow_depth_bits,
                    .specular_anti_aliasing = parameters.specular_anti_aliasing,
                    .fp16_paths             = parameters.fp16_paths,
                    .multiview_count        = view_count,
                    .ddgi_enabled           = parameters.ddgi,
                    .lightmap_enabled       = parameters.lightmap,
                    .flat_draw_color        = parameters.flat_draw_color,
                    .shadow_tint_enabled    = parameters.shadow_tint
                }
            );
        }
        const Shader_bool_force_masks force_masks{
            .enable  = parameters.shader_key_force_enable_mask,
            .disable = parameters.shader_key_force_disable_mask
        };
        prewarm_material_variants(
            Material_prewarm_parameters{
                .materials    = parameters.extra_materials,
                .environments = environments,
                .force_masks  = std::span<const Shader_bool_force_masks>{&force_masks, 1},
                .mesh_memory  = parameters.mesh_memory
            }
        );
    }

    return pipeline_warmup_count;
}

namespace {

class Keyed_format
{
public:
    Shader_key                             key{};
    const erhe::dataformat::Vertex_format* vertex_format{nullptr};
    [[nodiscard]] auto operator==(const Keyed_format& other) const -> bool = default;
};

class Keyed_format_hash
{
public:
    [[nodiscard]] auto operator()(const Keyed_format& value) const noexcept -> std::size_t
    {
        return Shader_key_hash{}(value.key) ^ (std::hash<const void*>{}(value.vertex_format) * 0x9e3779b97f4a7c15ull);
    }
};

// Appends value when it is new.
void add_distinct(std::vector<Keyed_format>& list, std::unordered_set<Keyed_format, Keyed_format_hash>& seen, const Keyed_format& value)
{
    if (seen.insert(value).second) {
        list.push_back(value);
    }
}

} // anonymous namespace

void Forward_renderer::prewarm_material_variants(const Material_prewarm_parameters& parameters)
{
    ERHE_PROFILE_FUNCTION();

    const Mesh_memory& mesh_memory = parameters.mesh_memory;
    // The derive depends on the environment and the material, not on the pass: each pass only adds its force masks.
    std::vector<Keyed_format>                             derived_keys;
    std::unordered_set<Keyed_format, Keyed_format_hash>   derived_seen;
    std::vector<Keyed_format>                             request_keys;
    std::unordered_set<Keyed_format, Keyed_format_hash>   request_seen;
    for (const Color_pass_environment& environment : parameters.environments) {
        const Shader_key environment_key = make_environment_key(environment);
        derived_keys.clear();
        derived_seen.clear();
        // Every Vertex_space (node, skinned, world) over the content and the optimized fallback formats: they can
        // differ in the position encoding and in the attribute gates, so a fill draw of either derives its own key.
        for (const std::shared_ptr<erhe::primitive::Material>& material : parameters.materials) {
            if (!material) {
                continue;
            }
            for (const Vertex_space vertex_space : { Vertex_space::node, Vertex_space::skinned, Vertex_space::world }) {
                const bool has_skin = (vertex_space == Vertex_space::skinned);
                const erhe::dataformat::Vertex_format* const vertex_formats[] = {
                    has_skin ? &mesh_memory.vertex_format_skinned           : &mesh_memory.vertex_format_not_skinned,
                    has_skin ? &mesh_memory.vertex_format_skinned_optimized : &mesh_memory.vertex_format_not_skinned_optimized
                };
                for (const erhe::dataformat::Vertex_format* const vertex_format : vertex_formats) {
                    add_distinct(derived_keys, derived_seen, Keyed_format{.key = environment_key.derive(material.get(), vertex_format, vertex_space, Vertex_motion::rest), .vertex_format = vertex_format});
                }
            }
            // Swaying meshes of the wind vertex format (USE_WIND_VERTEX_STREAM).
            const erhe::dataformat::Vertex_format* const wind_formats[] = {
                &mesh_memory.vertex_format_wind,
                &mesh_memory.vertex_format_wind_optimized
            };
            for (const erhe::dataformat::Vertex_format* const vertex_format : wind_formats) {
                add_distinct(derived_keys, derived_seen, Keyed_format{.key = environment_key.derive(material.get(), vertex_format, Vertex_space::node, Vertex_motion::wind), .vertex_format = vertex_format});
            }
        }
        const Specular_anti_aliasing specular_anti_aliasing = get_specular_anti_aliasing(environment_key);
        const uint32_t               fp16_paths             = get_fp16_paths(environment_key);
        for (const Shader_bool_force_masks& force_masks : parameters.force_masks) {
            for (const Keyed_format& derived : derived_keys) {
                Keyed_format value = derived;
                apply_shader_bool_force_masks(value.key, force_masks.enable, force_masks.disable);
                // After the force masks, as the draw path applies it.
                set_specular_anti_aliasing_axis(value.key, specular_anti_aliasing);
                set_fp16_paths_axis(value.key, fp16_paths);
                add_distinct(request_keys, request_seen, value);
            }
        }
    }
    for (const Keyed_format& value : request_keys) {
        static_cast<void>(m_shader_variant_cache.request(value.key, value.vertex_format, Shader_variant_need::library));
    }
}

} // namespace erhe::scene_renderer
