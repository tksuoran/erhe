#ifndef ERHE_BXDF_GLSL
#define ERHE_BXDF_GLSL

#include "erhe_math.glsl" // clamped_dot(), heaviside()
#include "erhe_ggx.glsl"
#include "erhe_fp16_paths.glsl" // brdf_float / brdf_vec3

// Schlick 1994. The caller keeps cos_theta in [0, 1].
vec3 fresnel_schlick(float cos_theta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(1.0 - cos_theta, 5.0);
}

// Specular anti-aliasing (doc/erhe/scene_renderer.md "Specular
// anti-aliasing"): a kernel roughness added to alpha^2 of anisotropic_brdf()
// filters the specular lobe over the pixel footprint.
// Tokuyoshi and Kaplanyan 2019: alpha^2 + min(2 variance, kappa).
//
// The mode is the SPECULAR_ANTI_ALIASING variant axis
// (erhe::scene_renderer::Specular_anti_aliasing); only the selected mode's
// code exists in a specialized variant, every mode's in a generic shader:
//   OFF               - no kernel.
//   NORMAL_KERNEL     - from the screen space derivatives of the shading
//                       normal (after normal mapping), once per fragment.
//                       The Tokuyoshi-Kaplanyan kernel; Filament evaluates
//                       it on the geometric normal, this uses the shading
//                       normal so that normal map detail finer than a pixel
//                       is filtered too (the variance it measures is the
//                       one the BRDF actually sees).
//   FINITE_DIFFERENCE - from the change of the shading frame half vector
//                       toward the x and y neighbours, per light; the
//                       neighbours' shading inputs come from derivatives
//                       taken once per fragment, so no derivative is taken
//                       inside the light loops (whose bodies are non-uniform
//                       control flow).
// Shaders that do not define the axis (compute shaders: no derivatives) get
// OFF and pass a zero kernel.
#define ERHE_SPECULAR_ANTI_ALIASING_OFF               0
#define ERHE_SPECULAR_ANTI_ALIASING_NORMAL_KERNEL     1
#define ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE 2
#if !defined(ERHE_SPECULAR_ANTI_ALIASING) && !defined(ERHE_HAS_SPECULAR_ANTI_ALIASING)
#  define ERHE_SPECULAR_ANTI_ALIASING ERHE_SPECULAR_ANTI_ALIASING_OFF
#endif
// ERHE_SPECULAR_AA_FINITE_DIFFERENCE_CODE: the finite difference kernel's code exists.
#if defined(ERHE_FRAGMENT_SHADER)
#  if defined(ERHE_HAS_SPECULAR_ANTI_ALIASING)
#    if ERHE_HAS_SPECULAR_ANTI_ALIASING(ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE)
#      define ERHE_SPECULAR_AA_FINITE_DIFFERENCE_CODE 1
#    endif
#  elif ERHE_SPECULAR_ANTI_ALIASING == ERHE_SPECULAR_ANTI_ALIASING_FINITE_DIFFERENCE
#    define ERHE_SPECULAR_AA_FINITE_DIFFERENCE_CODE 1
#  endif
#endif

// sigma is the standard deviation of the screen space pixel filter (the
// variance is sigma^2); Kappa clamps the kernel roughness. Both forms (the
// half vector footprint and the normal derivatives) use the same pair: both
// estimate the slope variance over the pixel footprint. They are not equal
// estimates - the half vector form squares an L1 footprint (|d/dx| + |d/dy|)
// while the normal form sums the squared derivatives, so for the same
// slope change they can differ by up to a factor of 2 - and the constants
// are kept shared rather than tuned per form.
const float c_specular_aa_sigma = 0.50;
const float c_specular_aa_kappa = 0.18;

// screen_variance is per axis of the shading frame, before sigma^2.
vec2 specular_aa_kernel_from_variance(vec2 screen_variance)
{
    return min(2.0 * c_specular_aa_sigma * c_specular_aa_sigma * screen_variance, vec2(c_specular_aa_kappa));
}

// footprint is the width of the pixel in half vector xy: |d/dx| + |d/dy|,
// what fwidth() gives.
vec2 specular_aa_kernel_from_footprint(vec2 footprint)
{
    return specular_aa_kernel_from_variance(footprint * footprint);
}

// The shading normal in place of the half vector.
vec2 specular_aa_kernel_from_normal_derivatives(vec3 dNdx, vec3 dNdy, vec3 T, vec3 B)
{
    vec2 delta_u = vec2(dot(dNdx, T), dot(dNdx, B));
    vec2 delta_v = vec2(dot(dNdy, T), dot(dNdy, B));
    return specular_aa_kernel_from_variance((delta_u * delta_u) + (delta_v * delta_v));
}

