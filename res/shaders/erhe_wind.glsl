#ifndef ERHE_WIND_GLSL
#define ERHE_WIND_GLSL

// Level 0 sway, level 1 branch bend and leaf flutter (doc/erhe/scene_renderer.md "Wind response"); ERHE_WIND_* come from
// Program_interface::add_program_defines().

#if defined(ERHE_USE_WIND)

const float erhe_wind_two_pi = 6.2831853;

// Turns per metre of each sinusoid's phase over the world xz position: a different direction and wavelength each.
const vec2 erhe_wind_phase_gradient[4] = vec2[4](vec2(0.37, 0.23), vec2(-0.19, 0.41), vec2(0.29, -0.31), vec2(-0.43, -0.17));
// The fixed phase (turns) of each sinusoid on the x and the z axis.
const vec4 erhe_wind_axis_phase_x = vec4(0.00, 0.17, 0.53, 0.71);
const vec4 erhe_wind_axis_phase_z = vec4(0.25, 0.61, 0.83, 0.37);

// Cycles of frequency (Hz) at the period fraction wind_time.x, rounded to whole cycles per period wind_time.y.
float erhe_wind_cycles(float frequency, vec4 wind_time)
{
    return round(frequency * wind_time.y) * wind_time.x;
}

// The spectrum's sinusoids at resonance (Hz) with a phase (turns): per-axis amplitude sums, unscaled.
vec2 erhe_wind_spectral_sum(vec3 node_origin, float resonance, float phase, vec4 wind_time, vec4 ratios, vec4 amplitudes)
{
    vec2 sway = vec2(0.0);
    for (int k = 0; k < 4; ++k) {
        float turns = fract(erhe_wind_cycles(ratios[k] * resonance, wind_time)) + fract(dot(node_origin.xz, erhe_wind_phase_gradient[k])) + phase;
        sway += amplitudes[k] * vec2(
            sin(erhe_wind_two_pi * (turns + erhe_wind_axis_phase_x[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_axis_phase_z[k]))
        );
    }
    return sway;
}

// Smooth saturation, so the tip share stays below max_share whatever the spectrum.
vec2 erhe_wind_saturate(vec2 amplitude, float max_share)
{
    return amplitude * inversesqrt(1.0 + (dot(amplitude, amplitude) / (max_share * max_share)));
}

// Lean and sway saturated separately to their shares of max_share, so the sway keeps its range in a strong lean.
vec2 erhe_wind_combine(vec2 lean, vec2 sway, float max_share)
{
    return erhe_wind_saturate(lean, ERHE_WIND_LEAN_SHARE * max_share) + erhe_wind_saturate(sway, ERHE_WIND_SWAY_SHARE * max_share);
}

// The gust factor 1 + g on the wind strength at the node origin (doc/erhe/scene_renderer.md "Gusts"): plane waves
// travelling downwind, each at whole cycles per period; exactly 1 for zero waves. Mirrors get_wind_gust_factor().
float erhe_wind_gust_factor(vec3 node_origin, vec4 wind_time, vec4 waves[ERHE_WIND_GUST_WAVE_COUNT])
{
    float gust = 0.0;
    for (int k = 0; k < ERHE_WIND_GUST_WAVE_COUNT; ++k) {
        float turns = fract(dot(node_origin.xz, waves[k].xy)) - fract(waves[k].z * wind_time.x);
        gust += waves[k].w * sin(erhe_wind_two_pi * turns);
    }
    return 1.0 + gust;
}

// The lean on two deflection axes (thesis 4.21, 4.22): the wind velocity projected on them, times speed and the
// gust factor squared (a force goes with speed squared).
vec2 erhe_wind_lean(vec2 projected_wind, float speed, float gust)
{
    return (ERHE_WIND_LEAN_GAIN * speed * gust * gust) * projected_wind;
}

// The world-space tip deflection (xz, a share of the level 0 length): the spectrum's sinusoids and the lean.
vec2 erhe_wind_world_amplitude(vec3 node_origin, float flexibility, float resonance, vec4 wind, float gust, vec4 wind_time, vec4 ratios, vec4 amplitudes)
{
    vec2 sway = erhe_wind_spectral_sum(node_origin, resonance, 0.0, wind_time, ratios, amplitudes);
    float speed = length(wind.xyz);
    sway *= wind.w * ERHE_WIND_SWAY_GAIN * speed * gust;
    return erhe_wind_combine(flexibility * erhe_wind_lean(wind.xz, speed, gust), flexibility * sway, ERHE_WIND_MAX_TIP_SHARE);
}

// The wind velocity in node space: on the node's normalized axes.
vec3 erhe_wind_node_velocity(mat4 world_from_node, vec4 wind)
{
    vec3 node_x = world_from_node[0].xyz;
    vec3 node_y = world_from_node[1].xyz;
    vec3 node_z = world_from_node[2].xyz;
    return vec3(
        dot(wind.xyz, node_x) * inversesqrt(max(dot(node_x, node_x), 1.0e-20)),
        dot(wind.xyz, node_y) * inversesqrt(max(dot(node_y, node_y), 1.0e-20)),
        dot(wind.xyz, node_z) * inversesqrt(max(dot(node_z, node_z), 1.0e-20))
    );
}

// The tapered beam (Habel 2009, 4.8 - 4.11) in its frame (deflection axis 1, beam axis, deflection axis 2): the
// displacement of a point at coordinate x whose offset from its axis point is q, for the tip amplitude a (a share
// of length on the two deflection axes). The axis point bends and is length corrected; q turns with the tangent.
vec3 erhe_wind_beam_displacement(float beam_length, float x, vec3 q, vec2 a, float c4)
{
    float c2 = 1.0 - c4;
    float u;       // unit-amplitude deflection
    float u_slope; // its derivative
    if (x <= 1.0) {
        float x2 = x * x;
        u        = (c2 * x2) + (c4 * x2 * x2);
        u_slope  = (2.0 * c2 * x) + (4.0 * c4 * x2 * x);
    } else {
        // Above the tip the axis continues straight along the tip tangent.
        u_slope  = (2.0 * c2) + (4.0 * c4);
        u        = 1.0 + (u_slope * (x - 1.0));
    }
    float a2 = dot(a, a);
    float s  = sqrt(1.0 + (a2 * u_slope * u_slope));
    // (s - 1) = u'^2 / (s + 1): the length correction without dividing by u'.
    float s_s1  = s * (s + 1.0);
    float qa    = dot(q.xz, a);
    float slope2 = u_slope * u_slope;
    float lateral = ((beam_length * u) / s) - ((qa * slope2) / s_s1) + ((q.y * u_slope) / s);
    float axial   = -(((beam_length * a2 * u * u_slope) / s_s1) + ((qa * u_slope) / s) + ((q.y * a2 * slope2) / s_s1));
    return vec3(a.x * lateral, axial, a.y * lateral);
}

// The node-space displacement of rest position p by the level 0 bend; exactly zero for a zero amplitude.
vec3 erhe_wind_node_displacement(vec3 p, mat4 world_from_node, vec4 wind_response, vec4 wind, float gust, vec4 wind_time, vec4 ratios, vec4 amplitudes)
{
    vec2 world_amplitude = erhe_wind_world_amplitude(world_from_node[3].xyz, wind_response.y, wind_response.w, wind, gust, wind_time, ratios, amplitudes);
    vec3 node_x = world_from_node[0].xyz;
    vec3 node_z = world_from_node[2].xyz;
    vec3 world_amplitude_3 = vec3(world_amplitude.x, 0.0, world_amplitude.y);
    // The bend plane in node space: the world amplitude on the node's x and z axes.
    vec2 a = vec2(
        dot(world_amplitude_3, node_x) * inversesqrt(max(dot(node_x, node_x), 1.0e-20)),
        dot(world_amplitude_3, node_z) * inversesqrt(max(dot(node_z, node_z), 1.0e-20))
    );
    float length_0 = wind_response.x;
    float x        = max(p.y, 0.0) / length_0;
    return erhe_wind_beam_displacement(length_0, x, vec3(p.x, 0.0, p.z), a, wind_response.z);
}

// Wind vertex stream decode (doc/erhe/scene_renderer.md "Wind vertex stream"); mirrors erhe_primitive/wind_vertex_encoding.cpp.
// extent is the primitive record's wind_branch.x.
vec3 erhe_wind_branch_root(vec4 branch_origin, float extent)
{
    return extent * vec3(branch_origin.x - 0.5, branch_origin.y, branch_origin.z - 0.5);
}

float erhe_wind_branch_w1(vec4 branch_origin)
{
    return branch_origin.w;
}

// The unit branch axis from its octahedral pair (y is the octahedron's pole).
vec3 erhe_wind_branch_direction(vec4 branch_axis)
{
    vec2  p = (2.0 * branch_axis.xy) - vec2(1.0);
    vec3  n = vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y);
    float t = max(-n.y, 0.0);
    n.x += (n.x >= 0.0) ? -t : t;
    n.z += (n.z >= 0.0) ? -t : t;
    return normalize(n);
}

