layout(location = 0) out vec2       v_window;
layout(location = 1) flat out vec2  v_origin;
layout(location = 2) flat out vec4  v_source;
layout(location = 3) flat out float v_opacity;
layout(location = 5) flat out vec4  v_fill;
layout(location = 6) flat out float v_scale;
layout(location = 7) flat out vec4  v_tint;
layout(location = 8) flat out vec2  v_icon;

#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
layout(location = 4) flat out uvec2 v_texture;
#elif defined(ERHE_TEXTURE_HEAP_VULKAN)
layout(location = 4) flat out uint v_texture_index;
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
layout(location = 4) flat out uint v_texture_index;
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
layout(location = 4) flat out uint v_texture_index;
#endif

void main()
{
    gl_Position = projection.clip_from_window * vec4(a_position, -0.5, 1.0);

#if defined(ERHE_TEXTURE_HEAP_OPENGL_BINDLESS)
    v_texture   = projection.texture;
#elif defined(ERHE_TEXTURE_HEAP_VULKAN)
    v_texture_index = projection.texture.x;
#elif defined(ERHE_TEXTURE_HEAP_OPENGL_SAMPLER_ARRAY)
    v_texture_index = projection.texture.x;
#elif defined(ERHE_TEXTURE_HEAP_METAL_ARGUMENT_BUFFER)
    v_texture_index = projection.texture.x;
#endif

    v_window  = a_position;
    v_origin  = a_texcoord_0;
    v_source  = a_texcoord_1;
    v_opacity = a_custom_0;
    v_fill    = a_color_0;
    v_scale   = a_custom_1;
    v_tint    = a_color_1;
    v_icon    = a_custom_2;
}