// The half vector in the shading frame, as anisotropic_brdf() builds it.
vec3 shading_frame_half_vector(mat3 TBN_t, vec3 V, vec3 L)
{
    vec3 wo = normalize(TBN_t * V);
    vec3 wi = normalize(TBN_t * L);
    return normalize(wo + wi);
}

#if defined(ERHE_SPECULAR_AA_FINITE_DIFFERENCE_CODE)
// Fine derivatives where available: a coarse derivative may give the
// second row of a quad the first row's x difference, and value plus that
// difference is then not the neighbouring pixel's value.
#  if __VERSION__ >= 450
#    define ERHE_SPECULAR_AA_DFDX dFdxFine
#    define ERHE_SPECULAR_AA_DFDY dFdyFine
#  else
#    define ERHE_SPECULAR_AA_DFDX dFdx
#    define ERHE_SPECULAR_AA_DFDY dFdy
#  endif

// Per fragment state of the finite difference kernel: the x / y
// neighbours' shading frame, view direction (in their shading frame) and
// position offset (neighbour minus this fragment).
struct Specular_aa_fragment
{
    vec3 wo;       // this fragment's view direction in its shading frame
    mat3 TBN_t_dx;
    mat3 TBN_t_dy;
    vec3 wo_dx;
    vec3 wo_dy;
    vec3 dpdx;
    vec3 dpdy;
};

// Must be called in uniform control flow. TBN_t is this fragment's shading
// frame (transposed), V its view direction. position_to_view is the vector
// from the fragment to the eye (unnormalized), position_for_derivatives any
// position whose screen space derivatives are the fragment position's (a
// view relative position keeps more precision than the world position).
Specular_aa_fragment specular_aa_begin_fragment(
    mat3 TBN_t,
    vec3 V,
    vec3 position_for_derivatives,
    vec3 position_to_view,
    vec3 T,
    vec3 B,
    vec3 N
)
{
    // The neighbours' shading inputs: the other pixel of this pixel's quad
    // pair in x (and in y) has value + derivative when this pixel is the
    // pair's first, value - derivative when it is the second, so both pixels
    // of a pair difference the same two pixels, as fwidth() of the half
    // vector would. Which one this pixel is follows from the derivative of
    // its own column (row) parity, so no quad alignment is assumed.
    float parity_x = fract(gl_FragCoord.x * 0.5);
    float parity_y = fract(gl_FragCoord.y * 0.5);
    float step_x   = ((parity_x < 0.5) == (ERHE_SPECULAR_AA_DFDX(parity_x) > 0.0)) ? 1.0 : -1.0;
    float step_y   = ((parity_y < 0.5) == (ERHE_SPECULAR_AA_DFDY(parity_y) > 0.0)) ? 1.0 : -1.0;
    vec3 T_dx = T + step_x * ERHE_SPECULAR_AA_DFDX(T);
    vec3 T_dy = T + step_y * ERHE_SPECULAR_AA_DFDY(T);
    vec3 B_dx = B + step_x * ERHE_SPECULAR_AA_DFDX(B);
    vec3 B_dy = B + step_y * ERHE_SPECULAR_AA_DFDY(B);
    vec3 N_dx = N + step_x * ERHE_SPECULAR_AA_DFDX(N);
    vec3 N_dy = N + step_y * ERHE_SPECULAR_AA_DFDY(N);
    Specular_aa_fragment result;
    result.wo       = normalize(TBN_t * V);
    result.dpdx     = step_x * ERHE_SPECULAR_AA_DFDX(position_for_derivatives);
    result.dpdy     = step_y * ERHE_SPECULAR_AA_DFDY(position_for_derivatives);
    result.TBN_t_dx = transpose(mat3(T_dx, B_dx, N_dx));
    result.TBN_t_dy = transpose(mat3(T_dy, B_dy, N_dy));
    result.wo_dx    = normalize(result.TBN_t_dx * (position_to_view - result.dpdx));
    result.wo_dy    = normalize(result.TBN_t_dy * (position_to_view - result.dpdy));
    return result;
}

