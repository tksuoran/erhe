// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_scene_renderer/light_buffer.hpp"
#include "erhe_scene_renderer/buffer_binding_points.hpp"
#include "erhe_scene_renderer/camera_buffer.hpp"
#include "erhe_scene_renderer/shadow_renderer.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_scene_renderer/light_set.hpp"
#include "erhe_renderer/renderer_config.hpp"

#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/span.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/transform.hpp"
#include "erhe_scene_renderer/scene_renderer_log.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cstring>
#include <cmath>
#include <limits>

namespace erhe::scene_renderer {

Light_interface::Light_interface(erhe::graphics::Device& graphics_device, const int max_light_count, const Light_cluster_config& cluster_config)
    : max_light_count    {static_cast<std::size_t>(max_light_count)}
    , light_block        {graphics_device, "light_block",         light_buffer_binding_point,         erhe::graphics::Shader_resource::Type::uniform_block}
    , light_control_block{graphics_device, "light_control_block", light_control_buffer_binding_point, erhe::graphics::Shader_resource::Type::uniform_block}
    , light_array_block{
        graphics_device,
        {
            .name          = "light_array",
            .binding_point = light_array_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , light_shadowed_array_block{
        graphics_device,
        {
            .name          = "light_shadowed_array",
            .binding_point = light_shadowed_array_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , light_shadow_world_array_block{
        graphics_device,
        {
            .name          = "light_shadow_world_array",
            .binding_point = light_shadow_world_array_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , light_cluster_block{
        graphics_device,
        {
            .name          = "light_cluster",
            .binding_point = light_cluster_buffer_binding_point,
            .type          = erhe::graphics::Shader_resource::Type::shader_storage_block,
            .readonly      = true
        }
    }
    , cluster_config     {cluster_config}
    , light_struct       {graphics_device, "Light"}
    , light_shadowed_struct{graphics_device, "Light_shadowed"}
    , light_shadow_world_struct{graphics_device, "Light_shadow_world"}
    , offsets{
        .shadow_texture_compare    = light_block.add_uvec2("shadow_texture_compare"   )->get_offset_in_parent(),
        .shadow_texture_no_compare = light_block.add_uvec2("shadow_texture_no_compare")->get_offset_in_parent(),
        .directional_light_count   = light_block.add_uint ("directional_light_count"  )->get_offset_in_parent(),
        .spot_light_count          = light_block.add_uint ("spot_light_count"         )->get_offset_in_parent(),
        .point_light_count         = light_block.add_uint ("point_light_count"        )->get_offset_in_parent(),
        .directional_shadow_count  = light_block.add_uint ("directional_shadow_count" )->get_offset_in_parent(),
        .spot_shadow_count         = light_block.add_uint ("spot_shadow_count"        )->get_offset_in_parent(),
        .point_shadow_count        = light_block.add_uint ("point_shadow_count"       )->get_offset_in_parent(),
        .brdf_material             = light_block.add_uint ("brdf_material"            )->get_offset_in_parent(),
        .lightmap_flags            = light_block.add_uint ("lightmap_flags"           )->get_offset_in_parent(),
        .brdf_phi_incident_phi     = light_block.add_vec2 ("brdf_phi_incident_phi"    )->get_offset_in_parent(),
        .shadow_debug_light_index  = light_block.add_uint ("shadow_debug_light_index" )->get_offset_in_parent(),
        .shader_debug_range        = light_block.add_float("shader_debug_range"       )->get_offset_in_parent(),
        .ambient_light             = light_block.add_vec4 ("ambient_light"            )->get_offset_in_parent(),
        .shadow_bias_scales        = light_block.add_vec2 ("shadow_bias_scales"       )->get_offset_in_parent(),
        .shadow_normal_offset      = light_block.add_vec2 ("shadow_normal_offset"     )->get_offset_in_parent(),

        .ddgi_grid_origin          = light_block.add_vec4 ("ddgi_grid_origin"         )->get_offset_in_parent(),
        .ddgi_grid_spacing         = light_block.add_vec4 ("ddgi_grid_spacing"        )->get_offset_in_parent(),
        .ddgi_counts               = light_block.add_uvec4("ddgi_counts"              )->get_offset_in_parent(),
        .ddgi_texels               = light_block.add_uvec4("ddgi_texels"              )->get_offset_in_parent(),
        .ddgi_params               = light_block.add_vec4 ("ddgi_params"              )->get_offset_in_parent(),

        .cluster_clip_from_cluster_relative = light_block.add_mat4 ("cluster_clip_from_cluster_relative")->get_offset_in_parent(),
        .cluster_view_origin                = light_block.add_vec4 ("cluster_view_origin"               )->get_offset_in_parent(),
        .cluster_view_axis                  = light_block.add_vec4 ("cluster_view_axis"                 )->get_offset_in_parent(),
        .cluster_slices                     = light_block.add_vec4 ("cluster_slices"                    )->get_offset_in_parent(),
        .cluster_counts                     = light_block.add_uvec4("cluster_counts"                    )->get_offset_in_parent(),

        .variant_axes_0                     = light_block.add_uint ("variant_axes_0"                    )->get_offset_in_parent(),
        .variant_axes_1                     = light_block.add_uint ("variant_axes_1"                    )->get_offset_in_parent(),
        .variant_force_enable               = light_block.add_uint ("variant_force_enable"              )->get_offset_in_parent(),
        .variant_force_disable              = light_block.add_uint ("variant_force_disable"             )->get_offset_in_parent(),

        .light = {
            .position_and_inner_spot_cos  = light_struct.add_vec4("position_and_inner_spot_cos" )->get_offset_in_parent(),
            .direction_and_outer_spot_cos = light_struct.add_vec4("direction_and_outer_spot_cos")->get_offset_in_parent(),
            .radiance_and_range           = light_struct.add_vec4("radiance_and_range"          )->get_offset_in_parent()
        },
        .shadowed = {
            .position_and_inner_spot_cos  = light_shadowed_struct.add_vec4("position_and_inner_spot_cos" )->get_offset_in_parent(),
            .direction_and_outer_spot_cos = light_shadowed_struct.add_vec4("direction_and_outer_spot_cos")->get_offset_in_parent(),
            .radiance_and_range           = light_shadowed_struct.add_vec4("radiance_and_range"          )->get_offset_in_parent(),
            .view_origin                  = light_shadowed_struct.add_vec4("view_origin"                 )->get_offset_in_parent(),
            .shadow_params                = light_shadowed_struct.add_vec4("shadow_params"               )->get_offset_in_parent(),
            .texture_from_view_relative   = light_shadowed_struct.add_mat4("texture_from_view_relative"  )->get_offset_in_parent(),
            .view_relative_from_texture   = light_shadowed_struct.add_mat4("view_relative_from_texture"  )->get_offset_in_parent(),
            .mobile_bias                  = light_shadowed_struct.add_vec4("mobile_bias"                 )->get_offset_in_parent()
        },
        .shadow_world = {
            .texture_from_world = light_shadow_world_struct.add_mat4("texture_from_world")->get_offset_in_parent(),
            .world_from_texture = light_shadow_world_struct.add_mat4("world_from_texture")->get_offset_in_parent()
        },
        .light_struct        = light_array_block.add_struct("lights", &light_struct, erhe::graphics::Shader_resource::unsized_array)->get_offset_in_parent(),
        .shadowed_struct     = light_shadowed_array_block.add_struct("lights", &light_shadowed_struct, erhe::graphics::Shader_resource::unsized_array)->get_offset_in_parent(),
        .shadow_world_struct = light_shadow_world_array_block.add_struct("transforms", &light_shadow_world_struct, erhe::graphics::Shader_resource::unsized_array)->get_offset_in_parent()
    }
    , light_index_offset{
        light_control_block.add_uint("light_index")->get_offset_in_parent()
    }
    , shadow_map_resolution_offset{
        light_control_block.add_float("shadow_map_resolution")->get_offset_in_parent()
    }
    , shadow_sampler_compare{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter        = erhe::graphics::Filter::nearest,
            .mag_filter        = erhe::graphics::Filter::nearest,
            .mipmap_mode       = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode      = {
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge
            },
            .compare_enable    = true,
            // Comparison op is baked here from the engine-wide reverse_depth
            // setting because the descriptor set layout pins this sampler as
            // an immutable sampler -- the Vulkan portability subset on
            // MoltenVK refuses comparison samplers via push descriptors, so
            // direction has to be fixed at engine init.
            .compare_operation = graphics_device.get_reverse_depth()
                ? erhe::graphics::Compare_operation::greater_or_equal
                : erhe::graphics::Compare_operation::less_or_equal,
            .lod_bias     = 0.0f,
            .max_lod      = 0.0f,
            .min_lod      = 0.0f,
            .debug_label  = "Light_interface::shadow_sampler_compare"
        }
    }
    , shadow_sampler_no_compare{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter     = erhe::graphics::Filter::nearest,
            .mag_filter     = erhe::graphics::Filter::nearest,
            .mipmap_mode    = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode   = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .compare_enable = false,
            .lod_bias       = 0.0f,
            .max_lod        = 0.0f,
            .min_lod        = 0.0f,
            .debug_label    = "Light_interface::shadow_sampler_no_compare"
        }
    }
    , shadow_sampler_compare_linear{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter        = erhe::graphics::Filter::linear,
            .mag_filter        = erhe::graphics::Filter::linear,
            .mipmap_mode       = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode      = {
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge
            },
            .compare_enable    = true,
            .compare_operation = graphics_device.get_reverse_depth()
                ? erhe::graphics::Compare_operation::greater_or_equal
                : erhe::graphics::Compare_operation::less_or_equal,
            .lod_bias     = 0.0f,
            .max_lod      = 0.0f,
            .min_lod      = 0.0f,
            .debug_label  = "Light_interface::shadow_sampler_compare_linear"
        }
    }
    , lightmap_sampler{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter     = erhe::graphics::Filter::linear,
            .mag_filter     = erhe::graphics::Filter::linear,
            .mipmap_mode    = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode   = {
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge
            },
            .compare_enable = false,
            .lod_bias       = 0.0f,
            .max_lod        = 0.0f,
            .min_lod        = 0.0f,
            .debug_label    = "Light_interface::lightmap_sampler"
        }
    }
    , shadow_sampler_tint{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter     = erhe::graphics::Filter::linear,
            .mag_filter     = erhe::graphics::Filter::linear,
            .mipmap_mode    = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode   = { erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge, erhe::graphics::Sampler_address_mode::clamp_to_edge },
            .compare_enable = false,
            .lod_bias       = 0.0f,
            .max_lod        = 0.0f,
            .min_lod        = 0.0f,
            .debug_label    = "Light_interface::shadow_sampler_tint"
        }
    }
    , ddgi_sampler{
        graphics_device,
        erhe::graphics::Sampler_create_info{
            .min_filter     = erhe::graphics::Filter::linear,
            .mag_filter     = erhe::graphics::Filter::linear,
            .mipmap_mode    = erhe::graphics::Sampler_mipmap_mode::not_mipmapped,
            .address_mode   = {
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge,
                erhe::graphics::Sampler_address_mode::clamp_to_edge
            },
            .compare_enable = false,
            .lod_bias       = 0.0f,
            .max_lod        = 0.0f,
            .min_lod        = 0.0f,
            .debug_label    = "Light_interface::ddgi_sampler"
        }
    }
{
    // Cluster headers and light lists (light_cluster.hpp).
    light_cluster_block.add_uint("data", erhe::graphics::Shader_resource::unsized_array);

    // The std430 record sizes the shaders index with (doc/erhe/scene_renderer.md
    // "Light records"): every member is a vec4 or mat4, so no padding.
    ERHE_VERIFY(light_struct.get_size_bytes()              == 48);
    ERHE_VERIFY(light_shadowed_struct.get_size_bytes()     == 224);
    ERHE_VERIFY(light_shadow_world_struct.get_size_bytes() == 128);
}

auto Light_interface::get_sampler(const bool compare) const -> const erhe::graphics::Sampler*
{
    return compare ? &shadow_sampler_compare : &shadow_sampler_no_compare;
}

Light_buffer::Light_buffer(
    erhe::graphics::Device&         graphics_device,
    erhe::graphics::Command_buffer& init_command_buffer,
    Light_interface&                light_interface
)
    : m_graphics_device{graphics_device}
    , m_light_interface{light_interface}
    , m_light_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Light_buffer::m_light_buffer",
        light_interface.light_block.get_binding_point()
    }
    , m_light_array_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::storage,
        "Light_buffer::m_light_array_buffer",
        light_interface.light_array_block.get_binding_point()
    }
    , m_light_shadowed_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::storage,
        "Light_buffer::m_light_shadowed_buffer",
        light_interface.light_shadowed_array_block.get_binding_point()
    }
    , m_light_shadow_world_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::storage,
        "Light_buffer::m_light_shadow_world_buffer",
        light_interface.light_shadow_world_array_block.get_binding_point()
    }
    , m_light_cluster_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::storage,
        "Light_buffer::m_light_cluster_buffer",
        light_interface.light_cluster_block.get_binding_point()
    }
    , m_control_buffer{
        graphics_device,
        erhe::graphics::Buffer_target::uniform,
        "Light_buffer::m_control_buffer",
        light_interface.light_control_block.get_binding_point()
    }
    , m_fallback_shadow_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst | erhe::graphics::Image_usage_flag_bit_mask::depth_stencil_attachment,
                .type              = erhe::graphics::Texture_type::texture_2d_array,
                .pixelformat       = graphics_device.choose_depth_stencil_format(erhe::graphics::format_flag_require_depth, 0),
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .array_layer_count = 1,
                .debug_label       = "Light_buffer::m_fallback_shadow_texture"
            }
        )
    }
    , m_fallback_ddgi_rgba_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d,
                .pixelformat       = erhe::dataformat::Format::format_16_vec4_float,
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .debug_label       = "Light_buffer::m_fallback_ddgi_rgba_texture"
            }
        )
    }
    , m_fallback_ddgi_rg_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d,
                .pixelformat       = erhe::dataformat::Format::format_16_vec2_float,
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .debug_label       = "Light_buffer::m_fallback_ddgi_rg_texture"
            }
        )
    }
    , m_fallback_distance_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d_array,
                .pixelformat       = erhe::dataformat::Format::format_32_scalar_float,
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .array_layer_count = 1,
                .debug_label       = "Light_buffer::m_fallback_distance_texture"
            }
        )
    }
    , m_fallback_point_cube_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_cube_map_array,
                .pixelformat       = erhe::dataformat::Format::format_32_scalar_float,
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .array_layer_count = 6, // one cube (6 faces)
                .debug_label       = "Light_buffer::m_fallback_point_cube_texture"
            }
        )
    }
    , m_fallback_lightmap_texture{
        std::make_shared<erhe::graphics::Texture>(
            graphics_device,
            erhe::graphics::Texture_create_info {
                .device            = graphics_device,
                .usage_mask        = erhe::graphics::Image_usage_flag_bit_mask::sampled | erhe::graphics::Image_usage_flag_bit_mask::transfer_dst,
                .type              = erhe::graphics::Texture_type::texture_2d,
                .pixelformat       = erhe::dataformat::Format::format_32_vec4_float,
                .width             = 1,
                .height            = 1,
                .depth             = 1,
                .debug_label       = "Light_buffer::m_fallback_lightmap_texture"
            }
        )
    }
{
    // Initialize fallback shadow texture contents (clear to far-plane depth) and
    // leave it in DEPTH_STENCIL_READ_ONLY_OPTIMAL. A bare UNDEFINED -> READ_ONLY
    // transition would discard contents and is flagged by the validation layer
    // as a best-practices error.
    init_command_buffer.clear_texture(*m_fallback_shadow_texture.get(), {1.0, 0.0, 0.0, 0.0});
    // Same for the distance-map fallback (color R32F light distances): clear to
    // a large distance so a stray sample resolves to "lit", like the distance
    // map's own clear value. The shader's max_u32 sentinel normally
    // short-circuits before sampling, so the exact value only matters defensively.
    init_command_buffer.clear_texture(*m_fallback_distance_texture.get(), {1.0e30, 0.0, 0.0, 0.0});
    // Point-shadow cube fallback (R32F radial distance): clear to a large
    // distance so any sample reads "occluder very far away" => lit. Bound
    // whenever no point shadow cube array is active.
    init_command_buffer.clear_texture(*m_fallback_point_cube_texture.get(), {1.0e30, 0.0, 0.0, 0.0});
    // Lightmap fallback: black (no baked light). The per-primitive scale
    // gate normally short-circuits before sampling.
    init_command_buffer.clear_texture(*m_fallback_lightmap_texture.get(), {0.0, 0.0, 0.0, 0.0});
    // DDGI fallbacks: black irradiance, zero distance, inactive probe. The
    // ddgi_counts.w gate normally short-circuits before sampling.
    init_command_buffer.clear_texture(*m_fallback_ddgi_rgba_texture.get(), {0.0, 0.0, 0.0, 0.0});
    init_command_buffer.clear_texture(*m_fallback_ddgi_rg_texture.get(),   {0.0, 0.0, 0.0, 0.0});
}

