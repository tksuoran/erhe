#include "erhe_scene_renderer/shadow_renderer.hpp"
#include "erhe_scene_renderer/render_pipeline_batch.hpp"
#include "erhe_scene_renderer/draw_list_renderer.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_scene_renderer/program_interface.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_scene_renderer/shader_variant_cache.hpp"

#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/scoped_debug_group.hpp"
#include "erhe_graphics/scoped_gpu_zone.hpp"
#include "erhe_graphics/shader_stages.hpp"
#include "erhe_graphics/state/vertex_input_state.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_graphics/texture_heap.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <optional>

namespace erhe::scene_renderer {

using erhe::graphics::Render_pass;
using erhe::graphics::Texture;

using erhe::graphics::Vertex_input_state;
using erhe::graphics::Input_assembly_state;
using erhe::graphics::Rasterization_state;
using erhe::graphics::Depth_stencil_state;
using erhe::graphics::Color_blend_state;

static constexpr std::string_view c_shadow_renderer_initialize_component{"Shadow_renderer::initialize_component()"};

namespace {

// Cube face look / up vectors in Vulkan cube-face order (+X, -X, +Y, -Y,
// +Z, -Z), matching the layer order the point cube pass writes and the
// direction-based samplerCubeArray lookup in the forward pass. These match
// the GL/forge cube up-vectors.
constexpr std::array<glm::vec3, 6> c_cube_look{
    glm::vec3{ 1.0f,  0.0f,  0.0f}, glm::vec3{-1.0f,  0.0f,  0.0f},
    glm::vec3{ 0.0f,  1.0f,  0.0f}, glm::vec3{ 0.0f, -1.0f,  0.0f},
    glm::vec3{ 0.0f,  0.0f,  1.0f}, glm::vec3{ 0.0f,  0.0f, -1.0f}
};
constexpr std::array<glm::vec3, 6> c_cube_up{
    glm::vec3{ 0.0f, -1.0f,  0.0f}, glm::vec3{ 0.0f, -1.0f,  0.0f},
    glm::vec3{ 0.0f,  0.0f,  1.0f}, glm::vec3{ 0.0f,  0.0f, -1.0f},
    glm::vec3{ 0.0f, -1.0f,  0.0f}, glm::vec3{ 0.0f, -1.0f,  0.0f}
};

// The pose of one point light cube face: the camera the face's camera block
// is written from. The faces look along the world axes, so face f's culling
// view is the octant Draw_list_scene::add_point_light_cull_views() tests.
[[nodiscard]] auto make_cube_face_transform(const glm::vec3& light_pos, const int face) -> erhe::scene::Trs_transform
{
    const glm::mat4 world_from_face = erhe::math::create_look_at(
        light_pos,                                                 // eye
        light_pos + c_cube_look[static_cast<std::size_t>(face)],   // center
        c_cube_up[static_cast<std::size_t>(face)]                  // up
    );
    return erhe::scene::Trs_transform{world_from_face, glm::inverse(world_from_face)};
}

// Cube-shadow caster coordinate conventions. Unlike a 2D color target or
// the 2D shadow map (which is sampled through a texture_from_world matrix
// that absorbs the flip via Light::get_texture_from_clip), a cube face is
// sampled by raw direction through the API's FIXED cube-map (s,t)
// convention, which is vertically inverted relative to the framebuffer
// row order. So the stored face must be physically oriented to match it:
// the cube caster needs its clip-space Y flipped OPPOSITE to the screen
// pass. erhe's framebuffer y-flip is the framebuffer_origin compensation
// (a negative-height viewport on top_left backends, none on bottom_left
// GL). We express the cube's counter-flip the same convention-driven way
// get_texture_from_clip does -- derived from framebuffer_origin, via
// clip_space_y_flip: on a top_left framebuffer the projection y-negate
// cancels the viewport flip (net GL-native orientation == the cube
// convention); on bottom_left GL nothing is flipped. This is the one
// legitimate use of clip_space_y_flip (disabled device-wide otherwise).
[[nodiscard]] auto make_cube_conventions(const erhe::math::Coordinate_conventions& conventions) -> erhe::math::Coordinate_conventions
{
    erhe::math::Coordinate_conventions cube_conventions = conventions;
    cube_conventions.clip_space_y_flip =
        (conventions.framebuffer_origin == erhe::math::Framebuffer_origin::top_left)
            ? erhe::math::Clip_space_y_flip::enabled
            : erhe::math::Clip_space_y_flip::disabled;
    return cube_conventions;
}

// True when every primitive of the mesh is unlit (KHR_materials_unlit), i.e.
// the mesh contributes no caster to the shadow pass once unlit primitives are
// excluded. A mesh with a mix of lit and unlit primitives still casts, and
// keeps its whole (conservative) AABB in the frustum fit.
[[nodiscard]] auto is_fully_unlit(const erhe::scene::Mesh& mesh) -> bool
{
    const std::vector<erhe::scene::Mesh_primitive>& primitives = mesh.get_primitives();
    if (primitives.empty()) {
        return false;
    }
    for (const erhe::scene::Mesh_primitive& mesh_primitive : primitives) {
        const erhe::primitive::Material* material = mesh_primitive.material.get();
        if ((material == nullptr) || (material->get_bxdf_model() != erhe::primitive::Bxdf_model::unlit)) {
            return false;
        }
    }
    return true;
}

// The draw-list statistics of one shadow pass, into the slot the pass
// renders (a slot already holding a cube face's statistics sums).
// The second draw of a pass (the tint casters) added to its first.
void add_draw_statistics(Draw_statistics& total, const Draw_statistics& draw)
{
    total.draw_list_count += draw.draw_list_count;
    total.entry_count     += draw.entry_count;
    total.draw_call_count += draw.draw_call_count;
    total.culled_count    += draw.culled_count;
    total.lod_counts.add(draw.lod_counts);
    total.gpu_generated = total.gpu_generated || draw.gpu_generated;
    total.wind_casters  = total.wind_casters  || draw.wind_casters;
}

void accumulate_pass_statistics(Shadow_draw_statistics* statistics, std::vector<Draw_statistics>& slots, const std::size_t slot, const Draw_statistics& pass)
{
    if (statistics == nullptr) {
        return;
    }
    if (slots.size() <= slot) {
        slots.resize(slot + 1);
    }
    Draw_statistics& entry = slots[slot];
    entry.draw_list_count += pass.draw_list_count;
    entry.entry_count     += pass.entry_count;
    entry.draw_call_count += pass.draw_call_count;
    entry.culled_count    += pass.culled_count;
    statistics->total.draw_list_count += pass.draw_list_count;
    statistics->total.entry_count     += pass.entry_count;
    statistics->total.draw_call_count += pass.draw_call_count;
    statistics->total.culled_count    += pass.culled_count;
}

// The draw-list statistics of one point cube face, into its own slot (the
// cube's slot and the total are accumulate_pass_statistics()'s).
void record_face_statistics(Shadow_draw_statistics* statistics, const std::size_t face_slot, const Draw_statistics& face)
{
    if (statistics == nullptr) {
        return;
    }
    if (statistics->point_cube_faces.size() <= face_slot) {
        statistics->point_cube_faces.resize(face_slot + 1);
    }
    statistics->point_cube_faces[face_slot] = face;
}

}

void Shadow_draw_statistics::clear()
{
    shadow_map_2d.clear();
    point_cubes.clear();
    point_cube_faces.clear();
    point_cube_skipped_faces.clear();
    total = Draw_statistics{};
    shadow_map_2d_cached.clear();
    point_cube_cached_faces.clear();
    cached_pass_count = 0;
    shadow_map_2d_draw_counts.clear();
    point_cube_face_draw_counts.clear();
    gpu_counts_frame_index.reset();
}

void Shadow_map_cache::clear()
{
    m_usable = false;
    m_passes_2d.clear();
    m_cube_faces.clear();
}

void Shadow_map_cache::begin_frame(
    const Configuration&                         configuration,
    const std::span<const erhe::scene::Layer_id> layers,
    const Draw_list_content_changes&             content,
    const erhe::Item_filter&                     filter,
    const Wind_parameters&                       wind
)
{
    const bool same_layers = std::equal(layers.begin(), layers.end(), m_layers.begin(), m_layers.end());
    bool forget_all = !m_usable || !(configuration == m_configuration) || !same_layers;
    // A zero wind velocity leaves every caster at rest, whatever the time.
    const bool      still_air = (wind.wind.x == 0.0f) && (wind.wind.y == 0.0f) && (wind.wind.z == 0.0f);
    Wind_parameters effective_wind{};
    if (!still_air) {
        effective_wind = wind;
    }
    const bool wind_moved = !(effective_wind == m_wind);
    if (!forget_all && wind_moved) {
        forget_wind_casters(m_passes_2d);
        forget_wind_casters(m_cube_faces);
    }
    if (!forget_all && (content.serial != m_content_serial)) {
        // The passes hold the content of m_content_serial: the published
        // changes describe the step from base_serial only. A frame this
        // cache did not see leaves a gap whose changes are unknown.
        if (
            (content.base_serial != m_content_serial) ||
            content.unbounded ||
            (content.changed_bounds == nullptr) ||
            (content.flag_changed_bounds == nullptr) ||
            (content.skinned_changed_bounds == nullptr)
        ) {
            forget_all = true;
        } else {
            forget_reached(m_passes_2d,  *content.changed_bounds,         Entry_culling::culled);
            forget_reached(m_cube_faces, *content.changed_bounds,         Entry_culling::culled);
            forget_reached(m_passes_2d,  *content.skinned_changed_bounds, Entry_culling::unculled);
            forget_reached(m_cube_faces, *content.skinned_changed_bounds, Entry_culling::unculled);
            // A flags change alters a pass only through the caster filter
            // (the shadow shaders read no flag-dependent record field): an
            // entry the filter accepts (or rejects) before and after draws
            // the same.
            const Draw_list_bounds& flag_bounds = *content.flag_changed_bounds;
            const std::size_t       flag_count  = flag_bounds.extent_x.size();
            ERHE_VERIFY((content.flag_changed_old_bits.size() == flag_count) && (content.flag_changed_new_bits.size() == flag_count));
            m_filtered_flag_changes.resize(0);
            for (std::size_t i = 0; i < flag_count; ++i) {
                if (filter(content.flag_changed_old_bits[i]) == filter(content.flag_changed_new_bits[i])) {
                    continue;
                }
                const std::size_t n = m_filtered_flag_changes.extent_x.size();
                m_filtered_flag_changes.resize(n + 1);
                m_filtered_flag_changes.center_x[n] = flag_bounds.center_x[i];
                m_filtered_flag_changes.center_y[n] = flag_bounds.center_y[i];
                m_filtered_flag_changes.center_z[n] = flag_bounds.center_z[i];
                m_filtered_flag_changes.extent_x[n] = flag_bounds.extent_x[i];
                m_filtered_flag_changes.extent_y[n] = flag_bounds.extent_y[i];
                m_filtered_flag_changes.extent_z[n] = flag_bounds.extent_z[i];
            }
            forget_reached(m_passes_2d,  m_filtered_flag_changes, Entry_culling::culled);
            forget_reached(m_cube_faces, m_filtered_flag_changes, Entry_culling::culled);
        }
    }
    if (forget_all) {
        // (clear() keeps the vectors' capacity.)
        m_passes_2d.clear();
        m_cube_faces.clear();
    }
    m_configuration  = configuration;
    m_content_serial = content.serial;
    m_wind           = effective_wind;
    if (!same_layers) {
        m_layers.assign(layers.begin(), layers.end());
    }
    m_usable = true;
}

void Shadow_map_cache::forget_wind_casters(std::vector<Pass>& passes)
{
    for (Pass& pass : passes) {
        if (pass.wind_casters) {
            pass.valid = false;
        }
    }
}

void Shadow_map_cache::forget_reached(std::vector<Pass>& passes, const Draw_list_bounds& changed_bounds, const Entry_culling entry_culling)
{
    if (changed_bounds.extent_x.empty()) {
        return;
    }
    // A changed entry whose old and new bounds both miss a pass's view was
    // culled from the pass before and after the change. An unculled entry
    // (skinned) is drawn into every pass, and what of it lands in the map is
    // what the pass's clip volume holds: the planes of a 2D pass are its clip
    // volume (a depth-clamped pass's side planes are), and a cube face's is
    // inside its octant and inside the sphere through its far corners
    // (radius range * sqrt(3): the face frustum's far plane is at the range,
    // its far corners beyond it), with a margin for rounding.
    for (Pass& pass : passes) {
        if (!pass.valid) {
            continue;
        }
        bool reached = false;
        if ((entry_culling == Entry_culling::unculled) && (pass.view.kind == Cull_view_kind::cube_face)) {
            Cull_view_tests octant = pass.view;
            // sqrt(3): the distance from a face frustum's apex to its far
            // corners in units of its far plane distance (the range); the
            // 0.1 % margin covers the rounding of the face projection.
            constexpr float far_corner_radius_scale = 1.7320508f * 1.001f;
            octant.sphere.radius = pass.view.sphere.radius * far_corner_radius_scale;
            reached = cull_lanes::reaches_view(octant, changed_bounds, m_reach_scratch);
        } else {
            reached = cull_lanes::reaches_view(pass.view, changed_bounds, m_reach_scratch);
        }
        if (reached) {
            pass.valid = false;
        }
    }
}

auto Shadow_map_cache::is_kept(
    const std::vector<Pass>& passes,
    const std::size_t        index,
    const std::size_t        light_id,
    const glm::mat4&         clip_from_world,
    const Cull_view_tests&   view,
    const Lod_column_change  lod_change,
    const uint64_t           frame_index
) const -> bool
{
    if (!m_usable || (index >= passes.size())) {
        return false;
    }
    const Pass& pass = passes[index];
    if (!pass.valid || (pass.light_id != light_id) || (pass.clip_from_world != clip_from_world) || !pass.view.is_same(view)) {
        return false;
    }
    // The levels (doc/plans/lod_gpu_selection.md section 4): the template
    // range while the view has no column; the column's levels while they
    // did not change since the frame the map holds, which must be the
    // frame right before (a frame without this test leaves them unknown).
    switch (lod_change) {
        case Lod_column_change::none:      return pass.levels == Pass_levels::template_range;
        case Lod_column_change::unchanged: return (pass.levels == Pass_levels::selected) && ((pass.lod_frame_index + 1) == frame_index);
        case Lod_column_change::changed:   return false;
        default:                           return false;
    }
}

void Shadow_map_cache::keep(std::vector<Pass>& passes, const std::size_t index, const uint64_t frame_index)
{
    ERHE_VERIFY(index < passes.size());
    passes[index].lod_frame_index = frame_index;
}

void Shadow_map_cache::store(
    std::vector<Pass>&       passes,
    const std::size_t        index,
    const std::size_t        light_id,
    const glm::mat4&         clip_from_world,
    const Cull_view_tests&   view,
    const Lod_column_change  lod_change,
    const uint64_t           frame_index,
    const Pass_wind          pass_wind,
    const Pass_extra_casters pass_extra_casters
)
{
    if (!m_usable) {
        return;
    }
    if (passes.size() <= index) {
        passes.resize(index + 1);
    }
    passes[index] = Pass{
        .light_id        = light_id,
        .clip_from_world = clip_from_world,
        .view            = view,
        .levels          = (lod_change == Lod_column_change::none) ? Pass_levels::template_range : Pass_levels::selected,
        .lod_frame_index = frame_index,
        .valid           = (pass_extra_casters == Pass_extra_casters::complete),
        .wind_casters    = (pass_wind == Pass_wind::wind_casters)
    };
}

void Shadow_map_cache::count_drawn(std::vector<uint32_t>& draw_counts, const std::size_t index)
{
    if (draw_counts.size() <= index) {
        draw_counts.resize(index + 1, uint32_t{0});
    }
    ++draw_counts[index];
}

namespace {

void mark_cached(std::vector<uint8_t>& flags, const std::size_t slot, const uint8_t bits)
{
    if (flags.size() <= slot) {
        flags.resize(slot + 1, uint8_t{0});
    }
    flags[slot] |= bits;
}

} // anonymous namespace

namespace {

[[nodiscard]] auto is_same_format(const erhe::graphics::Render_pass_format& lhs, const erhe::graphics::Render_pass_format& rhs) -> bool
{
    return
        (lhs.color_attachment_count    == rhs.color_attachment_count) &&
        (lhs.color_attachment_formats  == rhs.color_attachment_formats) &&
        (lhs.depth_attachment_format   == rhs.depth_attachment_format) &&
        (lhs.stencil_attachment_format == rhs.stencil_attachment_format) &&
        (lhs.sample_count              == rhs.sample_count) &&
        (lhs.view_mask                 == rhs.view_mask) &&
        (lhs.fragment_density_map      == rhs.fragment_density_map);
}

}

class Shadow_renderer::Requested_selection
{
public:
    Shadow_pipeline_selection          selection;
    erhe::graphics::Render_pass_format format;
};

namespace {

[[nodiscard]] auto is_same_request(
    const Shadow_pipeline_selection&          other,
    const erhe::graphics::Render_pass_format& other_format,
    const Shadow_pipeline_selection&          selection,
    const erhe::graphics::Render_pass_format& format
) -> bool
{
    return
        (other.base_render_pipeline    == selection.base_render_pipeline) &&
        (other.color_blend             == selection.color_blend) &&
        (other.color_blend_attachments == selection.color_blend_attachments) &&
        std::ranges::equal(other.layers, selection.layers) &&
        (other.sub_variant             == selection.sub_variant) &&
        (other.winding                 == selection.winding) &&
        is_same_format(other_format, format);
}

}

class Shadow_renderer::Pass_selections
{
public:
    Shadow_pipeline_selection occluder;
    Shadow_pipeline_selection tint;
    bool                      draw_tint{false};
};

Shadow_renderer::Shadow_renderer(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    Mesh_memory&                    mesh_memory,
    Program_interface&              program_interface,
    Shader_variant_cache&           shader_variant_cache
)
    : m_graphics_device{graphics_device}
    , m_mesh_memory{mesh_memory}
    , m_shader_variant_cache{shader_variant_cache}
    , m_empty_fragment_outputs{}
    , m_bind_group_layout{program_interface.bind_group_layout.get()}
    , m_y_flip{graphics_device.get_info().coordinate_conventions.clip_space_y_flip == erhe::math::Clip_space_y_flip::enabled}
    , m_vertex_input        {graphics_device}
    , m_draw_indirect_buffer{graphics_device, program_interface.config.max_draw_count}
    , m_joint_buffer        {graphics_device, program_interface.joint_interface}
    , m_light_buffer        {graphics_device, init_command_buffer, program_interface.light_interface}
    , m_camera_buffer       {graphics_device, program_interface.camera_interface}
    , m_primitive_buffer    {graphics_device, program_interface.primitive_interface}
{
    // The receivers' caster vertex snap bound assumes the rasterizer snaps
    // vertices to a 2^-8 sub-pixel grid (doc/erhe/shadows.md "Tap offsets",
    // the 1/256 caster_snap_texels of erhe_light.glsl and
    // get_spot_distance_min_resolution()). Vulkan guarantees only 4 bits and
    // the measured margin of the bound is 2x, so a device below 8 bits can
    // show acne on grazing receivers with the hard filter: say so loudly.
    constexpr int assumed_sub_pixel_precision_bits = 8;
    const int sub_pixel_precision_bits = graphics_device.get_info().sub_pixel_precision_bits;
    if (sub_pixel_precision_bits == 0) {
        log_shadow_renderer->warn(
            "Shadow_renderer: the device does not report its rasterizer sub-pixel precision; the shadow caster vertex snap bound assumes {} bits",
            assumed_sub_pixel_precision_bits
        );
    } else if (sub_pixel_precision_bits < assumed_sub_pixel_precision_bits) {
        log_shadow_renderer->error(
            "Shadow_renderer: the device rasterizes with {} sub-pixel bits, fewer than the {} the shadow caster vertex snap bound assumes"
            " (the 1/256 caster_snap_texels of erhe_light.glsl): shadow receivers can show acne on grazing surfaces, most visibly with the hard filter",
            sub_pixel_precision_bits,
            assumed_sub_pixel_precision_bits
        );
    } else {
        log_shadow_renderer->info(
            "Shadow_renderer: device sub-pixel precision {} bits (the shadow caster vertex snap bound assumes {})",
            sub_pixel_precision_bits,
            assumed_sub_pixel_precision_bits
        );
    }

    // Build one shadow caster pipeline per Shadow_cull_mode, plus a depth-clamp
    // sibling for each. Cull back (the default; front faces write depth) lets
    // single-sided geometry cast shadows from the lit side; cull front (back
    // faces only) leaks light where a caster touches a receiver, its back
    // face meeting the receiver at the contact; cull none rasterizes both
    // sides (the Shadow_cull_mode comment in shadow_renderer.hpp). Light
    // projections use the same device coordinate conventions as viewport
    // passes, so the same y-flip winding compensation applies. Depth bias is
    // enabled so the magnitudes (App_settings preset) can be applied per pass
    // via encoder.set_depth_bias(). The depth-clamp variants differ ONLY in
    // depth clamping (Shadow_frustum_fit_settings::depth_clamp), not culling.
    const bool reverse_depth = graphics_device.get_reverse_depth();
    auto build_pipeline = [&](const char* label, const Rasterization_state& rasterization) -> erhe::graphics::Base_render_pipeline {
        return erhe::graphics::Base_render_pipeline{
            m_graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label       = erhe::utility::Debug_label{label},
                .input_assembly    = Input_assembly_state::triangle,
                .rasterization     = rasterization.with_depth_bias().with_winding_flip_if(m_y_flip),
                .depth_stencil     = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth),
                .bind_group_layout = m_bind_group_layout,
                // GPU-generated shadow commands are drawn as prepared count
                // draws (Draw_list_scene::draw_list_gpu_chunks()).
                .indirect_count_draws = erhe::graphics::Indirect_count_draw_support::enabled
            }
        };
    };

    using Cull = Shadow_cull_mode;
    m_pipelines[static_cast<std::size_t>(Cull::cull_front)] = build_pipeline("Shadow Renderer Cull Front", Rasterization_state::cull_mode_front_ccw);
    m_pipelines[static_cast<std::size_t>(Cull::cull_back )] = build_pipeline("Shadow Renderer Cull Back",  Rasterization_state::cull_mode_back_ccw );
    m_pipelines[static_cast<std::size_t>(Cull::cull_none )] = build_pipeline("Shadow Renderer Cull None",  Rasterization_state::cull_mode_none     );
    m_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_front)] = build_pipeline("Shadow Renderer Cull Front Depth Clamp", Rasterization_state::cull_mode_front_ccw_depth_clamp);
    m_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_back )] = build_pipeline("Shadow Renderer Cull Back Depth Clamp",  Rasterization_state::cull_mode_back_ccw_depth_clamp );
    m_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_none )] = build_pipeline("Shadow Renderer Cull None Depth Clamp",  Rasterization_state::cull_mode_none_depth_clamp     );

    // Tint casters: tested against the occluders' depth, writing none.
    erhe::graphics::Depth_stencil_state tint_depth_stencil = Depth_stencil_state::depth_test_enabled_stencil_test_disabled(reverse_depth);
    tint_depth_stencil.depth_write_enable = false;
    auto build_tint_pipeline = [&](const char* label, const Rasterization_state& rasterization) -> erhe::graphics::Base_render_pipeline {
        return erhe::graphics::Base_render_pipeline{
            m_graphics_device,
            erhe::graphics::Base_render_pipeline_create_info{
                .debug_label          = erhe::utility::Debug_label{label},
                .input_assembly       = Input_assembly_state::triangle,
                .rasterization        = rasterization.with_depth_bias().with_winding_flip_if(m_y_flip),
                .depth_stencil        = tint_depth_stencil,
                .bind_group_layout    = m_bind_group_layout,
                .indirect_count_draws = erhe::graphics::Indirect_count_draw_support::enabled
            }
        };
    };
    m_tint_pipelines[static_cast<std::size_t>(Cull::cull_front)] = build_tint_pipeline("Shadow Tint Cull Front", Rasterization_state::cull_mode_front_ccw);
    m_tint_pipelines[static_cast<std::size_t>(Cull::cull_back )] = build_tint_pipeline("Shadow Tint Cull Back",  Rasterization_state::cull_mode_back_ccw );
    m_tint_pipelines[static_cast<std::size_t>(Cull::cull_none )] = build_tint_pipeline("Shadow Tint Cull None",  Rasterization_state::cull_mode_none     );
    m_tint_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_front)] = build_tint_pipeline("Shadow Tint Cull Front Depth Clamp", Rasterization_state::cull_mode_front_ccw_depth_clamp);
    m_tint_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_back )] = build_tint_pipeline("Shadow Tint Cull Back Depth Clamp",  Rasterization_state::cull_mode_back_ccw_depth_clamp );
    m_tint_pipelines_depth_clamp[static_cast<std::size_t>(Cull::cull_none )] = build_tint_pipeline("Shadow Tint Cull None Depth Clamp",  Rasterization_state::cull_mode_none_depth_clamp     );
}

