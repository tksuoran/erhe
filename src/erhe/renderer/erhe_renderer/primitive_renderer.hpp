#pragma once

#include "erhe_renderer/debug_renderer.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/glm.hpp>

#include <span>
#include <vector>

namespace erhe::graphics {
    class Buffer;
}
namespace erhe::scene {
    class Camera;
    class Transform;
}

namespace erhe::renderer {

class Debug_renderer;
class Debug_renderer_bucket;

class Line
{
public:
    glm::vec3 p0;
    glm::vec3 p1;
};

class Line4
{
public:
    glm::vec4 p0;
    glm::vec4 p1;
};

// A filled circle that faces the viewer. The diameter is a width of set_thickness(): negative for pixels.
class Dot
{
public:
    glm::vec3 position;
    float     diameter;
};

// Whether the shape helpers (add_sphere, add_cone, add_capsule, add_torus)
// emit their minor-style lines: the parts of the shape behind its own
// silhouette (back arcs, self-occluded wireframe, structural lines). skip
// draws only the self-visible parts and runs no occlusion tests for the rest.
enum class Minor_lines : unsigned int
{
    draw,
    skip
};

class Primitive_renderer
{
public:
    // Records into the bucket's draws of the device frame frame_index
    // (Debug_renderer::get() passes the calling role's frame).
    Primitive_renderer(Debug_renderer& debug_renderer, Debug_renderer_bucket& bucket, uint64_t frame_index);
    Primitive_renderer(Primitive_renderer& other) = delete;
    auto operator=    (Primitive_renderer& other) -> Primitive_renderer& = delete;
    Primitive_renderer(Primitive_renderer&& old) noexcept;
    auto operator=    (Primitive_renderer&& old) noexcept -> Primitive_renderer&;

#pragma region Draw API
    void set_line_color(float r, float g, float b, float a);
    void set_line_color(const glm::vec3& color);
    void set_line_color(const glm::vec4& color);
    void set_thickness (float thickness);
    void set_minor_lines(Minor_lines minor_lines);

    // Routes the minor-style lines of the shape helpers through the bucket of
    // minor_line_renderer instead of this renderer's own bucket. Give that
    // bucket a lower stencil reference than this one and the major-style
    // lines win every pixel they share with a minor line, whatever order the
    // helper emits them in; in one bucket the first fringe to land on a
    // pixel keeps it (doc/erhe/renderer.md "Line anti-aliasing"), so a
    // self-occluded segment emitted first would cut the visible outline.
    // Only the bucket is taken, so minor_line_renderer may go out of scope.
    void set_minor_line_renderer(const Primitive_renderer& minor_line_renderer);

    void add_lines(const std::vector<Line>& lines);
    void add_lines(const std::initializer_list<Line> lines);

    void add_lines(const glm::mat4& transform, const std::vector<Line>& lines);
    void add_lines(const glm::mat4& transform, const std::initializer_list<Line> lines);
    void add_lines(const glm::mat4& transform, const std::initializer_list<Line4> lines);
    void add_lines(const glm::mat4& transform, std::span<Line> lines);

    void add_line(const glm::vec4& color0, float width0, glm::vec3 p0, const glm::vec4& color1, float width1, glm::vec3 p2);

    void add_lines(const glm::mat4 transform, const glm::vec4& color, const std::initializer_list<Line> lines)
    {
        set_line_color(color);
        add_lines(transform, lines);
    }
    void add_lines(const glm::mat4 transform, const glm::vec4& color, const std::vector<Line>& lines)
    {
        set_line_color(color);
        add_lines(transform, lines);
    }
    void add_lines(const glm::mat4 transform, const glm::vec4& color, std::span<Line> lines)
    {
        set_line_color(color);
        add_lines(transform, lines);
    }

    void add_lines(const glm::vec4& color, const std::initializer_list<Line> lines)
    {
        set_line_color(color);
        add_lines(lines);
    }

    // Lines with an explicit per-line WORLD-space surface normal (the same
    // normal for both endpoints). `transform` is applied to the line
    // positions only; the normal is written unchanged, so callers pass an
    // already-world-space normal. The line shaders use it to push a
    // surface-aligned line toward the viewer (NdotV^2 bias); a zero normal
    // means no bias. normals[i] pairs with lines[i].
    void add_lines(const glm::mat4& transform, const glm::vec4& color, std::span<const Line> lines, std::span<const glm::vec3> normals);

    // As above, with the widths of p0 and p1 of every line in the place of set_thickness(); the width
    // changes linearly between them (doc/erhe/renderer.md "Line widths").
    void add_lines(
        const glm::mat4&           transform,
        const glm::vec4&           color,
        float                      width0,
        float                      width1,
        std::span<const Line>      lines,
        std::span<const glm::vec3> normals
    );