namespace {

// Largest |texture depth| over the corners of the caster bounds, at least 1
// (doc/erhe/shadows.md "Minimum bias", raster term under depth clamp). With
// depth clamp the rasterizer clips a caster primitive only against the x / y
// planes of the clip volume, so every vertex it interpolates lies on the
// primitive, inside its mesh's world AABB; the texture depth of the
// orthographic directional projection is an affine function of the position,
// so its extremes over a box are at the corners. Evaluated in double,
// relative to the light's view origin, and rounded up to float.
[[nodiscard]] auto get_max_caster_texture_depth(
    const glm::dmat4&                       texture_from_view_relative,
    const glm::vec3&                        view_origin,
    const std::span<const erhe::math::Aabb> caster_world_aabbs
) -> float
{
    const glm::dvec4 row_z{texture_from_view_relative[0].z, texture_from_view_relative[1].z, texture_from_view_relative[2].z, texture_from_view_relative[3].z};
    const glm::dvec4 row_w{texture_from_view_relative[0].w, texture_from_view_relative[1].w, texture_from_view_relative[2].w, texture_from_view_relative[3].w};
    const glm::dvec3 origin{view_origin};
    double max_depth = 1.0;
    for (const erhe::math::Aabb& aabb : caster_world_aabbs) {
        const glm::dvec3 lo = glm::dvec3{aabb.min} - origin;
        const glm::dvec3 hi = glm::dvec3{aabb.max} - origin;
        for (int corner = 0; corner < 8; ++corner) {
            const glm::dvec4 p{
                ((corner & 1) != 0) ? hi.x : lo.x,
                ((corner & 2) != 0) ? hi.y : lo.y,
                ((corner & 4) != 0) ? hi.z : lo.z,
                1.0
            };
            const double depth = glm::dot(row_z, p) / glm::dot(row_w, p);
            max_depth = std::max(max_depth, std::abs(depth));
        }
    }
    return (max_depth <= 1.0)
        ? 1.0f
        : std::nextafter(static_cast<float>(max_depth), std::numeric_limits<float>::infinity());
}

// Bound on the fp32 rounding of any caster vertex position in the shadow
// passes of a light whose view origin is view_origin (doc/erhe/shadows.md
// "Minimum bias", position term; Light_shadow_limits::caster_vertex_rounding).
// standard.vert computes a vertex as linear * node_position +
// (translation - view_origin), a four-term fp32 sum per component: at most
// gamma_4 = 4u times the magnitudes it adds, plus the rounding of the
// translation difference (u), which passes through the sum: 4u sum_j
// |linear_ij| |x_j| + 5u |t_i| per component, largest at the corner of the
// mesh's node-space bounds with the largest |coordinate| per axis
// (Caster_vertex_extent::node_abs_extent). The length over the components,
// the largest over the casters, evaluated in double and rounded up to float.
[[nodiscard]] auto get_max_caster_vertex_rounding(
    const glm::vec3&                             view_origin,
    const std::span<const Caster_vertex_extent>  caster_vertex_extents
) -> float
{
    constexpr double unit_roundoff = 1.0 / 16777216.0; // 2^-24
    const glm::dvec3 origin{view_origin};
    double max_rounding = 0.0;
    for (const Caster_vertex_extent& extent : caster_vertex_extents) {
        const glm::dmat3 linear{extent.world_from_node_linear};
        const glm::dvec3 abs_extent{extent.node_abs_extent};
        const glm::dvec3 abs_translation = glm::abs(glm::dvec3{extent.world_translation} - origin);
        glm::dvec3 rounding{0.0};
        for (int row = 0; row < 3; ++row) {
            const double magnitudes =
                (std::abs(linear[0][row]) * abs_extent.x) +
                (std::abs(linear[1][row]) * abs_extent.y) +
                (std::abs(linear[2][row]) * abs_extent.z);
            rounding[row] = ((4.0 * unit_roundoff) * magnitudes) + ((5.0 * unit_roundoff) * abs_translation[row]);
        }
        max_rounding = std::max(max_rounding, glm::length(rounding));
    }
    return (max_rounding <= 0.0)
        ? 0.0f
        : std::nextafter(static_cast<float>(max_rounding), std::numeric_limits<float>::infinity());
}

} // anonymous namespace

