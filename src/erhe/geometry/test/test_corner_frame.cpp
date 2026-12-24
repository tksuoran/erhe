// Corner sets, frame rules and Frame_carry (doc/erhe/geometry.md "Corner frames").

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace {

using erhe::geometry::Corner_frame;
using erhe::geometry::Frame_carry;
using erhe::geometry::Frame_carry_state;
using erhe::geometry::Geometry;
using erhe::geometry::Mesh_attributes;
using erhe::geometry::Normal_style;
using erhe::geometry::Raw_corner_frame;
using erhe::geometry::get_pointf;
using erhe::geometry::set_pointf;

constexpr float c_epsilon = 1.0e-5f;

const GEO::vec3f unit_x{1.0f, 0.0f, 0.0f};
const GEO::vec3f unit_y{0.0f, 1.0f, 0.0f};
const GEO::vec3f unit_z{0.0f, 0.0f, 1.0f};

void expect_vector(const GEO::vec3f& actual, const GEO::vec3f& expected, const float epsilon = c_epsilon)
{
    EXPECT_NEAR(actual.x, expected.x, epsilon);
    EXPECT_NEAR(actual.y, expected.y, epsilon);
    EXPECT_NEAR(actual.z, expected.z, epsilon);
}

[[nodiscard]] auto xyz(const GEO::vec4f& v) -> GEO::vec3f
{
    return GEO::vec3f{v.x, v.y, v.z};
}

void process(Geometry& geometry)
{
    geometry.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges | Geometry::process_flag_compute_smooth_vertex_normals});
}

void make_box(Geometry& geometry, const int cells)
{
    erhe::geometry::shapes::make_box(geometry.get_mesh(), GEO::vec3f{2.0f, 2.0f, 2.0f}, GEO::vec3i{cells - 1, cells - 1, cells - 1}, 1.0f);
    process(geometry);
}

// Every corner stores a whole frame with the uniform smooth normal, or with an area weighted one.
enum class Sphere_normals : unsigned int { uniform, area_weighted };

void make_sphere(Geometry& geometry, const Sphere_normals normals)
{
    erhe::geometry::shapes::make_sphere(geometry.get_mesh(), 1.0f, 12, 7);
    process(geometry);
    Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const GEO::index_t vertex = geometry.get_mesh().facet_corners.vertex(corner);
        GEO::vec3f         weighted{0.0f, 0.0f, 0.0f};
        for (const GEO::index_t other : geometry.get_vertex_corners(vertex)) {
            weighted += erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), geometry.get_corner_facet(other));
        }
        attributes.corner_normal.set(corner, (normals == Sphere_normals::uniform) ? attributes.vertex_normal_smooth.get(vertex) : GEO::normalize(weighted));
        static_cast<void>(erhe::geometry::materialize_corner_frame(geometry, corner, Normal_style::corner_normals));
    }
}

// A flat grid of cells x cells quads in the XZ plane, normals +Y, with stored corner frames.
void make_grid(Geometry& geometry, const GEO::index_t cells)
{
    GEO::Mesh& mesh = geometry.get_mesh();
    mesh.vertices.create_vertices((cells + 1) * (cells + 1));
    for (GEO::index_t z = 0; z <= cells; ++z) {
        for (GEO::index_t x = 0; x <= cells; ++x) {
            set_pointf(mesh.vertices, (z * (cells + 1)) + x, GEO::vec3f{static_cast<float>(x), 0.0f, static_cast<float>(z)});
        }
    }
    for (GEO::index_t z = 0; z < cells; ++z) {
        for (GEO::index_t x = 0; x < cells; ++x) {
            const GEO::index_t v     = (z * (cells + 1)) + x;
            const GEO::index_t facet = mesh.facets.create_quads(1);
            mesh.facets.set_vertex(facet, 0, v);
            mesh.facets.set_vertex(facet, 1, v + cells + 1);
            mesh.facets.set_vertex(facet, 2, v + cells + 2);
            mesh.facets.set_vertex(facet, 3, v + 1);
        }
    }
    process(geometry);
    for (const GEO::index_t corner : mesh.facet_corners) {
        static_cast<void>(erhe::geometry::materialize_corner_frame(geometry, corner, Normal_style::corner_normals));
    }
}

void move_vertex(Geometry& geometry, const GEO::index_t vertex, const GEO::vec3f& offset)
{
    set_pointf(geometry.get_mesh().vertices, vertex, get_pointf(geometry.get_mesh().vertices, vertex) + offset);
}

void carry(Geometry& geometry, const std::vector<GEO::index_t>& vertices, const GEO::vec3f& offset)
{
    Frame_carry frame_carry;
    frame_carry.capture(geometry, vertices);
    for (const GEO::index_t vertex : vertices) {
        move_vertex(geometry, vertex, offset);
    }
    frame_carry.update(geometry.get_mesh());
    frame_carry.write(geometry.get_attributes(), Frame_carry_state::after);
}

[[nodiscard]] auto find_vertex(const Geometry& geometry, const GEO::vec3f& position) -> GEO::index_t
{
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        if (GEO::length(get_pointf(geometry.get_mesh().vertices, vertex) - position) < 1.0e-4f) {
            return vertex;
        }
    }
    ADD_FAILURE() << "no vertex at the position";
    return 0;
}

[[nodiscard]] auto get_unit_facet_normal(const Geometry& geometry, const GEO::index_t corner) -> GEO::vec3f
{
    return GEO::normalize(erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), geometry.get_corner_facet(corner)));
}

[[nodiscard]] auto get_smooth_normal(const Geometry& geometry, const GEO::index_t vertex) -> GEO::vec3f
{
    GEO::vec3f sum{0.0f, 0.0f, 0.0f};
    for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
        sum += get_unit_facet_normal(geometry, corner);
    }
    return GEO::normalize(sum);
}