Shadow_renderer::~Shadow_renderer() noexcept = default;

void Shadow_renderer::prepare(const Prepare_parameters& parameters, Render_bucket_snapshot& out) const
{
    ERHE_PROFILE_FUNCTION();

    out.clear();
    for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : parameters.mesh_spans) {
        if (!meshes.empty()) {
            out.has_meshes = true;
            break;
        }
    }

    const erhe::primitive::Primitive_mode primitive_mode{erhe::primitive::Primitive_mode::polygon_fill};
    const Shader_key environment_key{};
    // The pass variant bits (depth-only / distance / cube) are ORed into the
    // prepared keys per pass by draw_shadow_casters(); ORing one mask into
    // every key does not change how bucket_primitives() partitions.
    const Shader_bool_mask boolean_mask_force_enable  = 0;
    const Shader_bool_mask boolean_mask_force_disable = 0; // TODO

    // Leaf-function scratch (AGENTS.md): the entries hold raw Mesh pointers
    // only while this call runs.
    static thread_local Render_bucket_list s_buckets;
    // Occluders, then (with tint maps) the tint casters, each bucket marked
    // for the draw of the pass that takes it.
    const bool tint = (parameters.shadow_tint == Shadow_tint::enabled);
    const Shadow_caster_class caster_classes[] = { Shadow_caster_class::occluder, Shadow_caster_class::tint };
    for (const Shadow_caster_class caster_class : caster_classes) {
        if ((caster_class == Shadow_caster_class::tint) && !tint) {
            continue;
        }
        const Blending_mode_policy policy = !tint
            ? Blending_mode_policy::opaque_primitives_only
            : (caster_class == Shadow_caster_class::occluder)
                ? Blending_mode_policy::shadow_occluder_primitives_only
                : Blending_mode_policy::shadow_tint_primitives_only;
        s_buckets.clear();
        for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : parameters.mesh_spans) {
            bucket_primitives(
                s_buckets,
                boolean_mask_force_enable,
                boolean_mask_force_disable,
                m_mesh_memory,
                environment_key,
                meshes,
                parameters.caster_filter,
                primitive_mode,
                policy,
                erhe::primitive::Mesh_variant::optimized,
                {}, // no shader debug filter
                parameters.exclude_unlit_casters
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
            prepared.primitive_mode       = primitive_mode;
            prepared.shadow_caster_class  = caster_class;
            prepared.first_entry          = out.draw_commands.size();
            prepared.entry_count          = bucket.entries.size();
            // The records name slots in the set the shadow pass binds (D5).
            m_primitive_buffer.append_records(bucket, parameters.material_source, primitive_mode, Primitive_interface_settings{}, out.primitive_records);
            m_draw_indirect_buffer.append_commands(bucket, primitive_mode, out.draw_commands);
            ERHE_VERIFY(out.draw_commands.size() == prepared.first_entry + prepared.entry_count);
        }
    }
    s_buckets.clear();
}

