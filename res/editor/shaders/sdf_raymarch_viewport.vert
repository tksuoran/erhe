// The marched box of Sdf_raymarch_renderer::render_viewport(): 12 triangles,
// counter-clockwise seen from outside; the pipeline culls the front faces.
layout(location = 0) out vec3 sdf_host_v_local;

void main()
{
    const int indices[36] = int[36](
        0, 4, 6,  0, 6, 2,  // -x
        1, 3, 7,  1, 7, 5,  // +x
        0, 1, 5,  0, 5, 4,  // -y
        2, 6, 7,  2, 7, 3,  // +y
        0, 2, 3,  0, 3, 1,  // -z
        4, 5, 7,  4, 7, 6   // +z
    );
    int  corner = indices[gl_VertexID];
    vec3 t      = vec3(float(corner & 1), float((corner >> 1) & 1), float((corner >> 2) & 1));
    vec3 p      = mix(sdf_host_viewport_view.box_min_step.xyz, sdf_host_viewport_view.box_max_shrink.xyz, t);
    sdf_host_v_local     = p;
    gl_Position = sdf_host_viewport_view.clip_from_local * vec4(p, 1.0);
}