void tilt(Geometry& geometry, const GEO::index_t corner, const float angle)
{
    const Corner_frame frame = erhe::geometry::resolve_corner_frame(geometry, corner, Normal_style::corner_normals);
    const glm::dquat   turn  = glm::angleAxis(static_cast<double>(angle), glm::normalize(glm::dvec3{0.3, 0.5, -0.8}));
    erhe::geometry::write_corner_frame(geometry.get_attributes(), corner, erhe::geometry::rotate_frame(frame, turn));
}

void expect_orthonormal(const Corner_frame& frame)
{
    EXPECT_NEAR(GEO::length(frame.normal),  1.0f, 1.0e-6f);
    EXPECT_NEAR(GEO::length(frame.tangent), 1.0f, 1.0e-6f);
    EXPECT_NEAR(GEO::dot(frame.normal, frame.tangent), 0.0f, 1.0e-6f);
    EXPECT_EQ  (std::abs(frame.handedness), 1.0f);
}

void expect_stored_frames_orthonormal(const Geometry& geometry, const float handedness)
{
    const Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const GEO::vec3f normal    = attributes.corner_normal   .get(corner);
        const GEO::vec4f tangent   = attributes.corner_tangent  .get(corner);
        const GEO::vec3f bitangent = attributes.corner_bitangent.get(corner);
        EXPECT_NEAR(GEO::length(normal),       1.0f, c_epsilon);
        EXPECT_NEAR(GEO::length(xyz(tangent)), 1.0f, c_epsilon);
        EXPECT_NEAR(GEO::dot(normal, xyz(tangent)), 0.0f, c_epsilon);
        EXPECT_EQ  (tangent.w, handedness);
        expect_vector(bitangent, tangent.w * GEO::cross(normal, xyz(tangent)));
    }
}

[[nodiscard]] auto sorted(std::vector<GEO::index_t> values) -> std::vector<GEO::index_t>
{
    std::sort(values.begin(), values.end());
    return values;
}

} // anonymous namespace

TEST(Corner_frame, corner_sets_of_vertex_facet_and_edge)
{
    Geometry geometry{"box"};
    make_box(geometry, 1);
    const GEO::Mesh&          mesh = geometry.get_mesh();
    std::vector<GEO::index_t> corners{99, 98}; // cleared by each call

    for (const GEO::index_t vertex : mesh.vertices) {
        std::vector<GEO::index_t> expected;
        for (const GEO::index_t corner : mesh.facet_corners) {
            if (mesh.facet_corners.vertex(corner) == vertex) {
                expected.push_back(corner);
            }
        }
        erhe::geometry::get_corners_of_vertex(geometry, vertex, corners);
        EXPECT_EQ(corners.size(), 3u);
        EXPECT_EQ(sorted(corners), expected);
    }
    for (const GEO::index_t facet : mesh.facets) {
        erhe::geometry::get_corners_of_facet(geometry, facet, corners);
        ASSERT_EQ(corners.size(), 4u);
        for (const GEO::index_t corner : corners) {
            EXPECT_EQ(geometry.get_corner_facet(corner), facet);
        }
    }
    ASSERT_EQ(mesh.edges.nb(), 12u);
    for (const GEO::index_t edge : mesh.edges) {
        std::vector<GEO::index_t> expected;
        for (const GEO::index_t corner : mesh.facet_corners) {
            const GEO::index_t                  vertex = mesh.facet_corners.vertex(corner);
            const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
            const bool is_end      = (vertex == mesh.edges.vertex(edge, 0)) || (vertex == mesh.edges.vertex(edge, 1));
            const bool is_adjacent = std::find(facets.begin(), facets.end(), geometry.get_corner_facet(corner)) != facets.end();
            if (is_end && is_adjacent) {
                expected.push_back(corner);
            }
        }
        erhe::geometry::get_corners_of_edge(geometry, edge, corners);
        EXPECT_EQ(corners.size(), 4u);
        EXPECT_EQ(sorted(corners), expected);
    }
}

TEST(Corner_frame, boundary_edge_has_the_corners_of_its_one_facet)
{
    Geometry geometry{"grid"};
    make_grid(geometry, 2);
    std::vector<GEO::index_t> corners;
    erhe::geometry::get_corners_of_edge(geometry, geometry.get_edge(0, 1), corners);
    ASSERT_EQ(corners.size(), 2u);
    EXPECT_EQ(geometry.get_corner_facet(corners[0]), 0u);
    EXPECT_EQ(geometry.get_corner_facet(corners[1]), 0u);
    erhe::geometry::get_corners_of_edge(geometry, geometry.get_edge(1, 4), corners);
    EXPECT_EQ(corners.size(), 4u);
}