// The kernel roughness for one light. point_to_light is the vector from the
// fragment to the light (the light direction for a directional light),
// positional 1.0 for a spot or point light (the vector changes with the
// fragment position), 0.0 for a directional light. No derivatives: safe in
// non-uniform control flow.
vec2 specular_aa_light_kernel(
    Specular_aa_fragment fragment,
    mat3                 TBN_t,
    vec3                 L,
    vec3                 point_to_light,
    float                positional
)
{
    vec3 wh    = normalize(fragment.wo + normalize(TBN_t * L));
    vec3 wi_dx = normalize(fragment.TBN_t_dx * (point_to_light - positional * fragment.dpdx));
    vec3 wi_dy = normalize(fragment.TBN_t_dy * (point_to_light - positional * fragment.dpdy));
    vec3 wh_dx = normalize(fragment.wo_dx + wi_dx);
    vec3 wh_dy = normalize(fragment.wo_dy + wi_dy);
    vec2 footprint = abs(wh_dx.xy - wh.xy) + abs(wh_dy.xy - wh.xy);
    return specular_aa_kernel_from_footprint(footprint);
}
#endif

// Microfacet BRDFs, multiplied by cos(theta_i): formulas, papers and limits
// are in doc/erhe/scene_renderer.md "Microfacet BRDFs".

// Written in the BRDF path's precision (brdf_float / brdf_vec3 of
// erhe_fp16_paths.glsl, the ERHE_FP16_PATH_BRDF bit; float16_t when the
// path is live, float otherwise). The fp16 path (doc/plans/shader_fp16.md
// P2) differs in three places, all under ERHE_FP16_BRDF:
//   - the vectors L, V, N and H stay fp32 and only their dot products cross
//     into fp16: a unit vector quantized to fp16 carries an angular error of
//     2^-11 radians, which at the flank of a sharp highlight (alpha ~ 0.01)
//     is a 10 - 70% error of the distribution (measured, the all-fp16 first
//     form); the dot products themselves carry one fp16 rounding;
//   - the GGX distribution takes sin^2 of the half angle as |cross(N, H)|^2
//     (in fp32) instead of 1 - N.H^2, and its denominator normalized by
//     alpha^2 so that every fp16 term is a normal number: near the peak
//     N.H is within one fp16 ulp of 1 and 1 - N.H^2 would collapse to a
//     few bands, and sin^2 itself is below the fp16 normal range there.
//     The bound is the peak value 1 / (pi alpha^2) <= 65504, roughness
//     >= 0.064; the P1 roughness floor 0.09 keeps a margin;
//   - the visibility denominator floor is the smallest normal fp16 number
//     instead of 1e-8 (a denormal fp16 that flushes to zero on some drivers
//     and would divide by zero).
brdf_vec3 isotropic_brdf(
    brdf_vec3  base_color,
    brdf_float roughness,
    brdf_float metalness,
    brdf_float reflectance,
    vec3       L,
    vec3       V,
    vec3       N
) {
    vec3       H      = normalize(L + V);
    brdf_float cos_i  = brdf_float(clamped_dot(N, L));
    brdf_float cos_o  = brdf_float(clamped_dot(N, V));
    brdf_float cos_m  = brdf_float(dot(N, H));
    brdf_float cos_d  = brdf_float(dot(V, H)); // the same for L
    brdf_float one    = brdf_float(1.0);
    brdf_float alpha  = roughness * roughness;
    brdf_float alpha2 = alpha * alpha;

    // D = lobe^2 / pi
#if defined(ERHE_FP16_BRDF)
    // The ratio is formed in fp32: sin^2 alone flushes to zero in fp16 near the peak.
    vec3       sine      = cross(N, H);
    float      alpha_f   = float(alpha);
    brdf_float bracket   = brdf_float(dot(sine, sine) / (alpha_f * alpha_f)) + (cos_m * cos_m);
    brdf_float lobe      = one / (alpha * bracket);
    brdf_float min_denom = brdf_float(6.1e-5);
#else
    brdf_float sin2_m    = one - (cos_m * cos_m);
    brdf_float lobe      = alpha / max(sin2_m + (alpha2 * cos_m * cos_m), brdf_float(1e-7));
    brdf_float min_denom = brdf_float(1e-8);
#endif
    brdf_float D = lobe * lobe * brdf_float(m_i_pi);

    // G / (4 cos_i cos_o)
    brdf_float root_i     = sqrt(alpha2 + ((one - alpha2) * cos_i * cos_i));
    brdf_float root_o     = sqrt(alpha2 + ((one - alpha2) * cos_o * cos_o));
    brdf_float visibility = brdf_float(0.5) / max((cos_i * root_o) + (cos_o * root_i), min_denom);

    brdf_float dielectric = one - metalness;
    brdf_vec3  F0         = (base_color * metalness) + (brdf_float(0.16) * reflectance * reflectance * dielectric);
    brdf_vec3  F          = F0 + (one - F0) * pow(one - clamp(cos_d, brdf_float(0.0), one), brdf_float(5.0));

    // The light that is not reflected specularly is diffuse.
    brdf_vec3 diffuse = (one - F) * (brdf_float(m_i_pi) * dielectric * base_color);
    return cos_i * (diffuse + (D * visibility * F));
}

