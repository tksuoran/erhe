#ifndef ERHE_SDF_RAYMARCH_GLSL
#define ERHE_SDF_RAYMARCH_GLSL

// The surface of a lit raymarched SDF draw, VARIANT_SDF_RAYMARCH of standard.frag
// (doc/erhe/shader_variants.md "SDF raymarch"). The fragment stage is the emitted
// source (vec2 sdf_map(vec3 p)) followed by standard.frag; the march after Material
// Maker (addons/material_maker/nodes/preview_sdf3d.gdshader,
// https://github.com/RodZill4/material-maker - MIT license, Copyright (c)
// 2018-present Rodolphe Suescun and contributors; license text in
// src/erhe/sdf/material_maker_license.txt).

#include "erhe_camera_view.glsl"
#include "erhe_position_rounding.glsl"

#if defined(ERHE_VARIANT_POSITION_PASS)
#   error "VARIANT_SDF_RAYMARCH has no position pass form"
#endif
#if defined(ERHE_MULTIVIEW)
#   error "VARIANT_SDF_RAYMARCH draws single-view passes only"
#endif
#if defined(ERHE_OVERDRAW) && (ERHE_OVERDRAW != 0)
#   error "VARIANT_SDF_RAYMARCH has no overdraw form"
#endif
#if defined(ERHE_SPECULAR_ANTI_ALIASING) && (ERHE_SPECULAR_ANTI_ALIASING != 0)
#   error "VARIANT_SDF_RAYMARCH: specular anti-aliasing takes screen derivatives"
#endif
#if defined(ERHE_USE_LAYER_MATERIALS) || defined(ERHE_USE_DETAIL_BLEND) || defined(ERHE_USE_MACRO_VARIATION) || \
    defined(ERHE_SOLID_WIREFRAME) || defined(ERHE_USE_LIGHTMAP_SAMPLING) || defined(ERHE_USE_TANGENT_TEXGEN) || \
    defined(ERHE_USE_TERRAIN_UV_TEXGEN)
#   error "VARIANT_SDF_RAYMARCH: an axis make_sdf_raymarch_key() forces off is set"
#endif

// The box point standard.vert emits; the ray through the fragment passes it.
layout(location = 0) in vec3 erhe_sdf_v_local;

// The surface globals standard.frag reads in place of its varyings (D2 of
// doc/plans/geometry_graph/sdf_raymarch_material_shading.md); erhe_sdf_raymarch_surface() writes them.
vec4  v_position;
vec3  v_view_relative_position;
#if !defined(ERHE_SHADOW_NORMAL_OFFSET)
float v_position_rounding;
#endif
vec2  v_texcoord_0;
vec2  v_texcoord_1;
vec3  v_T;
vec3  v_B;
vec3  v_N;
uint  v_material_index;
const vec2 v_texcoord_2          = vec2(0.5, 0.5);
const vec3 v_node_position       = vec3(0.0);
const vec4 v_color               = vec4(1.0);
const vec2 v_aniso_control       = vec2(0.0);
const vec3 v_T_scale_only        = vec3(1.0, 0.0, 0.0);
const vec3 v_B_scale_only        = vec3(0.0, 0.0, 1.0);
const vec3 v_position_scale_only = vec3(0.0);

// Ray differentials of the texture coordinate over one pixel in x and y (D18).
vec2  erhe_sdf_texcoord_dx;
vec2  erhe_sdf_texcoord_dy;
// get_receiver_geometric_normal() of the hit: the unit SDF normal and its error bound in radians.
vec4  erhe_sdf_receiver_plane;

// The placeholder texture coordinate (D18): the two local coordinates other than axis. The only place that knows the
// mapping.
vec2 erhe_sdf_raymarch_texcoord(vec3 local_position, int axis)
{
    return (axis == 0) ? local_position.yz : ((axis == 1) ? local_position.xz : local_position.xy);
}

// The axis of the largest absolute component; ties to x, then y.
int erhe_sdf_dominant_axis(vec3 n)
{
    vec3 a = abs(n);
    if ((a.x >= a.y) && (a.x >= a.z)) {
        return 0;
    }
    return (a.y >= a.z) ? 1 : 2;
}