TEST(Corner_frame, raw_frame_follows_the_builder_precedence)
{
    Geometry geometry{"box"};
    erhe::geometry::shapes::make_box(geometry.get_mesh(), 1.0f);
    geometry.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    const GEO::Mesh&   mesh       = geometry.get_mesh();
    Mesh_attributes&   attributes = geometry.get_attributes();
    const GEO::index_t corner     = 5;
    const GEO::index_t vertex     = mesh.facet_corners.vertex(corner);
    const GEO::index_t facet      = geometry.get_corner_facet(corner);
    attributes.corner_normal .clear();
    attributes.facet_normal  .clear();
    attributes.vertex_normal .clear();
    attributes.corner_tangent.clear();
    attributes.facet_tangent .clear();
    attributes.vertex_tangent.clear();
    const auto resolve = [&](const Normal_style style) -> Raw_corner_frame {
        return erhe::geometry::resolve_raw_corner_frame(mesh, attributes, facet, corner, style);
    };
    const GEO::vec3f computed = get_unit_facet_normal(geometry, corner);
    expect_vector(resolve(Normal_style::corner_normals ).normal, computed, 0.0f);
    expect_vector(resolve(Normal_style::point_normals  ).normal, computed, 0.0f);
    expect_vector(resolve(Normal_style::polygon_normals).normal, computed, 0.0f);
    expect_vector(resolve(Normal_style::none           ).normal, unit_y,   0.0f);
    expect_orthonormal(erhe::geometry::orthonormalize(resolve(Normal_style::corner_normals)));

    // Stored values come back as they are, not normalized.
    const GEO::vec3f of_vertex{0.0f, 0.0f, 2.0f};
    const GEO::vec3f of_facet {0.0f, 3.0f, 0.0f};
    const GEO::vec3f of_corner{4.0f, 0.0f, 0.0f};
    attributes.vertex_normal.set(vertex, of_vertex);
    expect_vector(resolve(Normal_style::corner_normals ).normal, of_vertex, 0.0f);
    expect_vector(resolve(Normal_style::polygon_normals).normal, computed,  0.0f);
    attributes.facet_normal.set(facet, of_facet);
    expect_vector(resolve(Normal_style::corner_normals ).normal, of_facet,  0.0f);
    expect_vector(resolve(Normal_style::point_normals  ).normal, of_vertex, 0.0f);
    expect_vector(resolve(Normal_style::polygon_normals).normal, of_facet,  0.0f);
    attributes.corner_normal.set(corner, of_corner);
    expect_vector(resolve(Normal_style::corner_normals ).normal, of_corner, 0.0f);
    expect_vector(resolve(Normal_style::point_normals  ).normal, of_vertex, 0.0f);
    expect_vector(resolve(Normal_style::polygon_normals).normal, of_facet,  0.0f);
    expect_vector(resolve(Normal_style::none           ).normal, unit_y,    0.0f);

    attributes.vertex_tangent.set(vertex, GEO::vec4f{1.0f, 0.0f, 0.0f, -1.0f});
    EXPECT_EQ(resolve(Normal_style::none).tangent.x, 1.0f);
    attributes.facet_tangent.set(facet, GEO::vec4f{2.0f, 0.0f, 0.0f, -1.0f});
    EXPECT_EQ(resolve(Normal_style::none).tangent.x, 2.0f);
    attributes.corner_tangent.set(corner, GEO::vec4f{3.0f, 0.0f, 0.0f, -1.0f});
    EXPECT_EQ(resolve(Normal_style::none).tangent.x,  3.0f);
    EXPECT_EQ(resolve(Normal_style::none).tangent.w, -1.0f);
}

TEST(Corner_frame, materialize_writes_a_square_frame)
{
    Geometry geometry{"box"};
    make_box(geometry, 1);
    Mesh_attributes& attributes = geometry.get_attributes();
    attributes.corner_normal .set(0, GEO::vec3f{0.0f, 2.0f, 0.0f});
    attributes.corner_tangent.set(0, GEO::vec4f{3.0f, 1.0f, 0.0f, -1.0f});
    const Corner_frame frame = erhe::geometry::materialize_corner_frame(geometry, 0, Normal_style::corner_normals);
    expect_orthonormal(frame);
    expect_vector(attributes.corner_normal   .get(0),      unit_y);
    expect_vector(xyz(attributes.corner_tangent.get(0)),   unit_x);
    EXPECT_EQ    (attributes.corner_tangent  .get(0).w,    -1.0f);
    expect_vector(attributes.corner_bitangent.get(0),      unit_z); // -(y cross x)

    // Another style materializes what that style shows.
    attributes.vertex_normal.set(geometry.get_mesh().facet_corners.vertex(0), unit_z);
    static_cast<void>(erhe::geometry::materialize_corner_frame(geometry, 0, Normal_style::point_normals));
    expect_vector(attributes.corner_normal.get(0), unit_z);

    // Zero vectors still give a frame.
    expect_orthonormal(erhe::geometry::orthonormalize(Raw_corner_frame{.normal = GEO::vec3f{}, .tangent = GEO::vec4f{}}));
}

TEST(Corner_frame, set_normal_makes_the_tangent_square)
{
    const Corner_frame frame{.normal = unit_z, .tangent = unit_x, .handedness = -1.0f};
    const Corner_frame result = erhe::geometry::set_normal(frame, GEO::vec3f{1.0f, 1.0f, 2.0f});
    const GEO::vec3f   normal = GEO::normalize(GEO::vec3f{1.0f, 1.0f, 2.0f});
    expect_orthonormal(result);
    expect_vector(result.normal,  normal);
    expect_vector(result.tangent, GEO::normalize(unit_x - normal.x * normal));
    EXPECT_EQ(result.handedness, -1.0f);

    const Corner_frame opposite = erhe::geometry::set_normal(frame, -unit_z);
    expect_vector(opposite.normal,  -unit_z);
    expect_vector(opposite.tangent, unit_x);

    const Corner_frame unchanged = erhe::geometry::set_normal(frame, GEO::vec3f{0.0f, 0.0f, 0.0f});
    expect_vector(unchanged.normal,  unit_z, 0.0f);
    expect_vector(unchanged.tangent, unit_x, 0.0f);
}

TEST(Corner_frame, set_normal_near_the_tangent_transports_it)
{
    const Corner_frame frame{.normal = unit_z, .tangent = unit_x, .handedness = 1.0f};
    for (const float z : {0.02f, 0.005f, 1.0e-4f, 0.0f, -1.0e-4f, -0.005f}) { // both sides of the threshold: one continuous result
        const Corner_frame result = erhe::geometry::set_normal(frame, GEO::vec3f{1.0f, 0.0f, z});
        expect_orthonormal(result);
        expect_vector(result.tangent, -unit_z, 0.03f);
    }
}