auto get_spot_distance_min_resolution(const float outer_spot_angle, const erhe::scene::Shadow_map_footprint footprint) -> float
{
    // The receiver meets its own ray at |N . d| >= 0.05 (the grazing limit)
    // and the determined-plane rule admits a normal error of up to half of
    // that; each tap ray has to keep |N . d| above the error, so the tap rays
    // may deviate from the receiver's ray by less than 0.05 - 0.025.
    constexpr float grazing_cos        = 0.05f;
    constexpr float max_ray_deviation  = grazing_cos - (0.5f * grazing_cos);
    constexpr float caster_snap_texels = 1.0f / 256.0f;
    const float half_angle = 0.5f * outer_spot_angle;
    if (half_angle >= (0.5f * glm::pi<float>())) {
        return std::numeric_limits<float>::infinity();
    }
    const float tan_half_outer   = std::tan(std::max(half_angle, 0.0f));
    const float reach_texels     = footprint.tap_reach_texels + caster_snap_texels;
    const float margin_texels    = footprint.get_coverage_margin_texels();
    return (2.0f * margin_texels) + ((2.0f * std::sqrt(2.0f) * reach_texels * tan_half_outer) / max_ray_deviation);
}

void Light_projections::report_distance_fallbacks()
{
    // Called once per shadow pass with the distance technique active; logs
    // only the lights whose fallback state changed since the previous call.
    std::swap(previous_distance_fallback_light_ids, distance_fallback_light_ids);
    distance_fallback_light_ids.clear();
    const float map_resolution = static_cast<float>(std::min(parameters.shadow_map_viewport.width, parameters.shadow_map_viewport.height));
    for (std::size_t slot = 0, end = light_projection_transforms.size(); slot < end; ++slot) {
        const erhe::scene::Light_projection_transforms& transforms = light_projection_transforms[slot];
        if ((transforms.light == nullptr) || light_shadow_limits[slot].distance_rays_valid || !transforms.is_shadow_mapped()) {
            continue;
        }
        const std::size_t id = transforms.light->get_id();
        distance_fallback_light_ids.push_back(id);
        if (std::find(previous_distance_fallback_light_ids.begin(), previous_distance_fallback_light_ids.end(), id) == previous_distance_fallback_light_ids.end()) {
            log_render->info(
                "Spot light '{}': outer cone {:.1f} deg with a {:.1f} texel filter reach needs a {:.0f} texel shadow map for the distance technique, the map has {:.0f}: shadowed with the depth technique",
                transforms.light->get_name(),
                glm::degrees(transforms.light->get_outer_spot_angle()),
                parameters.shadow_map_footprint.tap_reach_texels,
                std::ceil(get_spot_distance_min_resolution(transforms.light->get_outer_spot_angle(), parameters.shadow_map_footprint)),
                map_resolution
            );
        }
    }
    for (std::size_t slot = 0, end = light_projection_transforms.size(); slot < end; ++slot) {
        const erhe::scene::Light_projection_transforms& transforms = light_projection_transforms[slot];
        if ((transforms.light == nullptr) || !light_shadow_limits[slot].distance_rays_valid || !transforms.is_shadow_mapped()) {
            continue;
        }
        const std::size_t id = transforms.light->get_id();
        if (std::find(previous_distance_fallback_light_ids.begin(), previous_distance_fallback_light_ids.end(), id) != previous_distance_fallback_light_ids.end()) {
            log_render->info("Spot light '{}': shadowed with the distance technique again", transforms.light->get_name());
        }
    }
}

void Light_projections::reset_distance_fallbacks()
{
    distance_fallback_light_ids.clear();
    previous_distance_fallback_light_ids.clear();
}

void Shadow_fit_cache::clear()
{
    m_extents = Caster_extents_identity{};
    m_entries.clear();
}

void Shadow_fit_cache::begin_apply(const Caster_extents_identity& extents)
{
    // Entries were computed from the extents of m_extents; other extents
    // (or unknown ones) leave none of them valid.
    if (!extents.is_known() || !(extents == m_extents)) {
        m_entries.clear();
    }
    m_extents = extents;
    ++m_apply_serial;
}

void Shadow_fit_cache::end_apply()
{
    // Lights this apply() did not fit (removed, no longer shadow-mapped):
    // dropped, so the entries stay bounded by the shadow-mapped lights.
    std::erase_if(m_entries, [this](const Entry& entry) { return entry.apply_serial != m_apply_serial; });
}

auto Shadow_fit_cache::find(const std::size_t light_id, const glm::vec3& view_origin) -> Entry*
{
    if (!m_extents.is_known()) {
        return nullptr;
    }
    for (Entry& entry : m_entries) {
        if (
            (entry.light_id == light_id) &&
            (std::memcmp(&entry.view_origin, &view_origin, sizeof(glm::vec3)) == 0)
        ) {
            entry.apply_serial = m_apply_serial;
            return &entry;
        }
    }
    return nullptr;
}

auto Shadow_fit_cache::store(const std::size_t light_id, const glm::vec3& view_origin, const float caster_vertex_rounding) -> uint64_t
{
    if (!m_extents.is_known()) {
        return 0;
    }
    const Entry stored{
        .light_id               = light_id,
        .view_origin            = view_origin,
        .caster_vertex_rounding = caster_vertex_rounding,
        .apply_serial           = m_apply_serial,
        .computed_serial        = ++m_computed_serial
    };
    for (Entry& entry : m_entries) {
        if (entry.light_id == light_id) {
            entry = stored;
            return stored.computed_serial;
        }
    }
    m_entries.push_back(stored);
    return stored.computed_serial;
}

void Light_projections::clear()
{
    view_buffers.reset();
    light_projection_transforms.clear();
    light_view_relative_transforms.clear();
    light_shadow_limits.clear();
    light_fit_reused.clear();
    light_fit_serials.clear();
    fit_reused_count = 0;
    light_partition = Light_layer_partition{};
    shadow_map_2d_slots.clear();
    point_shadow_slots.clear();
    shadow_map_texture      = {};
    shadow_distance_texture = {};
    shadow_cube_texture     = {};
    shadow_tint_texture            = {};
    shadow_tint_depth_texture      = {};
    shadow_cube_tint_texture       = {};
    shadow_cube_tint_depth_texture = {};
    fit_debug_data.clear();
}