void Shadow_renderer::draw_shadow_casters(
    erhe::graphics::Command_buffer&          command_buffer,
    erhe::graphics::Render_command_encoder&  encoder,
    erhe::graphics::Base_render_pipeline&    base_pipeline,
    const erhe::graphics::Render_pass&       render_pass,
    const erhe::graphics::Color_blend_state* color_blend,
    const erhe::graphics::Color_blend_attachments* const color_blend_attachments,
    const Render_bucket_snapshot&            casters,
    const Shadow_caster_class                caster_class,
    const Shader_bool_mask                   boolean_mask_force_enable,
    const Shadow_pass_winding                winding
)
{
    using Ring_buffer_range          = erhe::graphics::Ring_buffer_range;
    using Draw_indirect_buffer_range = erhe::scene_renderer::Draw_indirect_buffer_range;

    const std::span<const Prepared_bucket> buckets     = casters.get_buckets();
    const std::size_t                      record_size = m_primitive_buffer.get_record_size();

    for (std::size_t bucket_index = 0, end = buckets.size(); bucket_index < end; ++bucket_index) {
        const Prepared_bucket& bucket = buckets[bucket_index];
        if (bucket.shadow_caster_class != caster_class) {
            continue;
        }
        m_bucket_label.clear();
        fmt::format_to(
            std::back_inserter(m_bucket_label),
            "shadow bucket {}/{} entries={} streams={}",
            bucket_index + 1,
            buckets.size(),
            bucket.entry_count,
            bucket.buffer_set.vertex_buffers.size()
        );
        erhe::graphics::Scoped_debug_group bucket_scope{command_buffer, std::string_view{m_bucket_label}};

        // The pass's variant bits, applied as bucket_primitives() applied
        // forced bits after deriving the key.
        Shader_key shader_key = bucket.shader_key;
        shader_key.bool_mask |= boolean_mask_force_enable;

        const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(bucket.buffer_set.vertex_input_key);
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
        // Mirrored (negative determinant) buckets get the front-face-flipped
        // variant so the active cull mode removes the same side (relative to
        // the light) as for non-mirrored casters. Double-sided buckets write
        // both faces, whichever side faces the light.
        erhe::graphics::Render_pipeline* render_pipeline = base_pipeline.get_pipeline_for(
            render_pass.get_descriptor(),
            color_blend,
            &reloadable_shader_stages->shader_stages,
            vertex_input.vertex_input.get(),
            &vertex_input.vertex_format,
            bucket.negative_determinant != (winding == Shadow_pass_winding::reversed),
            bucket.double_sided,
            erhe::graphics::Indirect_count_draw_support::disabled,
            color_blend_attachments
        );
        if (render_pipeline == nullptr) {
            log_draw->warn("No render pipeline");
            continue;
        }
        // Bind the pipeline before the index/vertex buffers: switching the
        // pipeline switches the GL VAO, and the element array buffer
        // binding is VAO-local.
        encoder.set_render_pipeline(*render_pipeline);

        erhe::graphics::Buffer* index_buffer = m_mesh_memory.get_index_buffer(bucket.buffer_set.index_buffer);
        encoder.set_index_buffer(index_buffer);
        for (std::size_t stream_index = 0; stream_index < bucket.buffer_set.vertex_buffers.size(); ++stream_index) {
            erhe::graphics::Buffer* vertex_buffer = m_mesh_memory.get_vertex_buffer(bucket.buffer_set.vertex_buffers[stream_index]);
            encoder.set_vertex_buffer(
                vertex_buffer,
                0,
                static_cast<uint32_t>(stream_index)
            );
        }

        ERHE_VERIFY(bucket.entry_count > 0);
        Ring_buffer_range          primitive_range            = m_primitive_buffer.update(casters.get_records(bucket, record_size));
        Draw_indirect_buffer_range draw_indirect_buffer_range = m_draw_indirect_buffer.update(casters.get_draw_commands(bucket));
        ERHE_VERIFY(bucket.entry_count == draw_indirect_buffer_range.draw_indirect_count);

        m_primitive_buffer.bind(encoder, primitive_range);
        m_draw_indirect_buffer.bind(encoder, draw_indirect_buffer_range.range);

        encoder.multi_draw_indexed_primitives_indirect(
            base_pipeline.data.input_assembly.primitive_topology,
            m_mesh_memory.get_index_format(bucket.buffer_set.index_buffer),
            draw_indirect_buffer_range.range.get_byte_start_offset_in_buffer(),
            draw_indirect_buffer_range.draw_indirect_count,
            sizeof(erhe::graphics::Draw_indexed_primitives_indirect_command)
        );

        primitive_range.release();
        draw_indirect_buffer_range.range.release();
    }
}

namespace {

// The per-attachment blend states of a pass with tint maps
// (doc/erhe/shadows.md "Transparent shadows", "Pass"). occluder is null
// when the occluders' single state already fits.
class Tint_pass_blend
{
public:
    const erhe::graphics::Color_blend_attachments* occluder{nullptr};
    const erhe::graphics::Color_blend_attachments* tint    {nullptr};
};

enum class Tint_depth_nearest : uint8_t
{
    minimum, // forward depth, distances
    maximum  // reverse depth
};

// Whether the pass has the technique's own color map (the distance map, a
// cube face) as attachment 0, before the tint maps.
enum class Tint_pass_map : uint8_t
{
    none,
    present
};

[[nodiscard]] auto get_tint_pass_blend(const Tint_pass_map pass_map, const Tint_depth_nearest nearest) -> Tint_pass_blend
{
    const bool has_map_attachment = (pass_map == Tint_pass_map::present);
    using erhe::graphics::Blend_equation_mode;
    using erhe::graphics::Blending_factor;
    using erhe::graphics::Color_blend_attachments;
    using erhe::graphics::Color_blend_state;
    static const Color_blend_state multiply{
        .enabled = true,
        .rgb     = {.equation_mode = Blend_equation_mode::func_add, .source_factor = Blending_factor::zero, .destination_factor = Blending_factor::src_color},
        .alpha   = {.equation_mode = Blend_equation_mode::func_add, .source_factor = Blending_factor::zero, .destination_factor = Blending_factor::one}
    };
    static const Color_blend_state keep_minimum{
        .enabled = true,
        .rgb     = {.equation_mode = Blend_equation_mode::min_, .source_factor = Blending_factor::one, .destination_factor = Blending_factor::one},
        .alpha   = {.equation_mode = Blend_equation_mode::min_, .source_factor = Blending_factor::one, .destination_factor = Blending_factor::one}
    };
    static const Color_blend_state keep_maximum{
        .enabled = true,
        .rgb     = {.equation_mode = Blend_equation_mode::max_, .source_factor = Blending_factor::one, .destination_factor = Blending_factor::one},
        .alpha   = {.equation_mode = Blend_equation_mode::max_, .source_factor = Blending_factor::one, .destination_factor = Blending_factor::one}
    };
    const Color_blend_state* const off = &Color_blend_state::color_writes_disabled;
    static const Color_blend_attachments tint_minimum          {&multiply, &keep_minimum, nullptr, nullptr};
    static const Color_blend_attachments tint_maximum          {&multiply, &keep_maximum, nullptr, nullptr};
    static const Color_blend_attachments occluder_after_map    {nullptr, off, off, nullptr};
    static const Color_blend_attachments tint_after_map_minimum{off, &multiply, &keep_minimum, nullptr};
    static const Color_blend_attachments tint_after_map_maximum{off, &multiply, &keep_maximum, nullptr};
    const bool maximum = (nearest == Tint_depth_nearest::maximum);
    if (has_map_attachment) {
        return Tint_pass_blend{.occluder = &occluder_after_map, .tint = maximum ? &tint_after_map_maximum : &tint_after_map_minimum};
    }
    return Tint_pass_blend{.occluder = nullptr, .tint = maximum ? &tint_maximum : &tint_minimum};
}

// The passes a render draws: a directional / spot light's 2D pass, and a
// point light's cube (nullptr: the light has no pass).
[[nodiscard]] auto find_2d_pass(const Shadow_renderer::Render_parameters& parameters, const std::size_t light_slot) -> const erhe::scene::Light_projection_transforms*
{
    const erhe::scene::Light_snapshot& light = parameters.light_set.get_lights()[light_slot];
    if (
        !light.casts_shadow() ||
        (
            (light.get_light_type() != erhe::scene::Light_type::directional) &&
            (light.get_light_type() != erhe::scene::Light_type::spot)
        )
    ) {
        return nullptr;
    }
    // Slot i of the set is entry i of the projections (Light_projections::apply).
    if (light_slot >= parameters.light_projections.light_projection_transforms.size()) {
        return nullptr;
    }
    const erhe::scene::Light_projection_transforms* light_projection_transform = &parameters.light_projections.light_projection_transforms[light_slot];
    ERHE_VERIFY(light_projection_transform->index == light_slot);
    if (light_projection_transform->shadow_index >= parameters.render_passes.size()) {
        return nullptr;
    }
    return light_projection_transform;
}

[[nodiscard]] auto has_point_cubes(const Shadow_renderer::Render_parameters& parameters) -> bool
{
    return
        (parameters.point_cube_texture != nullptr) &&
        (parameters.point_cube_render_passes != nullptr) &&
        (parameters.point_shadow_viewport.width > 0) &&
        (parameters.point_shadow_viewport.height > 0);
}

// The point light cubes the passes draw (zero without point cube passes).
[[nodiscard]] auto get_point_cube_count(const Shadow_renderer::Render_parameters& parameters) -> std::size_t
{
    const bool draw_point_cubes = has_point_cubes(parameters) && !parameters.point_cube_render_passes->empty();
    return draw_point_cubes ? (parameters.point_cube_render_passes->size() / 6) : std::size_t{0};
}

// Whether a box reaches the sphere: a point light's faces draw nothing outside
// its range sphere (the culling views' sphere test).
[[nodiscard]] auto reaches_range_sphere(const std::vector<erhe::math::Aabb>& boxes, const glm::vec3& center, const float radius) -> bool
{
    for (const erhe::math::Aabb& box : boxes) {
        const glm::vec3 nearest = glm::clamp(center, box.min, box.max);
        const glm::vec3 offset  = nearest - center;
        if (glm::dot(offset, offset) <= (radius * radius)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] auto find_cube(const Shadow_renderer::Render_parameters& parameters, const std::size_t cube_count, const std::size_t light_slot) -> const erhe::scene::Light_projection_transforms*
{
    const erhe::scene::Light_snapshot& light = parameters.light_set.get_lights()[light_slot];
    if (!light.casts_shadow() || (light.get_light_type() != erhe::scene::Light_type::point)) {
        return nullptr;
    }
    if (light_slot >= parameters.light_projections.light_projection_transforms.size()) {
        return nullptr;
    }
    const erhe::scene::Light_projection_transforms* lpt = &parameters.light_projections.light_projection_transforms[light_slot];
    ERHE_VERIFY(lpt->index == light_slot);
    if (lpt->point_shadow_index >= cube_count) {
        return nullptr;
    }
    return lpt;
}

} // anonymous namespace

void Shadow_renderer::fit(const Render_parameters& parameters, Cull_views& cull_views)
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(parameters.view_camera != nullptr);
    ERHE_VERIFY(parameters.texture);

    const auto& mesh_spans = parameters.mesh_spans;

    const erhe::Item_filter& shadow_filter = parameters.caster_filter;

    // One world-space AABB per shadow caster for the tight directional
    // shadow frustum fit. The per-light contribution filter - culling casters
    // whose bounds cannot shadow a visible receiver - needs each caster's
    // bounds individually and depends on the light direction, so it runs per
    // light inside the fit (Light::tight_directional_light_projection_transforms);
    // here we only collect the candidates. Every caster is gathered, whatever
    // the fit settings: its node transform and node-space bounds bound the
    // caster vertex rounding of every light's minimum bias
    // (Light_shadow_limits::caster_vertex_rounding), and its world bounds fit
    // the directional frustum and bound the vertex depths of the
    // depth-clamped directional passes (Light_shadow_limits::
    // raster_vertex_depth). Receiver bounds refine the caster cull
    // (Shadow_frustum_fit_settings::fit_to_receivers) and are only consumed
    // when casters are also fitted. Light_projections::apply() borrows the
    // vectors as spans for the duration of the call; no copy is made.
    const bool gather_receivers =
        (parameters.fit_settings != nullptr) &&
        parameters.fit_settings->fit_to_casters &&
        parameters.fit_settings->fit_to_receivers;
    std::span<const erhe::math::Aabb>     caster_world_aabbs{};
    std::span<const erhe::math::Aabb>     receiver_world_aabbs{};
    std::span<const Caster_vertex_extent> caster_vertex_extents{};
    // Known for the prepared bounds only: the bucket path gathers per frame.
    Caster_extents_identity               caster_extents_identity{};
    if ((parameters.shadow_bounds != nullptr) || (parameters.draw_list_scene != nullptr)) {
        // The prepare phase gathered the bounds from the registered objects
        // into this frame's slot (Draw_list_scene::prepare_shadow_bounds);
        // the render phase reads no mesh or node.
        const Shadow_bounds& shadow_bounds = (parameters.shadow_bounds != nullptr)
            ? *parameters.shadow_bounds
            : parameters.draw_list_scene->get_shadow_bounds(m_graphics_device.get_frame_index(), parameters.caster_filter);
        caster_world_aabbs      = shadow_bounds.caster_world_aabbs;
        caster_vertex_extents   = shadow_bounds.caster_vertex_extents;
        caster_extents_identity = shadow_bounds.extents_identity;
        if (gather_receivers) {
            receiver_world_aabbs = shadow_bounds.receiver_world_aabbs;
        }
    } else {
        ERHE_PROFILE_SCOPE("shadow: gather caster/receiver bounds");
        m_caster_world_aabbs.clear();
        m_receiver_world_aabbs.clear();
        m_caster_vertex_extents.clear();
        for (const auto& meshes : mesh_spans) {
            for (const std::shared_ptr<erhe::scene::Mesh>& mesh : meshes) {
                if (!mesh) {
                    continue;
                }
                // Receivers are all visible content meshes; casters additionally
                // require the shadow_cast flag (shadow_filter). Every caster is a
                // receiver, so compute the world AABB once and bucket it into both.
                const uint64_t flag_bits = mesh->get_flag_bits();
                if ((flag_bits & (erhe::Item_flags::visible | erhe::Item_flags::active)) != (erhe::Item_flags::visible | erhe::Item_flags::active)) {
                    continue;
                }
                const bool is_caster =
                    shadow_filter(flag_bits) &&
                    (!parameters.exclude_unlit_casters || !is_fully_unlit(*mesh.get()));
                if (!gather_receivers && !is_caster) {
                    continue; // nothing to gather for this mesh; skip the AABB compute
                }
                const erhe::math::Aabb aabb = mesh->get_render_aabb_world();
                if (!aabb.is_valid_3d()) {
                    continue;
                }
                if (gather_receivers) {
                    m_receiver_world_aabbs.push_back(aabb);
                }
                if (is_caster) {
                    m_caster_world_aabbs.push_back(aabb);
                    // The vertex shader's inputs: the mesh node's world
                    // transform and the node-space bounds of its primitives
                    // (a skinned mesh blends absolute joint matrices instead,
                    // outside the bound's scope: doc/erhe/shadows.md
                    // "View-relative positions").
                    const glm::mat4 world_from_node = mesh->world_from_node();
                    glm::vec3 node_abs_extent{0.0f};
                    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                        const erhe::math::Aabb node_aabb = mesh->get_primitive_node_aabb(*mesh_primitive.primitive);
                        if (!node_aabb.is_valid_3d()) {
                            continue;
                        }
                        node_abs_extent = glm::max(node_abs_extent, glm::max(glm::abs(node_aabb.min), glm::abs(node_aabb.max)));
                    }
                    m_caster_vertex_extents.push_back(
                        Caster_vertex_extent{
                            .world_from_node_linear = glm::mat3{world_from_node},
                            .world_translation      = glm::vec3{world_from_node[3]},
                            .node_abs_extent        = node_abs_extent
                        }
                    );
                }
            }
        }
        caster_world_aabbs    = m_caster_world_aabbs;
        receiver_world_aabbs  = m_receiver_world_aabbs;
        caster_vertex_extents = m_caster_vertex_extents;
    }