TEST(Corner_frame, rotate_and_flip_handedness)
{
    const Corner_frame frame{.normal = unit_z, .tangent = unit_x, .handedness = -1.0f};
    expect_vector(frame.get_bitangent(), -unit_y);
    const Corner_frame rotated = erhe::geometry::rotate_frame(frame, glm::angleAxis(glm::radians(90.0), glm::dvec3{1.0, 0.0, 0.0}));
    expect_orthonormal(rotated);
    expect_vector(rotated.normal,  -unit_y);
    expect_vector(rotated.tangent, unit_x);
    EXPECT_EQ(rotated.handedness, -1.0f);
    const Corner_frame flipped = erhe::geometry::flip_handedness(frame);
    EXPECT_EQ(flipped.handedness, 1.0f);
    expect_vector(flipped.normal,          unit_z, 0.0f);
    expect_vector(flipped.tangent,         unit_x, 0.0f);
    expect_vector(flipped.get_bitangent(), unit_y);
}

TEST(Corner_frame, shortest_arc_of_opposite_directions_is_a_half_turn)
{
    for (const GEO::vec3f& from : {unit_x, unit_y, unit_z, GEO::normalize(GEO::vec3f{1.0f, -2.0f, 3.0f})}) {
        const glm::dquat arc    = erhe::geometry::get_shortest_arc(from, -from);
        const glm::dvec3 result = arc * glm::dvec3{from.x, from.y, from.z};
        expect_vector(GEO::vec3f{static_cast<float>(result.x), static_cast<float>(result.y), static_cast<float>(result.z)}, -from);
        EXPECT_NEAR(arc.w, 0.0, 1.0e-6);
    }
}

TEST(Corner_frame, moved_box_keeps_hard_edges)
{
    Geometry geometry{"box"};
    make_box(geometry, 2);
    std::vector<GEO::vec3f> side; // the box side of each corner
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        side.push_back(get_unit_facet_normal(geometry, corner));
    }
    const GEO::index_t box_corner = find_vertex(geometry, GEO::vec3f{1.0f, 1.0f, 1.0f});
    carry(geometry, {box_corner}, GEO::vec3f{0.4f, 0.7f, 0.2f});

    const Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        const std::span<const GEO::index_t> corners = geometry.get_vertex_corners(vertex);
        for (const GEO::index_t corner : corners) {
            GEO::vec3f sum{0.0f, 0.0f, 0.0f}; // of the facets of the same side only
            for (const GEO::index_t other : corners) {
                if (GEO::dot(side[corner], side[other]) > 0.9f) {
                    sum += get_unit_facet_normal(geometry, other);
                }
            }
            expect_vector(attributes.corner_normal.get(corner), GEO::normalize(sum));
        }
    }
    for (const GEO::index_t corner : geometry.get_vertex_corners(box_corner)) {
        expect_vector(attributes.corner_normal.get(corner), get_unit_facet_normal(geometry, corner));
        EXPECT_GT(GEO::length(attributes.corner_normal.get(corner) - side[corner]), 0.05f); // the check sees a turn
    }
    expect_stored_frames_orthonormal(geometry, 1.0f);
}

TEST(Corner_frame, moved_sphere_equals_the_smooth_normals)
{
    Geometry geometry{"sphere"};
    make_sphere(geometry, Sphere_normals::uniform);
    Mesh_attributes& attributes = geometry.get_attributes();
    const GEO::Mesh& mesh       = geometry.get_mesh();
    for (const GEO::index_t vertex : mesh.vertices) {
        attributes.vertex_normal.set(vertex, attributes.vertex_normal_smooth.get(vertex));
    }
    const GEO::index_t pole = find_vertex(geometry, unit_y);
    carry(geometry, {pole, 20, 21}, GEO::vec3f{0.1f, 0.3f, -0.2f});

    std::vector<GEO::vec3f> carried_smooth;
    for (const GEO::index_t vertex : mesh.vertices) {
        carried_smooth.push_back(attributes.vertex_normal_smooth.get(vertex));
    }
    erhe::geometry::compute_mesh_vertex_normal_smooth(geometry.get_mesh(), attributes);
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f smooth = attributes.vertex_normal_smooth.get(vertex);
        expect_vector(carried_smooth[vertex], smooth, 0.0f);
        expect_vector(attributes.vertex_normal.get(vertex), smooth, 1.0e-6f);
        for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
            expect_vector(attributes.corner_normal.get(corner), smooth, 1.0e-6f);
        }
    }
    expect_stored_frames_orthonormal(geometry, 1.0f);
}

TEST(Corner_frame, tilted_corner_of_a_box_keeps_its_angle_to_its_facet)
{
    Geometry geometry{"box"};
    make_box(geometry, 1);
    const GEO::index_t                  vertex  = find_vertex(geometry, GEO::vec3f{1.0f, 1.0f, 1.0f});
    const std::span<const GEO::index_t> corners = geometry.get_vertex_corners(vertex);
    tilt(geometry, corners[0], 0.5f);
    tilt(geometry, corners[1], 0.8f); // two tilted corners stay independent
    const Mesh_attributes& attributes = geometry.get_attributes();
    std::array<float, 2> before{};
    for (std::size_t i = 0; i < 2; ++i) {
        before[i] = GEO::dot(attributes.corner_normal.get(corners[i]), get_unit_facet_normal(geometry, corners[i]));
        EXPECT_LT(before[i], 0.99f);
    }
    carry(geometry, {vertex}, GEO::vec3f{0.5f, 0.9f, 0.3f});
    for (std::size_t i = 0; i < 2; ++i) {
        EXPECT_NEAR(GEO::dot(attributes.corner_normal.get(corners[i]), get_unit_facet_normal(geometry, corners[i])), before[i], c_epsilon);
    }
    expect_vector(attributes.corner_normal.get(corners[2]), get_unit_facet_normal(geometry, corners[2]));
    expect_stored_frames_orthonormal(geometry, 1.0f);
}