// 0 for a vertex of level 0 only.
float erhe_wind_branch_length(vec4 branch_axis, float extent)
{
    return extent * branch_axis.z * branch_axis.z;
}

// Turns in [0, 1]; 1 (a phase just below a whole turn, rounded up) is the same phase as 0.
float erhe_wind_branch_phase(vec4 branch_axis)
{
    return branch_axis.w;
}

// 0 where a leaf is attached and on wood, 1 at a leaf's tip.
float erhe_wind_leaf_x(vec4 leaf)
{
    return leaf.x;
}

// The factor on the mesh's level 1 flexibility (wind_branch.y).
float erhe_wind_leaf_flexibility(vec4 leaf)
{
    return leaf.z;
}

// The level 1 resonance (Hz) of the vertex's branch; 0 for a vertex of level 0 only.
float erhe_wind_leaf_resonance(vec4 leaf)
{
    return ERHE_WIND_MAX_BRANCH_RESONANCE * leaf.w;
}

// Two unit deflection axes perpendicular to the unit branch axis t, a function of t alone.
void erhe_wind_branch_basis(vec3 t, out vec3 e1, out vec3 e2)
{
    vec3 reference = (abs(t.y) < 0.99) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    e1 = normalize(cross(reference, t));
    e2 = cross(t, e1);
}

