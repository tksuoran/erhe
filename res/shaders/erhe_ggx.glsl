#ifndef ERHE_GGX_GLSL
#define ERHE_GGX_GLSL

#include "erhe_math.glsl" // m_i_pi

// Anisotropic GGX (doc/erhe/scene_renderer.md "Microfacet BRDFs"). Directions are in the shading
// frame (x tangent, y bitangent, z normal); alpha is the width of the lobe along x and y.

// Distribution of normals D, Heitz 2014 eq. 85; min_q bounds its denominator, which limits the peak.
float ggx_distribution(vec3 wm, vec2 alpha, float min_q)
{
    float alpha_xy = alpha.x * alpha.y;
    vec3  scaled   = vec3(wm.xy * alpha.yx, wm.z * alpha_xy);
    float ratio    = alpha_xy / max(dot(scaled, scaled), min_q);
    return m_i_pi * alpha_xy * ratio * ratio;
}

// cos(theta) (1 + 2 Lambda(w)), without a division by the cosine
float ggx_stretched_length(vec3 w, vec2 alpha)
{
    return length(vec3(w.xy * alpha, w.z));
}

// Lambda of the Smith masking function, Heitz 2014 eq. 80 and 86
float ggx_lambda(vec3 w, vec2 alpha)
{
    vec2 projected = w.xy * alpha;
    return 0.5 * (sqrt(1.0 + (dot(projected, projected) / (w.z * w.z))) - 1.0);
}

#endif // ERHE_GGX_GLSL
