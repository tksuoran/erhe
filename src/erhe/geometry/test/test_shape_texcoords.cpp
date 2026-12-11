#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/capsule.hpp"
#include "erhe_geometry/shapes/cone.hpp"
#include "erhe_geometry/shapes/disc.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_geometry/shapes/torus.hpp"
#include "erhe_math/math_util.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

// Texture coordinate 0 of the curved shapes, in the orientation the editor
// uses them: an image is unmirrored seen from outside on every facet, and
// upright (v grows downward) on shapes with an up axis
// (doc/erhe/geometry.md "Shape texture coordinates").

namespace {

class Texcoord_report
{
public:
    int    facet_count       {0};
    int    mirrored_count    {0};
    int    side_facet_count  {0};
    double side_v_up_sum     {0.0};
};

auto corner_texcoord(const GEO::Mesh& mesh, erhe::geometry::Mesh_attributes& attributes, const GEO::index_t facet, const GEO::index_t local_corner) -> std::optional<GEO::vec2f>
{
    const std::optional<GEO::vec2f> corner_value = attributes.corner_texcoord_0.try_get(mesh.facets.corner(facet, local_corner));
    if (corner_value.has_value()) {
        return corner_value;
    }
    return attributes.vertex_texcoord_0.try_get(mesh.facets.vertex(facet, local_corner));
}

auto measure(const std::function<void(GEO::Mesh&)>& make, const std::optional<glm::mat4>& transform) -> Texcoord_report
{
    GEO::Mesh mesh{3, true};
    make(mesh);
    if (transform.has_value()) {
        erhe::geometry::transform_mesh(mesh, erhe::geometry::to_geo_mat4f(transform.value()));
    }
    erhe::geometry::Mesh_attributes attributes{mesh};
    Texcoord_report report{};
    for (GEO::index_t facet : mesh.facets) {
        const std::optional<GEO::vec2f> t0 = corner_texcoord(mesh, attributes, facet, 0);
        const std::optional<GEO::vec2f> t1 = corner_texcoord(mesh, attributes, facet, 1);
        const std::optional<GEO::vec2f> t2 = corner_texcoord(mesh, attributes, facet, 2);
        EXPECT_TRUE(t0.has_value() && t1.has_value() && t2.has_value()) << "facet " << facet;
        if (!t0.has_value() || !t1.has_value() || !t2.has_value()) {
            continue;
        }
        const GEO::vec3f p0 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
        const GEO::vec3f e1 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 1)) - p0;
        const GEO::vec3f e2 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 2)) - p0;
        const GEO::vec2f d1 = t1.value() - t0.value();
        const GEO::vec2f d2 = t2.value() - t0.value();
        const float      uv_area = (d1.x * d2.y) - (d2.x * d1.y);
        const GEO::vec3f n       = GEO::cross(e1, e2);
        if ((std::abs(uv_area) < 1.0e-9f) || (GEO::length(n) < 1.0e-9f)) {
            continue; // a degenerate pole corner
        }
        const GEO::vec3f dp_du = ((e1 * d2.y) - (e2 * d1.y)) * (1.0f / uv_area);
        const GEO::vec3f dp_dv = ((e2 * d1.x) - (e1 * d2.x)) * (1.0f / uv_area);
        const GEO::vec3f unit_n = GEO::normalize(n);
        ++report.facet_count;
        // With row 0 at v = 0, (u, -v) is right-handed about the outward normal.
        if (GEO::dot(GEO::cross(dp_du, dp_dv), unit_n) > 0.0f) {
            ++report.mirrored_count;
        }
        if ((std::abs(unit_n.y) < 0.9f) && (GEO::length(dp_dv) > 0.0f)) {
            ++report.side_facet_count;
            report.side_v_up_sum += GEO::normalize(dp_dv).y;
        }
    }
    return report;
}

void expect_unmirrored(const char* label, const Texcoord_report& report)
{
    EXPECT_GT(report.facet_count, 0) << label;
    EXPECT_EQ(report.mirrored_count, 0) << label << ": " << report.mirrored_count << " of " << report.facet_count << " facets mirrored";
}

void expect_upright(const char* label, const Texcoord_report& report)
{
    ASSERT_GT(report.side_facet_count, 0) << label;
    EXPECT_LT(report.side_v_up_sum / report.side_facet_count, -0.5) << label << ": v does not grow downward on the sides";
}

