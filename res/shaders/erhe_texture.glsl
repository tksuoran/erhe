#ifndef ERHE_TEXTURE_GLSL
#define ERHE_TEXTURE_GLSL

const uint max_u32 = 4294967295u;

vec4 sample_texture(uvec2 texture_handle, vec2 texcoord) {
    if (texture_handle.x == max_u32) {
        return vec4(1.0, 1.0, 1.0, 1.0);
    }
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec4 v = texture(s_texture, texcoord);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec4 v = texture(erhe_texture_heap[texture_handle.x], texcoord);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 v = texture(s_texture[texture_handle.x], texcoord);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec4 v = texture(s_texture[texture_handle.x], texcoord);
#else
    vec4 v = vec4(1.0, 0.0, 1.0, 1.0);
#endif
    return v;
}

vec4 sample_texture(uvec2 texture_handle, vec2 texcoord, vec4 rotation_scale, vec2 offset) {
    if (texture_handle.x == max_u32) {
        return vec4(1.0, 1.0, 1.0, 1.0);
    }
    vec2 transformed_texcoord = mat2(rotation_scale.xy, rotation_scale.zw) * texcoord + offset;
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec4 v = texture(s_texture, transformed_texcoord);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec4 v = texture(erhe_texture_heap[texture_handle.x], transformed_texcoord);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 v = texture(s_texture[texture_handle.x], transformed_texcoord);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec4 v = texture(s_texture[texture_handle.x], transformed_texcoord);
#else
    vec4 v = vec4(1.0, 0.0, 1.0, 1.0);
#endif
    return v;
}

// Explicit base-level sample for stages without implicit derivatives
// (compute; used by the ray trace shader at hit points). Applies the same
// rotation/scale/offset transform as the sample_texture overload above.
vec4 sample_texture_lod0(uvec2 texture_handle, vec2 texcoord, vec4 rotation_scale, vec2 offset) {
    if (texture_handle.x == max_u32) {
        return vec4(1.0, 1.0, 1.0, 1.0);
    }
    vec2 transformed_texcoord = mat2(rotation_scale.xy, rotation_scale.zw) * texcoord + offset;
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec4 v = textureLod(s_texture, transformed_texcoord, 0.0);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec4 v = textureLod(erhe_texture_heap[texture_handle.x], transformed_texcoord, 0.0);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 v = textureLod(s_texture[texture_handle.x], transformed_texcoord, 0.0);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec4 v = textureLod(s_texture[texture_handle.x], transformed_texcoord, 0.0);
#else
    vec4 v = vec4(1.0, 0.0, 1.0, 1.0);
#endif
    return v;
}

// The transformed sample with explicit gradients of the untransformed texcoord, for a fetch outside uniform control
// flow (the layer mix of standard.frag).
vec4 sample_texture_grad(uvec2 texture_handle, vec2 texcoord, vec4 rotation_scale, vec2 offset, vec2 dpdx, vec2 dpdy) {
    if (texture_handle.x == max_u32) {
        return vec4(1.0, 1.0, 1.0, 1.0);
    }
    mat2 m = mat2(rotation_scale.xy, rotation_scale.zw);
    vec2 transformed_texcoord = m * texcoord + offset;
    vec2 transformed_dpdx     = m * dpdx;
    vec2 transformed_dpdy     = m * dpdy;
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec4 v = textureGrad(s_texture, transformed_texcoord, transformed_dpdx, transformed_dpdy);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec4 v = textureGrad(erhe_texture_heap[texture_handle.x], transformed_texcoord, transformed_dpdx, transformed_dpdy);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 v = textureGrad(s_texture[texture_handle.x], transformed_texcoord, transformed_dpdx, transformed_dpdy);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec4 v = textureGrad(s_texture[texture_handle.x], transformed_texcoord, transformed_dpdx, transformed_dpdy);
#else
    vec4 v = vec4(1.0, 0.0, 1.0, 1.0);
#endif
    return v;
}

vec4 sample_texture_lod_bias(uvec2 texture_handle, vec2 texcoord, float lod_bias) {
    if (texture_handle.x == max_u32) {
        return vec4(1.0, 1.0, 1.0, 1.0);
    }
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec4 v = texture(s_texture, texcoord, lod_bias);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec4 v = texture(erhe_texture_heap[texture_handle.x], texcoord, lod_bias);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec4 v = texture(s_texture[texture_handle.x], texcoord, lod_bias);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec4 v = texture(s_texture[texture_handle.x], texcoord, lod_bias);
#else
    vec4 v = vec4(1.0, 0.0, 1.0, 1.0);
#endif
    return v;
}

// Exact (filter-independent) integer texel fetch through the texture heap.
// Used by the ID-buffer edge-line method to read the face-ID buffer at a
// fragment's own pixel; bilinear sampling would blend neighbouring ids, so the
// comparison must use texelFetch. Returns 0 for an unbound handle.
vec4 texel_fetch(uvec2 texture_handle, ivec2 coord) {
    if (texture_handle.x == max_u32) {
        return vec4(0.0, 0.0, 0.0, 0.0);
    }
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    return texelFetch(s_texture, coord, 0);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    return texelFetch(erhe_texture_heap[texture_handle.x], coord, 0);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    return texelFetch(s_texture[texture_handle.x], coord, 0);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    return texelFetch(s_texture[texture_handle.x], coord, 0);
#else
    return vec4(0.0, 0.0, 0.0, 0.0);
#endif
}

vec2 get_texture_size(uvec2 texture_handle) {
    if (texture_handle.x == max_u32) {
        return vec2(1.0, 1.0);
    }
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(texture_handle);
    vec2 v = textureSize(s_texture, 0);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    vec2 v = textureSize(erhe_texture_heap[texture_handle.x], 0);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    vec2 v = textureSize(s_texture[texture_handle.x], 0);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    vec2 v = textureSize(s_texture[texture_handle.x], 0);
#else
    vec2 v = vec2(0.0, 0.0);
#endif
    return v;
}

// One channel of a sampled texel, by the component index a material carries
// for a scalar input (erhe::primitive::Texture_channel). The index 4 is
// `none`: the input reads no channel of that texture and keeps its own
// factor, so the value is one. Indexing the vec4 with 4 is out of range, so
// every read of a material channel index goes through this.
float texture_channel_value(vec4 texel, uint channel)
{
    return (channel < 4u) ? texel[channel] : 1.0;
}

// The values of erhe::primitive::Material_input_source, which a material
// record carries in `input_sources` for the base color and the fragment
// alpha. `vertex_color` means the mesh's color attribute alone supplies the
// input: neither the material's factor nor its texture is read.
#define ERHE_MATERIAL_INPUT_SOURCE_VALUE        0u
#define ERHE_MATERIAL_INPUT_SOURCE_VERTEX_COLOR 1u

#endif // ERHE_TEXTURE_GLSL