void Light_projections::apply(
    const Light_set&                                light_set,
    const erhe::scene::Camera_snapshot*             view_camera,
    const erhe::math::Viewport&                     view_camera_viewport,
    const erhe::math::Viewport&                     light_texture_viewport,
    const std::shared_ptr<erhe::graphics::Texture>& in_shadow_map_texture,
    const bool                                      reverse_depth,
    const erhe::math::Depth_range                   depth_range,
    const erhe::math::Coordinate_conventions&       conventions,
    const std::span<const erhe::math::Aabb>         in_caster_world_aabbs,
    const std::span<const erhe::math::Aabb>         in_receiver_world_aabbs,
    const erhe::scene::Shadow_frustum_fit_settings* fit_settings,
    const erhe::scene::Shadow_map_footprint         shadow_map_footprint,
    const std::span<const Caster_vertex_extent>     in_caster_vertex_extents,
    Shadow_fit_cache* const                         fit_cache,
    const Caster_extents_identity&                  caster_extents_identity
)
{
    ERHE_PROFILE_FUNCTION();
    // The AABB spans point directly at caller storage. They are consumed only
    // by the per-light fit calls in the loop below and reset right after it,
    // so the member parameters (which outlives this call) never holds dangling
    // spans and no per-frame copy of the AABBs is needed.
    // Invalidate (not clear - buffers keep capacity) the cross-light receiver
    // cache; the first tight directional fit of this pass refills it.
    fit_receiver_cache.valid = false;
    view_buffers.reset();
    parameters = erhe::scene::Light_projection_parameters{
        .view_camera          = view_camera,
        .main_camera_viewport = view_camera_viewport,
        .shadow_map_viewport  = light_texture_viewport,
        .reverse_depth        = reverse_depth,
        .depth_range          = depth_range,
        .conventions          = conventions,
        .shadow_map_footprint = shadow_map_footprint,
        .fit_settings         = fit_settings,
        .caster_world_aabbs   = in_caster_world_aabbs,
        .receiver_world_aabbs = in_receiver_world_aabbs,
        .receiver_cache       = &fit_receiver_cache,
        .fit_scratch          = &fit_scratch
    };
    shadow_map_texture = in_shadow_map_texture;

    // The resolved light set already holds the slot layout (type major,
    // shadow-mapped prefix per type) and the light layer partition; only the
    // shaded lights are in it, in slot order. Copy the layout so this
    // Light_projections stays self-contained for the frame (Light_buffer::
    // update and the forward pass partition read it), then compute the
    // projection transforms per slot.
    const std::vector<erhe::scene::Light_snapshot>& lights = light_set.get_lights();
    light_partition     = light_set.get_partition();
    shadow_map_2d_slots = light_set.get_shadow_map_2d_slots();
    point_shadow_slots  = light_set.get_point_shadow_slots();

    light_projection_transforms.clear();
    light_projection_transforms.reserve(lights.size());
    light_view_relative_transforms.clear();
    light_view_relative_transforms.reserve(lights.size());
    light_shadow_limits.clear();
    light_shadow_limits.reserve(lights.size());
    light_fit_reused.clear();
    light_fit_reused.reserve(lights.size());
    light_fit_serials.clear();
    light_fit_serials.reserve(lights.size());
    fit_reused_count = 0;
    if (fit_cache != nullptr) {
        fit_cache->begin_apply(caster_extents_identity);
    }
    const glm::dmat4 texture_from_clip{erhe::scene::Light::get_texture_from_clip(depth_range, conventions)};
    // Depth clamp applies to the directional passes only (Shadow_renderer);
    // their raster bound then comes from the caster bounds.
    const bool  directional_depth_clamp = (fit_settings != nullptr) && fit_settings->depth_clamp;
    const float map_resolution          = static_cast<float>(std::min(light_texture_viewport.width, light_texture_viewport.height));

    const bool collect_fit_debug = (fit_settings != nullptr) && fit_settings->collect_debug;
    fit_debug_data.clear();
    if (collect_fit_debug) {
        fit_debug_data.resize(lights.size());
    }

    // Slot i of the light UBO = lights[i]; the fragment shader's per-type
    // light loops cover [type base, type base + partition counts) with the
    // shadow-mapped lights first (see Light_set).
    for (std::size_t slot = 0, end = lights.size(); slot < end; ++slot) {
        const erhe::scene::Light_snapshot& light = lights[slot];
        parameters.fit_debug_out = collect_fit_debug ? &fit_debug_data[slot] : nullptr;
        // The slot layout already says which lights get a shadow map this
        // frame (the loops below assign the indices); only those pay for the
        // content-fitted projection.
        const bool slot_is_shadow_mapped =
            (std::find(shadow_map_2d_slots.begin(), shadow_map_2d_slots.end(), slot) != shadow_map_2d_slots.end()) ||
            (std::find(point_shadow_slots.begin(),  point_shadow_slots.end(),  slot) != point_shadow_slots.end());
        const erhe::scene::Light_shadow_use shadow_use = slot_is_shadow_mapped
            ? erhe::scene::Light_shadow_use::shadow_mapped
            : erhe::scene::Light_shadow_use::none;
        light_projection_transforms.push_back(light.projection_transforms(parameters, shadow_use));
        erhe::scene::Light_projection_transforms& transforms = light_projection_transforms.back();
        transforms.index              = slot;
        transforms.shadow_index       = std::numeric_limits<std::size_t>::max();
        transforms.point_shadow_index = std::numeric_limits<std::size_t>::max();

        Light_view_relative_transforms& view_relative = light_view_relative_transforms.emplace_back();
        Light_shadow_limits&            limits        = light_shadow_limits.emplace_back();
        uint8_t&                        reused        = light_fit_reused.emplace_back(uint8_t{0});
        uint64_t&                       fit_serial    = light_fit_serials.emplace_back(uint64_t{0});
        if (!slot_is_shadow_mapped) {
            // Only the shadow records read the view-relative matrices and the
            // bias limits (Light_buffer::write_light_records()).
            continue;
        }

        // Composed exactly as the shadow pass camera block composes its
        // clip_from_view_relative (same fp32 inputs, same function), then
        // inverted in double.
        const glm::mat4& world_from_light_camera = transforms.world_from_light_camera.get_matrix();
        view_relative.view_origin = get_view_origin(world_from_light_camera);
        // A function of the view origin and the extents alone: reused while
        // both are unchanged (Shadow_fit_cache).
        Shadow_fit_cache::Entry* const cached = (fit_cache != nullptr) ? fit_cache->find(light.get_id(), view_relative.view_origin) : nullptr;
        if (cached != nullptr) {
            limits.caster_vertex_rounding = cached->caster_vertex_rounding;
            fit_serial = cached->computed_serial;
            reused = uint8_t{1};
            ++fit_reused_count;
        } else {
            limits.caster_vertex_rounding = get_max_caster_vertex_rounding(view_relative.view_origin, in_caster_vertex_extents);
            if (fit_cache != nullptr) {
                fit_serial = fit_cache->store(light.get_id(), view_relative.view_origin, limits.caster_vertex_rounding);
            }
        }
        const erhe::scene::Light_type light_type = light.get_light_type();
        if (light_type != erhe::scene::Light_type::point) {
            const glm::dmat4 texture_from_view_relative = texture_from_clip * get_clip_from_view_relative(
                transforms.clip_from_light_camera.get_matrix(), world_from_light_camera, view_relative.view_origin
            );
            view_relative.texture_from_view_relative = glm::mat4{texture_from_view_relative};
            view_relative.view_relative_from_texture = glm::mat4{glm::inverse(texture_from_view_relative)};
            if ((light_type == erhe::scene::Light_type::directional) && directional_depth_clamp) {
                limits.raster_vertex_depth = get_max_caster_texture_depth(texture_from_view_relative, view_relative.view_origin, in_caster_world_aabbs);
            }
        }
        if (light_type == erhe::scene::Light_type::spot) {
            limits.distance_rays_valid = (map_resolution >= get_spot_distance_min_resolution(light.get_outer_spot_angle(), shadow_map_footprint));
        }
    }
    if (fit_cache != nullptr) {
        fit_cache->end_apply();
    }
    parameters.fit_debug_out        = nullptr;
    parameters.caster_world_aabbs   = {};
    parameters.receiver_world_aabbs = {};

    // Shadow layers: 2D shadow map array layer i (= Shadow_renderer render
    // pass i) belongs to slot shadow_map_2d_slots[i] (directional, then spot);
    // point shadow cube i to slot point_shadow_slots[i]. Point lights never
    // get a 2D layer (their shadow_index stays max(), which makes the 2D
    // shadow loop skip them via the render_passes.size() gate); the receiver
    // reads shadow_index / point_shadow_index from the light UBO.
    for (std::size_t i = 0, end = shadow_map_2d_slots.size(); i < end; ++i) {
        light_projection_transforms[shadow_map_2d_slots[i]].shadow_index = i;
    }
    for (std::size_t i = 0, end = point_shadow_slots.size(); i < end; ++i) {
        light_projection_transforms[point_shadow_slots[i]].point_shadow_index = i;
    }

    SPDLOG_LOGGER_TRACE(
        log_render,
        "light_projection_transforms.size() = {}",
        light_projection_transforms.size()
    );
}