TEST(Corner_frame, tilted_corners_of_a_smooth_vertex_keep_their_angle_and_the_rest_stays_smooth)
{
    for (const std::size_t tilted_count : {1u, 2u, 3u}) {
        Geometry geometry{"sphere"};
        make_sphere(geometry, Sphere_normals::uniform);
        const GEO::index_t                  vertex     = 30;
        const std::span<const GEO::index_t> corners    = geometry.get_vertex_corners(vertex);
        const Mesh_attributes&              attributes = geometry.get_attributes();
        ASSERT_EQ(corners.size(), 4u);
        std::array<float, 4> before{};
        for (std::size_t i = 0; i < tilted_count; ++i) {
            tilt(geometry, corners[i], (i < 2) ? 0.4f : 0.7f); // the first two share one normal
        }
        for (std::size_t i = 0; i < 4; ++i) {
            before[i] = GEO::dot(attributes.corner_normal.get(corners[i]), get_smooth_normal(geometry, vertex));
            EXPECT_EQ(before[i] < 0.99f, i < tilted_count);
        }
        const GEO::index_t neighbor = geometry.get_mesh().facet_corners.vertex(
            geometry.get_mesh().facets.next_corner_around_facet(geometry.get_corner_facet(corners[0]), corners[0])
        );
        // Moving a neighbor changes some facets of the vertex only, moving the vertex all of them.
        carry(geometry, {neighbor}, GEO::vec3f{0.1f, 0.2f, 0.1f});
        carry(geometry, {vertex},   GEO::vec3f{0.2f, 0.1f, -0.1f});
        const GEO::vec3f smooth = get_smooth_normal(geometry, vertex);
        for (std::size_t i = 0; i < 4; ++i) {
            EXPECT_NEAR(GEO::dot(attributes.corner_normal.get(corners[i]), smooth), before[i], c_epsilon);
            if (i >= tilted_count) {
                expect_vector(attributes.corner_normal.get(corners[i]), smooth);
            }
        }
        expect_stored_frames_orthonormal(geometry, 1.0f);
    }
}

TEST(Corner_frame, tilted_corner_of_a_flat_vertex_turns_with_the_whole_vertex)
{
    Geometry geometry{"grid"};
    make_grid(geometry, 3);
    const GEO::index_t                  vertex  = 5;
    const std::span<const GEO::index_t> corners = geometry.get_vertex_corners(vertex);
    ASSERT_EQ(corners.size(), 4u);
    tilt(geometry, corners[1], 0.4f);
    const Mesh_attributes& attributes = geometry.get_attributes();
    const float            before     = GEO::dot(attributes.corner_normal.get(corners[1]), unit_y);
    carry(geometry, {vertex + 1}, GEO::vec3f{0.0f, 0.8f, 0.0f});
    const GEO::vec3f smooth = get_smooth_normal(geometry, vertex);
    EXPECT_GT(GEO::length(smooth - unit_y), 0.1f);
    for (const std::size_t i : {0u, 2u, 3u}) {
        expect_vector(attributes.corner_normal.get(corners[i]), smooth);
    }
    EXPECT_NEAR(GEO::dot(attributes.corner_normal.get(corners[1]), smooth), before, c_epsilon);
}

TEST(Corner_frame, tilted_corner_beside_a_hard_edge_turns_with_its_smooth_group)
{
    // Smooth sides, flat top and bottom.
    Geometry geometry{"prism"};
    make_box(geometry, 1);
    Mesh_attributes& attributes = geometry.get_attributes();
    const GEO::Mesh& mesh       = geometry.get_mesh();
    for (const GEO::index_t corner : mesh.facet_corners) {
        const GEO::vec3f position = get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
        const Corner_frame frame  = erhe::geometry::resolve_corner_frame(geometry, corner, Normal_style::corner_normals);
        if (std::abs(frame.normal.y) < 0.5f) {
            erhe::geometry::write_corner_frame(attributes, corner, erhe::geometry::set_normal(frame, GEO::vec3f{position.x, 0.0f, position.z}));
        }
    }
    const GEO::index_t vertex = find_vertex(geometry, GEO::vec3f{1.0f, 1.0f, 1.0f});
    std::vector<GEO::index_t> sides;
    GEO::index_t              top{GEO::NO_INDEX};
    for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
        if (attributes.corner_normal.get(corner).y > 0.5f) {
            top = corner;
        } else {
            sides.push_back(corner);
        }
    }
    ASSERT_EQ(sides.size(), 2u);
    const GEO::vec3f shared = attributes.corner_normal.get(sides[1]);
    tilt(geometry, sides[0], 0.4f);
    const float before = GEO::dot(attributes.corner_normal.get(sides[0]), shared);
    carry(geometry, {vertex}, GEO::vec3f{0.6f, 0.4f, 0.1f});
    const GEO::vec3f side_normal = GEO::normalize(get_unit_facet_normal(geometry, sides[0]) + get_unit_facet_normal(geometry, sides[1]));
    expect_vector(attributes.corner_normal.get(top),      get_unit_facet_normal(geometry, top));
    expect_vector(attributes.corner_normal.get(sides[1]), side_normal);
    EXPECT_NEAR(GEO::dot(attributes.corner_normal.get(sides[0]), side_normal), before, c_epsilon);
}

TEST(Corner_frame, weighted_normals_turn_with_the_surface)
{
    Geometry geometry{"sphere"};
    make_sphere(geometry, Sphere_normals::area_weighted);
    const GEO::index_t                  vertex     = 30; // between two rings of unequal area
    const std::span<const GEO::index_t> corners    = geometry.get_vertex_corners(vertex);
    const Mesh_attributes&              attributes = geometry.get_attributes();
    ASSERT_EQ(corners.size(), 4u);
    EXPECT_GT(GEO::length(attributes.corner_normal.get(corners[1]) - get_smooth_normal(geometry, vertex)), 5.0e-3f);
    tilt(geometry, corners[0], 0.5f);
    std::array<float, 4> to_smooth{};
    for (std::size_t i = 0; i < 4; ++i) {
        to_smooth[i] = GEO::dot(attributes.corner_normal.get(corners[i]), get_smooth_normal(geometry, vertex));
    }
    carry(geometry, {vertex}, GEO::vec3f{0.2f, 0.1f, -0.1f});
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_NEAR(GEO::dot(attributes.corner_normal.get(corners[i]), get_smooth_normal(geometry, vertex)), to_smooth[i], c_epsilon);
    }
}

