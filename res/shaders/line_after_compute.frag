#include "erhe_camera_view.glsl"
#if defined(ERHE_CLIP_BY_QUADS)
#include "erhe_clip_quads.glsl"
#endif

layout(location = 0) flat in vec2 v_line_widths;
layout(location = 1) in vec4  v_color;
layout(location = 2) in vec4  v_start_end;

// A line with two widths: the hull of its two round caps, of radius r0 at the start and r1 at the end.
// p is the distance from the axis and the position along it. Returns the signed distance to the
// outline, the half width there, and 1 where the ribbon's edge is not the line's.
vec3 get_tapered_line(vec2 p, float r0, float r1, float line_length)
{
    float slope = (r0 - r1) / line_length;
    if (abs(slope) >= 1.0) { // one cap holds the other
        return (r0 > r1) ? vec3(length(p) - r0, r0, 1.0) : vec3(length(p - vec2(0.0, line_length)) - r1, r1, 1.0);
    }
    float slant    = sqrt(1.0 - (slope * slope));
    float k        = dot(p, vec2(-slope, slant)) / (slant * line_length); // along the side: 0 and 1 are where the caps meet it
    float distance =
        (k < 0.0) ? (length(p) - r0) :
        (k > 1.0) ? (length(p - vec2(0.0, line_length)) - r1) :
        (dot(p, vec2(slant, slope)) - r0);
    bool  is_cut   = (k < 0.0) || (k > 1.0) || (abs(slope) > 0.5); // as is_steep in compute_before_line.comp
    return vec3(distance, mix(r0, r1, clamp(k, 0.0, 1.0)), is_cut ? 1.0 : 0.0);
}

void main(void)
{
#if defined(ERHE_CLIP_BY_QUADS)
    if (is_behind_clip_quad()) {
        discard;
    }
#endif

    // v_start_end is in VIEWPORT-RELATIVE pixel coordinates (the
    // compute shader writes screen_from_ndc results in [0..vp_size]).
    // Subtract the (per-eye) viewport.xy from gl_FragCoord so the
    // line-distance math is correct regardless of where the viewport
    // sits inside the framebuffer. c_view_index is 0 for single-view
    // and gl_ViewIndex for multiview, indexing the per-eye ViewCamera
    // entry that the wide-line view UBO carries.
    vec2 vp_offset = view.cameras[c_view_index].viewport.xy;
    vec2 frag_xy   = gl_FragCoord.xy - vp_offset;
    vec2  start = v_start_end.xy;
    vec2  end   = v_start_end.zw;
    vec2  line  = end - start;
    float l2    = dot(line, line);

    // A dot (l2 = 0) is round caps only.
    bool  is_dot     = l2 < 1e-6;
    float t          = is_dot ? 0.0 : (dot(frag_xy - start, line) / l2);
    vec2  projection = start + clamp(t, 0.0, 1.0) * line;
    vec2  delta      = frag_xy - projection;
    float h          = 0.5 * v_line_widths.x;
    bool  is_tapered = !is_dot && (v_line_widths.x != v_line_widths.y);
    vec3  tapered    = vec3(0.0);
    if (is_tapered) {
        float line_length = sqrt(l2);
        vec2  axis        = line / line_length;
        vec2  p           = frag_xy - start;
        tapered = get_tapered_line(
            vec2(abs((p.x * axis.y) - (p.y * axis.x)), dot(p, axis)), h, 0.5 * v_line_widths.y, line_length
        );
        h = tapered.y;
    }

    float coverage;
    if (view.binary_edge > 0.0) {
        // Anti-aliasing off: the ribbon is exactly the line width, so its
        // rasterized edge is the line edge; only the round caps are cut by
        // the distance test.
        float d2         = dot(delta, delta);
        float k          = clamp((h * h) - d2, 0.0, 1.0);
        float end_weight = is_dot ? 0.0 : step(abs(t * 2.0 - 1.0), 1.0);
        bool  is_outside = is_tapered ? ((tapered.z > 0.0) && (tapered.x > 0.0)) : (mix(k, 1.0, end_weight) < 0.5);
        if (is_outside) {
            discard;
        }
        coverage = 1.0;
    } else {
        // Analytic coverage of a one-pixel box filter against the line edge
        // (doc/erhe/renderer.md "Line widths"): d is the distance to the
        // segment (round caps). The geometric half width hg is at least half
        // a pixel (view.fringe) so a thinner line keeps a one-pixel footprint
        // and fades by alpha (2 * h) instead: the coverage integrated across
        // the line is the full width for every width. The ribbon extends
        // hg + 0.5 from the segment, so every non-zero coverage is inside it.
        float d  = is_tapered ? (tapered.x + h) : length(delta);
        float hg = max(h, view.fringe);
        coverage = clamp(hg + 0.5 - d, 0.0, 1.0) * min(1.0, 2.0 * h);
        // Two draws per pass (doc/erhe/renderer.md "Line anti-aliasing"):
        // the core draw keeps the fully covered fragments, the fringe draw
        // (ERHE_DEBUG_LINE_FRINGE) the partial ones under a stencil compare
        // that lets the first fringe fragment win a pixel and never draws
        // over a core, so overlapping fringes (polyline joints) do not
        // blend twice.
#if defined(ERHE_DEBUG_LINE_FRINGE)
        if ((coverage <= 0.0) || (coverage >= 1.0)) {
            discard;
        }
#else
        if (coverage < 1.0) {
            discard;
        }
#endif
    }
    float alpha = v_color.a * coverage;
#if defined(ERHE_DEBUG_LINE_HIDDEN)
    // Hidden (occluded) pass: dimmed by the bucket's strength (0.1, or 1.0
    // for xray). Scaling the premultiplied output keeps the coverage-scaled
    // "over" blend, which a constant blend factor could not.
    alpha *= view.hidden_dim;
#endif
    out_color = vec4(v_color.rgb * alpha, alpha);
}
