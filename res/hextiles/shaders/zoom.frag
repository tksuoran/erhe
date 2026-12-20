layout(location = 0) in vec2       v_window;
layout(location = 1) flat in vec2  v_origin;  // window position of the top left corner of the image
layout(location = 2) flat in vec4  v_source;  // position and size of the image in the texture, in texels
layout(location = 3) flat in float v_opacity;
layout(location = 5) flat in vec4  v_fill;    // with an alpha of 1 a color in place of the image
layout(location = 6) flat in float v_scale;   // of the image, besides the zoom
layout(location = 7) flat in vec4  v_tint;    // multiplies the image

#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
layout(location = 4) flat in uvec2 v_texture;
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
layout(location = 4) flat in uint v_texture_index;
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
layout(location = 4) flat in uint v_texture_index;
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
layout(location = 4) flat in uint v_texture_index;
#endif

// The texel of the texture at a place in the image; the rows of a texture that was rendered to can be bottom first
vec4 fetch_texel(ivec2 texel)
{
    ivec2 at = ivec2((vec2(texel) * projection.fetch_from_texel.xy) + projection.fetch_from_texel.zw);
#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    sampler2D s_texture = sampler2D(v_texture);
    return texelFetch(s_texture, at, 0);
#elif defined(ERHE_TEXTURE_HEAP_VULKAN_DESCRIPTOR_INDEXING)
    return texelFetch(erhe_texture_heap[v_texture_index], at, 0);
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    return texelFetch(s_texture[v_texture_index], at, 0);
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    return texelFetch(s_texture[v_texture_index], at, 0);
#else
    return vec4(1.0, 0.0, 1.0, 1.0);
#endif
}

// The average of the texels under the pixel, with exact weights: get_texel_sample() and get_texel_coverage() of map_projection.cpp
void main(void)
{
    vec2  zoom     = projection.zoom * v_scale;
    vec2  pixel    = floor(v_window) + vec2(0.5); // without the error of the interpolation
    vec2  texel    = (pixel - v_origin) / zoom;
    vec2  boundary = floor(texel + vec2(0.5));
    vec2  weight   = clamp(((texel - boundary) * zoom) + vec2(0.5), vec2(0.0), vec2(1.0));
    ivec2 last     = ivec2(v_source.zw) - ivec2(1);
    ivec2 second   = clamp(ivec2(boundary), ivec2(0), last); // the samples stay inside the image
    ivec2 first    = clamp(ivec2(boundary) - ivec2(1), ivec2(0), last);
    ivec2 origin   = ivec2(v_source.xy);
    vec2  coverage =
        clamp((texel * zoom) + vec2(0.5), vec2(0.0), vec2(1.0)) *
        clamp(((v_source.zw - texel) * zoom) + vec2(0.5), vec2(0.0), vec2(1.0));

    vec4 top     = (fetch_texel(origin + first)                     * (1.0 - weight.x)) + (fetch_texel(origin + ivec2(second.x, first.y)) * weight.x);
    vec4 bottom  = (fetch_texel(origin + ivec2(first.x, second.y)) * (1.0 - weight.x)) + (fetch_texel(origin + second)                    * weight.x);
    vec4 t_color = (top * (1.0 - weight.y)) + (bottom * weight.y);

    t_color   = mix(t_color * v_tint, vec4(v_fill.rgb, 1.0), v_fill.a);
    out_color = t_color * (coverage.x * coverage.y * v_opacity); // premultiplied alpha
}