// The node-space displacement of rest position p by its branch's level 1 bend (doc/erhe/scene_renderer.md "Branch
// level"); zero at w1 = 0, for a zero amplitude and for a vertex of level 0 only. wind_branch is the primitive record's.
vec3 erhe_wind_branch_displacement(
    vec3 p,
    vec3 node_origin,
    vec4 branch_origin,
    vec4 branch_axis,
    vec4 leaf,
    vec4 wind_branch,
    vec4 wind,
    vec3 node_wind,
    float gust,
    vec4 wind_time,
    vec4 ratios,
    vec4 amplitudes
)
{
    float extent   = wind_branch.x;
    float length_1 = erhe_wind_branch_length(branch_axis, extent);
    if (!(length_1 > 0.0)) {
        return vec3(0.0);
    }
    vec3  t = erhe_wind_branch_direction(branch_axis);
    vec3  o = erhe_wind_branch_root(branch_origin, extent);
    float x = erhe_wind_branch_w1(branch_origin);
    vec3  e1;
    vec3  e2;
    erhe_wind_branch_basis(t, e1, e2);
    vec2  sway  = erhe_wind_spectral_sum(node_origin, erhe_wind_leaf_resonance(leaf), erhe_wind_branch_phase(branch_axis), wind_time, ratios, amplitudes);
    float speed = length(wind.xyz);
    vec2  lean  = erhe_wind_lean(vec2(dot(node_wind, e1), dot(node_wind, e2)), speed, gust);
    float flexibility = wind_branch.y * erhe_wind_leaf_flexibility(leaf);
    vec2  a     = erhe_wind_combine(
        flexibility * lean,
        flexibility * (sway * (wind.w * ERHE_WIND_SWAY_GAIN * speed * gust)),
        ERHE_WIND_LEVEL1_MAX_TIP_SHARE
    );
    vec3 offset = p - (o + (t * (length_1 * x)));
    vec3 q      = vec3(dot(offset, e1), dot(offset, t), dot(offset, e2));
    vec3 d      = erhe_wind_beam_displacement(length_1, x, q, a, wind_branch.z);
    return (e1 * d.x) + (t * d.y) + (e2 * d.z);
}

