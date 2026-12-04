// Raymarched SDF preview in the scene viewports, after Material Maker
// (addons/material_maker/nodes/preview_sdf3d.gdshader),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// D11 of doc/plans/geometry_graph/sdf3d.md: the ray through the box fragment is
// marched in the node's local space from the box entry point or the near plane,
// whichever is farther, so the near plane cuts the shape; the shape is
// max(f, distance to the box shrunk by the narrow band), as sdf_rasterize samples
// it; a miss is discarded and a hit writes its depth. Prepended by
// Sdf_raymarch_renderer: the sdf_parameters and sdf_host_viewport_view blocks (and
// sdf_buffer for a program with buffer data) and the emitted vec2 sdf_map(vec3 p).

layout(location = 0) in vec3 sdf_host_v_local;

vec2 sdf_host_viewport_map(vec3 p, vec3 center, vec3 half_extents)
{
    vec2  value = sdf_map(p);
    vec3  q     = abs(p - center) - half_extents;
    float box   = length(max(q, vec3(0.0))) + min(max(q.x, max(q.y, q.z)), 0.0);
    return vec2(max(value.x, box), value.y);
}

vec3 sdf_host_viewport_palette(float id)
{
    const vec3 palette[8] = vec3[8](
        vec3(0.80, 0.80, 0.80),
        vec3(0.90, 0.45, 0.35),
        vec3(0.40, 0.70, 0.95),
        vec3(0.55, 0.85, 0.45),
        vec3(0.95, 0.80, 0.35),
        vec3(0.75, 0.50, 0.90),
        vec3(0.35, 0.85, 0.80),
        vec3(0.95, 0.55, 0.75)
    );
    int index = int(round(id)) % 8;
    if (index < 0) {
        index += 8;
    }
    return palette[index];
}

void main()
{
    vec3  box_min      = sdf_host_viewport_view.box_min_step.xyz;
    vec3  box_max      = sdf_host_viewport_view.box_max_shrink.xyz;
    float step_scale   = sdf_host_viewport_view.box_min_step.w;
    vec3  center       = 0.5 * (box_min + box_max);
    vec3  half_extents = 0.5 * (box_max - box_min) - vec3(sdf_host_viewport_view.box_max_shrink.w);
    vec4  camera       = sdf_host_viewport_view.camera_local;
    int   max_steps    = int(sdf_host_viewport_view.depth_mode.z);

    // The ray through this fragment, as a line through sdf_host_v_local; t < 0 is toward the camera.
    vec3 rd = (camera.w > 0.5) ? normalize(sdf_host_v_local - camera.xyz) : -normalize(camera.xyz);

    // The near plane in local space, positive in front of it: the clip-space near
    // condition (z >= -w, z >= 0, or z <= w reversed) as a combination of clip rows.
    mat4  clip_from_local = sdf_host_viewport_view.clip_from_local;
    vec4  row_z           = vec4(clip_from_local[0].z, clip_from_local[1].z, clip_from_local[2].z, clip_from_local[3].z);
    vec4  row_w           = vec4(clip_from_local[0].w, clip_from_local[1].w, clip_from_local[2].w, clip_from_local[3].w);
    bool  reverse_depth   = (sdf_host_viewport_view.depth_mode.y > 0.5);
    vec4  near_plane      = reverse_depth ? (row_w - row_z) : ((sdf_host_viewport_view.depth_mode.x > 0.5) ? (row_w + row_z) : row_z);
    float near_rate       = dot(near_plane.xyz, rd);
    float near_offset     = dot(near_plane, vec4(sdf_host_v_local, 1.0));
    if ((near_rate <= 0.0) && (near_offset < 0.0)) {
        discard; // the whole ray lies behind the near plane
    }
    float t_near_plane = (near_rate > 0.0) ? (-near_offset / near_rate) : -1.0e30;

    vec3  inv_rd = 1.0 / rd;
    vec3  t0     = (box_min - sdf_host_v_local) * inv_rd;
    vec3  t1     = (box_max - sdf_host_v_local) * inv_rd;
    vec3  t_lo   = min(t0, t1);
    vec3  t_hi   = max(t0, t1);
    float t_near = max(max(t_lo.x, t_lo.y), max(t_lo.z, t_near_plane));
    float t_far  = min(min(t_hi.x, t_hi.y), t_hi.z);
    if (t_near >= t_far) {
        discard;
    }

    vec3  ro      = sdf_host_v_local + rd * t_near;
    float march_length = t_far - t_near;
    float extent  = length(box_max - box_min);
    float epsilon = 1.0e-4 * extent;
    float t       = 0.0;
    bool  hit     = false;
    vec2  value   = vec2(0.0);
    for (int i = 0; i < max_steps; ++i) {
        value = sdf_host_viewport_map(ro + rd * t, center, half_extents);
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
    float depth = (sdf_host_viewport_view.depth_mode.x > 0.5) ? (0.5 * z + 0.5) : z;
    if (reverse_depth ? (depth < 0.0) : (depth > 1.0)) {
        discard; // past the far plane
    }
    gl_FragDepth = clamp(depth, 0.0, 1.0); // a hit on the near plane may round past it

    // Central differences; one sdf_map call site in a loop, so a large sdf_map (a grid leaf) is inlined once.
    float e = 1.0e-3 * extent;
    vec3  n = vec3(0.0);
    for (int i = 0; i < 6; ++i) {
        int   axis      = i >> 1;
        float direction = ((i & 1) == 0) ? 1.0 : -1.0;
        vec3  offset    = vec3(0.0);
        offset[axis] = direction * e;
        n[axis] += direction * sdf_host_viewport_map(p + offset, center, half_extents).x;
    }
    float n_length = length(n);
    bool  near_cut = (t == 0.0) && (value.x < 0.0); // the march started inside the solid: a near-plane cap
    n = ((n_length > 0.0) && !near_cut) ? (n / n_length) : -rd;
    float light = 0.25 + 0.75 * max(dot(n, -rd), 0.0);
    sdf_host_out_color = vec4(sdf_host_viewport_palette(value.y) * light, 1.0);
}