    // The extra casters join the casters (and, as every caster, the
    // receivers); they add no vertex extents, so the extents identity holds.
    m_extra_caster_world_aabbs.clear();
    if (parameters.extra_casters != nullptr) {
        parameters.extra_casters->get_world_bounds(m_extra_caster_world_aabbs);
    }
    if (!m_extra_caster_world_aabbs.empty()) {
        m_fit_caster_world_aabbs.clear();
        m_fit_caster_world_aabbs.insert(m_fit_caster_world_aabbs.end(), caster_world_aabbs.begin(), caster_world_aabbs.end());
        m_fit_caster_world_aabbs.insert(m_fit_caster_world_aabbs.end(), m_extra_caster_world_aabbs.begin(), m_extra_caster_world_aabbs.end());
        caster_world_aabbs = m_fit_caster_world_aabbs;
        if (gather_receivers) {
            m_fit_receiver_world_aabbs.clear();
            m_fit_receiver_world_aabbs.insert(m_fit_receiver_world_aabbs.end(), receiver_world_aabbs.begin(), receiver_world_aabbs.end());
            m_fit_receiver_world_aabbs.insert(m_fit_receiver_world_aabbs.end(), m_extra_caster_world_aabbs.begin(), m_extra_caster_world_aabbs.end());
            receiver_world_aabbs = m_fit_receiver_world_aabbs;
        }
    }

    // Light count limits: how many lights of each type are shadow-mapped this
    // frame (and how many more shaded unshadowed), from the active graphics
    // preset. The shadow limits are what Shadow_render_node::reconfigure sized
    // the render pass allocations from (one 2D array layer / pass per
    // directional or spot shadow light, six passes per point light cube); the
    // shadow layer assignment below never exceeds them, and the pass loops
    // gate on the pass counts as well. Light_projections::apply() gives a
    // shadow layer only to the first shadow-limit casters of each type (input
    // order); further casters are slotted as non-shadow lights while the
    // unshadowed limit has room, so the loops below skip them and the
    // receiver shades them unshadowed.
    const bool have_point_cubes = has_point_cubes(parameters);
    Light_count_limits light_count_limits = parameters.light_set.get_light_count_limits();
    light_count_limits.per_type_shadow[0] = std::min(light_count_limits.per_type_shadow[0], parameters.render_passes.size());
    light_count_limits.per_type_shadow[1] = std::min(light_count_limits.per_type_shadow[1], parameters.render_passes.size() - light_count_limits.per_type_shadow[0]);
    light_count_limits.per_type_shadow[2] = have_point_cubes
        ? std::min(light_count_limits.per_type_shadow[2], parameters.point_cube_render_passes->size() / 6)
        : std::size_t{0};

    // Also assigns lights slot in uniform block shader resource
    parameters.light_projections.apply(
        parameters.light_set,
        parameters.view_camera,
        parameters.view_camera_viewport,
        parameters.light_camera_viewport,
        parameters.texture,
        parameters.reverse_depth,
        parameters.depth_range,
        parameters.conventions,
        caster_world_aabbs,
        receiver_world_aabbs,
        parameters.fit_settings,
        parameters.shadow_map_footprint,
        caster_vertex_extents,
        parameters.fit_cache,
        caster_extents_identity
    );

    // Make the distance map (if any) reachable to the forward pass'
    // bind_shadow_samplers via the shared Light_projections. Null for the depth
    // technique, in which case the receiver uses the depth samplers instead.
    parameters.light_projections.shadow_distance_texture = parameters.distance_texture;

    // Likewise expose the point-light shadow cube array (if any) so the forward
    // pass binds it to s_shadow_cube. Null when no point shadows are configured;
    // bind_shadow_samplers then binds the fallback cube.
    parameters.light_projections.shadow_cube_texture = parameters.point_cube_texture;

    // The tint maps, for the receivers (USE_SHADOW_TINT), in a frame whose
    // shadow lists hold a tint caster; the bucket path does not know its
    // casters yet and always exposes them.
    const bool expose_tint =
        (parameters.draw_list_scene == nullptr) ||
        parameters.draw_list_scene->has_shadow_tint_casters(m_graphics_device.get_frame_index());
    parameters.light_projections.shadow_tint_texture            = expose_tint ? parameters.tint_texture                  : std::shared_ptr<erhe::graphics::Texture>{};
    parameters.light_projections.shadow_tint_depth_texture      = expose_tint ? parameters.tint_depth_texture            : std::shared_ptr<erhe::graphics::Texture>{};
    parameters.light_projections.shadow_cube_tint_texture       = expose_tint ? parameters.point_cube_tint_texture       : std::shared_ptr<erhe::graphics::Texture>{};
    parameters.light_projections.shadow_cube_tint_depth_texture = expose_tint ? parameters.point_cube_tint_depth_texture : std::shared_ptr<erhe::graphics::Texture>{};

    // A spot light whose map is too coarse for its cone under the distance
    // technique is sampled with the depth technique (Light_shadow_limits::
    // distance_rays_valid); log when that changes.
    if (parameters.use_distance) {
        parameters.light_projections.report_distance_fallbacks();
    } else {
        parameters.light_projections.reset_distance_fallbacks();
    }

    // The receiver-side minimum bias scales go with the shadow maps they bias.
    parameters.light_projections.shadow_bias_texel_scale  = parameters.shadow_bias_texel_scale;
    parameters.light_projections.shadow_bias_origin_scale = parameters.shadow_bias_origin_scale;
    parameters.light_projections.shadow_normal_offset_texels = parameters.shadow_normal_offset_texels;
    parameters.light_projections.shadow_constant_bias_texels = parameters.shadow_constant_bias_texels;
    parameters.light_projections.point_shadow_resolution     = std::min(parameters.point_shadow_viewport.width, parameters.point_shadow_viewport.height);

    cull_views.views_2d.clear();
    cull_views.views_cube.clear();
    if (parameters.draw_list_scene == nullptr) {
        return;
    }

    // Depth clamping preserves casters outside the (tightly fitted) light
    // space near plane by clamping their depth instead of clipping them.
    // It is a setting of the directional fit (it pairs with
    // near_from_main_frustum) and applies to the directional passes only:
    // a spot pass clips at its fixed near plane, so every vertex depth it
    // interpolates stays within [0, 1], while under depth clamp a caster
    // passing close to the spot light has unbounded vertex depths and the
    // minimum bias's raster term no finite bound (doc/erhe/shadows.md
    // "Minimum bias"). Face culling is the active graphics preset's
    // Shadow_cull_mode; both dimensions index the pre-built pipeline set.
    const bool        use_depth_clamp = (parameters.fit_settings != nullptr) && parameters.fit_settings->depth_clamp;
    // The clip-space near depth of the culling planes.
    const float       clip_z_min = (parameters.depth_range == erhe::math::Depth_range::zero_to_one) ? 0.0f : -1.0f;
    const std::size_t cube_count = get_point_cube_count(parameters);

