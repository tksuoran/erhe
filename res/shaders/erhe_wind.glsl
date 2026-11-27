#ifndef ERHE_WIND_GLSL
#define ERHE_WIND_GLSL

// Level 0 sway (doc/erhe/scene_renderer.md "Wind response"); ERHE_WIND_* come from Program_interface::add_program_defines().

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

// The world-space tip deflection (xz, a share of the level 0 length): the spectrum's sinusoids plus a lean, saturated.
vec2 erhe_wind_world_amplitude(vec3 node_origin, float flexibility, float resonance, vec4 wind, vec4 wind_time, vec4 ratios, vec4 amplitudes)
{
    vec2 sway = vec2(0.0);
    for (int k = 0; k < 4; ++k) {
        float turns = fract(erhe_wind_cycles(ratios[k] * resonance, wind_time)) + fract(dot(node_origin.xz, erhe_wind_phase_gradient[k]));
        sway += amplitudes[k] * vec2(
            sin(erhe_wind_two_pi * (turns + erhe_wind_axis_phase_x[k])),
            sin(erhe_wind_two_pi * (turns + erhe_wind_axis_phase_z[k]))
        );
    }
    float speed = length(wind.xyz);
    sway *= flexibility * wind.w * ERHE_WIND_SWAY_GAIN * speed;
    // lean_gain * speed^2 along the wind direction.
    vec2 lean = (flexibility * ERHE_WIND_LEAN_GAIN * speed) * wind.xz;
    vec2 amplitude = sway + lean;
    // Saturated after the sum, so the tip share stays below ERHE_WIND_MAX_TIP_SHARE whatever the spectrum.
    return amplitude * inversesqrt(1.0 + (dot(amplitude, amplitude) / (ERHE_WIND_MAX_TIP_SHARE * ERHE_WIND_MAX_TIP_SHARE)));
}

// The node-space displacement of rest position p by the level 0 bend; exactly zero for a zero amplitude.
vec3 erhe_wind_node_displacement(vec3 p, mat4 world_from_node, vec4 wind_response, vec4 wind, vec4 wind_time, vec4 ratios, vec4 amplitudes)
{
    vec2 world_amplitude = erhe_wind_world_amplitude(world_from_node[3].xyz, wind_response.y, wind_response.w, wind, wind_time, ratios, amplitudes);
    vec3 node_x = world_from_node[0].xyz;
    vec3 node_z = world_from_node[2].xyz;
    vec3 world_amplitude_3 = vec3(world_amplitude.x, 0.0, world_amplitude.y);
    // The bend plane in node space: the world amplitude on the node's x and z axes.
    vec2 a = vec2(
        dot(world_amplitude_3, node_x) * inversesqrt(max(dot(node_x, node_x), 1.0e-20)),
        dot(world_amplitude_3, node_z) * inversesqrt(max(dot(node_z, node_z), 1.0e-20))
    );

    float length_0 = wind_response.x;
    float c4       = wind_response.z;
    float c2       = 1.0 - c4;
    float x        = max(p.y, 0.0) / length_0;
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
    float s_s1 = s * (s + 1.0);
    float qa   = dot(p.xz, a);
    float lateral  = ((length_0 * u) / s) - ((qa * u_slope * u_slope) / s_s1);
    float vertical = -(((length_0 * a2 * u * u_slope) / s_s1) + ((qa * u_slope) / s));
    return vec3(a.x * lateral, vertical, a.y * lateral);
}

#endif // ERHE_USE_WIND

#endif // ERHE_WIND_GLSL
