#ifndef ERHE_CLIP_QUADS_GLSL
#define ERHE_CLIP_QUADS_GLSL

#include "erhe_camera_view.glsl"

// True where the fragment is behind a quad that a compositor draws over the
// frame (doc/erhe/renderer.md "Compositor quads"). clip_quads maps window
// coordinates to the position on the quad, scaled by z, and the quad's depth.
bool is_behind_clip_quad()
{
    for (int i = 0; i < view.cameras[c_view_index].clip_quads.length(); ++i) {
        vec4 p = view.cameras[c_view_index].clip_quads[i] * vec4(gl_FragCoord.xy, 1.0, 0.0);
        if (
            (p.z > 0.0) && (abs(p.x) <= p.z) && (abs(p.y) <= p.z) &&
            (((gl_FragCoord.z - p.w) * view.clip_depth_direction) > 0.0)
        ) {
            return true;
        }
    }
    return false;
}

#endif // ERHE_CLIP_QUADS_GLSL