    // Culling views (doc/erhe/draw_list_renderer.md Q6): every pass adds
    // its planes to the draw list scene's view set, which the frame's
    // classification classifies with every other view of the frame before
    // the first pass draws (doc/plans/culling.md phase 6a). A pass's planes
    // are those of the clip_from_world it rasterizes with, in the
    // convention Draw_list_renderer builds the view planes. A depth-clamped
    // directional pass keeps casters beyond its depth planes (pancaked), so
    // it culls on the four side planes only; every other pass clips at all
    // six. A point light culls per cube face: the light's range sphere, then
    // the face's octant around the light
    // (Draw_list_scene::add_point_light_cull_views(), the world-axis-aligned
    // faces of make_cube_face_transform() in the same order).
    {
        cull_views.views_2d.assign(parameters.render_passes.size(), Cull_view::none);
        cull_views.views_cube.assign(cube_count * 6, Cull_view::none);
        const uint64_t frame_index = m_graphics_device.get_frame_index();
        for (const std::size_t light_slot : parameters.light_set.get_shadow_map_2d_slots()) {
            const erhe::scene::Light_projection_transforms* light_projection_transform = find_2d_pass(parameters, light_slot);
            if (light_projection_transform == nullptr) {
                continue;
            }
            const erhe::scene::Light_snapshot& light         = parameters.light_set.get_lights()[light_slot];
            const bool                         depth_clamped = use_depth_clamp && (light.get_light_type() == erhe::scene::Light_type::directional);
            const std::array<glm::vec4, 6>     light_frustum_planes = erhe::math::extract_frustum_planes(light_projection_transform->clip_from_world.get_matrix(), clip_z_min, 1.0f);
            const std::span<const glm::vec4>   cull_planes = depth_clamped
                ? std::span<const glm::vec4>{light_frustum_planes}.first(erhe::math::plane_near)
                : std::span<const glm::vec4>{light_frustum_planes};
            // The pass's level of detail selection inputs: the light's own
            // projection in the map's viewport, from the light (a spot
            // light's position; a directional pass is orthographic, so the
            // origin does not enter its selection), keyed by the light and,
            // for a directional pass fitted to the sampling view's camera,
            // by that view (doc/plans/lod_gpu_selection.md sections 4 and 6).
            const bool               directional = (light.get_light_type() == erhe::scene::Light_type::directional);
            std::optional<Lod_view>  lod_view{};
            if (parameters.lod_sampling_view_key != 0) {
                lod_view = Draw_list_renderer::get_projection_lod_view(
                    light_projection_transform->projection,
                    parameters.light_camera_viewport,
                    get_view_origin(light_projection_transform->world_from_light_camera.get_matrix()),
                    make_shadow_lod_key(
                        directional ? Lod_shadow_kind::directional : Lod_shadow_kind::spot,
                        light.get_id(),
                        directional ? parameters.lod_sampling_view_key : make_shadow_caster_key(parameters.caster_filter)
                    )
                );
                if (lod_view.has_value()) {
                    lod_view.value().sampling_view_key = parameters.lod_sampling_view_key;
                }
            }
            cull_views.views_2d[light_projection_transform->shadow_index] = parameters.draw_list_scene->add_cull_view(
                frame_index,
                Draw_purpose::shadow,
                cull_planes,
                glm::vec3{0.0f},
                glm::vec3{-1.0f},
                lod_view,
                parameters.caster_filter
            );
        }
        if (cube_count > 0) {
            for (const std::size_t light_slot : parameters.light_set.get_point_shadow_slots()) {
                const erhe::scene::Light_projection_transforms* lpt = find_cube(parameters, cube_count, light_slot);
                if (lpt == nullptr) {
                    continue;
                }
                const glm::vec3 light_pos = glm::vec3{lpt->world_from_light_camera.get_matrix() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
                // The range sphere is the first test of all six faces: a
                // caster wholly beyond the light's range shadows only
                // receivers beyond it, where the range attenuation is zero.
                // The faces' 90-degree frusta (Light_snapshot::
                // point_light_projection_transforms()) are the octants
                // around the light; their near plane is not tested (a caster
                // closer than it is clipped by the rasterizer).
                const Cull_sphere range_sphere{
                    .center = light_pos,
                    .radius = parameters.light_set.get_lights()[light_slot].get_range()
                };
                // One level of detail selection for the six faces: from the
                // light, through a face's 90-degree projection in the face
                // viewport (doc/plans/lod_gpu_selection.md sections 3 and 4).
                std::optional<Lod_view> lod_view{};
                if (parameters.lod_sampling_view_key != 0) {
                    lod_view = Draw_list_renderer::get_projection_lod_view(
                        lpt->projection,
                        parameters.point_shadow_viewport,
                        light_pos,
                        make_shadow_lod_key(Lod_shadow_kind::point, parameters.light_set.get_lights()[light_slot].get_id(), make_shadow_caster_key(parameters.caster_filter))
                    );
                    if (lod_view.has_value()) {
                        lod_view.value().sampling_view_key = parameters.lod_sampling_view_key;
                    }
                }
                const std::array<Cull_view, 6> face_views = parameters.draw_list_scene->add_point_light_cull_views(frame_index, Draw_purpose::shadow, range_sphere, lod_view, parameters.caster_filter);
                std::copy(face_views.begin(), face_views.end(), cull_views.views_cube.begin() + static_cast<std::ptrdiff_t>(lpt->point_shadow_index * 6));
            }
        }
        // This fit's pass layout, for the GPU count readback of the frame
        // (apply_gpu_counts(), frames in flight later).
        Cull_views::Fitted_frame& fitted = cull_views.fitted_frames[frame_index % cull_views.fitted_frames.size()];
        fitted.frame_index = frame_index;
        fitted.valid       = true;
        fitted.views_2d.assign(cull_views.views_2d.begin(), cull_views.views_2d.end());
        fitted.views_cube.assign(cull_views.views_cube.begin(), cull_views.views_cube.end());
        // What draw() draws, so that under Cull_classification::gpu the
        // frame's classification also generates the passes' commands
        // (doc/plans/culling.md phase 6). The GPU commands carry the
        // entries' raw index counts: with the draw indirect buffer's debug
        // index count clamp on, the passes keep the CPU-written commands.
        if (m_draw_indirect_buffer.is_index_count_clamped()) {
            if (!m_index_count_clamp_refusal_logged) {
                log_shadow_renderer->warn("Shadow_renderer: GPU shadow commands refused, the Draw_indirect_buffer index count clamp is enabled; the shadow passes write their commands on the CPU");
                m_index_count_clamp_refusal_logged = true;
            }
        } else {
            parameters.draw_list_scene->set_shadow_command_selection(
                frame_index,
                Shadow_command_selection{
                    .layers           = parameters.draw_list_layers,
                    .primitive_buffer = &m_primitive_buffer
                }
            );
        }
    }
}

void Shadow_renderer::draw(const Render_parameters& parameters, const Cull_views& cull_views)
{
    ERHE_PROFILE_FUNCTION();

    // The frame whose classification the passes read (once per draw()).
    const uint64_t frame_index = m_graphics_device.get_frame_index();

    ERHE_VERIFY(parameters.view_camera != nullptr);
    ERHE_VERIFY(parameters.texture);

    const auto& mesh_spans = parameters.mesh_spans;

    const erhe::Item_filter& shadow_filter = parameters.caster_filter;

    erhe::graphics::Scoped_debug_group debug_group{
        parameters.command_buffer,
        erhe::utility::Debug_label{"Shadow_renderer::render()"}
    };
    erhe::graphics::Scoped_gpu_zone gpu_zone{parameters.command_buffer, "Shadow_renderer::render()"};

    using Ring_buffer_range          = erhe::graphics::Ring_buffer_range;
    using Draw_indirect_buffer_range = erhe::scene_renderer::Draw_indirect_buffer_range;

    // Already updated for this frame (D6); this pass binds it and resets
    // nothing.
    ERHE_VERIFY(parameters.material_source != nullptr);
    Material_set& material_set = *parameters.material_source;
    // The bucket path's casters: prepared in the prepare phase, or prepared
    // here from mesh_spans by a caller that renders where it prepares.
    const Render_bucket_snapshot* casters = nullptr;
    if (parameters.draw_list_scene == nullptr) {
        if (parameters.casters != nullptr) {
            casters = parameters.casters;
        } else {
            prepare(
                Prepare_parameters{
                    .mesh_spans            = std::span<const std::span<const std::shared_ptr<erhe::scene::Mesh>>>{mesh_spans.begin(), mesh_spans.size()},
                    .material_source       = parameters.material_source,
                    .exclude_unlit_casters = parameters.exclude_unlit_casters,
                    .shadow_tint           = (parameters.tint_texture || parameters.point_cube_tint_texture) ? Shadow_tint::enabled : Shadow_tint::disabled
                },
                m_immediate_casters
            );
            casters = &m_immediate_casters;
        }
    }

    Ring_buffer_range joint_range    = m_joint_buffer.update(glm::uvec4{0xffffffffu, 0u, 0u, 0u}, {}, parameters.joint_poses);
    Light_buffer_ranges light_range  = m_light_buffer.update(&parameters.light_projections, glm::vec3{0.0f}, 0);

    // The rasterizer depth bias parameters are signed toward the light:
    // positive moves a caster's stored depth toward the light, negative away
    // from it (the reverse-Z device sense, where the light side is the larger
    // depth). The device adds the bias along its own depth axis, and forward-Z
    // puts the light side at the smaller depth, so forward-Z negates them.
    const float depth_bias_sign     = parameters.reverse_depth ? 1.0f : -1.0f;
    const float depth_bias_constant = depth_bias_sign * parameters.depth_bias_constant;
    const float depth_bias_slope    = depth_bias_sign * parameters.depth_bias_slope;

    // Depth clamping preserves casters outside the (tightly fitted) light
    // space near plane by clamping their depth instead of clipping them.
    // It is a setting of the directional fit (it pairs with
    // near_from_main_frustum) and applies to the directional passes only:
    // a spot pass clips at its fixed near plane, so every vertex depth it
    // interpolates stays within [0, 1], while under depth clamp a caster
    // passing close to the spot light has unbounded vertex depths and the
    // minimum bias's raster term no finite bound (doc/erhe/shadows.md
    // "Minimum bias"). Face culling is the active graphics preset's
    // Shadow_cull_mode; both dimensions index the pre-built pipeline set.
    const bool        use_depth_clamp = (parameters.fit_settings != nullptr) && parameters.fit_settings->depth_clamp;
    if (parameters.draw_statistics != nullptr) {
        parameters.draw_statistics->clear();
    }

    const std::size_t cube_count       = get_point_cube_count(parameters);
    const bool        draw_point_cubes = (cube_count > 0);
    const erhe::math::Coordinate_conventions cube_conventions = make_cube_conventions(parameters.conventions);

    // The culling views fit() added for these passes (draw-list path).
    if (parameters.draw_list_scene != nullptr) {
        ERHE_VERIFY(cull_views.views_2d.size() == parameters.render_passes.size());
        ERHE_VERIFY(cull_views.views_cube.size() == (cube_count * 6));
    }

    // GPU-generated commands: the passes count nothing on the CPU.
    const bool gpu_counted =
        (parameters.draw_list_scene != nullptr) &&
        parameters.draw_list_scene->has_gpu_shadow_commands(frame_index);

    // The maps keep the passes whose inputs did not change since they were
    // drawn (Shadow_map_cache).
    Shadow_map_cache* const map_cache = (parameters.draw_list_scene != nullptr) ? parameters.map_cache : nullptr;
    if (map_cache != nullptr) {
        const Draw_list_content_changes content = parameters.draw_list_scene->get_published_content_changes(frame_index);
        map_cache->begin_frame(
            Shadow_map_cache::Configuration{
                .texture               = parameters.texture.get(),
                .distance_texture      = parameters.distance_texture.get(),
                .point_cube_texture    = parameters.point_cube_texture.get(),
                .tint_texture          = parameters.tint_texture.get(),
                .tint_depth_texture    = parameters.tint_depth_texture.get(),
                .point_cube_tint_texture       = parameters.point_cube_tint_texture.get(),
                .point_cube_tint_depth_texture = parameters.point_cube_tint_depth_texture.get(),
                .tint_material_serial  = (parameters.tint_texture || parameters.point_cube_tint_texture) ? parameters.tint_material_serial : uint64_t{0},
                .depth_bias_constant   = depth_bias_constant,
                .depth_bias_slope      = depth_bias_slope,
                .cull_mode             = parameters.cull_mode,
                .use_distance          = parameters.use_distance,
                .use_depth_clamp       = use_depth_clamp,
                .reverse_depth         = parameters.reverse_depth,
                .depth_range           = parameters.depth_range,
                .border_texels         = parameters.shadow_map_footprint.get_border_texels(),
                .light_camera_viewport = parameters.light_camera_viewport,
                .point_shadow_viewport = parameters.point_shadow_viewport,
                .scene_instance        = content.scene_instance,
                .caster_filter         = shadow_filter,
                .extra_casters         = parameters.extra_casters,
                .extra_casters_serial  = (parameters.extra_casters != nullptr) ? parameters.extra_casters->get_serial() : uint64_t{0}
            },
            parameters.draw_list_layers,
            content,
            shadow_filter,
            parameters.wind_parameters
        );
    }
    // (Callers check draw_statistics, which owns flags.)
    const auto count_cached = [&parameters](std::vector<uint8_t>& flags, const std::size_t slot, const uint8_t bits) {
        mark_cached(flags, slot, bits);
        ++parameters.draw_statistics->cached_pass_count;
    };

    erhe::graphics::Render_pass* previous_render_pass = nullptr;
    for (const std::size_t light_slot : parameters.light_set.get_shadow_map_2d_slots()) {
        const erhe::scene::Light_projection_transforms* light_projection_transform = find_2d_pass(parameters, light_slot);
        if (light_projection_transform == nullptr) {
            continue;
        }
        const erhe::scene::Light_snapshot& light = parameters.light_set.get_lights()[light_slot];
        const std::size_t light_index  = light_projection_transform->index;
        const std::size_t shadow_index = light_projection_transform->shadow_index;
        const glm::mat4   clip_from_world = light_projection_transform->clip_from_world.get_matrix();
        const Cull_view_tests pass_view = (map_cache != nullptr)
            ? parameters.draw_list_scene->get_cull_view_tests(frame_index, cull_views.views_2d[shadow_index])
            : Cull_view_tests{};
        const Lod_column_change lod_change = (map_cache != nullptr)
            ? parameters.draw_list_scene->get_lod_column_change(frame_index, cull_views.views_2d[shadow_index])
            : Lod_column_change::none;
        if ((map_cache != nullptr) && map_cache->is_kept(map_cache->m_passes_2d, shadow_index, light.get_id(), clip_from_world, pass_view, lod_change, frame_index)) {
            Shadow_map_cache::keep(map_cache->m_passes_2d, shadow_index, frame_index);
            if (parameters.draw_statistics != nullptr) {
                count_cached(parameters.draw_statistics->shadow_map_2d_cached, shadow_index, uint8_t{1});
            }
            continue;
        }
        const Pass_selections selections = get_2d_pass_selections(parameters, light, shadow_index);

        // GPU-generated commands: the pass's jobs are prepared before its
        // render pass begins.
        if (gpu_counted) {
            parameters.draw_list_scene->prepare_gpu_shadow_pass(parameters.command_buffer, cull_views.views_2d[shadow_index], frame_index);
        }
        erhe::graphics::Render_command_encoder encoder = m_graphics_device.make_render_command_encoder(parameters.command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{
            *parameters.render_passes[shadow_index].get(),
            parameters.command_buffer,
            previous_render_pass,
            nullptr // TODO
        };
        previous_render_pass = parameters.render_passes[shadow_index].get();

        encoder.set_bind_group_layout(m_bind_group_layout);
        encoder.set_viewport_rect(
            parameters.light_camera_viewport.x,
            parameters.light_camera_viewport.y,
            parameters.light_camera_viewport.width,
            parameters.light_camera_viewport.height
        );
        // Hardware depth bias for the shadow (caster) pass. Both shadow
        // pipelines enable depth bias, so this must be set before their draws;
        // 0/0 means no bias. The values are in the device's depth direction
        // (converted above).
        encoder.set_depth_bias(depth_bias_constant, depth_bias_slope, 0.0f);
        m_joint_buffer.bind(encoder, joint_range);
        m_light_buffer.bind_light_buffer(encoder, light_range);

        // Empty border: the outermost border_texels texel rings keep the clear
        // value, so any lookup outside the map resolves lit through
        // clamp_to_edge (doc/erhe/shadows.md "Empty border and receiver
        // coverage").
        const int border_texels = parameters.shadow_map_footprint.get_border_texels();
        erhe::math::Viewport pass_scissor = parameters.light_camera_viewport;
        if (
            (parameters.light_camera_viewport.width  > (2 * border_texels)) &&
            (parameters.light_camera_viewport.height > (2 * border_texels))
        ) {
            pass_scissor = erhe::math::Viewport{
                .x      = parameters.light_camera_viewport.x + border_texels,
                .y      = parameters.light_camera_viewport.y + border_texels,
                .width  = parameters.light_camera_viewport.width  - (2 * border_texels),
                .height = parameters.light_camera_viewport.height - (2 * border_texels)
            };
            encoder.set_scissor_rect(pass_scissor.x, pass_scissor.y, pass_scissor.width, pass_scissor.height);
        }

        // For directional lights the light "camera" must be the FITTED pose
        // and projection computed by Light::projection_transforms()
        // (view-camera-centred along the light direction, snapped to
        // shadow-map texels), not the raw light node. light_buffer.cpp
        // writes texture_from_world from the same fitted clip_from_world,
        // and the shading pass samples shadows through that matrix --
        // rasterizing the shadow map from a different pose or projection
        // would make every shadow lookup miss.
        Ring_buffer_range camera_range = m_camera_buffer.update(
            light_projection_transform->projection,
            light_projection_transform->world_from_light_camera,
            parameters.light_camera_viewport,
            1.0f,                      // exposure
            Grid_parameters{},         // unused by shadow pass shaders
            Sky_parameters{},          // unused by shadow pass shaders
            parameters.wind_parameters,
            0,                         // frame number
            parameters.reverse_depth,
            parameters.depth_range
        );
        m_camera_buffer.bind(encoder, camera_range);

        // The distance caster finds its texel's centre ray from the map
        // resolution (the light viewport covers the whole map).
        Ring_buffer_range control_range = m_light_buffer.update_control(
            light_index,
            parameters.use_distance ? static_cast<float>(parameters.light_camera_viewport.width) : 0.0f
        );
        m_light_buffer.bind_control_buffer(encoder, control_range);

        material_set.bind(encoder);

        // Directional / spot caster variant: depth-only, plus the distance
        // fragment shader (and its R32F color attachment) when the distance
        // technique is active.
        erhe::scene_renderer::Shader_bool_mask boolean_mask_force_enable = erhe::scene_renderer::make_shader_bool_mask(
            erhe::scene_renderer::Shader_bool::VARIANT_DEPTH_ONLY
        );
        if (parameters.use_distance) {
            boolean_mask_force_enable |= erhe::scene_renderer::make_shader_bool_mask(
                erhe::scene_renderer::Shader_bool::VARIANT_SHADOW_DISTANCE
            );
        }
        const Shadow_pipeline_selection& occluder  = selections.occluder;
        const Shadow_pipeline_selection& tint      = selections.tint;
        const bool                       draw_tint = selections.draw_tint;

        Shadow_map_cache::Pass_wind pass_wind = Shadow_map_cache::Pass_wind::rest;
        if (parameters.draw_list_scene != nullptr) {
            Draw_statistics pass_statistics = parameters.draw_list_scene->draw_shadow(
                Draw_shadow_parameters{
                    .render_encoder          = encoder,
                    .selection               = occluder,
                    .primitive_buffer        = m_primitive_buffer,
                    .draw_indirect_buffer    = m_draw_indirect_buffer,
                    .filter                  = shadow_filter,
                    .cull_view               = cull_views.views_2d[shadow_index],
                    .debug_label             = "shadow draw lists",
                    .frame_index             = frame_index
                }
            );
            if (draw_tint) {
                add_draw_statistics(pass_statistics, parameters.draw_list_scene->draw_shadow(
                    Draw_shadow_parameters{
                        .render_encoder          = encoder,
                        .selection               = tint,
                        .primitive_buffer        = m_primitive_buffer,
                        .draw_indirect_buffer    = m_draw_indirect_buffer,
                        .filter                  = shadow_filter,
                        .cull_view               = cull_views.views_2d[shadow_index],
                        .debug_label             = "shadow tint draw lists",
                        .frame_index             = frame_index
                    }
                ));
            }
            if (parameters.draw_statistics != nullptr) {
                accumulate_pass_statistics(parameters.draw_statistics, parameters.draw_statistics->shadow_map_2d, shadow_index, pass_statistics);
            }
            if (pass_statistics.wind_casters) {
                pass_wind = Shadow_map_cache::Pass_wind::wind_casters;
            }
        } else {
            draw_shadow_casters(
                parameters.command_buffer,
                encoder,
                *occluder.base_render_pipeline,
                *occluder.render_pass,
                occluder.color_blend,
                occluder.color_blend_attachments,
                *casters,
                Shadow_caster_class::occluder,
                boolean_mask_force_enable
            );
            if (draw_tint) {
                erhe::scene_renderer::Shader_bool_mask tint_force_enable = erhe::scene_renderer::make_shader_bool_mask(
                    erhe::scene_renderer::Shader_bool::VARIANT_SHADOW_TINT
                );
                if (parameters.use_distance) {
                    tint_force_enable |= erhe::scene_renderer::make_shader_bool_mask(
                        erhe::scene_renderer::Shader_bool::VARIANT_SHADOW_DISTANCE
                    );
                }
                draw_shadow_casters(
                    parameters.command_buffer,
                    encoder,
                    *tint.base_render_pipeline,
                    *tint.render_pass,
                    tint.color_blend,
                    tint.color_blend_attachments,
                    *casters,
                    Shadow_caster_class::tint,
                    tint_force_enable
                );
            }
        }

        // The extra casters, after the pass's own; the distance technique's
        // layers get none (their programs write depth only).
        Shadow_map_cache::Pass_extra_casters pass_extra_casters = Shadow_map_cache::Pass_extra_casters::complete;
        if ((parameters.extra_casters != nullptr) && !parameters.use_distance) {
            const Shadow_extra_caster_result extra_result = parameters.extra_casters->draw(
                Shadow_extra_caster_pass{
                    .encoder                 = encoder,
                    .render_pass             = parameters.render_passes[shadow_index].get(),
                    .viewport                = parameters.light_camera_viewport,
                    .scissor                 = pass_scissor,
                    .map                     = Shadow_extra_caster_map::map_2d,
                    .light_type              = light.get_light_type(),
                    .clip_from_world         = clip_from_world,
                    .reverse_depth           = parameters.reverse_depth,
                    .depth_range             = parameters.depth_range,
                    .conventions             = parameters.conventions,
                    .depth_clamp             = use_depth_clamp && (light.get_light_type() == erhe::scene::Light_type::directional),
                    .color_blend             = occluder.color_blend,
                    .color_blend_attachments = occluder.color_blend_attachments
                }
            );
            if (extra_result == Shadow_extra_caster_result::pending) {
                pass_extra_casters = Shadow_map_cache::Pass_extra_casters::pending;
            }
        }

        control_range.release();
        camera_range.release();
        if (map_cache != nullptr) {
            map_cache->store(map_cache->m_passes_2d, shadow_index, light.get_id(), clip_from_world, pass_view, lod_change, frame_index, pass_wind, pass_extra_casters);
            Shadow_map_cache::count_drawn(map_cache->m_draw_counts_2d, shadow_index);
        }
    }

    // Omnidirectional point-light shadow cube pass. Each shadow-casting point
    // light renders the scene into the six faces of its R32F cube (radial
    // distance from the light), one render pass per face. cull_none (per the
    // forge SKILL.md: safe for non-watertight glTF) with color writes enabled.
    if (draw_point_cubes) {
        const std::vector<std::unique_ptr<erhe::graphics::Render_pass>>& cube_passes = *parameters.point_cube_render_passes;

        // The cube faces (c_cube_look / c_cube_up, make_cube_face_transform)
        // are world-axis aligned in the face order the culling views above
        // classify (Draw_list_scene::add_point_light_cull_views()).
        const erhe::scene_renderer::Shader_bool_mask cube_force_enable = erhe::scene_renderer::make_shader_bool_mask(
            erhe::scene_renderer::Shader_bool::VARIANT_SHADOW_CUBE
        );

        erhe::graphics::Scoped_debug_group cube_debug_group{
            parameters.command_buffer,
            erhe::utility::Debug_label{"Shadow_renderer point cubes"}
        };

        // The entries a skipped face would have culled, counted once per
        // render() at the first skipped face (statistics only).
        std::optional<std::size_t> skipped_face_culled_count{};

        erhe::graphics::Render_pass* previous_cube_render_pass = nullptr;
        for (const std::size_t light_slot : parameters.light_set.get_point_shadow_slots()) {
            const erhe::scene::Light_projection_transforms* lpt = find_cube(parameters, cube_count, light_slot);
            if (lpt == nullptr) {
                continue;
            }
            const std::size_t point_shadow_index = lpt->point_shadow_index;
            const std::size_t light_index = lpt->index;
            const glm::vec3   light_pos   = glm::vec3{lpt->world_from_light_camera.get_matrix() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
            // The faces' key: the cube projection with the light position (a
            // face's camera is fixed by both).
            const std::size_t cube_light_id = (lpt->light != nullptr) ? lpt->light->get_id() : 0;
            const glm::mat4   cube_key      = glm::translate(lpt->clip_from_light_camera.get_matrix(), -light_pos);

            // Empty faces (doc/plans/culling.md phase 3): a face whose view
            // has no surviving entry in any shadow list draws nothing. Its
            // render pass still begins and ends, because the pass's clear
            // (load action, 1.0e30 = no occluder) is what leaves the face
            // holding "lit" for the forward pass, which samples every face;
            // everything else of the face (buffer and pipeline binds,
            // camera and control blocks, record and command writes) is
            // skipped.
            const uint8_t skipped_faces = get_empty_cube_faces(parameters, cull_views, point_shadow_index, light_pos, light_slot, frame_index);
            if ((parameters.draw_list_scene != nullptr) && !reaches_range_sphere(m_extra_caster_world_aabbs, light_pos, parameters.light_set.get_lights()[light_slot].get_range())) {
                if (parameters.draw_statistics != nullptr) {
                    std::vector<uint8_t>& cube_skipped_faces = parameters.draw_statistics->point_cube_skipped_faces;
                    if (cube_skipped_faces.size() <= point_shadow_index) {
                        cube_skipped_faces.resize(point_shadow_index + 1, uint8_t{0});
                    }
                    cube_skipped_faces[point_shadow_index] = skipped_faces;
                }
            }

            for (int face = 0; face < 6; ++face) {
                const std::size_t pass_index = (point_shadow_index * 6) + static_cast<std::size_t>(face);
                Shadow_map_cache::Pass_extra_casters face_extra_casters = Shadow_map_cache::Pass_extra_casters::complete;
                const Cull_view_tests face_view = (map_cache != nullptr)
                    ? parameters.draw_list_scene->get_cull_view_tests(frame_index, cull_views.views_cube[pass_index])
                    : Cull_view_tests{};
                const Lod_column_change lod_change = (map_cache != nullptr)
                    ? parameters.draw_list_scene->get_lod_column_change(frame_index, cull_views.views_cube[pass_index])
                    : Lod_column_change::none;
                if ((map_cache != nullptr) && map_cache->is_kept(map_cache->m_cube_faces, pass_index, cube_light_id, cube_key, face_view, lod_change, frame_index)) {
                    Shadow_map_cache::keep(map_cache->m_cube_faces, pass_index, frame_index);
                    if (parameters.draw_statistics != nullptr) {
                        count_cached(parameters.draw_statistics->point_cube_cached_faces, point_shadow_index, static_cast<uint8_t>(1u << face));
                    }
                    continue;
                }

                // GPU-generated commands: a drawn face's jobs are prepared
                // before its render pass begins (an empty face draws nothing).
                if (gpu_counted && (((skipped_faces >> face) & 1u) == 0u)) {
                    parameters.draw_list_scene->prepare_gpu_shadow_pass(parameters.command_buffer, cull_views.views_cube[pass_index], frame_index);
                }
                erhe::graphics::Render_command_encoder encoder = m_graphics_device.make_render_command_encoder(parameters.command_buffer);
                erhe::graphics::Scoped_render_pass scoped_render_pass{
                    *cube_passes[pass_index].get(),
                    parameters.command_buffer,
                    previous_cube_render_pass,
                    nullptr
                };
                previous_cube_render_pass = cube_passes[pass_index].get();

                // The face's binds, blocks and draws; an empty face skips
                // them all (its render pass above is its clear).
                const auto draw_face = [&]() -> Draw_statistics {
                    encoder.set_bind_group_layout(m_bind_group_layout);
                    encoder.set_viewport_rect(
                        parameters.point_shadow_viewport.x,
                        parameters.point_shadow_viewport.y,
                        parameters.point_shadow_viewport.width,
                        parameters.point_shadow_viewport.height
                    );
                    // Full-face scissor: unlike the 2D map there is no empty border,
                    // so adjacent cube faces meet without a clear-value seam.
                    encoder.set_scissor_rect(
                        parameters.point_shadow_viewport.x,
                        parameters.point_shadow_viewport.y,
                        parameters.point_shadow_viewport.width,
                        parameters.point_shadow_viewport.height
                    );
                    encoder.set_depth_bias(depth_bias_constant, depth_bias_slope, 0.0f);
                    m_joint_buffer.bind(encoder, joint_range);
                    m_light_buffer.bind_light_buffer(encoder, light_range);

                    const erhe::scene::Trs_transform face_transform  = make_cube_face_transform(light_pos, face);
                    const glm::mat4                  world_from_face = face_transform.get_matrix();
                    Ring_buffer_range camera_range = m_camera_buffer.update(
                        lpt->projection,
                        face_transform,
                        parameters.point_shadow_viewport,
                        1.0f,                      // exposure
                        Grid_parameters{},
                        Sky_parameters{},
                        parameters.wind_parameters,
                        0,                         // frame number
                        parameters.reverse_depth,
                        parameters.depth_range,
                        cube_conventions           // clip_space_y_flip per framebuffer_origin (see above)
                    );
                    m_camera_buffer.bind(encoder, camera_range);

                    // The caster fragment shader reads the face resolution from the
                    // light control block to store the radial distance on each
                    // texel's centre ray. The face camera's view origin is the light
                    // position (world_from_face[3] = light_pos), so the caster's
                    // view-relative position is its direction from the light.
                    ERHE_VERIFY(get_view_origin(world_from_face) == light_pos);
                    Ring_buffer_range control_range = m_light_buffer.update_control(
                        light_index,
                        static_cast<float>(parameters.point_shadow_viewport.width)
                    );
                    m_light_buffer.bind_control_buffer(encoder, control_range);

                    material_set.bind(encoder);

                    const Pass_selections            selections = get_cube_face_selections(parameters, pass_index);
                    const Shadow_pipeline_selection& occluder   = selections.occluder;
                    const Shadow_pipeline_selection& tint       = selections.tint;

                    Draw_statistics face_statistics{};
                    if (parameters.draw_list_scene != nullptr) {
                        face_statistics = parameters.draw_list_scene->draw_shadow(
                            Draw_shadow_parameters{
                                .render_encoder          = encoder,
                                .selection               = occluder,
                                .primitive_buffer        = m_primitive_buffer,
                                .draw_indirect_buffer    = m_draw_indirect_buffer,
                                .filter                  = shadow_filter,
                                .cull_view               = cull_views.views_cube[pass_index],
                                .debug_label             = "shadow cube draw lists",
                                .frame_index             = frame_index
                            }
                        );
                        if (selections.draw_tint) {
                            add_draw_statistics(face_statistics, parameters.draw_list_scene->draw_shadow(
                                Draw_shadow_parameters{
                                    .render_encoder          = encoder,
                                    .selection               = tint,
                                    .primitive_buffer        = m_primitive_buffer,
                                    .draw_indirect_buffer    = m_draw_indirect_buffer,
                                    .filter                  = shadow_filter,
                                    .cull_view               = cull_views.views_cube[pass_index],
                                    .debug_label             = "shadow cube tint draw lists",
                                    .frame_index             = frame_index
                                }
                            ));
                        }
                    } else {
                        draw_shadow_casters(
                            parameters.command_buffer,
                            encoder,
                            *occluder.base_render_pipeline,
                            *occluder.render_pass,
                            occluder.color_blend,
                            occluder.color_blend_attachments,
                            *casters,
                            Shadow_caster_class::occluder,
                            cube_force_enable
                        );
                        if (selections.draw_tint) {
                            draw_shadow_casters(
                                parameters.command_buffer,
                                encoder,
                                *tint.base_render_pipeline,
                                *tint.render_pass,
                                tint.color_blend,
                                tint.color_blend_attachments,
                                *casters,
                                Shadow_caster_class::tint,
                                cube_force_enable | erhe::scene_renderer::make_shader_bool_mask(erhe::scene_renderer::Shader_bool::VARIANT_SHADOW_TINT),
                                tint.winding
                            );
                        }
                    }

                    // The extra casters, after the face's own.
                    if (parameters.extra_casters != nullptr) {
                        const Shadow_extra_caster_result extra_result = parameters.extra_casters->draw(
                            Shadow_extra_caster_pass{
                                .encoder                 = encoder,
                                .render_pass             = cube_passes[pass_index].get(),
                                .viewport                = parameters.point_shadow_viewport,
                                .scissor                 = parameters.point_shadow_viewport,
                                .map                     = Shadow_extra_caster_map::cube_face,
                                .light_type              = erhe::scene::Light_type::point,
                                .clip_from_world         = lpt->projection.clip_from_node_transform(parameters.point_shadow_viewport, parameters.reverse_depth, parameters.depth_range, cube_conventions).get_matrix() * face_transform.get_inverse_matrix(),
                                .light_position          = light_pos,
                                .face                    = face,
                                .range                   = parameters.light_set.get_lights()[light_slot].get_range(),
                                .reverse_depth           = parameters.reverse_depth,
                                .depth_range             = parameters.depth_range,
                                .conventions             = cube_conventions,
                                .color_blend             = occluder.color_blend,
                                .color_blend_attachments = occluder.color_blend_attachments
                            }
                        );
                        if (extra_result == Shadow_extra_caster_result::pending) {
                            face_extra_casters = Shadow_map_cache::Pass_extra_casters::pending;
                        }
                    }

                    control_range.release();
                    camera_range.release();
                    return face_statistics;
                };
                const auto skipped_face = [&]() -> Draw_statistics {
                    // Under GPU commands the readback gives every pass's
                    // counts, the skipped faces' too (apply_gpu_counts()).
                    if ((parameters.draw_statistics == nullptr) || gpu_counted) {
                        return Draw_statistics{};
                    }
                    if (!skipped_face_culled_count.has_value()) {
                        skipped_face_culled_count = parameters.draw_list_scene->get_filtered_entry_count(
                            frame_index,
                            Draw_purpose::shadow,
                            parameters.draw_list_layers,
                            shadow_filter
                        );
                    }
                    return Draw_statistics{.culled_count = skipped_face_culled_count.value()};
                };
                const bool            skipped         = (((skipped_faces >> face) & 1u) != 0);
                const Draw_statistics pass_statistics = skipped ? skipped_face() : draw_face();
                if ((parameters.draw_list_scene != nullptr) && (parameters.draw_statistics != nullptr)) {
                    accumulate_pass_statistics(parameters.draw_statistics, parameters.draw_statistics->point_cubes, point_shadow_index, pass_statistics);
                    record_face_statistics(parameters.draw_statistics, pass_index, pass_statistics);
                }
                if (map_cache != nullptr) {
                    const Shadow_map_cache::Pass_wind face_wind = pass_statistics.wind_casters ? Shadow_map_cache::Pass_wind::wind_casters : Shadow_map_cache::Pass_wind::rest;
                    map_cache->store(map_cache->m_cube_faces, pass_index, cube_light_id, cube_key, face_view, lod_change, frame_index, face_wind, face_extra_casters);
                    Shadow_map_cache::count_drawn(map_cache->m_draw_counts_cube, pass_index);
                }
            }
        }
    }

    if (gpu_counted && (parameters.draw_statistics != nullptr)) {
        apply_gpu_counts(parameters, cull_views, *parameters.draw_statistics);
    }
    if ((map_cache != nullptr) && (parameters.draw_statistics != nullptr)) {
        parameters.draw_statistics->shadow_map_2d_draw_counts  .assign(map_cache->m_draw_counts_2d.begin(),   map_cache->m_draw_counts_2d.end());
        parameters.draw_statistics->point_cube_face_draw_counts.assign(map_cache->m_draw_counts_cube.begin(), map_cache->m_draw_counts_cube.end());
    }

    // R9: bind / unbind stay per pass.
    material_set.unbind(parameters.command_buffer);

    joint_range.release();
    light_range.release();
}

auto Shadow_renderer::get_2d_pass_selections(
    const Render_parameters&           parameters,
    const erhe::scene::Light_snapshot& light,
    const std::size_t                  shadow_index
) -> Pass_selections
{
    // Depth clamping applies to the directional passes only (draw()).
    const bool        depth_clamped = (parameters.fit_settings != nullptr) && parameters.fit_settings->depth_clamp && (light.get_light_type() == erhe::scene::Light_type::directional);
    const std::size_t cull_index    = static_cast<std::size_t>(parameters.cull_mode);
    // With tint maps: the occluders, then the tint casters against the
    // occluders' depth (doc/erhe/shadows.md "Transparent shadows").
    const bool draw_tint = static_cast<bool>(parameters.tint_texture);
    const Tint_pass_blend tint_blend = draw_tint
        ? get_tint_pass_blend(
            parameters.use_distance ? Tint_pass_map::present : Tint_pass_map::none,
            (parameters.use_distance || !parameters.reverse_depth) ? Tint_depth_nearest::minimum : Tint_depth_nearest::maximum
        )
        : Tint_pass_blend{};
    const erhe::graphics::Render_pass* const render_pass = parameters.render_passes[shadow_index].get();
    return Pass_selections{
        .occluder = Shadow_pipeline_selection{
            .render_pass             = render_pass,
            .base_render_pipeline    = depth_clamped ? &m_pipelines_depth_clamp[cull_index] : &m_pipelines[cull_index],
            .color_blend             = parameters.use_distance
                ? &erhe::graphics::Color_blend_state::color_blend_disabled   // write biased distance to the color attachment
                : &erhe::graphics::Color_blend_state::color_writes_disabled, // depth-only
            .color_blend_attachments = tint_blend.occluder,
            .layers                  = parameters.draw_list_layers,
            .sub_variant             = parameters.use_distance ? Shadow_sub_variant::depth_only_distance : Shadow_sub_variant::depth_only
        },
        .tint = Shadow_pipeline_selection{
            .render_pass             = render_pass,
            .base_render_pipeline    = depth_clamped ? &m_tint_pipelines_depth_clamp[cull_index] : &m_tint_pipelines[cull_index],
            .color_blend             = &erhe::graphics::Color_blend_state::color_writes_disabled,
            .color_blend_attachments = tint_blend.tint,
            .layers                  = parameters.draw_list_layers,
            .sub_variant             = parameters.use_distance ? Shadow_sub_variant::tint_distance : Shadow_sub_variant::tint_depth
        },
        .draw_tint = draw_tint
    };
}

auto Shadow_renderer::get_cube_face_selections(const Render_parameters& parameters, const std::size_t pass_index) -> Pass_selections
{
    const erhe::graphics::Render_pass* const render_pass = (*parameters.point_cube_render_passes)[pass_index].get();
    // With tint maps: as the 2D passes.
    const bool draw_tint = static_cast<bool>(parameters.point_cube_tint_texture);
    const Tint_pass_blend tint_blend = draw_tint
        ? get_tint_pass_blend(Tint_pass_map::present, Tint_depth_nearest::minimum)
        : Tint_pass_blend{};
    // The tint casters keep the face culling of the 2D passes (one layer per
    // surface facing the light, and gl_FrontFacing for the closed leaves), so
    // their draws follow the face pass's winding; the occluders draw both faces.
    const erhe::math::Coordinate_conventions cube_conventions = make_cube_conventions(parameters.conventions);
    const Shadow_pass_winding cube_winding =
        (cube_conventions.clip_space_y_flip != parameters.conventions.clip_space_y_flip)
            ? Shadow_pass_winding::reversed
            : Shadow_pass_winding::as_pipeline;
    return Pass_selections{
        .occluder = Shadow_pipeline_selection{
            .render_pass             = render_pass,
            .base_render_pipeline    = &m_pipelines[static_cast<std::size_t>(Shadow_cull_mode::cull_none)],
            .color_blend             = &erhe::graphics::Color_blend_state::color_blend_disabled,
            .color_blend_attachments = tint_blend.occluder,
            .layers                  = parameters.draw_list_layers,
            .sub_variant             = Shadow_sub_variant::cube
        },
        .tint = Shadow_pipeline_selection{
            .render_pass             = render_pass,
            .base_render_pipeline    = &m_tint_pipelines[static_cast<std::size_t>(parameters.cull_mode)],
            .color_blend             = &erhe::graphics::Color_blend_state::color_writes_disabled,
            .color_blend_attachments = tint_blend.tint,
            .layers                  = parameters.draw_list_layers,
            .sub_variant             = Shadow_sub_variant::tint_cube,
            .winding                 = cube_winding
        },
        .draw_tint = draw_tint
    };
}

auto Shadow_renderer::get_empty_cube_faces(
    const Render_parameters& parameters,
    const Cull_views&        cull_views,
    const std::size_t        point_shadow_index,
    const glm::vec3&         light_position,
    const std::size_t        light_slot,
    const uint64_t           frame_index
) const -> uint8_t
{
    // Empty faces (doc/plans/culling.md phase 3): a face whose view has no
    // surviving entry in any shadow list draws nothing, unless an extra
    // caster reaches the light's range.
    uint8_t empty_faces = 0;
    if ((parameters.draw_list_scene != nullptr) && !reaches_range_sphere(m_extra_caster_world_aabbs, light_position, parameters.light_set.get_lights()[light_slot].get_range())) {
        for (std::size_t face = 0; face < 6; ++face) {
            if (!parameters.draw_list_scene->has_cull_view_survivors(frame_index, cull_views.views_cube[(point_shadow_index * 6) + face])) {
                empty_faces |= static_cast<uint8_t>(1u << face);
            }
        }
    }
    return empty_faces;
}

void Shadow_renderer::request_pipelines(const Render_parameters& parameters, const Cull_views& cull_views, Render_pipeline_batch& batch)
{
    ERHE_PROFILE_FUNCTION();
    ERHE_VERIFY(parameters.draw_list_scene != nullptr);
    Draw_list_scene&  draw_list_scene = *parameters.draw_list_scene;
    const uint64_t    frame_index     = m_graphics_device.get_frame_index();
    // A pass's pipelines depend on its render pass by format only: the passes of one format request once.
    m_requested_selections.clear();
    const auto request_one = [&](const Shadow_pipeline_selection& selection) {
        const erhe::graphics::Render_pass_format format = erhe::graphics::make_render_pass_format(selection.render_pass->get_descriptor());
        for (const Requested_selection& requested : m_requested_selections) {
            if (is_same_request(requested.selection, requested.format, selection, format)) {
                return;
            }
        }
        m_requested_selections.push_back(Requested_selection{.selection = selection, .format = format});
        draw_list_scene.request_shadow_pipelines(selection, frame_index, batch);
    };
    const auto request = [&](const Pass_selections& selections) {
        request_one(selections.occluder);
        if (selections.draw_tint) {
            request_one(selections.tint);
        }
    };
    // The passes in draw()'s order.
    for (const std::size_t light_slot : parameters.light_set.get_shadow_map_2d_slots()) {
        const erhe::scene::Light_projection_transforms* light_projection_transform = find_2d_pass(parameters, light_slot);
        if (light_projection_transform == nullptr) {
            continue;
        }
        request(get_2d_pass_selections(parameters, parameters.light_set.get_lights()[light_slot], light_projection_transform->shadow_index));
    }
    const std::size_t cube_count = get_point_cube_count(parameters);
    if (cube_count == 0) {
        return;
    }
    for (const std::size_t light_slot : parameters.light_set.get_point_shadow_slots()) {
        const erhe::scene::Light_projection_transforms* lpt = find_cube(parameters, cube_count, light_slot);
        if (lpt == nullptr) {
            continue;
        }
        const std::size_t point_shadow_index = lpt->point_shadow_index;
        const glm::vec3   light_position     = glm::vec3{lpt->world_from_light_camera.get_matrix() * glm::vec4{0.0f, 0.0f, 0.0f, 1.0f}};
        const uint8_t     empty_faces        = get_empty_cube_faces(parameters, cull_views, point_shadow_index, light_position, light_slot, frame_index);
        for (std::size_t face = 0; face < 6; ++face) {
            if (((empty_faces >> face) & 1u) == 0u) {
                request(get_cube_face_selections(parameters, (point_shadow_index * 6) + face));
            }
        }
    }
}

void Shadow_renderer::apply_gpu_counts(const Render_parameters& parameters, const Cull_views& cull_views, Shadow_draw_statistics& statistics)
{
    const Retired_gpu_shadow_counts* const counts = parameters.draw_list_scene->get_retired_gpu_shadow_counts();
    if (counts == nullptr) {
        return;
    }
    const Cull_views::Fitted_frame& counted = cull_views.fitted_frames[counts->frame_index % cull_views.fitted_frames.size()];
    if (!counted.valid || (counted.frame_index != counts->frame_index)) {
        return;
    }
    const auto view_statistics = [counts](const Cull_view view) -> Draw_statistics {
        const std::size_t view_index = static_cast<std::size_t>(view);
        if ((view == Cull_view::none) || (view_index >= counts->views.size())) {
            return Draw_statistics{};
        }
        const Gpu_shadow_view_counts& view_counts = counts->views[view_index];
        ERHE_VERIFY(view_counts.drawn <= view_counts.filtered);
        return Draw_statistics{
            .entry_count  = view_counts.drawn,
            .culled_count = view_counts.filtered - view_counts.drawn
        };
    };
    // Entry and culled counts by the counted frame's passes; the draw list
    // and draw call counts stay the frame's own.
    const auto set_counts = [](Draw_statistics& slot, const Draw_statistics& source) {
        slot.entry_count  = source.entry_count;
        slot.culled_count = source.culled_count;
    };
    statistics.total.entry_count  = 0;
    statistics.total.culled_count = 0;
    const std::vector<Cull_view>& views_2d = counted.views_2d;
    if (statistics.shadow_map_2d.size() < views_2d.size()) {
        statistics.shadow_map_2d.resize(views_2d.size());
    }
    for (std::size_t shadow_index = 0, end = views_2d.size(); shadow_index < end; ++shadow_index) {
        const Draw_statistics pass = view_statistics(views_2d[shadow_index]);
        set_counts(statistics.shadow_map_2d[shadow_index], pass);
        statistics.total.entry_count  += pass.entry_count;
        statistics.total.culled_count += pass.culled_count;
    }
    const std::vector<Cull_view>& views_cube = counted.views_cube;
    const std::size_t             cube_count = views_cube.size() / 6;
    if (statistics.point_cubes.size() < cube_count) {
        statistics.point_cubes.resize(cube_count);
    }
    if (statistics.point_cube_faces.size() < views_cube.size()) {
        statistics.point_cube_faces.resize(views_cube.size());
    }
    for (std::size_t cube = 0; cube < cube_count; ++cube) {
        Draw_statistics cube_counts{};
        for (std::size_t face = 0; face < 6; ++face) {
            const std::size_t     pass_index = (cube * 6) + face;
            const Draw_statistics pass       = view_statistics(views_cube[pass_index]);
            set_counts(statistics.point_cube_faces[pass_index], pass);
            cube_counts.entry_count  += pass.entry_count;
            cube_counts.culled_count += pass.culled_count;
        }
        set_counts(statistics.point_cubes[cube], cube_counts);
        statistics.total.entry_count  += cube_counts.entry_count;
        statistics.total.culled_count += cube_counts.culled_count;
    }
    statistics.gpu_counts_frame_index = counts->frame_index;
}

auto Shadow_renderer::render(const Render_parameters& parameters) -> bool
{
    // The draw-list path classifies the culling views between fit() and
    // draw(), with every other view of the frame.
    ERHE_VERIFY(parameters.draw_list_scene == nullptr);
    fit(parameters, m_immediate_cull_views);
    draw(parameters, m_immediate_cull_views);
    return true;
}

void Shadow_renderer::prewarm_pipelines(
    std::span<const std::unique_ptr<erhe::graphics::Render_pass>>           render_passes,
    const std::vector<std::span<const std::shared_ptr<erhe::scene::Mesh>>>& mesh_spans,
    const Shadow_cull_mode                                                  cull_mode,
    const Shadow_tint                                                       shadow_tint,
    const Shadow_occluder_keys                                              occluder_keys
)
{
    ERHE_PROFILE_FUNCTION();

    // The tint casters (doc/erhe/shadows.md "Transparent shadows"): their
    // keys carry the material, so they are walked per mesh; the variants of
    // the three techniques, and the pipelines of the technique render_passes
    // are built for (a pass with a distance map has three color attachments).
    if (shadow_tint == Shadow_tint::enabled) {
        const Shader_bool_mask tint_bit      = make_shader_bool_mask(Shader_bool::VARIANT_SHADOW_TINT);
        const Shader_bool_mask distance_mask = tint_bit | make_shader_bool_mask(Shader_bool::VARIANT_SHADOW_DISTANCE);
        const Shader_bool_mask cube_mask     = tint_bit | make_shader_bool_mask(Shader_bool::VARIANT_SHADOW_CUBE);
        const std::size_t      cull_index    = static_cast<std::size_t>(cull_mode);
        for (const Shader_bool_mask mask : { tint_bit, distance_mask, cube_mask }) {
            Render_bucket_list tint_buckets;
            for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : mesh_spans) {
                bucket_primitives(
                    tint_buckets,
                    mask,
                    Shader_bool_mask{0},
                    m_mesh_memory,
                    Shader_key{},
                    meshes,
                    shadow_caster_filter,
                    erhe::primitive::Primitive_mode::polygon_fill,
                    Blending_mode_policy::shadow_tint_primitives_only,
                    erhe::primitive::Mesh_variant::optimized
                );
            }
            for (const Render_bucket& bucket : tint_buckets.get_buckets()) {
                const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(bucket.buffer_set.vertex_input_key);
                const erhe::graphics::Reloadable_shader_stages* stages = m_shader_variant_cache.request(bucket.shader_key, &vertex_input.vertex_format, Shader_variant_need::scene).stages;
                if ((stages == nullptr) || (mask == cube_mask)) {
                    continue;
                }
                for (const std::unique_ptr<erhe::graphics::Render_pass>& render_pass : render_passes) {
                    if (!render_pass) {
                        continue;
                    }
                    const bool has_map = (render_pass->get_descriptor().color_attachments[2].texture != nullptr);
                    if (has_map != (mask == distance_mask)) {
                        continue;
                    }
                    const Tint_pass_blend blend = get_tint_pass_blend(
                        has_map ? Tint_pass_map::present : Tint_pass_map::none,
                        (has_map || !m_graphics_device.get_reverse_depth()) ? Tint_depth_nearest::minimum : Tint_depth_nearest::maximum
                    );
                    for (erhe::graphics::Base_render_pipeline* base_pipeline : { &m_tint_pipelines[cull_index], &m_tint_pipelines_depth_clamp[cull_index] }) {
                        for (const bool front_face_flip : { false, true }) {
                            static_cast<void>(
                                base_pipeline->get_pipeline_for(
                                    render_pass->get_descriptor(),
                                    &erhe::graphics::Color_blend_state::color_writes_disabled,
                                    &stages->shader_stages,
                                    vertex_input.vertex_input.get(),
                                    &vertex_input.vertex_format,
                                    front_face_flip,
                                    bucket.double_sided,
                                    erhe::graphics::Indirect_count_draw_support::disabled,
                                    blend.tint
                                )
                            );
                        }
                    }
                }
            }
        }
    }

    // Mirror the runtime bucket walk in render() above: empty environment
    // key, accept_all_variant_signatures policy (material -> nullptr),
    // VARIANT_DEPTH_ONLY forced on.
    const Shader_key environment_key{};
    const Shader_bool_mask boolean_mask_force_enable  = make_shader_bool_mask(Shader_bool::VARIANT_DEPTH_ONLY);
    const Shader_bool_mask boolean_mask_force_disable = 0;

    const erhe::Item_filter& shadow_filter = shadow_caster_filter;

    Render_bucket_list buckets;
    for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : mesh_spans) {
        bucket_primitives(
            buckets,
            boolean_mask_force_enable,
            boolean_mask_force_disable,
            m_mesh_memory,
            environment_key,
            meshes,
            shadow_filter,
            erhe::primitive::Primitive_mode::polygon_fill,
            Blending_mode_policy::opaque_primitives_only, // TODO
            erhe::primitive::Mesh_variant::optimized
        );
    }

    // Draw-list shadow keys (doc/erhe/draw_list_renderer.md R4/R22):
    // the persistent shadow draw lists resolve the coarsened key
    // {USE_SKINNING?} + VARIANT_DEPTH_ONLY with an empty environment and no
    // material bits, one variant per {skinning state, position encoding}. Warm
    // those too, so enabling the draw-list path does not compile on the first
    // shadow frame. Shader_variant_cache is keyed on the Shader_key alone: the
    // vertex format only matters at first compile, and the position (and
    // joints / weights) attributes sit at the same locations in every mesh
    // format. The position encoding is per VARIANT, not per session: the
    // content (base) formats are always float3 while the optimized formats may
    // be snorm16 (doc/erhe/meshoptimizer_integration.md, requirements 9-10), so the
    // optimized formats are warmed beside the content ones. When quantization
    // is off both derive the same key and the extra gets are cache hits.
    // All three sub-variants (depth-only, depth-only + distance, cube): neither the distance
    // technique nor the first point light compiles on the draw-list path.
    const Shader_bool_mask sub_variant_masks[] = {
        make_shader_bool_mask(Shader_bool::VARIANT_DEPTH_ONLY),
        make_shader_bool_mask(Shader_bool::VARIANT_DEPTH_ONLY) | make_shader_bool_mask(Shader_bool::VARIANT_SHADOW_DISTANCE),
        make_shader_bool_mask(Shader_bool::VARIANT_SHADOW_CUBE)
    };
    if (occluder_keys == Shadow_occluder_keys::given_meshes) {
        // The keys the draw lists of these meshes resolve (classify_primitive() in draw_list_scene.cpp).
        std::vector<Shader_key> occluder_key_set;
        for (const std::span<const std::shared_ptr<erhe::scene::Mesh>>& meshes : mesh_spans) {
            for (const std::shared_ptr<erhe::scene::Mesh>& mesh : meshes) {
                if (!mesh || !shadow_filter(mesh->get_flag_bits())) {
                    continue;
                }
                const Vertex_space  vertex_space  = get_vertex_space(*mesh);
                const Vertex_motion vertex_motion = get_vertex_motion(*mesh);
                for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh->get_primitives()) {
                    const erhe::primitive::Primitive* primitive = mesh_primitive.primitive.get();
                    if ((primitive == nullptr) || (primitive->render_shape == nullptr)) {
                        continue;
                    }
                    if (get_shadow_caster_class(mesh_primitive.material.get(), shadow_tint) != Shadow_caster_class::occluder) {
                        continue;
                    }
                    const erhe::primitive::Buffer_mesh* buffer_mesh = primitive->get_resolved_renderable_mesh(
                        erhe::primitive::Mesh_variant::optimized, erhe::primitive::Primitive_mode::polygon_fill
                    ).second;
                    if (buffer_mesh == nullptr) {
                        continue;
                    }
                    const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(buffer_mesh->vertex_input_key);
                    const Shader_key          occluder_key = make_shadow_occluder_key(&vertex_input.vertex_format, vertex_space, vertex_motion);
                    if (std::find(occluder_key_set.begin(), occluder_key_set.end(), occluder_key) != occluder_key_set.end()) {
                        continue;
                    }
                    occluder_key_set.push_back(occluder_key);
                    for (const Shader_bool_mask mask : sub_variant_masks) {
                        Shader_key key = occluder_key;
                        key.bool_mask |= mask;
                        static_cast<void>(m_shader_variant_cache.request(key, &vertex_input.vertex_format, Shader_variant_need::scene));
                    }
                }
            }
        }
    } else {
        // x {node, node with wind, node with the wind stream, world-space, skinned, layer weights} x {content, optimized}:
        // the first optimized-variant caster does not compile either.
        // Derive the position encoding from the very format each variant is
        // compiled against, so the two can never disagree. Shader_variant_cache
        // keys its map on the Shader_key alone, so an encoding-0 key prewarmed
        // against a quantized format would leave every real shadow draw missing
        // the cache and compiling on the render thread.
        auto prewarm = [this](Shader_key key, const erhe::dataformat::Vertex_format& vertex_format) {
            key.set(
                Shader_int::VERTEX_POSITION_ENCODING,
                static_cast<uint32_t>(erhe::dataformat::get_vertex_position_encoding(&vertex_format))
            );
            // Formats the scene may not hold yet: tagged library.
            static_cast<void>(m_shader_variant_cache.request(key, &vertex_format, Shader_variant_need::library));
        };
        for (const Shader_bool_mask mask : sub_variant_masks) {
            Shader_key key{};
            key.bool_mask = mask;
            prewarm(key, m_mesh_memory.vertex_format_not_skinned);
            prewarm(key, m_mesh_memory.vertex_format_not_skinned_optimized);
            key.set(Shader_bool::USE_WIND, true);
            prewarm(key, m_mesh_memory.vertex_format_not_skinned);
            prewarm(key, m_mesh_memory.vertex_format_not_skinned_optimized);
            key.set(Shader_bool::USE_WIND_VERTEX_STREAM, true);
            prewarm(key, m_mesh_memory.vertex_format_wind);
            prewarm(key, m_mesh_memory.vertex_format_wind_optimized);
            key.set(Shader_bool::USE_WIND_VERTEX_STREAM, false);
            key.set(Shader_bool::USE_WIND, false);
            key.set(Shader_bool::WORLD_SPACE_VERTICES, true);
            prewarm(key, m_mesh_memory.vertex_format_not_skinned);
            prewarm(key, m_mesh_memory.vertex_format_not_skinned_optimized);
            key.set(Shader_bool::WORLD_SPACE_VERTICES, false);
            key.set(Shader_bool::USE_SKINNING, true);
            prewarm(key, m_mesh_memory.vertex_format_skinned);
            prewarm(key, m_mesh_memory.vertex_format_skinned_optimized);
            key.set(Shader_bool::USE_SKINNING, false);
            key.set(Shader_bool::USE_LAYER_WEIGHT_STREAM, true);
            prewarm(key, m_mesh_memory.vertex_format_layer_weights);
            prewarm(key, m_mesh_memory.vertex_format_layer_weights_optimized);
        }
    }

