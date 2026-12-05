// Stub extra shadow caster of src/erhe/scene_renderer/test/test_shadow_extra_caster_gpu.cpp:
// the box BOX_MIN .. BOX_MAX (world), 36 vertices, through the pass's camera block.

void main()
{
    const int indices[36] = int[36](
        0, 1, 3,  0, 3, 2,  4, 6, 7,  4, 7, 5,
        0, 4, 5,  0, 5, 1,  2, 3, 7,  2, 7, 6,
        0, 2, 6,  0, 6, 4,  1, 5, 7,  1, 7, 3
    );
    int  corner = indices[gl_VertexID];
    vec3 p = vec3(
        ((corner & 1) != 0) ? BOX_MAX.x : BOX_MIN.x,
        ((corner & 2) != 0) ? BOX_MAX.y : BOX_MIN.y,
        ((corner & 4) != 0) ? BOX_MAX.z : BOX_MIN.z
    );
    gl_Position = camera.cameras[0].clip_from_world * vec4(p, 1.0);
}