// The function bounded by the marched box shrunk by the narrow band, as sdf_rasterize samples it.
vec2 erhe_sdf_bounded_map(vec3 p, vec3 center, vec3 half_extents)
{
    vec2  value = sdf_map(p);
    vec3  q     = abs(p - center) - half_extents;
    float box   = length(max(q, vec3(0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
    return vec2(max(value.x, box), value.y);
}

// The texture coordinate where the ray through the clip point ndc meets the tangent plane (p, n), all local.
vec2 erhe_sdf_neighbor_texcoord(vec3 ndc, vec3 p, vec3 n, vec3 rd, vec4 camera_local, int axis)
{
    vec4  q4    = sdf_draw.local_from_clip * vec4(ndc, 1.0);
    vec3  q     = q4.xyz / q4.w;
    vec3  d     = (camera_local.w > 0.5) ? (q - camera_local.xyz) : rd;
    float d_n   = dot(d, n);
    // Grazing: the intersection runs far away, which the clamp keeps finite.
    float limit = 1.0e-4 * length(d);
    float rate  = (abs(d_n) < limit) ? ((d_n < 0.0) ? -limit : limit) : d_n;
    vec3  x     = q + (d * (dot(n, p - q) / rate));
    return erhe_sdf_raymarch_texcoord(x, axis);
}

// Marches the ray of this fragment and fills the surface globals; a miss is discarded. Called first in main().
void erhe_sdf_raymarch_surface()
{
    vec3  box_min      = sdf_draw.box_min_step.xyz;
    vec3  box_max      = sdf_draw.box_max_shrink.xyz;
    float step_scale   = sdf_draw.box_min_step.w;
    vec3  center       = 0.5 * (box_min + box_max);
    vec3  half_extents = 0.5 * (box_max - box_min) - vec3(sdf_draw.box_max_shrink.w);
    vec4  camera_local = sdf_draw.camera_local;
    int   max_steps    = int(sdf_draw.depth_mode.z);

    // The ray through this fragment, as a line through erhe_sdf_v_local; t < 0 is toward the camera.
    vec3 rd = (camera_local.w > 0.5) ? normalize(erhe_sdf_v_local - camera_local.xyz) : -normalize(camera_local.xyz);

    // The near plane in local space, positive in front of it: the clip-space near
    // condition (z >= -w, z >= 0, or z <= w reversed) as a combination of clip rows.
    mat4  clip_from_local = sdf_draw.clip_from_local;
    vec4  row_z           = vec4(clip_from_local[0].z, clip_from_local[1].z, clip_from_local[2].z, clip_from_local[3].z);
    vec4  row_w           = vec4(clip_from_local[0].w, clip_from_local[1].w, clip_from_local[2].w, clip_from_local[3].w);
    bool  reverse_depth   = (sdf_draw.depth_mode.y > 0.5);
    vec4  near_plane      = reverse_depth ? (row_w - row_z) : ((sdf_draw.depth_mode.x > 0.5) ? (row_w + row_z) : row_z);
    float near_rate       = dot(near_plane.xyz, rd);
    float near_offset     = dot(near_plane, vec4(erhe_sdf_v_local, 1.0));
    if ((near_rate <= 0.0) && (near_offset < 0.0)) {
        discard; // the whole ray lies behind the near plane
    }
    float t_near_plane = (near_rate > 0.0) ? (-near_offset / near_rate) : -1.0e30;

    vec3  inv_rd = 1.0 / rd;
    vec3  t0     = (box_min - erhe_sdf_v_local) * inv_rd;
    vec3  t1     = (box_max - erhe_sdf_v_local) * inv_rd;
    vec3  t_lo   = min(t0, t1);
    vec3  t_hi   = max(t0, t1);
    float t_near = max(max(t_lo.x, t_lo.y), max(t_lo.z, t_near_plane));
    float t_far  = min(min(t_hi.x, t_hi.y), t_hi.z);
    if (t_near >= t_far) {
        discard;
    }

    vec3  ro           = erhe_sdf_v_local + rd * t_near;
    float march_length = t_far - t_near;
    float extent       = length(box_max - box_min);
    float epsilon      = 1.0e-4 * extent;
    float t            = 0.0;
    bool  hit          = false;
    vec2  value        = vec2(0.0);
    for (int i = 0; i < max_steps; ++i) {
        value = erhe_sdf_bounded_map(ro + rd * t, center, half_extents);
        if (value.x < epsilon * (1.0 + t)) {
            hit = true;
            break;
        }
        t += value.x * step_scale;
        if (t > march_length) {
            break;
        }
    }
    if (!hit) {
        discard;
    }

    vec3 p    = ro + rd * t;
    vec4 clip = clip_from_local * vec4(p, 1.0);
    if (clip.w <= 0.0) {
        discard;
    }
    float z     = clip.z / clip.w;
    float depth = (sdf_draw.depth_mode.x > 0.5) ? (0.5 * z + 0.5) : z;
    if (reverse_depth ? (depth < 0.0) : (depth > 1.0)) {
        discard; // past the far plane
    }
    gl_FragDepth = clamp(depth, 0.0, 1.0); // a hit on the near plane may round past it

    // Central differences; one map call site in a loop, so a large sdf_map (a grid leaf) is inlined once.
    float e = 1.0e-3 * extent;
    vec3  n = vec3(0.0);
    for (int i = 0; i < 6; ++i) {
        int   axis      = i >> 1;
        float direction = ((i & 1) == 0) ? 1.0 : -1.0;
        vec3  offset    = vec3(0.0);
        offset[axis] = direction * e;
        n[axis] += direction * erhe_sdf_bounded_map(p + offset, center, half_extents).x;
    }
    float n_length    = length(n);
    bool  near_cut    = (t == 0.0) && (value.x < 0.0); // the march started inside the solid: a near-plane cap
    bool  has_normal  = (n_length > 0.0) && !near_cut;
    vec3  local_n     = has_normal ? (n / n_length) : -rd;

    mat3 world_from_local  = mat3(sdf_draw.world_from_local);
    mat3 normal_from_local = mat3(sdf_draw.normal_from_local);
    vec3 world_n           = has_normal ? normalize(normal_from_local * local_n) : -normalize(world_from_local * rd);

    // From the ray: the offset of the hit from the camera position, or for an
    // orthographic camera from the view origin through the node translation.
    if (camera_local.w > 0.5) {
        v_view_relative_position = world_from_local * (p - camera_local.xyz);
    } else {
        v_view_relative_position = (world_from_local * p) + (sdf_draw.world_from_local[3].xyz - camera.cameras[c_view_index].view_origin.xyz);
    }
    v_position = sdf_draw.world_from_local * vec4(p, 1.0);
#if !defined(ERHE_SHADOW_NORMAL_OFFSET)
    v_position_rounding = epsilon * (1.0 + t) * sdf_draw.depth_mode.w;
#endif
    v_N = world_n;

    // The texture coordinate, its frame and its ray differentials (D18).
    int  axis     = erhe_sdf_dominant_axis(local_n);
    vec2 texcoord = erhe_sdf_raymarch_texcoord(p, axis);
    v_texcoord_0  = texcoord;
    v_texcoord_1  = texcoord;
    vec3 u_axis   = (axis == 0) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 v_axis   = (axis == 2) ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
    vec3 u_world  = world_from_local * u_axis;
    vec3 v_world  = world_from_local * v_axis;
    v_T = normalize(u_world - (world_n * dot(world_n, u_world)));
    v_B = normalize(v_world - (world_n * dot(world_n, v_world)) - (v_T * dot(v_T, v_world)));

    vec3 hit_ndc   = clip.xyz / clip.w;
    vec2 pixel_ndc = 2.0 / camera.cameras[c_view_index].viewport.zw;
    erhe_sdf_texcoord_dx = erhe_sdf_neighbor_texcoord(hit_ndc + vec3(pixel_ndc.x, 0.0, 0.0), p, local_n, rd, camera_local, axis) - texcoord;
    erhe_sdf_texcoord_dy = erhe_sdf_neighbor_texcoord(hit_ndc + vec3(0.0, pixel_ndc.y, 0.0), p, local_n, rd, camera_local, axis) - texcoord;

    // The receiver plane (D3): each tap carries at most tap_error, so each component of n at most twice that; a near
    // cap is the exact near plane, and a zero gradient leaves the plane undetermined, as a zero cross product does.
    float tap_error = 8.0 * erhe_fp32_unit_roundoff * (length(p) + extent);
    erhe_sdf_receiver_plane = near_cut
        ? vec4(world_n, 0.0)
        : (has_normal ? vec4(world_n, (2.0 * sqrt(3.0) * tap_error) / n_length) : vec4(0.0));

    int id = clamp(int(round(value.y)), 0, 7);
    v_material_index = sdf_draw.material_slots[id >> 2][id & 3];
}

#endif // ERHE_SDF_RAYMARCH_GLSL
