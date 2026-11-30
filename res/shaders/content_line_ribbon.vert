#include "erhe_camera_view.glsl"
#include "erhe_depth_pull.glsl"
#include "erhe_line_surface_bias.glsl"
#ifdef ERHE_USE_SKINNING
#include "erhe_skinning.glsl"
#endif
#ifdef ERHE_USE_WIND
#include "erhe_wind.glsl"
#endif
#if defined(ERHE_USE_INDEXED_EDGES) && (defined(ERHE_USE_SKINNING) || defined(ERHE_USE_WIND))
#error "indexed edge lines draw at rest"
#endif

layout(location = 0) out float v_line_width;
layout(location = 1) out vec4  v_color;
layout(location = 2) out vec4  v_start_end;

// Full line width in framebuffer pixels. The ribbon offsets go through
// ndc_from_screen_direction(), which maps it to half of it on each side.
float get_line_width(vec4 position, float thickness, vec4 fov, vec4 viewport, float pixel_scale)
{
    // Negative thickness: a constant screen-space line -thickness logical
    // pixels wide, scaled to framebuffer pixels by the view's pixel scale.
    if (thickness < 0.0) {
        return -thickness * pixel_scale;
    }
    // Positive thickness: distance-scaled width (wide_lines.vert).
    float fov_width        = fov[1] - fov[0];
    float viewport_width   = viewport[2];
    float max_size         = 4.0 * thickness;
    float scaled_thickness = max(max_size / position.w, 1.0);
    return (1.0 / 1024.0) * viewport_width * scaled_thickness / fov_width;
}

bool clip_line(
    in  vec4  v0,
    in  vec4  v1,
    out vec4  clipped_v0,
    out vec4  clipped_v1,
    out float clipped_t0,
    out float clipped_t1
)
{
    vec4  l      = v1 - v0;
    float denom4 =  l.z + l.w; float num4 = -v0.z - v0.w; float t4 = num4 / denom4;
    float denom5 = -l.z + l.w; float num5 =  v0.z - v0.w; float t5 = num5 / denom5;
    float tmin   = 0.0;
    float tmax   = 1.0;
    if (denom4 > 0.0) {
        if (t4 > tmax) return false;
        if (t4 > tmin) tmin = t4;
    } else if (denom4 < 0.0) {
        if (t4 < tmin) return false;
        if (t4 < tmax) tmax = t4;
    } else if (num4 > 0.0) {
        return false;
    }
    if (denom5 > 0.0) {
        if (t5 > tmax) return false;
        if (t5 > tmin) tmin = t5;
    } else if (denom5 < 0.0) {
        if (t5 < tmin) return false;
        if (t5 < tmax) tmax = t5;
    } else if (num5 > 0.0) {
        return false;
    }
    clipped_v0 = mix(v0, v1, tmin);
    clipped_v1 = mix(v0, v1, tmax);
    clipped_t0 = tmin;
    clipped_t1 = tmax;
    return true;
}

vec2 screen_from_ndc(vec2 ndc, vec2 vp_size)
{
    return (ndc * 0.5 + 0.5) * vp_size;
}

vec2 ndc_from_screen_direction(vec2 screen, vec2 vp_size)
{
    return screen / vp_size;
}

float plane_z(vec2 xy, vec3 ref_ndc, vec3 plane_n)
{
    if (abs(plane_n.z) < 1e-6 * length(plane_n)) return ref_ndc.z;
    return ref_ndc.z - (plane_n.x * (xy.x - ref_ndc.x) + plane_n.y * (xy.y - ref_ndc.y)) / plane_n.z;
}

// NDC normal of the plane through the clipped edge (v0, v1) that contains the clip space direction d: the NDC
// tangent of v0 + s * d at s = 0, so no point of the plane is projected and none can lie behind the eye.
vec3 ndc_edge_plane_normal(vec4 v0_clip, vec3 v0_ndc, vec3 v1_ndc, vec4 d_clip)
{
    vec3 tangent_ndc = (d_clip.xyz * v0_clip.w) - (v0_clip.xyz * d_clip.w);
    return cross(v1_ndc - v0_ndc, tangent_ndc);
}