auto Light_projections::get_light_projection_transforms_for_light_id(const std::size_t light_id) -> erhe::scene::Light_projection_transforms*
{
    for (erhe::scene::Light_projection_transforms& i : light_projection_transforms) {
        if ((i.light != nullptr) && (i.light->get_id() == light_id)) {
            return &i;
        }
    }
    return nullptr;
}

auto Light_projections::get_light_projection_transforms_for_light_id(const std::size_t light_id) const -> const erhe::scene::Light_projection_transforms*
{
    for (const erhe::scene::Light_projection_transforms& i : light_projection_transforms) {
        if ((i.light != nullptr) && (i.light->get_id() == light_id)) {
            return &i;
        }
    }
    return nullptr;
}

auto Light_buffer::get_light_count(const Light_projections* light_projections) const -> std::size_t
{
    return (light_projections != nullptr)
        ? std::min(light_projections->light_projection_transforms.size(), m_light_interface.max_light_count)
        : std::size_t{0};
}

namespace {

// Shaded and shadow-mapped light counts per type of a resolved light set,
// the light_block header counts.
class Light_type_counts
{
public:
    uint32_t directional       {0u};
    uint32_t spot              {0u};
    uint32_t point             {0u};
    uint32_t directional_shadow{0u};
    uint32_t spot_shadow       {0u};
    uint32_t point_shadow      {0u};
};

[[nodiscard]] auto get_light_type_counts(const Light_projections* light_projections, const std::size_t light_count) -> Light_type_counts
{
    // A light is shadow-mapped iff it got a shadow layer / cube, not merely
    // cast_shadow. Without light projections the counts stay 0.
    Light_type_counts counts{};
    for (std::size_t light_index = 0; light_index < light_count; ++light_index) {
        const erhe::scene::Light_projection_transforms& light_projection_transforms = light_projections->light_projection_transforms[light_index];
        const erhe::scene::Light_snapshot* const light = light_projection_transforms.light;
        ERHE_VERIFY(light != nullptr);
        const bool shadow_mapped = light_projection_transforms.is_shadow_mapped();
        switch (light->get_light_type()) {
            case erhe::scene::Light_type::directional: ++counts.directional; counts.directional_shadow += shadow_mapped ? 1u : 0u; break;
            case erhe::scene::Light_type::spot:        ++counts.spot;        counts.spot_shadow        += shadow_mapped ? 1u : 0u; break;
            case erhe::scene::Light_type::point:       ++counts.point;       counts.point_shadow       += shadow_mapped ? 1u : 0u; break;
            default: break;
        }
    }
    return counts;
}

// The shadow record index of a shadow-mapped slot: the slot less the
// unshadowed slots before it. Slots are type major with the shadow-mapped
// lights first within a type, so those are the unshadowed directional slots
// for a spot light and the unshadowed directional and spot slots for a point
// light. erhe_light_shadow_record() (erhe_light_record.glsl) is the same formula
// over the light_block counts.
[[nodiscard]] auto get_shadow_record_index(const std::size_t slot, const Light_type_counts& counts) -> std::size_t
{
    const std::size_t directional_unshadowed = counts.directional - counts.directional_shadow;
    const std::size_t spot_unshadowed        = counts.spot        - counts.spot_shadow;
    if (slot < counts.directional) {
        return slot;
    }
    if (slot < (counts.directional + counts.spot)) {
        return slot - directional_unshadowed;
    }
    return slot - directional_unshadowed - spot_unshadowed;
}

[[nodiscard]] auto to_float_index(const std::size_t index) -> float
{
    // Layers and cubes are small: exact in float. A missing one (max()) is
    // written as -1, which no lookup reads.
    return (index == std::numeric_limits<std::size_t>::max()) ? -1.0f : static_cast<float>(index);
}

} // anonymous namespace

auto Light_buffer::get_shadow_count(const Light_projections* light_projections, const std::size_t light_count) const -> std::size_t
{
    if (light_projections == nullptr) {
        return 0;
    }
    // Every shadow-mapped slot is a shaded slot (Light_set hands the shadow
    // slots out of the shaded ones).
    for (const std::size_t slot : light_projections->shadow_map_2d_slots) {
        ERHE_VERIFY(slot < light_count);
    }
    for (const std::size_t slot : light_projections->point_shadow_slots) {
        ERHE_VERIFY(slot < light_count);
    }
    return light_projections->shadow_map_2d_slots.size() + light_projections->point_shadow_slots.size();
}

auto Light_buffer::get_array_bytes(const std::size_t offset, const erhe::graphics::Shader_resource& record, const std::size_t count) const -> std::size_t
{
    // An empty array still gets one zero record: a storage range cannot be empty.
    return offset + (std::max(count, std::size_t{1}) * record.get_size_bytes());
}

