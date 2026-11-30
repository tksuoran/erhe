#ifndef ERHE_DEPTH_PULL_GLSL
#define ERHE_DEPTH_PULL_GLSL

// clip moved pull meters nearer to the camera along the view axis, z only, never in front of the near plane
// (doc/erhe/scene_renderer.md "Depth pull" names the inputs).
vec4 erhe_depth_pull(vec4 clip, vec4 eye_clip, float z_per_meter, float view_depth_near, float pull)
{
    if (pull <= 0.0) {
        return clip;
    }
    if (abs(eye_clip.w) < 0.5) {
        // Perspective: clip.w is the view depth d and clip.z = a * d + eye_clip.z.
        float d = clip.w;
        if (d <= view_depth_near) {
            return clip;
        }
        float d_pulled = max(d - pull, view_depth_near);
        float a        = (clip.z - eye_clip.z) / d;
        clip.z = (a + (eye_clip.z / d_pulled)) * clip.w;
        return clip;
    }
    // Orthographic: clip.w is 1 and clip.z = eye_clip.z + z_per_meter * d.
    if (abs(z_per_meter) < 1e-20) {
        return clip;
    }
    float d = (clip.z - eye_clip.z) / z_per_meter;
    if (d <= view_depth_near) {
        return clip;
    }
    float d_pulled = max(d - pull, view_depth_near);
    clip.z = eye_clip.z + (z_per_meter * d_pulled);
    return clip;
}

#endif // ERHE_DEPTH_PULL_GLSL