const glm::mat4 x_axis_to_y = erhe::math::create_rotation<float>(glm::half_pi<float>(), glm::vec3{0.0f, 0.0f, 1.0f});
const glm::mat4 y_axis_to_z = erhe::math::create_rotation<float>(glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f});

} // anonymous namespace

TEST(Shape_texcoords, sphere)
{
    const Texcoord_report report = measure([](GEO::Mesh& m) { erhe::geometry::shapes::make_sphere(m, 1.0f, 16, 8); }, std::nullopt);
    expect_unmirrored("sphere", report);
    expect_upright   ("sphere", report);
}

TEST(Shape_texcoords, capsule)
{
    const Texcoord_report report = measure([](GEO::Mesh& m) { erhe::geometry::shapes::make_capsule(m, 0.5f, 1.0f, 16, 4); }, std::nullopt);
    expect_unmirrored("capsule", report);
    expect_upright   ("capsule", report);
}

TEST(Shape_texcoords, cylinder_and_cone)
{
    const auto cylinder = [](GEO::Mesh& m) { erhe::geometry::shapes::make_cylinder(m, -1.0f, 1.0f, 1.0f, true, true, 16, 2); };
    const auto cone     = [](GEO::Mesh& m) { erhe::geometry::shapes::make_cone    (m, -1.0f, 1.0f, 1.0f, true, 16, 2); };
    const auto frustum  = [](GEO::Mesh& m) { erhe::geometry::shapes::make_conical_frustum(m, -1.0f, 1.0f, 1.0f, 0.5f, true, true, 16, 2); };
    expect_unmirrored("cylinder (x axis)", measure(cylinder, std::nullopt));
    expect_unmirrored("cone (x axis)",     measure(cone,     std::nullopt));
    const Texcoord_report cylinder_y = measure(cylinder, x_axis_to_y);
    const Texcoord_report cone_y     = measure(cone,     x_axis_to_y);
    const Texcoord_report frustum_y  = measure(frustum,  x_axis_to_y);
    expect_unmirrored("cylinder (y axis)", cylinder_y);
    expect_upright   ("cylinder (y axis)", cylinder_y);
    expect_unmirrored("cone (y axis)",     cone_y);
    expect_upright   ("cone (y axis)",     cone_y);
    expect_unmirrored("frustum (y axis)",  frustum_y);
    expect_upright   ("frustum (y axis)",  frustum_y);
}

TEST(Shape_texcoords, torus_and_disc)
{
    const auto torus = [](GEO::Mesh& m) { erhe::geometry::shapes::make_torus(m, 1.0f, 0.25f, 16, 8); };
    expect_unmirrored("torus (y axis)", measure(torus, std::nullopt));
    expect_unmirrored("torus (z axis)", measure(torus, y_axis_to_z));
    expect_unmirrored("disc", measure([](GEO::Mesh& m) { erhe::geometry::shapes::make_disc(m, 1.0f, 0.25f, 16, 2); }, std::nullopt));
}

TEST(Shape_texcoords, cone_frame_points_outward)
{
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_conical_frustum(mesh, -1.0f, 1.0f, 1.0f, 0.5f, false, false, 16, 2);
    erhe::geometry::Mesh_attributes attributes{mesh};
    int checked = 0;
    for (GEO::index_t vertex : mesh.vertices) {
        if (!attributes.vertex_normal.has(vertex) || !attributes.vertex_tangent.has(vertex)) {
            continue;
        }
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        const GEO::vec3f n = attributes.vertex_normal.get(vertex);
        const GEO::vec4f t = attributes.vertex_tangent.get(vertex);
        const GEO::vec3f b = attributes.vertex_bitangent.get(vertex);
        EXPECT_GT(GEO::dot(n, GEO::vec3f{0.0f, p.y, p.z}), 0.0f) << "vertex " << vertex;
        EXPECT_EQ(t.w, (GEO::dot(GEO::cross(n, GEO::vec3f{t.x, t.y, t.z}), b) < 0.0f) ? -1.0f : 1.0f) << "vertex " << vertex;
        EXPECT_GT(b.x, 0.0f) << "vertex " << vertex; // B points to max_x, the image's top
        ++checked;
    }
    EXPECT_GT(checked, 0);
}