void Light_buffer::write_light_records(
    const Light_projections*           light_projections,
    const std::size_t                  light_count,
    const std::size_t                  shadow_count,
    erhe::graphics::Ring_buffer_range& out_lights,
    erhe::graphics::Ring_buffer_range& out_shadowed,
    erhe::graphics::Ring_buffer_range& out_shadow_worlds
)
{
    ERHE_PROFILE_FUNCTION();

    using erhe::graphics::as_span;
    using erhe::graphics::write;
    using vec3 = glm::vec3;
    using vec4 = glm::vec4;
    using mat4 = glm::mat4;

    const Light_block& offsets = m_light_interface.offsets;
    const erhe::graphics::Shader_resource& light_record        = m_light_interface.light_struct;
    const erhe::graphics::Shader_resource& shadowed_record     = m_light_interface.light_shadowed_struct;
    const erhe::graphics::Shader_resource& shadow_world_record = m_light_interface.light_shadow_world_struct;
    const std::size_t lights_bytes        = get_array_bytes(offsets.light_struct,        light_record,        light_count);
    const std::size_t shadowed_bytes      = get_array_bytes(offsets.shadowed_struct,     shadowed_record,     shadow_count);
    const std::size_t shadow_worlds_bytes = get_array_bytes(offsets.shadow_world_struct, shadow_world_record, shadow_count);
    out_lights        = m_light_array_buffer       .acquire(erhe::graphics::Ring_buffer_usage::CPU_write, lights_bytes);
    out_shadowed      = m_light_shadowed_buffer    .acquire(erhe::graphics::Ring_buffer_usage::CPU_write, shadowed_bytes);
    out_shadow_worlds = m_light_shadow_world_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, shadow_worlds_bytes);
    const std::span<std::byte> lights        = out_lights       .get_span();
    const std::span<std::byte> shadowed      = out_shadowed     .get_span();
    const std::span<std::byte> shadow_worlds = out_shadow_worlds.get_span();
    ERHE_VERIFY(lights.size_bytes()        >= lights_bytes);
    ERHE_VERIFY(shadowed.size_bytes()      >= shadowed_bytes);
    ERHE_VERIFY(shadow_worlds.size_bytes() >= shadow_worlds_bytes);
    if (light_count == 0) {
        memset(lights.data() + offsets.light_struct, 0, light_record.get_size_bytes());
    }
    if (shadow_count == 0) {
        memset(shadowed.data()      + offsets.shadowed_struct,     0, shadowed_record.get_size_bytes());
        memset(shadow_worlds.data() + offsets.shadow_world_struct, 0, shadow_world_record.get_size_bytes());
    }
    if (light_count > 0) {
        ERHE_VERIFY(light_projections->light_view_relative_transforms.size() == light_projections->light_projection_transforms.size());
        ERHE_VERIFY(light_projections->light_shadow_limits.size()            == light_projections->light_projection_transforms.size());
    }
    const Light_type_counts counts = get_light_type_counts(light_projections, light_count);
    std::size_t written_shadow_count = 0;

    // The light array slots are the resolved light set's slots (Light_set /
    // Light_projections::apply): transforms[i] shades slot i. A shadow-mapped
    // slot also gets its hot and cold shadow records at its shadow record
    // index, which is its 2D layer, or the 2D layer count plus its cube.
    const std::size_t shadow_2d_count = (light_projections != nullptr) ? light_projections->shadow_map_2d_slots.size() : 0;
    for (std::size_t slot = 0; slot < light_count; ++slot) {
        const erhe::scene::Light_projection_transforms& light_projection_transforms = light_projections->light_projection_transforms[slot];
        const erhe::scene::Light_snapshot* const light = light_projection_transforms.light;
        ERHE_VERIFY(light != nullptr);
        ERHE_VERIFY(light_projection_transforms.index == slot);

        // From the orthonormal light frame: already unit length, and consistent
        // with the frame the shadow projection was fitted in.
        const vec3  direction            = light->get_light_frame().direction;
        const vec3  position             = vec3{light_projection_transforms.world_from_light_camera.get_matrix() * vec4{0.0f, 0.0f, 0.0f, 1.0f}};
        const vec4  radiance             = vec4{light->get_intensity() * light->get_effective_color(), light->get_range()};
        const float inner_spot_cos       = std::cos(light->get_inner_spot_angle() * 0.5f);
        const float outer_spot_cos       = std::cos(light->get_outer_spot_angle() * 0.5f);
        const vec4  position_inner_spot  = vec4{position, inner_spot_cos};
        const vec4  direction_outer_spot = vec4{glm::normalize(vec3{direction}), outer_spot_cos};

        const std::size_t light_offset = offsets.light_struct + (slot * light_record.get_size_bytes());
        ERHE_VERIFY((light_offset + light_record.get_size_bytes()) <= lights_bytes);
        write(lights, light_offset + offsets.light.position_and_inner_spot_cos,  as_span(position_inner_spot));
        write(lights, light_offset + offsets.light.direction_and_outer_spot_cos, as_span(direction_outer_spot));
        write(lights, light_offset + offsets.light.radiance_and_range,           as_span(radiance));

        if (!light_projection_transforms.is_shadow_mapped()) {
            continue;
        }
        const std::size_t record = get_shadow_record_index(slot, counts);
        // The slot ordering and the shadow layer / cube hand-out agree
        // (Light_projections::apply()): the record is the slot's 2D layer, or
        // its cube after the 2D layers.
        ERHE_VERIFY(record == ((light_projection_transforms.shadow_index != std::numeric_limits<std::size_t>::max())
            ? light_projection_transforms.shadow_index
            : (shadow_2d_count + light_projection_transforms.point_shadow_index)));
        ERHE_VERIFY(record < shadow_count);
        ++written_shadow_count;

        // The light's shadow view origin and view-relative matrices, composed
        // once per frame by Light_projections::apply().
        const Light_view_relative_transforms& view_relative = light_projections->light_view_relative_transforms[slot];
        const Light_shadow_limits&            limits        = light_projections->light_shadow_limits[slot];
        const vec4 view_origin   = vec4{view_relative.view_origin, limits.raster_vertex_depth};
        const vec4 shadow_params = vec4{
            limits.caster_vertex_rounding,
            to_float_index(light_projection_transforms.shadow_index),
            to_float_index(light_projection_transforms.point_shadow_index),
            limits.distance_rays_valid ? 1.0f : 0.0f
        };
        // The normal-offset lookup's texel size at unit depth: a texel spans
        // 2 / (P[0][0] * resolution) of the light camera's x axis at unit
        // depth for an orthographic and a perspective projection alike (a cube
        // face is a 90 degree perspective, P[0][0] = 1).
        const erhe::scene::Light_type light_type       = light->get_light_type();
        const bool                    perspective      = (light_type != erhe::scene::Light_type::directional);
        const float                   projection_scale = std::abs(light_projection_transforms.clip_from_light_camera.get_matrix()[0][0]);
        const float                   resolution       = (light_type == erhe::scene::Light_type::point)
            ? static_cast<float>(light_projections->point_shadow_resolution)
            : static_cast<float>(std::min(light_projections->parameters.shadow_map_viewport.width, light_projections->parameters.shadow_map_viewport.height));
        const float texel_at_unit_depth = ((projection_scale > 0.0f) && (resolution > 0.0f)) ? (2.0f / (projection_scale * resolution)) : 0.0f;
        const vec4  mobile_bias         = vec4{texel_at_unit_depth, perspective ? 1.0f : 0.0f, 0.0f, 0.0f};
        const std::size_t shadowed_offset = offsets.shadowed_struct + (record * shadowed_record.get_size_bytes());
        write(shadowed, shadowed_offset + offsets.shadowed.position_and_inner_spot_cos,  as_span(position_inner_spot));
        write(shadowed, shadowed_offset + offsets.shadowed.direction_and_outer_spot_cos, as_span(direction_outer_spot));
        write(shadowed, shadowed_offset + offsets.shadowed.radiance_and_range,           as_span(radiance));
        write(shadowed, shadowed_offset + offsets.shadowed.view_origin,                  as_span(view_origin));
        write(shadowed, shadowed_offset + offsets.shadowed.shadow_params,                as_span(shadow_params));
        write(shadowed, shadowed_offset + offsets.shadowed.texture_from_view_relative,   as_span(view_relative.texture_from_view_relative));
        write(shadowed, shadowed_offset + offsets.shadowed.view_relative_from_texture,   as_span(view_relative.view_relative_from_texture));
        write(shadowed, shadowed_offset + offsets.shadowed.mobile_bias,                  as_span(mobile_bias));

        const mat4 texture_from_world = light_projection_transforms.texture_from_world.get_matrix();
        const mat4 world_from_texture = light_projection_transforms.texture_from_world.get_inverse_matrix();
        const std::size_t shadow_world_offset = offsets.shadow_world_struct + (record * shadow_world_record.get_size_bytes());
        write(shadow_worlds, shadow_world_offset + offsets.shadow_world.texture_from_world, as_span(texture_from_world));
        write(shadow_worlds, shadow_world_offset + offsets.shadow_world.world_from_texture, as_span(world_from_texture));
    }
    ERHE_VERIFY(written_shadow_count == shadow_count);

    out_lights       .bytes_written(lights_bytes);
    out_shadowed     .bytes_written(shadowed_bytes);
    out_shadow_worlds.bytes_written(shadow_worlds_bytes);
    out_lights       .close();
    out_shadowed     .close();
    out_shadow_worlds.close();
}

void Light_view_buffers::reset()
{
    written       = false;
    grid          = Light_cluster_grid{};
    lights        = erhe::graphics::Ring_buffer_range{};
    shadowed      = erhe::graphics::Ring_buffer_range{};
    shadow_worlds = erhe::graphics::Ring_buffer_range{};
    clusters      = erhe::graphics::Ring_buffer_range{};
}

void Light_buffer::write_view(
    Light_projections&        light_projections,
    const Light_cluster_view& cluster_view,
    const Light_view_binning& binning
)
{
    ERHE_PROFILE_FUNCTION();

    Light_view_buffers& view = light_projections.view_buffers;
    ERHE_VERIFY(!view.written);

    const uint64_t frame_index = m_graphics_device.get_frame_index();
    if (binning.view_state != nullptr) {
        binning.view_state->retire(frame_index);
    }

    const std::size_t light_count  = get_light_count(&light_projections);
    const std::size_t shadow_count = get_shadow_count(&light_projections, light_count);
    write_light_records(&light_projections, light_count, shadow_count, view.lights, view.shadowed, view.shadow_worlds);
    view.lights       .release();
    view.shadowed     .release();
    view.shadow_worlds.release();

    const Light_layer_partition& partition = light_projections.light_partition;
    // Every slot a cluster list names is in the light array written above.
    ERHE_VERIFY(get_cluster_slot_end(partition) <= light_count);
    if ((partition.light_shading == Light_shading::clustered) && (cluster_view.camera != nullptr)) {
        const bool gpu =
            (binning.binning        == Light_cluster_binning::gpu) &&
            (binning.gpu_binner     != nullptr) &&
            binning.gpu_binner->is_supported() &&
            (binning.command_buffer != nullptr) &&
            (binning.view_state     != nullptr);
        if (gpu) {
            // Fixed-offset lists into device memory; the dispatch fills them
            // (C3, C4). The CPU binner only builds the grid and the inputs.
            m_binner.prepare(light_projections, cluster_view, m_light_interface.cluster_config);
            view.grid = m_binner.get_grid();
            const std::size_t byte_count = m_binner.get_fixed_byte_count();
            view.clusters = m_light_cluster_buffer.acquire(erhe::graphics::Ring_buffer_usage::GPU_access, byte_count);
            view.clusters.bytes_gpu_used(byte_count);
            view.clusters.close();
            binning.gpu_binner->dispatch(
                *binning.command_buffer,
                m_binner,
                *view.clusters.get_buffer()->get_buffer(),
                view.clusters.get_byte_start_offset_in_buffer(),
                byte_count,
                *binning.view_state,
                frame_index,
                binning.label
            );
            view.clusters.release();
            view.written = true;
            return;
        }
        m_binner.bin(light_projections, cluster_view, m_light_interface.cluster_config);
        view.grid = m_binner.get_grid();
        const std::size_t byte_count = m_binner.get_byte_count();
        view.clusters = m_light_cluster_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
        m_binner.write(view.clusters.get_span());
        view.clusters.bytes_written(byte_count);
        if (binning.view_state != nullptr) {
            binning.view_state->set_cpu_stats(frame_index, &m_binner);
        }
    } else {
        view.grid = Light_cluster_grid{};
        const std::size_t byte_count = get_single_cluster_byte_count(partition);
        view.clusters = m_light_cluster_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, byte_count);
        write_single_cluster(partition, view.clusters.get_span());
        view.clusters.bytes_written(byte_count);
        if (binning.view_state != nullptr) {
            binning.view_state->set_cpu_stats(frame_index, nullptr);
        }
    }
    view.clusters.close();
    view.clusters.release();
    view.written = true;
}