// Depth of the corner at xy that is nearer the camera: the plane of a front-facing face whose interior lies on the
// corner's screen side when it is nearer than the bisector depth z (doc/erhe/scene_renderer.md "Edge line depth").
float nearer_face_z(float z, vec2 xy, vec3 v0_ndc, vec3 face_plane_n, bool face_on_side)
{
    if (!face_on_side || (abs(face_plane_n.z) < 1e-6 * length(face_plane_n))) {
        return z;
    }
    float face_z = plane_z(xy, v0_ndc, face_plane_n);
    return ((face_z * view.clip_depth_direction) < (z * view.clip_depth_direction)) ? face_z : z;
}

#if defined(ERHE_USE_WIND)
// An edge endpoint swayed as standard.vert sways its fill vertex, and its face normal turned with it
// (doc/erhe/scene_renderer.md "Wind edge lines").
vec3 erhe_line_wind_sway(vec3 node_position, uint endpoint, mat4 world_from_node, inout vec3 node_normal)
{
#   if defined(ERHE_USE_WIND_VERTEX_STREAM)
    uint word = view.wind_base_word + (endpoint * view.wind_stride_words);
    vec4 branch_origin = unpackUnorm4x8(edge_line_wind_buffer.words[word]);
    vec4 branch_axis   = unpackUnorm4x8(edge_line_wind_buffer.words[word + 1u]);
    vec4 leaf          = unpackUnorm4x8(edge_line_wind_buffer.words[word + 2u]);
#   else
    vec4 branch_origin = vec4(0.0);
    vec4 branch_axis   = vec4(0.0);
    vec4 leaf          = vec4(0.0);
#   endif
    Erhe_wind_turns turns;
    vec3 moved_position = erhe_wind_sway(
        node_position,
        world_from_node,
        view.wind_response,
        view.wind_branch,
        branch_origin,
        branch_axis,
        leaf,
        line_wind.wind,
        line_wind.wind_time,
        line_wind.wind_frequency_ratios[0],
        line_wind.wind_amplitudes[0],
        line_wind.wind_frequency_ratios[1],
        line_wind.wind_amplitudes[1],
        line_wind.wind_gust_waves,
        line_wind.wind_leaf_waves,
        line_wind.wind_leaf_amplitudes,
        turns
    );
    node_normal = erhe_wind_turn_frame(turns, node_normal);
    return moved_position;
}
#endif

#if defined(ERHE_USE_INDEXED_EDGES)
// The node space float3 position of a vertex of the record's position stream.
vec3 erhe_indexed_edge_position(uint vertex)
{
    uint word = view.position_base_word + (vertex * view.position_stride_words);
    return vec3(
        uintBitsToFloat(edge_line_position_buffer.words[word]),
        uintBitsToFloat(edge_line_position_buffer.words[word + 1u]),
        uintBitsToFloat(edge_line_position_buffer.words[word + 2u])
    );
}
#endif