    // Surface-aligned edge lines with per-endpoint face normals. Unlike the
    // single-normal overload above, the two endpoints of line i carry the
    // edge's two adjacent face normals: endpoint 0 gets face_normals_a[i],
    // endpoint 1 gets face_normals_b[i]. interior_signs_a[i] is +/-1 chosen so
    // that interior_signs_a[i] * cross(face_normals_a[i], edge_direction) is
    // face A's world-space interior tangent; the compute line shader uses it to
    // decide which face governs each screen side of the wide-line ribbon, then
    // makes each side coplanar with its face (the "tent"). All vectors are
    // already world-space (transform applies to positions only). Zero normals
    // fall back to an unbiased flat line.
    void add_surface_lines(
        const glm::mat4&           transform,
        const glm::vec4&           color,
        std::span<const Line>      lines,
        std::span<const glm::vec3> face_normals_a,
        std::span<const glm::vec3> face_normals_b,
        std::span<const float>     interior_signs_a
    );

    // World space. Only in a wide line bucket (doc/erhe/renderer.md "Line widths").
    void add_dots(const glm::vec4& color, std::span<const Dot> dots);

    // Filled triangles. These use the same per-vertex layout as lines
    // (position + color; the line-width slot is unused) and are rendered by
    // the triangle-primitive bucket (Debug_renderer_shader_key tier=simple,
    // primitive_type=triangle). A color alpha < 1 gives a translucent fill
    // through the premultiplied-over visible blend state. positions is an
    // index buffer of triangle list indices into positions.
    void add_triangle (const glm::mat4& transform, const glm::vec4& color, const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2);
    void add_triangles(const glm::mat4& transform, const glm::vec4& color, std::span<const glm::vec3> positions, std::span<const uint32_t> indices);

    void add_plane(const glm::vec4& color, const glm::vec4& plane);

    // Draws the orientation indicator add_plane() uses - a center marker, a
    // stub along the normal, and a tangent/bitangent cross - at an explicit
    // point (e.g. the center of a bounded face) rather than at the plane's
    // closest point to the world origin. The bounding quad is not drawn.
    void add_plane_indicator(const glm::vec4& color, const glm::vec3& center, const glm::vec3& normal);

    void add_cube(
        const glm::mat4& transform,
        const glm::vec4& color,
        const glm::vec3& min_corner,
        const glm::vec3& max_corner,
        bool             z_cross = false
    );

    void add_bone(
        const glm::mat4& transform,
        const glm::vec4& color,
        const glm::vec3& start,
        const glm::vec3& end
    );

    // Sphere with great circles in the world XY, YZ and XZ planes and, when
    // a camera transform is given, the exact view silhouette circle. The
    // silhouette and the visible great circle arcs use major style, hidden
    // arcs minor style; the visible/hidden split is exact, so visible arc
    // endpoints lie on the silhouette circle. Without a camera (or with the
    // camera inside the sphere) the great circles are drawn fully in minor
    // style and the silhouette is omitted. Sphere_lines::silhouette draws only
    // the silhouette circle (nothing without a camera or from inside the sphere).
    enum class Sphere_lines : unsigned int { all, silhouette };

    // The edges of erhe::geometry::shapes::make_sphere()'s polyhedron
    // (slice_count meridians, stack_count bands, centered on the node origin):
    // an edge with a camera-facing facet in major style, the rest minor style.
    void add_uv_sphere(
        const erhe::scene::Transform& world_from_node,
        const glm::vec4&              major_color,
        const glm::vec4&              minor_color,
        float                         major_thickness,
        float                         minor_thickness,
        float                         radius,
        const glm::vec3&              camera_position_in_world,
        int                           slice_count,
        int                           stack_count
    );

    void add_sphere(
        const erhe::scene::Transform& transform,
        const glm::vec4&              major_color,
        const glm::vec4&              minor_color,
        float                         major_thickness,
        float                         minor_thickness,
        const glm::vec3&              local_center,
        float                         local_radius,
        const erhe::scene::Transform* camera_world_from_node = nullptr,
        int                           step_count = 40,
        Sphere_lines                  lines = Sphere_lines::all
    );

    // Cone (or truncated cone) on the local Y axis. Draws the rim circles,
    // the silhouette generatrices, the cap cross lines, the lateral
    // generatrices in the XZ axis directions and the axis. The cone is
    // convex, so every surface line is classified exactly: rim arcs are
    // split at the silhouette azimuths, a cap cross line is visible when its
    // cap is, a lateral generatrix when the lateral surface faces the camera
    // at its azimuth; visible parts use major style, the rest and the axis
    // (inside the cone) minor style. Cone_lines::edges draws only the rim
    // circles and the silhouette generatrices.
    enum class Cone_lines : unsigned int { all, edges };
    void add_cone(
        const erhe::scene::Transform& transform,
        const glm::vec4&              major_color,
        const glm::vec4&              minor_color,
        float                         major_thickness,
        float                         minor_thickness,
        const glm::vec3&              center,
        float                         height,
        float                         bottom_radius,
        float                         top_radius,
        const glm::vec3&              camera_position_in_world,
        int                           side_count,
        Cone_lines                    lines = Cone_lines::all
    );