auto Light_buffer::update(
    const Light_projections* light_projections,
    const glm::vec3&         ambient_light,
    const uint32_t           lightmap_flags,
    const Ddgi_parameters*   ddgi,
    const uint32_t           shadow_debug_light_index,
    const float              shader_debug_range,
    const Environment_axis_words& environment_axis_words
) -> Light_buffer_ranges
{
    ERHE_PROFILE_FUNCTION();

    const Light_block& offsets = m_light_interface.offsets;

    const Light_view_buffers* view_buffers = ((light_projections != nullptr) && light_projections->view_buffers.written)
        ? &light_projections->view_buffers
        : nullptr;
    const std::size_t light_count       = get_light_count(light_projections);
    const std::size_t header_byte_count = m_light_interface.light_block.get_size_bytes();

    Light_buffer_ranges ranges{};
    ranges.header = m_light_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, header_byte_count);
    if (view_buffers != nullptr) {
        ranges.view_buffers = view_buffers;
    } else {
        const std::size_t shadow_count = get_shadow_count(light_projections, light_count);
        write_light_records(light_projections, light_count, shadow_count, ranges.lights, ranges.shadowed, ranges.shadow_worlds);

        const Light_layer_partition partition = (light_projections != nullptr) ? light_projections->light_partition : Light_layer_partition{};
        // Every slot the single cluster names is in the light array written above.
        ERHE_VERIFY(get_cluster_slot_end(partition) <= light_count);
        const std::size_t cluster_byte_count = get_single_cluster_byte_count(partition);
        ranges.clusters = m_light_cluster_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, cluster_byte_count);
        write_single_cluster(partition, ranges.clusters.get_span());
        ranges.clusters.bytes_written(cluster_byte_count);
        ranges.clusters.close();
    }
    const Light_cluster_grid& grid = (view_buffers != nullptr) ? view_buffers->grid : Light_cluster_grid{};

    std::span<std::byte> header_gpu_data = ranges.header.get_span();
    ERHE_VERIFY(header_gpu_data.size_bytes() >= header_byte_count);

    // The per-type shadow-mapped / total counts follow the resolution (a
    // light is shadow-mapped iff it got a shadow layer, not merely
    // cast_shadow); the shaders find a shadow record index from them
    // (erhe_light_shadow_record()). Without light projections they stay 0.
    const Light_type_counts counts = get_light_type_counts(light_projections, light_count);
    const uint32_t directional_light_count  = counts.directional;
    const uint32_t spot_light_count         = counts.spot;
    const uint32_t point_light_count        = counts.point;
    const uint32_t directional_shadow_count = counts.directional_shadow;
    const uint32_t spot_shadow_count        = counts.spot_shadow;
    const uint32_t point_shadow_count       = counts.point_shadow;

    const erhe::graphics::Sampler* compare_sampler    = m_light_interface.get_sampler(true);
    const erhe::graphics::Sampler* no_compare_sampler = m_light_interface.get_sampler(false);

    uint64_t shadow_map_texture_handle_compare    = erhe::graphics::invalid_texture_handle;
    uint64_t shadow_map_texture_handle_no_compare = erhe::graphics::invalid_texture_handle;
    // No shadow map (no Light_projections at all, or Light_projections::apply()
    // ran with a null texture - the per-view "shadows off" path in
    // Shadow_render_node): leave the handles at invalid_texture_handle so the
    // shader's max_u32 "no shadow map" sentinel fires and every light shades
    // unshadowed. bind_shadow_samplers() below still binds the fallback texture
    // to keep the sampler bindings valid; it is never sampled then.
    erhe::graphics::Texture* shadow_map_texture = light_projections ? light_projections->shadow_map_texture.get() : nullptr;
    if (shadow_map_texture != nullptr) {
        // The handles written into the header are only used as a "shadow
        // texture present" sentinel on all backends: the shader reads
        // shadow_texture_compare.x and treats max_u32 as "no shadow map".
        // Actual shadow sampling goes through the named s_shadow_compare /
        // s_shadow_no_compare uniform bindings declared in the default
        // uniform block, which bind_shadow_samplers() below binds via
        // set_sampled_image() for every backend. A zero handle stub from
        // backends without GL_ARB_bindless_texture is fine for the sentinel
        // check.
        shadow_map_texture_handle_compare    = m_graphics_device.get_handle(*shadow_map_texture, *compare_sampler);
        shadow_map_texture_handle_no_compare = m_graphics_device.get_handle(*shadow_map_texture, *no_compare_sampler);
    }

    using erhe::graphics::as_span;
    using erhe::graphics::write;

    const std::size_t common_offset = 0;

    const glm::vec2 brdf_phi_incident_phi = (light_projections != nullptr) ? glm::vec2{light_projections->brdf_phi, light_projections->brdf_incident_phi} : glm::vec2{0.0f, 0.0f};
    const uint32_t  brdf_material         = (light_projections != nullptr) ? light_projections->brdf_material_slot : 0u;
    const glm::vec2 shadow_bias_scales    = (light_projections != nullptr)
        ? glm::vec2{light_projections->shadow_bias_texel_scale, light_projections->shadow_bias_origin_scale}
        : glm::vec2{1.0f, 1.0f};
    const glm::vec2 shadow_normal_offset  = (light_projections != nullptr)
        ? glm::vec2{light_projections->shadow_normal_offset_texels, light_projections->shadow_constant_bias_texels}
        : glm::vec2{1.0f, 1.0f};

    // The header: shadow map sentinels, light counts, ambient, DDGI volume
    write(header_gpu_data, common_offset + offsets.shadow_texture_compare,    as_span(shadow_map_texture_handle_compare));
    write(header_gpu_data, common_offset + offsets.shadow_texture_no_compare, as_span(shadow_map_texture_handle_no_compare));

    write(header_gpu_data, common_offset + offsets.directional_light_count,   as_span(directional_light_count) );
    write(header_gpu_data, common_offset + offsets.spot_light_count,          as_span(spot_light_count)        );
    write(header_gpu_data, common_offset + offsets.point_light_count,         as_span(point_light_count)       );
    write(header_gpu_data, common_offset + offsets.directional_shadow_count,  as_span(directional_shadow_count));

    write(header_gpu_data, common_offset + offsets.spot_shadow_count,         as_span(spot_shadow_count)       );
    write(header_gpu_data, common_offset + offsets.point_shadow_count,        as_span(point_shadow_count)      );
    write(header_gpu_data, common_offset + offsets.brdf_material,             as_span(brdf_material)           );
    write(header_gpu_data, common_offset + offsets.lightmap_flags,            as_span(lightmap_flags)          );

    write(header_gpu_data, common_offset + offsets.brdf_phi_incident_phi,     as_span(brdf_phi_incident_phi)   );
    write(header_gpu_data, common_offset + offsets.shadow_debug_light_index,  as_span(shadow_debug_light_index));
    write(header_gpu_data, common_offset + offsets.shader_debug_range,        as_span(shader_debug_range)      );

    write(header_gpu_data, common_offset + offsets.ambient_light,             as_span(ambient_light)          );
    write(header_gpu_data, common_offset + offsets.shadow_bias_scales,        as_span(shadow_bias_scales)     );
    write(header_gpu_data, common_offset + offsets.shadow_normal_offset,      as_span(shadow_normal_offset)   );

    // DDGI probe volume (doc/editor/ddgi.md phase 6). ddgi_counts.w is the
    // gate the fragment shader reads: 0 = no volume, keep the flat ambient.
    const bool       ddgi_valid = (ddgi != nullptr) && ddgi->is_valid();
    const glm::vec4  ddgi_grid_origin  = ddgi_valid ? glm::vec4{ddgi->grid_origin,  0.0f} : glm::vec4{0.0f};
    const glm::vec4  ddgi_grid_spacing = ddgi_valid ? glm::vec4{ddgi->grid_spacing, 0.0f} : glm::vec4{1.0f};
    const glm::uvec4 ddgi_counts = ddgi_valid
        ? glm::uvec4{
            static_cast<uint32_t>(ddgi->grid_counts.x),
            static_cast<uint32_t>(ddgi->grid_counts.y),
            static_cast<uint32_t>(ddgi->grid_counts.z),
            1u
        }
        : glm::uvec4{0u, 0u, 0u, 0u};
    const glm::uvec4 ddgi_texels = ddgi_valid
        ? glm::uvec4{
            static_cast<uint32_t>(ddgi->irradiance_texels),
            static_cast<uint32_t>(ddgi->distance_texels),
            static_cast<uint32_t>(ddgi->tiles_per_row),
            0u
        }
        : glm::uvec4{0u, 0u, 0u, 0u};
    const glm::vec4 ddgi_params = ddgi_valid
        ? glm::vec4{ddgi->normal_bias, ddgi->view_bias, ddgi->depth_sharpness, ddgi->intensity}
        : glm::vec4{0.0f, 0.0f, 50.0f, 1.0f};
    write(header_gpu_data, common_offset + offsets.ddgi_grid_origin,          as_span(ddgi_grid_origin)       );
    write(header_gpu_data, common_offset + offsets.ddgi_grid_spacing,         as_span(ddgi_grid_spacing)      );
    write(header_gpu_data, common_offset + offsets.ddgi_counts,               as_span(ddgi_counts)            );
    write(header_gpu_data, common_offset + offsets.ddgi_texels,               as_span(ddgi_texels)            );
    write(header_gpu_data, common_offset + offsets.ddgi_params,               as_span(ddgi_params)            );

    // The light cluster grid of the view (Light_cluster_grid).
    write(header_gpu_data, common_offset + offsets.cluster_clip_from_cluster_relative, as_span(grid.clip_from_cluster_relative));
    write(header_gpu_data, common_offset + offsets.cluster_view_origin,                as_span(grid.view_origin));
    write(header_gpu_data, common_offset + offsets.cluster_view_axis,                  as_span(grid.view_axis));
    write(header_gpu_data, common_offset + offsets.cluster_slices,                     as_span(grid.slices));
    write(header_gpu_data, common_offset + offsets.cluster_counts,                     as_span(grid.counts));

    // The run-time axes of the pass's generic shaders (doc/erhe/shader_variants.md "Environment words").
    write(header_gpu_data, common_offset + offsets.variant_axes_0,        as_span(environment_axis_words.environment[0]));
    write(header_gpu_data, common_offset + offsets.variant_axes_1,        as_span(environment_axis_words.environment[1]));
    write(header_gpu_data, common_offset + offsets.variant_force_enable,  as_span(environment_axis_words.force_enable));
    write(header_gpu_data, common_offset + offsets.variant_force_disable, as_span(environment_axis_words.force_disable));

    ranges.header.bytes_written(header_byte_count);
    ranges.header.close();
    SPDLOG_LOGGER_TRACE(log_draw, "wrote {} entries to light buffer", light_count);

    return ranges;
}

