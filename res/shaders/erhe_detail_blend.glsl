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

// doc/erhe/math.md "Layer height blend". erhe::math::layer_height_blend_score() and layer_height_blend() are the CPU
// twins of the two functions below: keep them in the same arithmetic.
float erhe_layer_height_blend_score(float w, float h, float w_max)
{
    return h + (w / w_max);
}

// The blend weights of 8 layers of weights summing to 1 and heights in [0, 1]; bit i of height_mask is set when
// layer i has a height texture.
void erhe_layer_height_blend(float w[8], float h[8], uint height_mask, float influence, float width, float pixel_width, out float b[8])
{
    float height_share = 0.0;
    float w_max        = 0.0;
    for (int i = 0; i < 8; ++i) {
        w_max = max(w_max, w[i]);
        if ((w[i] > 0.0) && ((height_mask & (1u << uint(i))) != 0u)) {
            height_share += w[i];
        }
    }
    if (height_share <= 0.0) {
        b = w;
        return;
    }
    float k = influence * height_share;
    float s = max(max(width, pixel_width), 1.0e-4);
    float m = 0.0;
    for (int i = 0; i < 8; ++i) {
        if (w[i] > 0.0) {
            m = max(m, erhe_layer_height_blend_score(w[i], h[i], w_max));
        }
    }
    float d[8];
    float d_sum = 0.0;
    for (int i = 0; i < 8; ++i) {
        d[i] = w[i] * max(erhe_layer_height_blend_score(w[i], h[i], w_max) - m + s, 0.0);
        d_sum += d[i];
    }
    for (int i = 0; i < 8; ++i) {
        b[i] = w[i] + (((d[i] / d_sum) - w[i]) * k);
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
