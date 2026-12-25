#if defined(ERHE_CLIP_BY_QUADS)
#include "erhe_clip_quads.glsl"
#endif

layout(location = 0) in vec4 v_color;

void main()
{
#if defined(ERHE_CLIP_BY_QUADS)
    if (is_behind_clip_quad()) {
        discard;
    }
#endif
    out_color = vec4(v_color.rgb * v_color.a, v_color.a);
}
