#include "brushes/reference_frame.hpp"

#include "erhe_geometry/geometry.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>

using editor::Frame_orientation;
using editor::Reference_frame;

namespace {

// A triangle that no axis plane holds, so an uneven scale turns its normal.
void make_triangle(erhe::geometry::Geometry& geometry, const glm::mat4& transform, const bool is_reversed)
{
    std::array<glm::vec3, 3> points{glm::vec3{1.0f, 0.0f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f}, glm::vec3{0.0f, 0.0f, 1.0f}};
    if (is_reversed) {
        std::swap(points[0], points[1]);
    }
    GEO::Mesh& mesh = geometry.get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(3);
    mesh.facets.create_triangles(1);
    for (GEO::index_t i = 0; i < 3; ++i) {
        erhe::geometry::set_pointf(mesh.vertices, i, erhe::geometry::to_geo_vec3f(glm::vec3{transform * glm::vec4{points[i], 1.0f}}));
        mesh.facets.set_vertex(0, i, i);
    }
}

void expect_equal(const GEO::vec3f& a, const GEO::vec3f& b)
{
    EXPECT_NEAR(a.x, b.x, 1e-5f);
    EXPECT_NEAR(a.y, b.y, 1e-5f);
    EXPECT_NEAR(a.z, b.z, 1e-5f);
}

// The frame of the facet moved with the mesh is the frame of the facet of the moved mesh.
void expect_moves_with_mesh(const glm::mat4& transform)
{
    // A mirror turns the winding around: the moved mesh has it turned back.
    const bool is_mirror = glm::determinant(glm::mat3{transform}) < 0.0f;
    for (const Frame_orientation orientation : {Frame_orientation::in, Frame_orientation::out}) {
        erhe::geometry::Geometry source{"source"};
        erhe::geometry::Geometry moved{"moved"};
        make_triangle(source, glm::mat4{1.0f}, false);
        make_triangle(moved, transform, is_mirror);
        Reference_frame frame{source.get_mesh(), 0, 0, 0, orientation};
        frame.transform_by(erhe::geometry::to_geo_mat4f(transform));
        const Reference_frame expected{moved.get_mesh(), 0, 0, 0, orientation};
        expect_equal(frame.m_centroid, expected.m_centroid);
        expect_equal(frame.m_T, expected.m_T);
        expect_equal(frame.m_N, expected.m_N);
        expect_equal(frame.m_B, expected.m_B);
        EXPECT_NEAR(frame.scale(), expected.scale(), 1e-5f);
    }
}

} // anonymous namespace

TEST(Reference_frame, moves_with_a_rotation)
{
    expect_moves_with_mesh(glm::rotate(glm::translate(glm::mat4{1.0f}, glm::vec3{1.0f, 2.0f, 3.0f}), 0.7f, glm::normalize(glm::vec3{1.0f, 2.0f, -1.0f})));
}

TEST(Reference_frame, stands_on_the_facet_of_an_unevenly_scaled_node)
{
    expect_moves_with_mesh(glm::rotate(glm::mat4{1.0f}, 0.7f, glm::vec3{0.0f, 1.0f, 0.0f}) * glm::scale(glm::mat4{1.0f}, glm::vec3{4.0f, 1.0f, 0.5f}));
}

TEST(Reference_frame, keeps_its_side_in_a_mirrored_node)
{
    expect_moves_with_mesh(glm::scale(glm::mat4{1.0f}, glm::vec3{-2.0f, 1.0f, 1.0f}));
}