TEST(Corner_frame, steps_do_not_accumulate_and_before_restores)
{
    Geometry geometry{"sphere"};
    make_sphere(geometry, Sphere_normals::uniform);
    Mesh_attributes&   attributes = geometry.get_attributes();
    const GEO::Mesh&   mesh       = geometry.get_mesh();
    const GEO::index_t vertex     = 25;
    const GEO::vec3f   start      = get_pointf(mesh.vertices, vertex);
    std::vector<GEO::vec3f> normals;
    for (const GEO::index_t corner : mesh.facet_corners) {
        normals.push_back(attributes.corner_normal.get(corner));
    }

    Frame_carry frame_carry;
    frame_carry.capture(geometry, std::vector<GEO::index_t>{vertex});
    // Moved facets: 4 around the vertex; affected vertices: the 9 of those facets.
    EXPECT_EQ(frame_carry.get_facets  ().size(), 4u);
    EXPECT_EQ(frame_carry.get_vertices().size(), 9u);
    EXPECT_EQ(frame_carry.get_corners ().size(), 36u);
    for (int step = 1; step <= 50; ++step) {
        set_pointf(geometry.get_mesh().vertices, vertex, start + (0.05f * static_cast<float>(step)) * unit_x);
        frame_carry.update(mesh);
        frame_carry.write(attributes, Frame_carry_state::after);
    }
    const GEO::vec3f stepped = attributes.corner_normal.get(geometry.get_vertex_corners(vertex)[0]);
    EXPECT_GT(GEO::length(stepped - normals[geometry.get_vertex_corners(vertex)[0]]), 0.1f);

    Geometry direct{"sphere"};
    make_sphere(direct, Sphere_normals::uniform);
    carry(direct, {vertex}, (0.05f * 50.0f) * unit_x);
    expect_vector(stepped, direct.get_attributes().corner_normal.get(geometry.get_vertex_corners(vertex)[0]), 0.0f);

    frame_carry.write(attributes, Frame_carry_state::before);
    for (const GEO::index_t corner : mesh.facet_corners) {
        expect_vector(attributes.corner_normal.get(corner), normals[corner], 0.0f);
    }
    // Back at the start position the after state is the before state, to the bit.
    set_pointf(geometry.get_mesh().vertices, vertex, start);
    frame_carry.update(mesh);
    frame_carry.write(attributes, Frame_carry_state::after);
    for (const GEO::index_t corner : mesh.facet_corners) {
        expect_vector(attributes.corner_normal.get(corner), normals[corner], 0.0f);
    }
}

TEST(Corner_frame, mirrored_handedness_is_kept)
{
    Geometry geometry{"sphere"};
    make_sphere(geometry, Sphere_normals::uniform);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const Corner_frame frame = erhe::geometry::resolve_corner_frame(geometry, corner, Normal_style::corner_normals);
        erhe::geometry::write_corner_frame(
            geometry.get_attributes(), corner, Corner_frame{.normal = frame.normal, .tangent = frame.tangent, .handedness = -1.0f}
        );
    }
    tilt(geometry, geometry.get_vertex_corners(25)[2], 0.6f);
    expect_stored_frames_orthonormal(geometry, -1.0f);
    carry(geometry, {25, 26, 40}, GEO::vec3f{0.5f, -0.4f, 0.3f});
    expect_stored_frames_orthonormal(geometry, -1.0f);
}

TEST(Corner_frame, tangents_turn_with_the_surface)
{
    Geometry geometry{"grid"};
    make_grid(geometry, 1);
    // Lift the +X side: a 45 degree turn about Z.
    const Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        erhe::geometry::write_corner_frame(geometry.get_attributes(), corner, Corner_frame{.normal = unit_y, .tangent = unit_x, .handedness = 1.0f});
    }
    carry(geometry, {1, 3}, unit_y);
    const float h = std::sqrt(0.5f);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_vector(attributes.corner_normal.get(corner),       GEO::vec3f{-h, h, 0.0f});
        expect_vector(xyz(attributes.corner_tangent.get(corner)), GEO::vec3f{ h, h, 0.0f});
        expect_vector(attributes.corner_bitangent.get(corner),    -unit_z);
    }
}

using Move = glm::dvec3 (*)(const glm::dvec3&);

const glm::dquat c_skew_turn = glm::angleAxis(2.1, glm::normalize(glm::dvec3{0.3, -0.7, 0.5}));

[[nodiscard]] auto turn(const glm::dquat& rotation, const GEO::vec3f& v) -> GEO::vec3f
{
    const glm::dvec3 result = rotation * glm::dvec3{v.x, v.y, v.z};
    return GEO::vec3f{static_cast<float>(result.x), static_cast<float>(result.y), static_cast<float>(result.z)};
}

template <typename F>
void place_vertices(Geometry& geometry, const std::vector<GEO::index_t>& vertices, F&& f)
{
    for (const GEO::index_t vertex : vertices) {
        const GEO::vec3f p = get_pointf(geometry.get_mesh().vertices, vertex);
        const glm::dvec3 q = f(glm::dvec3{p.x, p.y, p.z});
        set_pointf(geometry.get_mesh().vertices, vertex, GEO::vec3f{static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z)});
    }
}

