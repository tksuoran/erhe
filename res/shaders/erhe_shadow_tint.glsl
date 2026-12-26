#ifndef ERHE_SHADOW_TINT_GLSL
#define ERHE_SHADOW_TINT_GLSL

// The transmittance a shadow caster fragment multiplies into the shadow tint
// map (doc/erhe/shadows.md "Transparent shadows"). base_color and coverage
// are the fragment's base color and alpha as the color pass computes them;
// covered_transmittance is what the surface itself lets through where it
// covers the texel: a leaf material's diffuse transmission, 0 otherwise.
// Needs the MATERIAL_BLENDING_MODE axis forms (erhe_standard_variant.glsl).
vec3 erhe_shadow_tint_transmittance(vec3 base_color, float coverage, vec3 covered_transmittance)
{
#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND)
    if (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_ALPHA_BLEND) {
        // No shadow at coverage 0, the covered transmittance at coverage 1,
        // tinted by the base color in between.
        return ((1.0 - coverage) * mix(vec3(1.0), base_color, coverage)) + (coverage * covered_transmittance);
    }
#endif
#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_MULTIPLY)
    if (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_MULTIPLY) {
        return base_color;
    }
#endif
#if ERHE_HAS_MATERIAL_BLENDING_MODE(ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR)
    if (ERHE_VALUE_MATERIAL_BLENDING_MODE == ERHE_MATERIAL_BLENDING_MODE_SCREEN_DOOR) {
        // The dither's mean: coverage of the surface, the rest passes.
        return mix(vec3(1.0), covered_transmittance, coverage);
    }
#endif
    // opaque, and alpha_test where the color pass keeps the fragment.
    return covered_transmittance;
}

#endif // ERHE_SHADOW_TINT_GLSL