void Light_buffer::bind_shadow_samplers(
    erhe::graphics::Render_command_encoder& encoder,
    const Light_projections*                light_projections
)
{
    ERHE_PROFILE_FUNCTION();

    // Bind the shadow map to the named sampler bindings declared in the
    // bind group layout (s_shadow_compare and s_shadow_no_compare). The
    // depth aspect comes from the layout binding's Sampler_aspect::depth
    // annotation set in program_interface.cpp; the encoder's
    // set_sampled_image() implementation reads it and creates a
    // depth-aspect VkImageView. The fallback texture (always created in
    // the constructor) ensures we always have a valid texture to bind.
    erhe::graphics::Texture* shadow_map_texture = (light_projections != nullptr)
        ? light_projections->shadow_map_texture.get()
        : nullptr;
    if (shadow_map_texture == nullptr) {
        shadow_map_texture = m_fallback_shadow_texture.get();
    }
    if (shadow_map_texture == nullptr) {
        return;
    }
    const erhe::graphics::Sampler* compare_sampler    = m_light_interface.get_sampler(true);
    const erhe::graphics::Sampler* no_compare_sampler = m_light_interface.get_sampler(false);
    // Bind shadow textures to the uniform sampler declarations in the
    // default uniform block. All backends use set_sampled_image() for
    // dedicated (non-texture-heap) samplers.
    encoder.set_sampled_image(c_texture_heap_slot_shadow_compare,    *shadow_map_texture, *compare_sampler);
    encoder.set_sampled_image(c_texture_heap_slot_shadow_no_compare, *shadow_map_texture, *no_compare_sampler);
    encoder.set_sampled_image(c_texture_heap_slot_shadow_compare_linear, *shadow_map_texture, m_light_interface.shadow_sampler_compare_linear);

    // Distance map (Shadow_technique_mode::distance) -> s_shadow_distance. Falls
    // back to the 1x1 R32F texture when no distance map is active (depth
    // technique) so the color-aspect binding always has a valid texture.
    erhe::graphics::Texture* shadow_distance_texture = (light_projections != nullptr)
        ? light_projections->shadow_distance_texture.get()
        : nullptr;
    if (shadow_distance_texture == nullptr) {
        shadow_distance_texture = m_fallback_distance_texture.get();
    }
    encoder.set_sampled_image(c_texture_heap_slot_shadow_distance, *shadow_distance_texture, *no_compare_sampler);

    // Point-light shadow cube array (R32F radial distance), sampled by direction
    // through s_shadow_cube. Falls back to the 1x1 cube array when no point
    // shadows are configured so the samplerCubeArray binding always has a valid
    // texture.
    erhe::graphics::Texture* shadow_cube_texture = (light_projections != nullptr)
        ? light_projections->shadow_cube_texture.get()
        : nullptr;
    if (shadow_cube_texture == nullptr) {
        shadow_cube_texture = m_fallback_point_cube_texture.get();
    }
    encoder.set_sampled_image(c_texture_heap_slot_shadow_cube, *shadow_cube_texture, *no_compare_sampler);

    // Shadow tint maps (doc/erhe/shadows.md "Transparent shadows"). A pass
    // without them compiles no read of these bindings (USE_SHADOW_TINT off);
    // the distance and cube fallbacks keep them valid.
    const auto pick = [light_projections](const std::shared_ptr<erhe::graphics::Texture> Light_projections::* member, erhe::graphics::Texture* fallback) -> erhe::graphics::Texture* {
        erhe::graphics::Texture* texture = (light_projections != nullptr) ? (light_projections->*member).get() : nullptr;
        return (texture != nullptr) ? texture : fallback;
    };
    encoder.set_sampled_image(c_texture_heap_slot_shadow_tint,            *pick(&Light_projections::shadow_tint_texture,            m_fallback_distance_texture.get()),   m_light_interface.shadow_sampler_tint);
    encoder.set_sampled_image(c_texture_heap_slot_shadow_tint_depth,      *pick(&Light_projections::shadow_tint_depth_texture,      m_fallback_distance_texture.get()),   *no_compare_sampler);
    encoder.set_sampled_image(c_texture_heap_slot_shadow_cube_tint,       *pick(&Light_projections::shadow_cube_tint_texture,       m_fallback_point_cube_texture.get()), m_light_interface.shadow_sampler_tint);
    encoder.set_sampled_image(c_texture_heap_slot_shadow_cube_tint_depth, *pick(&Light_projections::shadow_cube_tint_depth_texture, m_fallback_point_cube_texture.get()), *no_compare_sampler);
}

void Light_buffer::bind_lightmap(
    erhe::graphics::Render_command_encoder& encoder,
    const erhe::graphics::Texture*          lightmap_texture
)
{
    ERHE_PROFILE_FUNCTION();

    const erhe::graphics::Texture* texture = (lightmap_texture != nullptr)
        ? lightmap_texture
        : m_fallback_lightmap_texture.get();
    encoder.set_sampled_image(c_texture_heap_slot_lightmap, *texture, m_light_interface.lightmap_sampler);
}

void Light_buffer::bind_ddgi(
    erhe::graphics::Render_command_encoder& encoder,
    const erhe::graphics::Texture*          irradiance_texture,
    const erhe::graphics::Texture*          distance_texture,
    const erhe::graphics::Texture*          probe_data_texture
)
{
    ERHE_PROFILE_FUNCTION();

    const erhe::graphics::Texture* irradiance = (irradiance_texture != nullptr) ? irradiance_texture : m_fallback_ddgi_rgba_texture.get();
    const erhe::graphics::Texture* distance   = (distance_texture   != nullptr) ? distance_texture   : m_fallback_ddgi_rg_texture  .get();
    const erhe::graphics::Texture* probe_data = (probe_data_texture != nullptr) ? probe_data_texture : m_fallback_ddgi_rgba_texture.get();
    encoder.set_sampled_image(c_texture_heap_slot_ddgi_irradiance, *irradiance, m_light_interface.ddgi_sampler);
    encoder.set_sampled_image(c_texture_heap_slot_ddgi_distance,   *distance,   m_light_interface.ddgi_sampler);
    encoder.set_sampled_image(c_texture_heap_slot_ddgi_probe_data, *probe_data, m_light_interface.ddgi_sampler);
}

auto Light_buffer::update_control(const std::size_t light_index, const float shadow_map_resolution) -> erhe::graphics::Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    const auto                        entry_size   = m_light_interface.light_control_block.get_size_bytes();
    erhe::graphics::Ring_buffer_range buffer_range = m_control_buffer.acquire(erhe::graphics::Ring_buffer_usage::CPU_write, entry_size);
    const auto                        gpu_data     = buffer_range.get_span();
    size_t                            write_offset = 0;

    using erhe::graphics::as_span;
    using erhe::graphics::write;

    const auto uint_light_index = static_cast<uint32_t>(light_index);
    write(gpu_data, m_light_interface.light_index_offset,                as_span(uint_light_index));
    write(gpu_data, m_light_interface.shadow_map_resolution_offset,      as_span(shadow_map_resolution));
    write_offset += entry_size;

    buffer_range.bytes_written(write_offset);
    buffer_range.close();

    return buffer_range;
}

void Light_buffer_ranges::release()
{
    header       .release();
    lights       .release();
    shadowed     .release();
    shadow_worlds.release();
    clusters.release();
}

void Light_buffer::bind_light_buffer(erhe::graphics::Command_encoder& encoder, const Light_buffer_ranges& ranges)
{
    m_light_buffer        .bind(encoder, ranges.header);
    const Light_view_buffers* view = ranges.view_buffers;
    m_light_array_buffer       .bind(encoder, (view != nullptr) ? view->lights        : ranges.lights);
    m_light_shadowed_buffer    .bind(encoder, (view != nullptr) ? view->shadowed      : ranges.shadowed);
    m_light_shadow_world_buffer.bind(encoder, (view != nullptr) ? view->shadow_worlds : ranges.shadow_worlds);
    m_light_cluster_buffer     .bind(encoder, (view != nullptr) ? view->clusters      : ranges.clusters);
}

void Light_buffer::bind_control_buffer(erhe::graphics::Command_encoder& encoder, const erhe::graphics::Ring_buffer_range& range)
{
    m_control_buffer.bind(encoder, range);
}

} // namespace erhe::scene_renderer