[[nodiscard]] auto get_all_vertices(const Geometry& geometry) -> std::vector<GEO::index_t>
{
    std::vector<GEO::index_t> vertices;
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        vertices.push_back(vertex);
    }
    return vertices;
}

[[nodiscard]] auto get_stored_frames(const Geometry& geometry) -> std::vector<Raw_corner_frame>
{
    std::vector<Raw_corner_frame> frames;
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        frames.push_back(Raw_corner_frame{
            .normal    = geometry.get_attributes().corner_normal   .get(corner),
            .tangent   = geometry.get_attributes().corner_tangent  .get(corner),
            .bitangent = geometry.get_attributes().corner_bitangent.get(corner)
        });
    }
    return frames;
}

void expect_frame(const Geometry& geometry, const GEO::index_t corner, const Raw_corner_frame& before, const glm::dquat& rotation, const float epsilon)
{
    const Mesh_attributes& attributes = geometry.get_attributes();
    expect_vector(attributes.corner_normal.get(corner),       turn(rotation, before.normal), epsilon);
    expect_vector(xyz(attributes.corner_tangent.get(corner)), turn(rotation, xyz(before.tangent)), epsilon);
    expect_vector(attributes.corner_bitangent.get(corner),    turn(rotation, before.bitangent), epsilon);
}

TEST(Corner_frame, a_facet_turned_about_its_normal_takes_its_frames_with_it)
{
    Geometry geometry{"box"};
    make_box(geometry, 1);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        static_cast<void>(erhe::geometry::materialize_corner_frame(geometry, corner, Normal_style::corner_normals));
    }
    std::vector<GEO::index_t> top;
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        if (get_pointf(geometry.get_mesh().vertices, vertex).y > 0.0f) {
            top.push_back(vertex);
        }
    }
    ASSERT_EQ(top.size(), 4u);
    GEO::index_t top_facet = GEO::NO_INDEX;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        if (GEO::normalize(erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), facet)).y > 0.9f) {
            top_facet = facet;
        }
    }
    ASSERT_NE(top_facet, GEO::NO_INDEX);
    tilt(geometry, geometry.get_mesh().facets.corner(top_facet, 0), 0.4f);

    const std::vector<Raw_corner_frame> before = get_stored_frames(geometry);
    Frame_carry                         frame_carry;
    frame_carry.capture(geometry, top);
    // Four steps of the same drag: each is the whole turn from the start.
    double angle = 0.0;
    for (int step = 0; step < 4; ++step) {
        const glm::dquat rotation = glm::angleAxis(0.7853981633974483, glm::dvec3{0.0, 1.0, 0.0});
        place_vertices(geometry, top, [&rotation](const glm::dvec3& p) { return rotation * p; });
        angle += 0.7853981633974483;
        frame_carry.update(geometry.get_mesh());
        frame_carry.write(geometry.get_attributes(), Frame_carry_state::after);
        for (const GEO::index_t corner : geometry.get_mesh().facets.corners(top_facet)) {
            expect_frame(geometry, corner, before[corner], glm::angleAxis(angle, glm::dvec3{0.0, 1.0, 0.0}), c_epsilon);
        }
    }
    frame_carry.write(geometry.get_attributes(), Frame_carry_state::before);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_frame(geometry, corner, before[corner], glm::dquat{1.0, 0.0, 0.0, 0.0}, 0.0f);
    }
}

TEST(Corner_frame, a_mesh_turned_as_a_whole_takes_its_frames_with_it)
{
    for (const bool is_box : {true, false}) {
        Geometry geometry{"mesh"};
        if (is_box) {
            make_box(geometry, 2);
            for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
                static_cast<void>(erhe::geometry::materialize_corner_frame(geometry, corner, Normal_style::corner_normals));
            }
        } else {
            make_sphere(geometry, Sphere_normals::uniform);
        }
        tilt(geometry, 17, 0.5f);
        const std::vector<Raw_corner_frame> before   = get_stored_frames(geometry);
        const std::vector<GEO::index_t>     vertices = get_all_vertices(geometry);
        Frame_carry                         frame_carry;
        frame_carry.capture(geometry, vertices);
        place_vertices(geometry, vertices, [](const glm::dvec3& p) { return (c_skew_turn * p) + glm::dvec3{3.0, -2.0, 1.0}; });
        frame_carry.update(geometry.get_mesh());
        frame_carry.write(geometry.get_attributes(), Frame_carry_state::after);
        for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
            expect_frame(geometry, corner, before[corner], c_skew_turn, c_epsilon);
        }
    }
}

TEST(Corner_frame, translation_and_uniform_scale_add_no_twist)
{
    const std::array<Move, 2> moves{
        [](const glm::dvec3& p) { return p + glm::dvec3{0.7, -1.3, 2.1}; },
        [](const glm::dvec3& p) { return 1.7 * p; }
    };
    for (const Move move : moves) {
        Geometry geometry{"sphere"};
        make_sphere(geometry, Sphere_normals::uniform);
        const std::vector<Raw_corner_frame> before   = get_stored_frames(geometry);
        const std::vector<GEO::index_t>     vertices = get_all_vertices(geometry);
        Frame_carry                         frame_carry;
        frame_carry.capture(geometry, vertices);
        place_vertices(geometry, vertices, move);
        frame_carry.update(geometry.get_mesh());
        frame_carry.write(geometry.get_attributes(), Frame_carry_state::after);
        for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
            expect_frame(geometry, corner, before[corner], glm::dquat{1.0, 0.0, 0.0, 0.0}, 1.0e-6f);
        }
    }
}

