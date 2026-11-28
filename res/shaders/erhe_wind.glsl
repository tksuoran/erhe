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

// The gust factor 1 + g on the wind strength at the node origin (doc/erhe/scene_renderer.md "Gusts"): fixed plane
// waves shifted by their advected phase; exactly 1 for zero waves. Mirrors get_wind_gust_factor().
float erhe_wind_gust_factor(vec3 node_origin, vec4 waves[ERHE_WIND_GUST_WAVE_COUNT])
{
    float gust = 0.0;
    for (int k = 0; k < ERHE_WIND_GUST_WAVE_COUNT; ++k) {
        float turns = fract(dot(node_origin.xz, waves[k].xy)) - waves[k].z;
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

// A turn r of a frame vector v: v + (r.xyz x v) + r.w (r.xyz x (r.xyz x v)), r.xyz = sin(angle) * unit axis,
// r.w = 1 / (1 + cos(angle)) (doc/erhe/scene_renderer.md "Normals"); returns the change, exactly zero for r.xyz = 0.
vec3 erhe_wind_turn_change(vec4 r, vec3 v)
{
    vec3 c = cross(r.xyz, v);
    return c + (r.w * cross(r.xyz, c));
}

vec3 erhe_wind_turn(vec4 r, vec3 v)
{
    return v + erhe_wind_turn_change(r, v);
}

// The tapered beam (Habel 2009, 4.8 - 4.11) in its frame (deflection axis 1, beam axis, deflection axis 2) at
// coordinate x for the tip amplitude a (a share of length on the two deflection axes): the length corrected
// displacement of the axis point, and in turn_factors (sin over |a|, 1 / (1 + cos)) of the angle of the corrected
// axis curve's tangent (doc/erhe/scene_renderer.md "Normals"). An offset from the axis point turns with it.
vec3 erhe_wind_beam_axis_displacement(float beam_length, float x, vec2 a, float c4, out vec2 turn_factors)
{
    // Above the tip the axis continues straight along the tip's corrected tangent.
    float xt      = min(x, 1.0);
    float c2      = 1.0 - c4;
    float x2      = xt * xt;
    float u       = (c2 * x2) + (c4 * x2 * x2);           // unit-amplitude deflection
    float u_slope = (2.0 * c2 * xt) + (4.0 * c4 * x2 * xt); // u'
    float u_curve = (2.0 * c2) + (12.0 * c4 * x2);          // u''
    float a2      = dot(a, a);
    float s       = sqrt(1.0 + (a2 * u_slope * u_slope));
    // (s - 1) = u'^2 / (s + 1): the length correction without dividing by u'.
    float s_s1    = s * (s + 1.0);
    float lateral = u / s;
    float axial   = -((a2 * u * u_slope) / s_s1);
    // The derivatives of lateral and of x + axial; the axial one stays above 0.5 for |a| <= 3 and any c4 share in [0, 1], so n > 0.
    float s_slope         = (a2 * u_slope * u_curve) / s;
    float lateral_slope   = (u_slope * (1.0 + (a2 * ((u_slope * u_slope) - (u * u_curve))))) / (s * s * s);
    float axial_slope     = 1.0 - ((a2 * ((((u_slope * u_slope) + (u * u_curve)) * s_s1) - (u * u_slope * s_slope * ((2.0 * s) + 1.0)))) / (s_s1 * s_s1));
    float n               = sqrt((a2 * lateral_slope * lateral_slope) + (axial_slope * axial_slope));
    float extension       = max(x - 1.0, 0.0);
    lateral += extension * (lateral_slope / n);
    axial   += extension * ((axial_slope / n) - 1.0);
    turn_factors = vec2(lateral_slope / n, n / (n + axial_slope));
    return beam_length * vec3(a.x * lateral, axial, a.y * lateral);
}

// The node-space displacement of rest position p by the level 0 bend and in turn its node-space turn; exactly
// zero for a zero amplitude.
vec3 erhe_wind_node_displacement(vec3 p, mat4 world_from_node, vec4 wind_response, vec4 wind, float gust, vec4 wind_time, vec4 ratios, vec4 amplitudes, out vec4 turn)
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
    vec2  turn_factors;
    vec3  axis_displacement = erhe_wind_beam_axis_displacement(length_0, x, a, wind_response.z, turn_factors);
    // +Y x (a.x, 0, a.y): the turn takes +Y toward the amplitude.
    turn = vec4(turn_factors.x * vec3(a.y, 0.0, -a.x), turn_factors.y);
    return axis_displacement + erhe_wind_turn_change(turn, vec3(p.x, 0.0, p.z));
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
// level") and in turn its node-space turn; zero at w1 = 0, for a zero amplitude and for a vertex of level 0 only.
// wind_branch is the primitive record's.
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
    vec4 amplitudes,
    out vec4 turn
)
{
    float extent   = wind_branch.x;
    float length_1 = erhe_wind_branch_length(branch_axis, extent);
    if (!(length_1 > 0.0)) {
        turn = vec4(0.0);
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
    vec2 turn_factors;
    vec3 d      = erhe_wind_beam_axis_displacement(length_1, x, a, wind_branch.z, turn_factors);
    // t x (a.x e1 + a.y e2): the turn takes t toward the amplitude.
    turn        = vec4(turn_factors.x * ((a.x * e2) - (a.y * e1)), turn_factors.y);
    vec3 offset = p - (o + (t * (length_1 * x)));
    return (e1 * d.x) + (t * d.y) + (e2 * d.z) + erhe_wind_turn_change(turn, offset);
}

const vec4 erhe_wind_leaf_phase_0 = ERHE_WIND_LEAF_PHASE_0;
const vec4 erhe_wind_leaf_phase_1 = ERHE_WIND_LEAF_PHASE_1;
const vec4 erhe_wind_leaf_phase_2 = ERHE_WIND_LEAF_PHASE_2;

// The leaf turbulence field (doc/erhe/scene_renderer.md "Leaf flutter") at a world position: two deflection signals
// and the torsion signal, each RMS 1, on the same waves. Mirrors get_wind_leaf_signals().
vec3 erhe_wind_leaf_signals(vec3 world_position, vec4 waves[ERHE_WIND_LEAF_WAVE_COUNT], vec4 amplitudes)
{
    vec3 signals = vec3(0.0);
    for (int k = 0; k < ERHE_WIND_LEAF_WAVE_COUNT; ++k) {
        float turns = fract(dot(world_position, waves[k].xyz)) - waves[k].w;
        signals += amplitudes[k] * vec3(
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_0[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_1[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_leaf_phase_2[k]))
        );
    }
    return signals;
}

// The node-space leaf flutter of rest position p (doc/erhe/scene_renderer.md "Leaf flutter") and in turn its
// torsion; exactly zero at leaf x = 0 and for a zero amplitude or strength. world_rest is p in world space.
vec3 erhe_wind_leaf_displacement(
    vec3  p,
    vec3  world_rest,
    vec4  branch_origin,
    vec4  branch_axis,
    vec4  leaf,
    vec4  wind_branch,
    vec4  wind,
    float gust,
    vec4  waves[ERHE_WIND_LEAF_WAVE_COUNT],
    vec4  amplitudes,
    out vec4 turn
)
{
    turn = vec4(0.0);
    float x         = erhe_wind_leaf_x(leaf);
    float amplitude = wind_branch.w;
    if (!(x > 0.0) || !(amplitude > 0.0)) {
        return vec3(0.0);
    }
    vec3  s          = erhe_wind_leaf_signals(world_rest, waves, amplitudes);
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
    // The torsion about t.
    turn = vec4(sin(angle) * t, 1.0 / (1.0 + cos(angle)));
    return (e1 * deflection.x) + (e2 * deflection.y) + erhe_wind_turn_change(turn, p - axis_point);
}

// The turns erhe_wind_sway() gives a vertex's frame; a zero turn leaves a vector as it is.
struct Erhe_wind_turns
{
    vec4 leaf;
    vec4 branch;
    vec4 node;
};

// The swayed node-space position of rest position p, level0(level1(leaf(p))) (W1), and in turns the turns of its
// frame: the one sway of a vertex for the fill (standard.vert) and the edge lines (content_line_ribbon.vert). The
// wind stream values branch_origin, branch_axis and leaf are read under ERHE_USE_WIND_VERTEX_STREAM only.
vec3 erhe_wind_sway(
    vec3  p,
    mat4  world_from_node,
    vec4  wind_response,
    vec4  wind_branch,
    vec4  branch_origin,
    vec4  branch_axis,
    vec4  leaf,
    vec4  wind,
    vec4  wind_time,
    vec4  ratios_0,
    vec4  amplitudes_0,
    vec4  ratios_1,
    vec4  amplitudes_1,
    vec4  gust_waves[ERHE_WIND_GUST_WAVE_COUNT],
    vec4  leaf_waves[ERHE_WIND_LEAF_WAVE_COUNT],
    vec4  leaf_amplitudes,
    out Erhe_wind_turns turns
)
{
    float gust = erhe_wind_gust_factor(world_from_node[3].xyz, gust_waves);
#if defined(ERHE_USE_WIND_VERTEX_STREAM)
    // The leaf flutters in its rest frame, sampling the field at its rest world position.
    vec3 leaf_position = p + erhe_wind_leaf_displacement(
        p, (world_from_node * vec4(p, 1.0)).xyz, branch_origin, branch_axis, leaf, wind_branch, wind, gust, leaf_waves, leaf_amplitudes, turns.leaf
    );
    vec3 branch_position = leaf_position + erhe_wind_branch_displacement(
        leaf_position, world_from_node[3].xyz, branch_origin, branch_axis, leaf, wind_branch, wind,
        erhe_wind_node_velocity(world_from_node, wind), gust, wind_time, ratios_1, amplitudes_1, turns.branch
    );
#else
    turns.leaf   = vec4(0.0);
    turns.branch = vec4(0.0);
    vec3 branch_position = p;
#endif
    // The limb bends in its rest frame, then the trunk carries the result (W1).
    return branch_position + erhe_wind_node_displacement(
        branch_position, world_from_node, wind_response, wind, gust, wind_time, ratios_0, amplitudes_0, turns.node
    );
}

// A frame vector turned as erhe_wind_sway() turned the position's offsets, level0(level1(leaf(v))).
vec3 erhe_wind_turn_frame(Erhe_wind_turns turns, vec3 v)
{
    return erhe_wind_turn(turns.node, erhe_wind_turn(turns.branch, erhe_wind_turn(turns.leaf, v)));
}

#endif // ERHE_USE_WIND

#endif // ERHE_WIND_GLSL
