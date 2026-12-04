// Fullscreen triangle for Sdf_raymarch_renderer; sdf_host_ndc is the clip-space position.
layout(location = 0) out vec2 sdf_host_ndc;

void main()
{
    const vec2 positions[3] = vec2[3](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0)
    );
    sdf_host_ndc = positions[gl_VertexID];
    gl_Position = vec4(sdf_host_ndc, 0.0, 1.0);
}