    // Tapered capsule on the local Y axis: cap spheres of bottom_radius at
    // bottom_center and top_radius at bottom_center + length * Y, joined by
    // their common tangent cone (the convex hull of the two spheres; equal
    // radii give the classic capsule). Draws the single closed view
    // silhouette and the structural lines (junction rings, cap profile arcs,
    // side generatrices, axis). The capsule is convex, so the structural
    // surface lines are classified exactly: rings are split at the
    // silhouette azimuths, profile arcs at the cap sphere's horizon, and a
    // generatrix is visible as a whole when the cone faces the camera at its
    // azimuth; visible parts use major style, the rest and the axis (inside
    // the capsule) minor style.
    void add_capsule(
        const erhe::scene::Transform& world_from_node,
        const glm::vec4&              major_color,
        const glm::vec4&              minor_color,
        float                         major_thickness,
        float                         minor_thickness,
        const glm::vec3&              bottom_center,
        float                         length,
        float                         bottom_radius,
        float                         top_radius,
        const glm::vec3&              camera_position_in_world,
        int                           side_count
    );

    // Torus with the major circle in the local XY plane (tube axis along Z).
    // Draws the wireframe circles and the exact silhouette contour (up to
    // two horizon points per tube cross section, traced around the major
    // circle). Visible lines use major style; back-facing or self-occluded
    // lines use minor style. Occlusion is ray tested against the torus;
    // epsilon is the self-hit tolerance for those rays. The step counts
    // choose how many wire circles are drawn; every circle and the contour
    // are sampled densely for the visibility split and drawn with a chord
    // per fixed turning angle, so segment lengths follow the curvature.
    void add_torus(
        const erhe::scene::Transform& world_from_node,
        const glm::vec4&              major_color,
        const glm::vec4&              minor_color,
        float                         major_thickness,
        float                         minor_thickness,
        float                         major_radius,
        float                         minor_radius,
        const glm::vec3&              camera_position_in_world,
        int                           major_step_count,
        int                           minor_step_count,
        float                         epsilon
    );
#pragma endregion Draw API

private:
    // The renderer the shape helpers emit their minor-style lines through:
    // over the minor bucket when one is set, else over this renderer's own
    // bucket. Line color and thickness are set per emission, so a fresh
    // renderer carries no state that matters.
    [[nodiscard]] auto make_minor_line_renderer() -> Primitive_renderer;

    void reserve_lines  (std::size_t line_count);
    void make_lines     (std::size_t line_count);
    // Allocate space for primitive_count primitives of vertices_per_primitive
    // vertices each (2 = line, 3 = triangle) and reset the put()
    // write cursor to the start of the allocation.
    void make_primitives(std::size_t primitive_count, std::size_t vertices_per_primitive);

    inline void put(
        const glm::vec3& point_world,
        float            thickness,
        const glm::vec4& color,
        const glm::vec3& normal_world = glm::vec3{0.0f},
        float            normal_w     = 0.0f
    )
    {
        if (m_last_allocate_gpu_float_data == nullptr) {
            return;
        }
        // 12 floats per vertex: position.xyz + thickness, color.rgba,
        // normal.xyz + normal.w. The normal is zero for ordinary lines /
        // triangles (the shaders then apply no surface bias). For surface-
        // aligned edge lines the two endpoints carry the edge's two adjacent
        // face normals, and normal.w on the first endpoint carries the
        // interior-tangent sign used by compute_before_line.comp's tent
        // (see Primitive_renderer::add_surface_lines).
        ERHE_VERIFY(m_last_allocate_word_offset + 12 <= m_last_allocate_word_count);
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = point_world.x;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = point_world.y;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = point_world.z;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = thickness;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = color.r;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = color.g;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = color.b;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = color.a;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = normal_world.x;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = normal_world.y;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = normal_world.z;
        m_last_allocate_gpu_float_data[m_last_allocate_word_offset++] = normal_w;
        ERHE_VERIFY(m_last_allocate_word_offset <= m_last_allocate_word_count);
    }

    Debug_renderer*        m_debug_renderer{nullptr};
    Debug_renderer_bucket* m_bucket{nullptr};
    Debug_renderer_bucket* m_minor_bucket{nullptr}; // see set_minor_line_renderer()
    uint64_t               m_frame_index{0};        // device frame the draws are recorded into

    // offset (in lines), relative to vertex buffer range in Line_renderer
    // initialized in Primitive_renderer constructor
    std::size_t            m_line_vertex_stride;

    std::span<std::byte>   m_last_allocate_gpu_data;
    float*                 m_last_allocate_gpu_float_data{nullptr};
    std::size_t            m_last_allocate_word_offset   {0};
    std::size_t            m_last_allocate_word_count    {0};

    // Current state
    glm::vec4              m_line_color           {1.0f, 1.0f, 1.0f, 1.0f};
    float                  m_half_line_thickness  {0.5f};
    Minor_lines            m_minor_lines          {Minor_lines::draw};
};

} // namespace erhe::renderer
