// Raymarched SDF preview, ported from Material Maker
// (addons/material_maker/nodes/preview_sdf3d.gdshader, preview_sdf3dc.gdshader),
// https://github.com/RodZill4/material-maker - MIT license,
// Copyright (c) 2018-present Rodolphe Suescun and contributors;
// license text in src/erhe/sdf/material_maker_license.txt.
// Deviations (doc/plans/geometry_graph/sdf3d.md D11): the march is bounded by the
// function's box and steps by d / L, the light is at the camera, and the color is
// a fixed palette indexed by the id. Prepended by Sdf_raymarch_renderer: the
// sdf_parameters and sdf_host_view blocks (and sdf_buffer for a program with buffer
// data) and the emitted vec2 sdf_map(vec3 p).

layout(location = 0) in vec2 sdf_host_ndc;

vec3 sdf_host_palette(float id)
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

// Central differences; one sdf_map call site in a loop, so a large sdf_map (a grid leaf) is inlined once.
vec3 sdf_host_normal(vec3 p, float e)
{
    vec3 n = vec3(0.0);
    for (int i = 0; i < 6; ++i) {
        int   axis      = i >> 1;
        float direction = ((i & 1) == 0) ? 1.0 : -1.0;
        vec3  offset    = vec3(0.0);
        offset[axis] = direction * e;
        n[axis] += direction * sdf_map(p + offset).x;
    }
    float len = length(n);
    return (len > 0.0) ? (n / len) : vec3(0.0, 0.0, 1.0);
}

void main()
{
    vec3  box_min       = sdf_host_view.box_min_step.xyz;
    vec3  box_max       = sdf_host_view.box_max_fov.xyz;
    float step_scale    = sdf_host_view.box_min_step.w;
    float tan_half_fov  = sdf_host_view.box_max_fov.w;
    int   max_steps     = int(sdf_host_view.march.x);

    vec3 ro = (sdf_host_view.local_from_view * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 rd = normalize(mat3(sdf_host_view.local_from_view) * normalize(vec3(sdf_host_ndc * tan_half_fov, -1.0)));

    // Ray - box slabs.
    vec3  inv_rd = 1.0 / rd;
    vec3  t0     = (box_min - ro) * inv_rd;
    vec3  t1     = (box_max - ro) * inv_rd;
    vec3  t_lo   = min(t0, t1);
    vec3  t_hi   = max(t0, t1);
    float t_near = max(max(t_lo.x, t_lo.y), max(t_lo.z, 0.0));
    float t_far  = min(min(t_hi.x, t_hi.y), t_hi.z);
    if (t_near >= t_far) {
        sdf_host_out_color = vec4(0.0);
        return;
    }

    float extent  = length(box_max - box_min);
    float epsilon = 1.0e-4 * extent;
    float t       = t_near;
    bool  hit     = false;
    vec2  value   = vec2(0.0);
    for (int i = 0; i < max_steps; ++i) {
        value = sdf_map(ro + rd * t);
        if (value.x < epsilon * (1.0 + t)) {
            hit = true;
            break;
        }
        t += value.x * step_scale;
        if (t > t_far) {
            break;
        }
    }
    if (!hit) {
        sdf_host_out_color = vec4(0.0);
        return;
    }

    vec3  p     = ro + rd * t;
    vec3  n     = sdf_host_normal(p, 1.0e-3 * extent);
    float light = 0.25 + 0.75 * max(dot(n, -rd), 0.0);
    sdf_host_out_color = vec4(sdf_host_palette(value.y) * light, 1.0);
}