// bitangent = cross(N, T) * w must hold after a reflection too.
TEST(Shape_texcoords, reflection_keeps_tangent_handedness)
{
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_sphere(mesh, 1.0f, 16, 8);
    erhe::geometry::transform_mesh(mesh, erhe::geometry::to_geo_mat4f(erhe::math::mat4_swap_xy));
    erhe::geometry::Mesh_attributes attributes{mesh};
    int checked = 0;
    for (GEO::index_t vertex : mesh.vertices) {
        if (!attributes.vertex_tangent.has(vertex)) {
            continue;
        }
        const GEO::vec3f n = attributes.vertex_normal.get(vertex);
        const GEO::vec4f t = attributes.vertex_tangent.get(vertex);
        const GEO::vec3f b = attributes.vertex_bitangent.get(vertex);
        EXPECT_GT(GEO::dot(GEO::cross(n, GEO::vec3f{t.x, t.y, t.z}) * t.w, b), 0.99f) << "vertex " << vertex;
        ++checked;
    }
    EXPECT_GT(checked, 0);
}

// compute_mesh_tangents() and the shapes' own frames follow one convention:
// B = cross(N, T) * w points at the image's top, w = +1 on an unmirrored map.
TEST(Shape_texcoords, generated_tangents_match_shape_frames)
{
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_sphere(mesh, 1.0f, 16, 8);
    erhe::geometry::Mesh_attributes attributes{mesh};
    erhe::geometry::compute_mesh_tangents(mesh, {.orthonormalize = true, .make_facets_flat = false, .texcoord_usage_index = 0});
    int checked = 0;
    for (GEO::index_t facet : mesh.facets) {
        for (GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if (!attributes.corner_tangent.has(corner) || !attributes.vertex_tangent.has(vertex)) {
                continue;
            }
            const GEO::vec4f generated = attributes.corner_tangent.get(corner);
            const GEO::vec4f analytic  = attributes.vertex_tangent.get(vertex);
            EXPECT_EQ(generated.w, 1.0f) << "corner " << corner;
            EXPECT_EQ(analytic.w,  1.0f) << "vertex " << vertex;
            EXPECT_GT(GEO::dot(GEO::vec3f{generated.x, generated.y, generated.z}, GEO::vec3f{analytic.x, analytic.y, analytic.z}), 0.8f) << "corner " << corner;
            ++checked;
        }
    }
    EXPECT_GT(checked, 0);
}

TEST(Shape_texcoords, box)
{
    const auto box = [](GEO::Mesh& m) { erhe::geometry::shapes::make_box(m, GEO::vec3f{2.0f, 1.0f, 3.0f}, GEO::vec3i{1, 2, 0}, 1.0f); };
    const Texcoord_report report = measure(box, std::nullopt);
    expect_unmirrored("box", report);
    expect_upright   ("box", report);

    // The frame follows the texcoords: compute_mesh_tangents() agrees with it.
    GEO::Mesh mesh{3, true};
    box(mesh);
    erhe::geometry::Mesh_attributes attributes{mesh};
    std::vector<GEO::vec4f> analytic;
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        analytic.push_back(attributes.corner_tangent.get(corner));
    }
    erhe::geometry::compute_mesh_tangents(mesh, {.orthonormalize = true, .make_facets_flat = false, .texcoord_usage_index = 0});
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        const GEO::vec4f generated = attributes.corner_tangent.get(corner);
        EXPECT_EQ(analytic[corner].w, 1.0f) << "corner " << corner;
        EXPECT_EQ(generated.w,        1.0f) << "corner " << corner;
        EXPECT_GT(GEO::dot(GEO::vec3f{generated.x, generated.y, generated.z}, GEO::vec3f{analytic[corner].x, analytic[corner].y, analytic[corner].z}), 0.99f) << "corner " << corner;
    }
}