const vec4 erhe_wind_leaf_phase_0 = ERHE_WIND_LEAF_PHASE_0;
const vec4 erhe_wind_leaf_phase_1 = ERHE_WIND_LEAF_PHASE_1;
const vec4 erhe_wind_leaf_phase_2 = ERHE_WIND_LEAF_PHASE_2;

// The leaf turbulence field (doc/erhe/scene_renderer.md "Leaf flutter") at a world position: two deflection signals
// and the torsion signal, each RMS 1, on the same waves. Mirrors get_wind_leaf_signals().
vec3 erhe_wind_leaf_signals(vec3 world_position, vec4 wind_time, vec4 waves[ERHE_WIND_LEAF_WAVE_COUNT], vec4 amplitudes)
{
    vec3 signals = vec3(0.0);
    for (int k = 0; k < ERHE_WIND_LEAF_WAVE_COUNT; ++k) {
        float turns = fract(dot(world_position, waves[k].xyz)) - fract(waves[k].w * wind_time.x);
        signals += amplitudes[k] * vec3(
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_0[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_1[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_2[k]))
        );
    }
    return signals;
}

// The node-space leaf flutter of rest position p (doc/erhe/scene_renderer.md "Leaf flutter"); exactly zero at
// leaf x = 0 and for a zero amplitude or strength. world_rest is p in world space.
vec3 erhe_wind_leaf_displacement(
    vec3  p,
    vec3  world_rest,
    vec4  branch_origin,
    vec4  branch_axis,
    vec4  leaf,
    vec4  wind_branch,
    vec4  wind,
    float gust,
    vec4  wind_time,
    vec4  waves[ERHE_WIND_LEAF_WAVE_COUNT],
    vec4  amplitudes
)
{
    float x         = erhe_wind_leaf_x(leaf);
    float amplitude = wind_branch.w;
    if (!(x > 0.0) || !(amplitude > 0.0)) {
        return vec3(0.0);
    }
    vec3  s          = erhe_wind_leaf_signals(world_rest, wind_time, waves, amplitudes);
    float strength   = wind.w * ERHE_WIND_SWAY_GAIN * length(wind.xyz) * gust;
    vec2  deflection = (amplitude * x) * erhe_wind_saturate(strength * s.xy, ERHE_WIND_LEAF_MAX_DEFLECTION);
    float length_1   = erhe_wind_branch_length(branch_axis, wind_branch.x);
    if (!(length_1 > 0.0)) {
        return vec3(deflection.x, 0.0, deflection.y);
    }
    vec3 t = erhe_wind_branch_direction(branch_axis);
    vec3 e1;
    vec3 e2;
    erhe_wind_branch_basis(t, e1, e2);
    float raw_angle = x * amplitude * ERHE_WIND_LEAF_TORSION_GAIN * strength * s.z;
    float angle     = raw_angle * inversesqrt(1.0 + ((raw_angle * raw_angle) / (ERHE_WIND_LEAF_MAX_ANGLE * ERHE_WIND_LEAF_MAX_ANGLE)));
    vec3  axis_point = erhe_wind_branch_root(branch_origin, wind_branch.x) + (t * (length_1 * erhe_wind_branch_w1(branch_origin)));
    vec3  q          = p - axis_point;
    float c          = cos(angle);
    // Rodrigues' rotation of q about t, minus q.
    vec3  turned     = ((c - 1.0) * q) + (sin(angle) * cross(t, q)) + ((1.0 - c) * dot(t, q) * t);
    return (e1 * deflection.x) + (e2 * deflection.y) + turned;
}

#endif // ERHE_USE_WIND

#endif // ERHE_WIND_GLSL
