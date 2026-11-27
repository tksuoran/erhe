#ifndef ERHE_WIND_GLSL
#define ERHE_WIND_GLSL

// Whole-plant sway (doc/erhe/scene_renderer.md "Wind response"); the constants mirror erhe_scene/wind_response.hpp.

#if defined(ERHE_USE_WIND)

const float erhe_wind_max_tip_share = 0.6;
const float erhe_wind_sway_gain     = 0.03;
const float erhe_wind_lean_gain     = 0.01;
const float erhe_wind_two_pi        = 6.2831853;

// The world-space tip deflection (xz, a share of the level 0 length): placeholder sines plus a lean, saturated.
vec2 erhe_wind_world_amplitude(vec3 node_origin, float flexibility, vec4 wind, float wind_time)
{
    float speed = length(wind.xyz);
    // Smooth in the world position (a dragged plant keeps a continuous motion); the term multipliers decorrelate.
    float phase = erhe_wind_two_pi * dot(node_origin.xz, vec2(0.37, 0.23));
    float t     = erhe_wind_two_pi * wind_time;
    float sway_x =
        (0.5 * sin((0.37 * t) + phase)) +
        (0.3 * sin((0.71 * t) + (1.7 * phase))) +
        (0.2 * sin((1.29 * t) + (2.3 * phase)));
    float sway_z =
        (0.5 * sin((0.43 * t) + phase + 2.1)) +
        (0.3 * sin((0.89 * t) + (1.3 * phase))) +
        (0.2 * sin((1.53 * t) + (2.9 * phase)));
    vec2 sway = (flexibility * wind.w * erhe_wind_sway_gain * speed) * vec2(sway_x, sway_z);
    // lean_gain * speed^2 along the wind direction.
    vec2 lean = (flexibility * erhe_wind_lean_gain * speed) * wind.xz;
    vec2 amplitude = sway + lean;
    return amplitude * inversesqrt(1.0 + (dot(amplitude, amplitude) / (erhe_wind_max_tip_share * erhe_wind_max_tip_share)));
}

// The node-space displacement of rest position p by the level 0 bend; exactly zero for a zero amplitude.
vec3 erhe_wind_node_displacement(vec3 p, mat4 world_from_node, vec4 wind_response, vec4 wind, float wind_time)
{
    vec2 world_amplitude = erhe_wind_world_amplitude(world_from_node[3].xyz, wind_response.y, wind, wind_time);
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