namespace {

// Both tangent methods on the mesh: the accumulated method's corner tangents point within the given angle of
// MikkTSpace's, with the same w; facets without texture coordinates get none from either. Returns the corners compared.
auto compare_tangent_methods(GEO::Mesh& mesh, const float max_angle_degrees) -> int
{
    erhe::geometry::Mesh_attributes attributes{mesh};
    attributes.corner_tangent.clear();
    EXPECT_TRUE(erhe::geometry::compute_mesh_tangents(mesh, {.texcoord_usage_index = 0, .method = erhe::geometry::Tangent_method::mikktspace}));
    std::vector<std::optional<GEO::vec4f>> reference;
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        reference.push_back(attributes.corner_tangent.try_get(corner));
    }
    attributes.corner_tangent.clear();
    EXPECT_TRUE(erhe::geometry::compute_mesh_tangents(mesh, {.texcoord_usage_index = 0, .method = erhe::geometry::Tangent_method::accumulated}));
    int compared = 0;
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        const std::optional<GEO::vec4f> accumulated = attributes.corner_tangent.try_get(corner);
        EXPECT_EQ(accumulated.has_value(), reference[corner].has_value()) << "corner " << corner;
        if (!accumulated.has_value() || !reference[corner].has_value()) {
            continue;
        }
        const GEO::vec4f a      = accumulated.value();
        const GEO::vec4f b      = reference[corner].value();
        const float      cosine = GEO::dot(GEO::normalize(GEO::vec3f{a.x, a.y, a.z}), GEO::normalize(GEO::vec3f{b.x, b.y, b.z}));
        const float      angle  = glm::degrees(std::acos(std::clamp(cosine, -1.0f, 1.0f)));
        EXPECT_LE(angle, max_angle_degrees) << "corner " << corner;
        EXPECT_EQ(a.w, b.w) << "corner " << corner;
        ++compared;
    }
    return compared;
}

} // anonymous namespace

TEST(Shape_texcoords, accumulated_tangents_match_mikktspace_on_flat_faces)
{
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_box(mesh, GEO::vec3f{2.0f, 1.0f, 3.0f}, GEO::vec3i{1, 2, 0}, 1.0f);
    EXPECT_GT(compare_tangent_methods(mesh, 0.5f), 0);
}

TEST(Shape_texcoords, accumulated_tangents_match_mikktspace_on_a_cylinder)
{
    // Smooth sides: both methods average the facets around a vertex.
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_cylinder(mesh, -1.0f, 1.0f, 1.0f, true, true, 16, 2);
    EXPECT_GT(compare_tangent_methods(mesh, 0.5f), 0);
}

TEST(Shape_texcoords, accumulated_tangents_keep_a_mirrored_shell_apart)
{
    // Two quads sharing the column x = 0, mapped u = |x|: the right one unmirrored, the left one mirrored. The
    // shared corners keep one tangent per side instead of cancelling.
    GEO::Mesh mesh{3, true};
    erhe::geometry::Mesh_attributes attributes{mesh};
    const float xs[3] = {-1.0f, 0.0f, 1.0f};
    for (const float y : {0.0f, 1.0f}) {
        for (const float x : xs) {
            const GEO::index_t vertex = mesh.vertices.create_vertex();
            erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{x, y, 0.0f});
            attributes.vertex_texcoord_0.set(vertex, GEO::vec2f{std::abs(x), 1.0f - y});
        }
    }
    mesh.facets.create_quad(0, 1, 4, 3);
    mesh.facets.create_quad(1, 2, 5, 4);
    EXPECT_EQ(compare_tangent_methods(mesh, 0.5f), 8);
    for (const GEO::index_t facet : mesh.facets) {
        const float expected_w = (facet == 0) ? -1.0f : 1.0f;
        const float expected_x = (facet == 0) ? -1.0f : 1.0f;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::vec4f tangent = attributes.corner_tangent.get(corner);
            EXPECT_EQ(tangent.w, expected_w) << "corner " << corner;
            EXPECT_NEAR(tangent.x, expected_x, 1.0e-5f) << "corner " << corner;
        }
    }
}

TEST(Shape_texcoords, untextured_facets_get_no_tangent)
{
    GEO::Mesh mesh{3, true};
    erhe::geometry::shapes::make_box(mesh, 1.0f, 1.0f, 1.0f);
    EXPECT_EQ(compare_tangent_methods(mesh, 0.0f), 0);
    erhe::geometry::Mesh_attributes attributes{mesh};
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        EXPECT_FALSE(attributes.corner_tangent.has(corner));
    }
}