TEST(Corner_frame, changed_before_values_restore_exactly)
{
    Geometry geometry{"sphere"};
    make_sphere(geometry, Sphere_normals::uniform);
    Mesh_attributes& attributes = geometry.get_attributes();
    attributes.vertex_normal_smooth.unset(25);
    const std::vector<Raw_corner_frame> before = get_stored_frames(geometry);
    const std::vector<GEO::index_t>     vertices{25, 26};
    Frame_carry                         frame_carry;
    frame_carry.capture(geometry, vertices);
    move_vertex(geometry, 25, GEO::vec3f{0.3f, 0.4f, -0.2f});
    frame_carry.update(geometry.get_mesh());
    frame_carry.write(attributes, Frame_carry_state::after);
    EXPECT_TRUE(attributes.vertex_normal_smooth.has(25));

    erhe::geometry::Stored_frame_values values;
    frame_carry.get_changed_before_values(values);
    EXPECT_GT(values.get_byte_count(), 0u);
    values.restore(attributes);
    EXPECT_FALSE(attributes.vertex_normal_smooth.has(25));
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_frame(geometry, corner, before[corner], glm::dquat{1.0, 0.0, 0.0, 0.0}, 0.0f);
    }
    values.clear();
    EXPECT_EQ(values.get_byte_count(), 0u);
}

TEST(Corner_frame, degenerate_and_inverted_facets)
{
    Geometry geometry{"grid"};
    make_grid(geometry, 1);
    Mesh_attributes& attributes = geometry.get_attributes();
    erhe::geometry::compute_facet_normals(geometry.get_mesh(), attributes);
    const std::vector<GEO::index_t> side{1, 3};

    // Collapsed: no surface direction, everything keeps its value.
    carry(geometry, side, -unit_x);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_vector(attributes.corner_normal.get(corner), unit_y, 0.0f);
    }
    expect_vector(attributes.facet_normal        .get(0), unit_y, 0.0f);
    expect_vector(attributes.vertex_normal_smooth.get(0), unit_y, 0.0f);

    // Opened again from the collapsed state, standing up: the arc starts at the stored normal.
    carry(geometry, side, unit_y);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_vector(attributes.corner_normal.get(corner), -unit_x);
    }
    expect_vector(attributes.facet_normal.get(0), -unit_x);
    expect_stored_frames_orthonormal(geometry, 1.0f);

    // Turned inside out: a half turn.
    carry(geometry, side, -2.0f * unit_y);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        expect_vector(attributes.corner_normal.get(corner), unit_x);
    }
    expect_stored_frames_orthonormal(geometry, 1.0f);
}

TEST(Corner_frame, a_degenerate_facet_does_not_soften_a_hard_edge)
{
    // Two quads in the XZ plane, the second collapsed onto the shared edge with a hard normal of its own.
    Geometry geometry{"grid"};
    make_grid(geometry, 2);
    Mesh_attributes& attributes = geometry.get_attributes();
    for (const GEO::index_t vertex : {2u, 5u, 8u}) {
        move_vertex(geometry, vertex, -unit_x);
    }
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const GEO::index_t facet = geometry.get_corner_facet(corner);
        if ((facet == 1) || (facet == 3)) {
            attributes.corner_normal.set(corner, unit_x);
        }
    }
    carry(geometry, {2, 5, 8}, -unit_y);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        const GEO::index_t facet = geometry.get_corner_facet(corner);
        expect_vector(attributes.corner_normal.get(corner), ((facet == 1) || (facet == 3)) ? unit_x : unit_y);
    }
}

TEST(Corner_frame, attributes_the_mesh_does_not_carry_stay_absent)
{
    Geometry geometry{"box"};
    erhe::geometry::shapes::make_box(geometry.get_mesh(), 1.0f);
    geometry.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    Mesh_attributes& attributes = geometry.get_attributes();
    attributes.corner_normal .clear();
    attributes.corner_tangent.clear();
    attributes.facet_normal  .clear();
    attributes.vertex_normal .clear();
    attributes.vertex_normal_smooth.clear();
    attributes.corner_tangent.set(0, GEO::vec4f{erhe::geometry::resolve_corner_frame(geometry, 0, Normal_style::corner_normals).tangent, 1.0f});
    attributes.vertex_normal .set(6, GEO::normalize(GEO::vec3f{1.0f, 3.0f, 2.0f})); // hand-set, not the smooth normal
    const float before = GEO::dot(attributes.vertex_normal.get(6), get_smooth_normal(geometry, 6));

    Frame_carry frame_carry;
    frame_carry.capture(geometry, std::vector<GEO::index_t>{geometry.get_mesh().facet_corners.vertex(0), 6});
    move_vertex(geometry, geometry.get_mesh().facet_corners.vertex(0), GEO::vec3f{0.3f, 0.2f, -0.4f});
    move_vertex(geometry, 6, GEO::vec3f{0.3f, 0.5f, 0.1f});
    frame_carry.update(geometry.get_mesh());
    frame_carry.write(attributes, Frame_carry_state::after);

    // A tangent without a stored normal follows the normal the corner shows, its facet's.
    EXPECT_NEAR(GEO::dot(xyz(attributes.corner_tangent.get(0)), get_unit_facet_normal(geometry, 0)), 0.0f, c_epsilon);
    EXPECT_NEAR(GEO::dot(attributes.vertex_normal.get(6), get_smooth_normal(geometry, 6)), before, c_epsilon);
    for (const GEO::index_t corner : geometry.get_mesh().facet_corners) {
        EXPECT_FALSE(attributes.corner_normal.has(corner));
        EXPECT_EQ(attributes.corner_tangent.has(corner), corner == 0);
    }
    EXPECT_FALSE(attributes.facet_normal .has(geometry.get_corner_facet(0)));
    EXPECT_FALSE(attributes.vertex_normal.has(geometry.get_mesh().facet_corners.vertex(0)));
    EXPECT_TRUE (attributes.vertex_normal_smooth.has(6));
    frame_carry.write(attributes, Frame_carry_state::before);
    EXPECT_FALSE(attributes.vertex_normal_smooth.has(6));
}
