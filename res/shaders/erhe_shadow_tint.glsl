#ifndef ERHE_SHADOW_TINT_GLSL
#define ERHE_SHADOW_TINT_GLSL

// The transmittance a shadow caster fragment multiplies into the shadow tint
// map (doc/erhe/shadows.md "Transparent shadows"). base_color and coverage
// are the fragment's base color and alpha as the color pass computes them;
// covered_transmittance is what the surface itself lets through where it
// covers the texel: a leaf material's diffuse transmission, 0 otherwise.
// Needs ERHE_MATERIAL_BLENDING_MODE (erhe_standard_variant.glsl).
vec3 erhe_shadow_tint_transmittance(vec3 base_color, float coverage, vec3 covered_transmittance)
{
#if ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND
    // No shadow at coverage 0, the covered transmittance at coverage 1,
    // tinted by the base color in between.
    return ((1.0 - coverage) * mix(vec3(1.0), base_color, coverage)) + (coverage * covered_transmittance);
#elif ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_MULTIPLY
    return base_color;
#elif ERHE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR
    // The dither's mean: coverage of the surface, the rest passes.
    return mix(vec3(1.0), covered_transmittance, coverage);
#else
    // opaque, and alpha_test where the color pass keeps the fragment.
    return covered_transmittance;
#endif
}

#endif // ERHE_SHADOW_TINT_GLSL
