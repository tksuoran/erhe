#ifndef ERHE_DETAIL_BLEND_GLSL
#define ERHE_DETAIL_BLEND_GLSL

// doc/erhe/shader_variants.md "Detail blend". erhe::math::detail_blend() is
// the CPU twin of erhe_detail_blend(): keep the two in the same arithmetic.

// (h - 1 + w) / s + w is doc/erhe/math.md's form: w = 0 and w = 1 give exactly 0 and 1.
float erhe_detail_blend(float w, float h, float influence, float width, float pixel_width)
{
    float s = max(max(width, pixel_width), 1.0e-4);
    float d = clamp(((h - 1.0 + w) / s) + w, 0.0, 1.0);
    return w + ((d - w) * influence);
}

// doc/erhe/math.md "Layer height blend". erhe::math::layer_coverages(), layer_upper_height(),
// layer_height_score_difference(), layer_height_mask() and layer_height_blend() are the CPU twins of the functions
// below: keep them in the same arithmetic.
void erhe_layer_coverages(float w[8], out float r[8])
{
    float below = 0.0;
    for (int k = 0; k < 8; ++k) {
        below += w[k];
        r[k] = (below > 0.0) ? (w[k] / below) : 0.0;
    }
}

// The polarity of the order rule: a layer shows first where the height map is low.
float erhe_layer_upper_height(float h)
{
    return 1.0 - h;
}

float erhe_layer_height_score_difference(float r, float h)
{
    float w_max = max(r, 1.0 - r);
    return (erhe_layer_upper_height(h) + (r / w_max)) - (h + ((1.0 - r) / w_max));
}

// The mask of a layer of relative coverage r over the layers below it at the shared height h.
float erhe_layer_height_mask(float r, float h, float influence, float width, float pixel_width)
{
    float s       = max(max(width, pixel_width), 1.0e-4);
    float w_max   = max(r, 1.0 - r);
    float x_lower = h + ((1.0 - r) / w_max);
    float x_upper = erhe_layer_upper_height(h) + (r / w_max);
    float m       = max(x_lower, x_upper);
    float d_lower = (1.0 - r) * max(x_lower - m + s, 0.0);
    float d_upper = r * max(x_upper - m + s, 0.0);
    return r + (((d_upper / (d_lower + d_upper)) - r) * influence);
}

// The blend weights of 8 layers of relative coverages r at the shared height h: W_k = m_k * prod_{j > k} (1 - m_j).
void erhe_layer_height_blend(float r[8], float h, float influence, float width, float pixel_width[8], out float b[8])
{
    float rest = 1.0;
    for (int k = 7; k >= 0; --k) {
        float m = erhe_layer_height_mask(r[k], h, influence, width, pixel_width[k]);
        b[k] = m * rest;
        rest *= (1.0 - m);
    }
}

// An integer hash of a lattice point, in [0, 1).
float erhe_detail_blend_hash(uvec3 v)
{
    uint h = (v.x * 0x8da6b343u) ^ (v.y * 0xd8163841u) ^ (v.z * 0xcb1ab31fu);
    h ^= h >> 16u;
    h *= 0x7feb352du;
    h ^= h >> 15u;
    h *= 0x846ca68bu;
    h ^= h >> 16u;
    return float(h >> 8u) * (1.0 / 16777216.0);
}

// 3D value noise in [0, 1): the hash at the eight lattice corners of the
// cell, blended with a smoothstep weight. One evaluation, no texture read.
float erhe_surface_noise(vec3 p)
{
    vec3  cell = floor(p);
    vec3  f    = p - cell;
    vec3  u    = f * f * (3.0 - (2.0 * f));
    uvec3 c    = uvec3(ivec3(cell));
    float n000 = erhe_detail_blend_hash(c);
    float n100 = erhe_detail_blend_hash(c + uvec3(1u, 0u, 0u));
    float n010 = erhe_detail_blend_hash(c + uvec3(0u, 1u, 0u));
    float n110 = erhe_detail_blend_hash(c + uvec3(1u, 1u, 0u));
    float n001 = erhe_detail_blend_hash(c + uvec3(0u, 0u, 1u));
    float n101 = erhe_detail_blend_hash(c + uvec3(1u, 0u, 1u));
    float n011 = erhe_detail_blend_hash(c + uvec3(0u, 1u, 1u));
    float n111 = erhe_detail_blend_hash(c + uvec3(1u, 1u, 1u));
    float x00  = mix(n000, n100, u.x);
    float x10  = mix(n010, n110, u.x);
    float x01  = mix(n001, n101, u.x);
    float x11  = mix(n011, n111, u.x);
    return mix(mix(x00, x10, u.y), mix(x01, x11, u.y), u.z);
}

#endif // ERHE_DETAIL_BLEND_GLSL
