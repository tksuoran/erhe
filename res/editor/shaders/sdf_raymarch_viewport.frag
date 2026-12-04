// Raymarched SDF preview in the scene viewports, after Material Maker
// (addons/material_maker/nodes/preview_sdf3d.gdshader),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// D11 of doc/plans/geometry_graph/sdf3d.md: the ray through the box fragment is
// marched in the node's local space from the box entry point; the shape is
// max(f, distance to the box shrunk by the narrow band), as sdf_rasterize samples
// it; a miss is discarded and a hit writes its depth. Prepended by
// Sdf_raymarch_renderer: the sdf_parameters and sdf_host_viewport_view blocks and the
// emitted vec2 sdf_map(vec3 p).

layout(location = 0) in vec3 sdf_host_v_local;

const int c_sdf_host_viewport_max_steps = 96;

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

    // The ray through this fragment, as a line through sdf_host_v_local; t < 0 is toward the camera.
    vec3  rd;
    float t_camera;
    if (camera.w > 0.5) {
        vec3 to_fragment = sdf_host_v_local - camera.xyz;
        rd       = normalize(to_fragment);
        t_camera = -length(to_fragment);
    } else {
        rd       = -normalize(camera.xyz);
        t_camera = -1.0e30;
    }
    vec3  inv_rd = 1.0 / rd;
    vec3  t0     = (box_min - sdf_host_v_local) * inv_rd;
    vec3  t1     = (box_max - sdf_host_v_local) * inv_rd;
    vec3  t_lo   = min(t0, t1);
    vec3  t_hi   = max(t0, t1);
    float t_near = max(max(t_lo.x, t_lo.y), max(t_lo.z, t_camera));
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
    for (int i = 0; i < c_sdf_host_viewport_max_steps; ++i) {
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
    vec4 clip = sdf_host_viewport_view.clip_from_local * vec4(p, 1.0);
    if (clip.w <= 0.0) {
        discard;
    }
    float z     = clip.z / clip.w;
    float depth = (sdf_host_viewport_view.depth_mode.x > 0.5) ? (0.5 * z + 0.5) : z;
    if ((depth < 0.0) || (depth > 1.0)) {
        discard; // in front of the near plane or past the far plane
    }
    gl_FragDepth = depth;

    float e = 1.0e-3 * extent;
    vec3 n = vec3(
        sdf_host_viewport_map(p + vec3(e, 0.0, 0.0), center, half_extents).x - sdf_host_viewport_map(p - vec3(e, 0.0, 0.0), center, half_extents).x,
        sdf_host_viewport_map(p + vec3(0.0, e, 0.0), center, half_extents).x - sdf_host_viewport_map(p - vec3(0.0, e, 0.0), center, half_extents).x,
        sdf_host_viewport_map(p + vec3(0.0, 0.0, e), center, half_extents).x - sdf_host_viewport_map(p - vec3(0.0, 0.0, e), center, half_extents).x
    );
    float n_length = length(n);
    n = (n_length > 0.0) ? (n / n_length) : -rd;
    float light = 0.25 + 0.75 * max(dot(n, -rd), 0.0);
    sdf_host_out_color = vec4(sdf_host_viewport_palette(value.y) * light, 1.0);
}