void main()
{
    // Edge from the vertex index, quad corner from the remainder. Corner
    // order a d b / b d c: two CCW triangles (doc/erhe/scene_renderer.md).
    uint edge   = uint(gl_VertexID) / 6u;
    uint corner = uint(gl_VertexID) % 6u;
    uint in_i0  = 2u * edge;
    uint in_i1  = in_i0 + 1u;

    // Endpoint 0 carries face A's normal, endpoint 1 face B's; the interior signs make
    // sign * cross(normal, position1 - position0) point into each face, 0 without a face (edge_line_vertex.hpp).
#if defined(ERHE_USE_INDEXED_EDGES)
    // Edge a b with the third vertices of triangles A (a b c) and B (b a d); d all ones: no triangle B, which then
    // takes A's normal as a boundary edge of the endpoint form does (doc/erhe/scene_renderer.md "Indexed edge lines").
    uvec4 indexed_edge   = indexed_edge_buffer.edges[view.first_edge + edge];
    vec3 local_position0 = erhe_indexed_edge_position(indexed_edge.x);
    vec3 local_position1 = erhe_indexed_edge_position(indexed_edge.y);
    bool boundary_edge   = (indexed_edge.w == 0xffffffffu);
    uint third_b         = boundary_edge ? indexed_edge.z : indexed_edge.w; // the sentinel is never fetched
    vec3 local_normal_a  = normalize(cross(local_position1 - local_position0, erhe_indexed_edge_position(indexed_edge.z) - local_position0));
    vec3 local_normal_b  = normalize(cross(local_position0 - local_position1, erhe_indexed_edge_position(third_b) - local_position1));
    local_normal_b       = boundary_edge ? local_normal_a : local_normal_b;
    float interior_sign_a = 1.0;
    float interior_sign_b = -1.0;
#else
    vec3 local_position0 = edge_line_vertex_buffer.vertices[in_i0].position.xyz;
    vec3 local_position1 = edge_line_vertex_buffer.vertices[in_i1].position.xyz;
    vec3 local_normal_a  = edge_line_vertex_buffer.vertices[in_i0].normal.xyz;
    vec3 local_normal_b  = edge_line_vertex_buffer.vertices[in_i1].normal.xyz;
    float interior_sign_a = sign(edge_line_vertex_buffer.vertices[in_i0].normal.w);
    float interior_sign_b = sign(edge_line_vertex_buffer.vertices[in_i1].normal.w);
#endif

    mat4 clip_from_world = view.cameras[c_view_index].clip_from_world;

#ifdef ERHE_USE_SKINNING
    // Per-endpoint linear-blend skinning: an edge's endpoints often span
    // different bones.
    mat4 world_from_bind_0, world_from_bind_normal_0;
    mat4 world_from_bind_1, world_from_bind_normal_1;
    erhe_skin_matrices(
        view.base_joint_index,
        edge_line_joint_buffer.vertices[in_i0].joint_indices,
        edge_line_joint_buffer.vertices[in_i0].joint_weights,
        world_from_bind_0,
        world_from_bind_normal_0
    );
    erhe_skin_matrices(
        view.base_joint_index,
        edge_line_joint_buffer.vertices[in_i1].joint_indices,
        edge_line_joint_buffer.vertices[in_i1].joint_weights,
        world_from_bind_1,
        world_from_bind_normal_1
    );
    vec3 local_edge       = local_position1 - local_position0;
    vec4 world_pos0       = world_from_bind_0 * vec4(local_position0, 1.0);
    vec4 world_pos1       = world_from_bind_1 * vec4(local_position1, 1.0);
    vec3 world_normal_a   = normalize(vec3(world_from_bind_normal_0 * vec4(local_normal_a, 0.0)));
    vec3 world_normal_b   = normalize(vec3(world_from_bind_normal_1 * vec4(local_normal_b, 0.0)));
    vec3 world_interior_a = vec3(world_from_bind_0 * vec4(interior_sign_a * cross(local_normal_a, local_edge), 0.0));
    vec3 world_interior_b = vec3(world_from_bind_1 * vec4(interior_sign_b * cross(local_normal_b, local_edge), 0.0));
#else
    // Inverse-transpose keeps the face normals right under non-uniform scale.
    mat4 world_from_node = view.world_from_node;
#   if defined(ERHE_USE_WIND)
    local_position0 = erhe_line_wind_sway(local_position0, in_i0, world_from_node, local_normal_a);
    local_position1 = erhe_line_wind_sway(local_position1, in_i1, world_from_node, local_normal_b);
#   endif
    // Interior tangents in node space, where no transform mirrors them; a direction in a face stays in it.
    vec3 local_edge       = local_position1 - local_position0;
    vec4 world_pos0       = world_from_node * vec4(local_position0, 1.0);
    vec4 world_pos1       = world_from_node * vec4(local_position1, 1.0);
    mat3 normal_matrix    = mat3(transpose(inverse(world_from_node)));
    vec3 world_normal_a   = normalize(normal_matrix * local_normal_a);
    vec3 world_normal_b   = normalize(normal_matrix * local_normal_b);
    vec3 world_interior_a = mat3(world_from_node) * (interior_sign_a * cross(local_normal_a, local_edge));
    vec3 world_interior_b = mat3(world_from_node) * (interior_sign_b * cross(local_normal_b, local_edge));
#endif

    float line_thickness = view.line_color.w;
    vec4  fov            = view.cameras[c_view_index].fov;
    vec4  viewport       = view.cameras[c_view_index].viewport;
    float pixel_scale    = view.cameras[c_view_index].pixel_scale;
    vec2  vp_size        = viewport.zw;
    vec3  view_position_in_world = view.cameras[c_view_index].view_position_in_world.xyz;

    v_color = vec4(view.line_color.xyz, 1.0);

    vec3 world_normal = normalize(world_normal_a + world_normal_b);
    vec4 v0           = clip_from_world * world_pos0;
    vec4 v1           = clip_from_world * world_pos1;

    vec4  v0_clipped;
    vec4  v1_clipped;
    float t0_clipped;
    float t1_clipped;
    if (!clip_line(v0, v1, v0_clipped, v1_clipped, t0_clipped, t1_clipped)) {
        // Every corner of a clipped-away edge at one point: a zero-area quad.
        gl_Position  = vec4(0.0, 0.0, 0.0, 1.0);
        v_line_width = 0.0;
        v_start_end  = vec4(0.0);
        return;
    }

    float width0 = get_line_width(v0_clipped, line_thickness, fov, viewport, pixel_scale);
    float width1 = get_line_width(v1_clipped, line_thickness, fov, viewport, pixel_scale);

    // The record's depth pull (doc/erhe/scene_renderer.md "Depth pull"), as standard.vert pulls its fill.
    if (view.depth_pull > 0.0) {
        vec4  eye_clip    = clip_from_world * vec4(view_position_in_world, 1.0);
        float z_per_meter = view.clip_depth_direction * length(vec3(clip_from_world[0][2], clip_from_world[1][2], clip_from_world[2][2]));
        float z_near      = view.cameras[c_view_index].view_depth_near;
        v0_clipped = erhe_depth_pull(v0_clipped, eye_clip, z_per_meter, z_near, view.depth_pull);
        v1_clipped = erhe_depth_pull(v1_clipped, eye_clip, z_per_meter, z_near, view.depth_pull);
    }

    vec3 v0_in_ndc = v0_clipped.xyz / v0_clipped.w;
    vec3 v1_in_ndc = v1_clipped.xyz / v1_clipped.w;

    // Depth bias against z-fighting with the surface, derived from depth precision and slope as line_simple.vert's;
    // each endpoint takes the larger of its two faces' biases, since the ribbon covers both faces at both endpoints.
    vec3  world_clipped0 = mix(world_pos0.xyz, world_pos1.xyz, t0_clipped);
    vec3  world_clipped1 = mix(world_pos0.xyz, world_pos1.xyz, t1_clipped);
    float bias0 = max(
        erhe_line_surface_bias_ndc(world_normal_a, world_clipped0, view_position_in_world, v0_in_ndc.z, view.line_bias_margin, view.window_to_ndc_scale),
        erhe_line_surface_bias_ndc(world_normal_b, world_clipped0, view_position_in_world, v0_in_ndc.z, view.line_bias_margin, view.window_to_ndc_scale)
    );
    float bias1 = max(
        erhe_line_surface_bias_ndc(world_normal_a, world_clipped1, view_position_in_world, v1_in_ndc.z, view.line_bias_margin, view.window_to_ndc_scale),
        erhe_line_surface_bias_ndc(world_normal_b, world_clipped1, view_position_in_world, v1_in_ndc.z, view.line_bias_margin, view.window_to_ndc_scale)
    );
    v0_in_ndc.z  -= bias0 * view.clip_depth_direction;
    v1_in_ndc.z  -= bias1 * view.clip_depth_direction;
    v0_clipped.z  = v0_in_ndc.z * v0_clipped.w;
    v1_clipped.z  = v1_in_ndc.z * v1_clipped.w;

    // The NDC plane through the edge across the averaged face normal (the bisector), and the plane of each face.
    vec3  edge_dir_world = normalize(world_pos1.xyz - world_pos0.xyz);
    vec3  side_cross     = cross(world_normal, edge_dir_world);
    float side_cross_len = length(side_cross);
    vec3  side_dir_world = (side_cross_len > 1e-6)
        ? side_cross / side_cross_len
        : normalize(cross(edge_dir_world, (abs(edge_dir_world.x) < 0.9) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0)));
    vec4  bisector_clip  = clip_from_world * vec4(side_dir_world, 0.0);
    vec4  interior_a_clip = clip_from_world * vec4(world_interior_a, 0.0);
    vec4  interior_b_clip = clip_from_world * vec4(world_interior_b, 0.0);
    vec3  plane_n        = ndc_edge_plane_normal(v0_clipped, v0_in_ndc, v1_in_ndc, bisector_clip);
    vec3  plane_n_a      = ndc_edge_plane_normal(v0_clipped, v0_in_ndc, v1_in_ndc, interior_a_clip);
    vec3  plane_n_b      = ndc_edge_plane_normal(v0_clipped, v0_in_ndc, v1_in_ndc, interior_b_clip);

    // Screen side of each face's interior: the sign of the homogeneous 2D determinant (positive: the left side of
    // v0 -> v1, the side of corners a and b); a face without a face (sign 0) or facing away takes no side.
    vec3  edge_midpoint  = 0.5 * (world_pos0.xyz + world_pos1.xyz);
    vec3  to_eye         = view_position_in_world - edge_midpoint;
    float side_a         = dot(v0_clipped.xyw, cross(v1_clipped.xyw, interior_a_clip.xyw));
    float side_b         = dot(v0_clipped.xyw, cross(v1_clipped.xyw, interior_b_clip.xyw));
    bool  front_a        = (interior_sign_a != 0.0) && (dot(world_normal_a, to_eye) > 0.0);
    bool  front_b        = (interior_sign_b != 0.0) && (dot(world_normal_b, to_eye) > 0.0);

    vec2 v0_in_screen   = screen_from_ndc(v0_in_ndc.xy, vp_size);
    vec2 v1_in_screen   = screen_from_ndc(v1_in_ndc.xy, vp_size);
    vec2 axis_in_screen = normalize(v1_in_screen - v0_in_screen);
    vec2 side_in_screen = vec2(-axis_in_screen.y, axis_in_screen.x);
    vec2 axis_in_ndc    = ndc_from_screen_direction(axis_in_screen, vp_size);
    vec2 side_in_ndc    = ndc_from_screen_direction(side_in_screen, vp_size);

    //  a - - - - - - - - - - b
    //  |  v0 - - - - - -> v1 |
    //  d - - - - - - - - - - c
    // Corners: 0 a, 1 d, 2 b, 3 b, 4 d, 5 c.
    bool  at_v1     = (corner == 2u) || (corner == 3u) || (corner == 5u);
    bool  left_side = (corner == 0u) || (corner == 2u) || (corner == 3u);
    float width     = at_v1 ? width1 : width0;
    vec2  base_xy   = at_v1 ? v1_in_ndc.xy : v0_in_ndc.xy;
    vec2  side      = left_side ? side_in_ndc : -side_in_ndc;
    vec2  axis      = at_v1 ? axis_in_ndc : -axis_in_ndc;
    vec2  xy        = base_xy + (side + axis) * width;

    float corner_z = plane_z(xy, v0_in_ndc, plane_n);
    corner_z = nearer_face_z(corner_z, xy, v0_in_ndc, plane_n_a, front_a && ((side_a > 0.0) == left_side) && (side_a != 0.0));
    corner_z = nearer_face_z(corner_z, xy, v0_in_ndc, plane_n_b, front_b && ((side_b > 0.0) == left_side) && (side_b != 0.0));

    gl_Position  = vec4(xy, corner_z, 1.0);
    v_line_width = width;

    // Endpoints in viewport-relative pixels for the fragment shader's
    // distance test; top-left framebuffer origins flip y.
    vec2 v0_frag_screen = v0_in_screen;
    vec2 v1_frag_screen = v1_in_screen;
    v0_frag_screen.y = mix(v0_frag_screen.y, vp_size.y - v0_in_screen.y, step(view.vp_y_sign, 0.0));
    v1_frag_screen.y = mix(v1_frag_screen.y, vp_size.y - v1_in_screen.y, step(view.vp_y_sign, 0.0));
    v_start_end = vec4(v0_frag_screen, v1_frag_screen);
}