    for (const Render_bucket& bucket : buckets.get_buckets()) {
        const Vertex_input_entry& vertex_input = m_mesh_memory.get_vertex_input(bucket.buffer_set.vertex_input_key);

        // Phase 1: shader-module compile (no-op on cache hit).
        const erhe::graphics::Reloadable_shader_stages* reloadable_shader_stages = m_shader_variant_cache.request(
            bucket.shader_key,
            &vertex_input.vertex_format,
            Shader_variant_need::scene
        ).stages;
        if (reloadable_shader_stages == nullptr) {
            continue;
        }

        // Phase 2: force the format-hashed Render_pipeline (and its
        // underlying VkPipeline on Vulkan) to be constructed before
        // the first draw. The ignored return is intentional -- the
        // side effect (cache population) is the goal. Skipped when no
        // render passes are available yet (e.g. orchestrator ran before
        // any Shadow_render_node was created); the runtime will still
        // hit a warm Shader_variant_cache.
        //
        // Both winding variants are warmed regardless of the bucket's
        // determinant: mirroring a mesh is an interactive editor
        // operation, and warming the flipped sibling here avoids a
        // first-mirrored-mesh pipeline-compile hitch. Both the regular
        // and the depth-clamp base pipelines are warmed so toggling
        // Shadow_frustum_fit_settings::depth_clamp does not hitch. Only the
        // active cull mode is warmed -- changing it is a rare settings action
        // that compiles the other mode's pipelines once, on demand.
        const std::size_t cull_index = static_cast<std::size_t>(cull_mode);
        for (const std::unique_ptr<erhe::graphics::Render_pass>& render_pass : render_passes) {
            if (!render_pass) {
                continue;
            }
            for (erhe::graphics::Base_render_pipeline* base_pipeline : { &m_pipelines[cull_index], &m_pipelines_depth_clamp[cull_index] }) {
                for (const bool front_face_flip : { false, true }) {
                    static_cast<void>(
                        base_pipeline->get_pipeline_for(
                            render_pass->get_descriptor(),
                            &erhe::graphics::Color_blend_state::color_writes_disabled,
                            &reloadable_shader_stages->shader_stages,
                            vertex_input.vertex_input.get(),
                            &vertex_input.vertex_format,
                            front_face_flip,
                            bucket.double_sided
                        )
                    );
                }
            }
        }
    }
}

} // namespace erhe::scene_renderer