// Leaf BSDF (doc/plans/leaf_material.md "Model"), cosine-weighted like
// isotropic_brdf(). N faces the viewer. reflect_albedo is the face's albedo
// times (1 - diffuse transmission); transmission is diffuse transmission
// times its color. Light on the viewer's side is reflected, light from the
// far side is transmitted as a Lambertian lobe.
brdf_vec3 leaf_bsdf(
    brdf_vec3  reflect_albedo,
    brdf_float roughness,
    brdf_float reflectance,
    brdf_vec3  transmission,
    vec3       L,
    vec3       V,
    vec3       N
) {
    float N_dot_L = dot(N, L);
    if (N_dot_L > 0.0) {
        return isotropic_brdf(reflect_albedo, roughness, brdf_float(0.0), reflectance, L, V, N);
    }
    // The exit through the viewer's face: (1 - Fresnel) at the view angle.
    brdf_float F0      = brdf_float(0.16) * reflectance * reflectance;
    brdf_float N_dot_V = brdf_float(clamped_dot(N, V));
    brdf_float F_v     = F0 + (brdf_float(1.0) - F0) * pow(brdf_float(1.0) - N_dot_V, brdf_float(5.0));
    return brdf_float(-N_dot_L) * (brdf_float(1.0) - F_v) * brdf_float(m_i_pi) * transmission;
}

// specular is D G / (4 cos_i cos_o), cos_d the cosine between the half vector and L or V.
vec3 microfacet_brdf(vec3 base_color, float metalness, float reflectance, float cos_i, float cos_d, float specular)
{
    float dielectric = 1.0 - metalness;
    vec3  F0         = (base_color * metalness) + (0.16 * reflectance * reflectance * dielectric);
    vec3  F          = fresnel_schlick(cos_d, F0);
    vec3  diffuse    = (1.0 - F) * (m_i_pi * dielectric * base_color);
    return cos_i * (diffuse + (specular * F));
}

vec3 anisotropic_brdf(
    vec3  base_color,
    float roughness_x,
    float roughness_y,
    float metalness,
    float reflectance,
    vec3  L,
    vec3  V,
    vec3  T,
    vec3  B,
    vec3  N,
    vec2  kernel_roughness // specular anti-aliasing kernel, added to alpha^2 (zero for none)
) {
    vec2  roughness2 = vec2(roughness_x * roughness_x, roughness_y * roughness_y);
    vec2  alpha      = sqrt((roughness2 * roughness2) + kernel_roughness);
    vec3  H          = normalize(L + V);
    float cos_i      = clamped_dot(N, L);
    float cos_o      = clamped_dot(N, V);

    float D          = ggx_distribution(vec3(dot(T, H), dot(B, H), dot(N, H)), alpha, 1e-7);
    float root_i     = ggx_stretched_length(vec3(dot(T, L), dot(B, L), cos_i), alpha);
    float root_o     = ggx_stretched_length(vec3(dot(T, V), dot(B, V), cos_o), alpha);
    float visibility = min(0.5 / ((cos_i * root_o) + (cos_o * root_i)), 1.0);

    return microfacet_brdf(base_color, metalness, reflectance, cos_i, clamped_dot(V, H), D * visibility);
}

// The model of anisotropic_brdf() with G from Lambda and other limits at
// grazing angles. TBN_t takes world space to the shading frame.
vec3 slope_brdf(
    vec3  base_color,
    float roughness_x,
    float roughness_y,
    float metallic,
    float reflectance,
    mat3  TBN_t,
    vec3  L,
    vec3  V
) {
    vec2  alpha = vec2(roughness_x * roughness_x, roughness_y * roughness_y);
    vec3  wi    = normalize(TBN_t * L);
    vec3  wo    = normalize(TBN_t * V);
    vec3  wm    = normalize(wi + wo);

    float D     = ggx_distribution(wm, alpha, 1e-37);
    float G     = 1.0 / (1.0 + ggx_lambda(wo, alpha) + ggx_lambda(wi, alpha));
    float denom = max(4.0 * wi.z * wo.z, 1e-2); // bounds the specular part at grazing angles

    return microfacet_brdf(base_color, metallic, reflectance, clamp(wi.z, 0.0, 1.0), clamp(dot(wi, wm), 0.0, 1.0), (D * G) / denom);
}

#endif // ERHE_BXDF_GLSL
