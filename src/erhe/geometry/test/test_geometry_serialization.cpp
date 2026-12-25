// Bit-exact Geometry <-> Geometry_flat_data round-trip
// (doc/editor/gltf_scene_roundtrip.md phase 2). The flat form is what the
// glTF exporter maps onto accessors + the ERHE_geometry extension; the
// round-trip must preserve every geogram attribute byte-exact (attribute
// bytes are compared with memcmp, satisfying the hexfloat discipline).

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_geometry/operation/generate_frame_field_tangents.hpp"
#include "erhe_geometry/operation/lattice_deform.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"
#include "erhe_geometry/shapes/regular_polyhedron.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

namespace {

using erhe::geometry::Geometry;
using erhe::geometry::Geometry_attribute_record;
using erhe::geometry::Geometry_flat_data;

constexpr uint64_t k_process_flags =
    Geometry::process_flag_connect                       |
    Geometry::process_flag_build_edges                   |
    Geometry::process_flag_compute_facet_centroids       |
    Geometry::process_flag_compute_smooth_vertex_normals |
    Geometry::process_flag_generate_facet_texture_coordinates;

[[nodiscard]] auto make_processed_torus() -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("torus");
    erhe::geometry::shapes::make_torus(geometry->get_mesh(), 1.0f, 0.25f, 12, 8);
    geometry->process({.flags = k_process_flags});
    return geometry;
}

[[nodiscard]] auto find_record(
    const Geometry_flat_data& data,
    const std::string&        element,
    const std::string&        name
) -> const Geometry_attribute_record*
{
    for (const Geometry_attribute_record& record : data.attributes) {
        if ((record.element == element) && (record.name == name)) {
            return &record;
        }
    }
    return nullptr;
}

void expect_flat_data_equal(const Geometry_flat_data& lhs, const Geometry_flat_data& rhs)
{
    EXPECT_EQ(lhs.vertex_count, rhs.vertex_count);
    EXPECT_EQ(lhs.facet_count,  rhs.facet_count);
    EXPECT_EQ(lhs.corner_count, rhs.corner_count);
    EXPECT_EQ(lhs.edge_count,   rhs.edge_count);

    ASSERT_EQ(lhs.positions.size(), rhs.positions.size());
    EXPECT_EQ(0, std::memcmp(lhs.positions.data(), rhs.positions.data(), lhs.positions.size() * sizeof(float)));

    EXPECT_EQ(lhs.triangle_indices,     rhs.triangle_indices);
    EXPECT_EQ(lhs.facet_vertex_counts,  rhs.facet_vertex_counts);
    EXPECT_EQ(lhs.facet_vertex_indices, rhs.facet_vertex_indices);
    EXPECT_EQ(lhs.edge_vertex_indices,  rhs.edge_vertex_indices);

    ASSERT_EQ(lhs.attributes.size(), rhs.attributes.size());
    for (const Geometry_attribute_record& lhs_record : lhs.attributes) {
        const Geometry_attribute_record* rhs_record = find_record(rhs, lhs_record.element, lhs_record.name);
        ASSERT_NE(rhs_record, nullptr) << "missing attribute " << lhs_record.element << "/" << lhs_record.name;
        EXPECT_EQ(lhs_record.element_type, rhs_record->element_type) << lhs_record.element << "/" << lhs_record.name;
        EXPECT_EQ(lhs_record.element_size, rhs_record->element_size) << lhs_record.element << "/" << lhs_record.name;
        EXPECT_EQ(lhs_record.dimension,    rhs_record->dimension)    << lhs_record.element << "/" << lhs_record.name;
        EXPECT_EQ(lhs_record.item_count,   rhs_record->item_count)   << lhs_record.element << "/" << lhs_record.name;
        ASSERT_EQ(lhs_record.bytes.size(), rhs_record->bytes.size()) << lhs_record.element << "/" << lhs_record.name;
        EXPECT_EQ(0, std::memcmp(lhs_record.bytes.data(), rhs_record->bytes.data(), lhs_record.bytes.size()))
            << "attribute bytes differ: " << lhs_record.element << "/" << lhs_record.name;
    }
}

} // anonymous namespace

TEST(GeometrySerialization, TorusRoundTripIsBitExact)
{
    std::unique_ptr<Geometry> torus = make_processed_torus();
    const Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*torus);

    // The processed torus must exercise all element kinds.
    EXPECT_GT(flat.vertex_count, 0u);
    EXPECT_GT(flat.facet_count,  0u);
    EXPECT_GT(flat.corner_count, 0u);
    EXPECT_GT(flat.edge_count,   0u);
    EXPECT_EQ(flat.facet_vertex_counts.size(),  flat.facet_count);
    EXPECT_EQ(flat.facet_vertex_indices.size(), flat.corner_count);
    // Quads fan into two triangles each.
    EXPECT_EQ(flat.triangle_indices.size(), flat.facet_count * 2 * 3);
    // process() populated attributes on multiple elements (the store names
    // are the per-element-manager descriptor names, see geometry.hpp c_*).
    EXPECT_NE(find_record(flat, "vertex", "normal_smooth"), nullptr);
    EXPECT_NE(find_record(flat, "facet",  "centroid"),      nullptr);
    EXPECT_NE(find_record(flat, "corner", "texcoord_0"),    nullptr);

    Geometry restored{"torus_restored"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(flat, restored));

    const GEO::Mesh& mesh = restored.get_mesh();
    EXPECT_EQ(mesh.vertices.nb(),      flat.vertex_count);
    EXPECT_EQ(mesh.facets.nb(),        flat.facet_count);
    EXPECT_EQ(mesh.facet_corners.nb(), flat.corner_count);
    EXPECT_EQ(mesh.edges.nb(),         flat.edge_count);

    const Geometry_flat_data flat_again = erhe::geometry::geometry_to_flat_data(restored);
    expect_flat_data_equal(flat, flat_again);
}

TEST(GeometrySerialization, CubeRoundTripIsBitExact)
{
    std::unique_ptr<Geometry> cube = std::make_unique<Geometry>("cube");
    erhe::geometry::shapes::make_cube(cube->get_mesh(), 1.0f);
    cube->process({.flags = k_process_flags});

    const Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*cube);
    Geometry restored{"cube_restored"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(flat, restored));
    const Geometry_flat_data flat_again = erhe::geometry::geometry_to_flat_data(restored);
    expect_flat_data_equal(flat, flat_again);
}

TEST(GeometrySerialization, InconsistentDataIsRejected)
{
    std::unique_ptr<Geometry> torus = make_processed_torus();
    Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*torus);

    {
        Geometry_flat_data broken = flat;
        broken.facet_vertex_counts.pop_back(); // facet count mismatch
        Geometry restored{"broken"};
        EXPECT_FALSE(erhe::geometry::geometry_from_flat_data(broken, restored));
    }
    {
        Geometry_flat_data broken = flat;
        broken.facet_vertex_indices[0] = static_cast<uint32_t>(broken.vertex_count); // out of range
        Geometry restored{"broken"};
        EXPECT_FALSE(erhe::geometry::geometry_from_flat_data(broken, restored));
    }
    {
        Geometry_flat_data broken = flat;
        if (!broken.attributes.empty()) {
            broken.attributes[0].bytes.pop_back(); // byte size mismatch
            Geometry restored{"broken"};
            EXPECT_FALSE(erhe::geometry::geometry_from_flat_data(broken, restored));
        }
    }
}

namespace {

[[nodiscard]] auto find_record_index(const Geometry_flat_data& data, const std::string& element, const std::string& name) -> std::size_t
{
    for (std::size_t i = 0; i < data.attributes.size(); ++i) {
        if ((data.attributes[i].element == element) && (data.attributes[i].name == name)) {
            return i;
        }
    }
    return data.attributes.size();
}

void expect_refused(const Geometry_flat_data& broken, const char* const what)
{
    // The geometry keeps what it had.
    const std::unique_ptr<Geometry> geometry = make_processed_torus();
    const Geometry_flat_data        before   = erhe::geometry::geometry_to_flat_data(*geometry);
    EXPECT_FALSE(erhe::geometry::geometry_from_flat_data(broken, *geometry)) << what;
    expect_flat_data_equal(before, erhe::geometry::geometry_to_flat_data(*geometry));
}

} // anonymous namespace

TEST(GeometrySerialization, ElementsThatAreNoMeshAreRefused)
{
    const Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*make_processed_torus());

    for (const float value : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()}) {
        Geometry_flat_data broken = flat;
        broken.positions[4] = value;
        expect_refused(broken, "position");
    }
    {
        Geometry_flat_data broken = flat;
        broken.facet_vertex_counts[0] = 0xffffffffu;
        expect_refused(broken, "corner count");
    }
    {
        Geometry_flat_data broken = flat;
        broken.vertex_count += (std::numeric_limits<std::size_t>::max() / 3) + 1; // the product with 3 wraps
        expect_refused(broken, "vertex count");
    }
}

TEST(GeometrySerialization, AttributesOfAnotherKindAreRefused)
{
    const Geometry_flat_data flat   = erhe::geometry::geometry_to_flat_data(*make_processed_torus());
    const std::size_t        smooth = find_record_index(flat, "vertex", "normal_smooth");
    ASSERT_LT(smooth, flat.attributes.size());
    const std::size_t item_count = flat.vertex_count;

    const auto expect_record_refused = [&flat, smooth](const Geometry_attribute_record& record, const char* const what) {
        Geometry_flat_data broken = flat;
        broken.attributes[smooth] = record;
        expect_refused(broken, what);
    };
    const Geometry_attribute_record good = flat.attributes[smooth];
    {
        Geometry_attribute_record record = good;
        record.element_type = "vec4f";
        record.element_size = 16;
        record.bytes.resize(item_count * 16);
        expect_record_refused(record, "type");
    }
    {
        Geometry_attribute_record record = good;
        record.dimension = 2;
        record.bytes.resize(item_count * 2 * 12);
        expect_record_refused(record, "dimension");
    }
    {
        Geometry_attribute_record record = good;
        record.dimension = 0;
        record.bytes.clear();
        expect_record_refused(record, "no dimension");
    }
    {
        Geometry_attribute_record record = good;
        record.name         = "present_normal_smooth";
        record.element_type = "float";
        record.element_size = 4;
        record.bytes.resize(item_count * 4);
        expect_record_refused(record, "type of a presence flag");
    }
    {
        Geometry_attribute_record record = good;
        record.item_count = item_count - 1;
        record.bytes.resize((item_count - 1) * 12);
        expect_record_refused(record, "item count");
    }
    {
        Geometry_attribute_record record = good;
        record.element_size = 4;
        record.dimension    = 3; // the same number of bytes
        expect_record_refused(record, "element size");
    }
    {
        Geometry_attribute_record record = good;
        record.name = "point_fp32";
        expect_record_refused(record, "name of the positions");
    }
    {
        Geometry_flat_data broken = flat;
        broken.attributes.push_back(good);
        expect_refused(broken, "attribute there twice");
    }
}

TEST(GeometrySerialization, AttributesOfOtherNamesAndTypesAreAccepted)
{
    Geometry_flat_data flat = erhe::geometry::geometry_to_flat_data(*make_processed_torus());
    Geometry_attribute_record own{};
    own.name         = "a_name_of_its_own";
    own.element      = "facet";
    own.element_type = "float";
    own.element_size = 4;
    own.dimension    = 5;
    own.item_count   = flat.facet_count;
    own.bytes.resize(flat.facet_count * 5 * 4);
    flat.attributes.push_back(own);
    Geometry restored{"restored"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(flat, restored));
    expect_flat_data_equal(flat, erhe::geometry::geometry_to_flat_data(restored));

    // An element or a type this program does not know: the attribute is skipped, whatever it holds, and the rest is read.
    Geometry_attribute_record unknown_type    = own;
    Geometry_attribute_record unknown_element = own;
    unknown_type.element_type = "a_type_of_the_future";
    unknown_type.item_count   = 1;
    unknown_element.element   = "cell";
    flat.attributes.pop_back();
    Geometry_flat_data newer = flat;
    newer.attributes.push_back(unknown_type);
    newer.attributes.push_back(unknown_type);
    newer.attributes.push_back(unknown_element);
    Geometry without{"without"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(newer, without));
    expect_flat_data_equal(flat, erhe::geometry::geometry_to_flat_data(without));
}

namespace {

// Two quads side by side: 3-2-5
//                         0-1-4
[[nodiscard]] auto make_two_quads() -> Geometry_flat_data
{
    Geometry_flat_data data;
    data.vertex_count         = 6;
    data.facet_count          = 2;
    data.corner_count         = 8;
    data.positions            = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 2.0f, 0.0f, 0.0f, 2.0f, 1.0f, 0.0f};
    data.facet_vertex_counts  = {4, 4};
    data.facet_vertex_indices = {0, 1, 2, 3, 1, 4, 5, 2};
    return data;
}

void add_numbers(Geometry_flat_data& data, const char* const element, const std::size_t count)
{
    std::vector<int32_t> numbers(count);
    std::iota(numbers.begin(), numbers.end(), 0);
    Geometry_attribute_record record{};
    record.name         = "number";
    record.element      = element;
    record.element_type = "int";
    record.element_size = 4;
    record.dimension    = 1;
    record.item_count   = count;
    record.bytes.resize(count * 4);
    std::memcpy(record.bytes.data(), numbers.data(), record.bytes.size());
    data.attributes.push_back(record);
}

[[nodiscard]] auto get_numbers(const Geometry_flat_data& data, const char* const element) -> std::vector<int32_t>
{
    const Geometry_attribute_record* const record = find_record(data, element, "number");
    if (record == nullptr) {
        return {};
    }
    std::vector<int32_t> numbers(record->item_count);
    std::memcpy(numbers.data(), record->bytes.data(), record->bytes.size());
    return numbers;
}

constexpr uint64_t k_edge_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges | Geometry::process_flag_compute_smooth_vertex_normals;

} // anonymous namespace

// A square with a square hole: one polygon with a seam 0-4, whose two ends are there twice.
[[nodiscard]] auto make_square_with_hole() -> Geometry_flat_data
{
    Geometry_flat_data data;
    data.vertex_count         = 8;
    data.facet_count          = 1;
    data.corner_count         = 10;
    data.positions            = {
        0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 3.0f, 3.0f, 0.0f, 0.0f, 3.0f, 0.0f,
        1.0f, 1.0f, 0.0f, 1.0f, 2.0f, 0.0f, 2.0f, 2.0f, 0.0f, 2.0f, 1.0f, 0.0f
    };
    data.facet_vertex_counts  = {10};
    data.facet_vertex_indices = {0, 1, 2, 3, 0, 4, 5, 6, 7, 4};
    return data;
}

TEST(GeometrySerialization, FacetThatComesBackToAVertexKeepsItsCorners)
{
    const Geometry_flat_data data = make_square_with_hole();
    Geometry geometry{"square with a hole"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, geometry));
    EXPECT_EQ(erhe::geometry::geometry_to_flat_data(geometry).facet_vertex_indices, data.facet_vertex_indices);
    const GEO::Mesh& mesh = geometry.get_mesh();
    EXPECT_EQ(mesh.facet_corners.adjacent_facet(4), 0u); // the seam joins the facet to itself
    EXPECT_EQ(mesh.facet_corners.adjacent_facet(9), 0u);
    EXPECT_EQ(mesh.facet_corners.adjacent_facet(0), GEO::NO_FACET);

    geometry.process({.flags = k_edge_flags});
    EXPECT_EQ(mesh.edges.nb(), 9u);

    // With its edges it is what a saved scene has.
    const Geometry_flat_data saved = erhe::geometry::geometry_to_flat_data(geometry);
    Geometry                 again{"again"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(saved, again));
    again.update_connectivity();
    EXPECT_TRUE(again.restore_edge_connectivity());
    expect_flat_data_equal(saved, erhe::geometry::geometry_to_flat_data(again));
}

// The operations that connect the facets of the mesh they are given.
TEST(GeometrySerialization, OperationsTakeAFacetThatComesBackToAVertex)
{
    Geometry source{"square with a hole"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(make_square_with_hole(), source));
    {
        Geometry result{"atlas"};
        ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(make_square_with_hole(), result));
        result.get_attributes().unbind();
        erhe::geometry::operation::generate_mesh_atlas_texture_coordinates(
            result.get_mesh(), result.get_attributes(), 0, 45.0, erhe::geometry::operation::Atlas_parameterizer::per_facet, erhe::geometry::operation::Atlas_packer::none
        );
        EXPECT_TRUE(result.get_attributes().corner_texcoord(0).has(9));
    }
    {
        Geometry result{"tangents"};
        erhe::geometry::operation::generate_frame_field_tangents(source, result);
        EXPECT_EQ(result.get_mesh().facets.nb(), 1u);
    }
    {
        Geometry result{"remesh"};
        erhe::geometry::operation::remesh(source, result, 100, 0.0, true);
        EXPECT_GT(result.get_mesh().facets.nb(), 0u);
    }
}

TEST(GeometrySerialization, SanitizeKeepsAFacetThatComesBackToAVertex)
{
    Geometry geometry{"square with a hole"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(make_square_with_hole(), geometry));
    EXPECT_EQ(geometry.validate(), std::string{});
    EXPECT_TRUE(geometry.sanitize().empty());
    ASSERT_EQ(geometry.get_mesh().facets.nb(), 1u);
    EXPECT_EQ(geometry.get_mesh().facets.nb_corners(0), 10u);

    // A quad with a vertex at two corners in a row goes.
    const GEO::index_t quad = geometry.get_mesh().facets.create_quads(1);
    const std::array<GEO::index_t, 4> vertices{4, 5, 5, 6};
    for (GEO::index_t i = 0; i < 4; ++i) {
        geometry.get_mesh().facets.set_vertex(quad, i, vertices[i]);
    }
    EXPECT_NE(geometry.validate(), std::string{});
    EXPECT_EQ(geometry.sanitize().size(), 1u);
    ASSERT_EQ(geometry.get_mesh().facets.nb(), 1u);
    EXPECT_EQ(geometry.get_mesh().facets.nb_corners(0), 10u);
    EXPECT_EQ(geometry.validate(), std::string{});
}

TEST(GeometrySerialization, AnOperationKeepsAFacetThatComesBackToAVertex)
{
    Geometry source{"square with a hole"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(make_square_with_hole(), source));
    source.process({.flags = k_edge_flags});

    // The lattice moves the vertices and copies the facets.
    erhe::geometry::operation::Lattice_deform_parameters parameters{.cage_min = glm::vec3{-1.0f}, .cage_max = glm::vec3{4.0f}};
    parameters.control_point_offsets.assign(erhe::geometry::operation::lattice_control_point_count(parameters.divisions), glm::vec3{0.0f, 0.0f, 1.0f});
    Geometry moved{"lattice"};
    erhe::geometry::operation::lattice_deform(source, moved, parameters);
    ASSERT_EQ(moved.get_mesh().facets.nb(), 1u);
    EXPECT_EQ(moved.get_mesh().facets.nb_corners(0), 10u);
    EXPECT_EQ(moved.get_mesh().edges.nb(), 9u);

    // One quad for each corner.
    Geometry subdivided{"subdivision"};
    erhe::geometry::operation::catmull_clark_subdivision(source, subdivided, nullptr, nullptr, k_edge_flags, k_edge_flags);
    EXPECT_EQ(subdivided.get_mesh().facets.nb(), 10u);
    EXPECT_EQ(subdivided.validate(), std::string{});
}

TEST(GeometrySerialization, ConnectFacetsConnectsAsGeogramDoes)
{
    // The facet that comes back to a vertex makes connect_facets() take its own way; the torus beside it must not notice.
    Geometry_flat_data       data      = erhe::geometry::geometry_to_flat_data(*make_processed_torus());
    const std::size_t        corners   = data.corner_count;
    const uint32_t           base      = static_cast<uint32_t>(data.vertex_count);
    data.attributes.clear();
    data.edge_vertex_indices.clear();
    data.edge_count = 0;
    Geometry torus{"torus"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, torus));

    data.vertex_count += 5;
    data.positions.insert(data.positions.end(), {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, -1.0f, 0.0f, 0.0f, -1.0f, -1.0f, 0.0f});
    data.facet_vertex_counts.push_back(6);
    data.facet_vertex_indices.insert(data.facet_vertex_indices.end(), {base, base + 1, base + 2, base, base + 3, base + 4});
    data.facet_count  += 1;
    data.corner_count += 6;
    Geometry both{"both"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, both));
    ASSERT_EQ(both.get_mesh().facet_corners.nb(), corners + 6);
    for (GEO::index_t corner = 0; corner < corners; ++corner) {
        ASSERT_NE(torus.get_mesh().facet_corners.adjacent_facet(corner), GEO::NO_FACET);
        ASSERT_EQ(both.get_mesh().facet_corners.adjacent_facet(corner), torus.get_mesh().facet_corners.adjacent_facet(corner));
    }
}

TEST(GeometrySerialization, RepeatedCornerIsLeftOutWithItsAttributes)
{
    class Case
    {
    public:
        std::vector<uint32_t> indices;
        std::vector<uint32_t> expected_counts;
        std::vector<uint32_t> expected_indices;
        std::vector<int32_t>  expected_corners;
        std::vector<int32_t>  expected_facets;
    };
    for (const Case& test_case : {
        Case{{0, 1, 1, 3, 1, 4, 5, 2}, {3, 4}, {0, 1, 3, 1, 4, 5, 2}, {0, 1, 3, 4, 5, 6, 7}, {0, 1}}, // after its first
        Case{{0, 1, 2, 0, 1, 4, 5, 2}, {3, 4}, {0, 1, 2, 1, 4, 5, 2}, {0, 1, 2, 4, 5, 6, 7}, {0, 1}}, // over the end
        Case{{0, 1, 1, 0, 1, 4, 5, 2}, {4},    {1, 4, 5, 2},          {4, 5, 6, 7},          {1}},    // a line
        Case{{0, 0, 0, 0, 1, 4, 5, 2}, {4},    {1, 4, 5, 2},          {4, 5, 6, 7},          {1}}     // a point
    }) {
        Geometry_flat_data data = make_two_quads();
        data.facet_vertex_indices = test_case.indices;
        add_numbers(data, "vertex", 6);
        add_numbers(data, "facet",  2);
        add_numbers(data, "corner", 8);
        Geometry geometry{"repaired"};
        ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, geometry));
        const Geometry_flat_data result = erhe::geometry::geometry_to_flat_data(geometry);
        EXPECT_EQ(result.vertex_count,           6u);
        EXPECT_EQ(result.facet_vertex_counts,    test_case.expected_counts);
        EXPECT_EQ(result.facet_vertex_indices,   test_case.expected_indices);
        EXPECT_EQ(get_numbers(result, "corner"), test_case.expected_corners);
        EXPECT_EQ(get_numbers(result, "facet"),  test_case.expected_facets);
        EXPECT_EQ(get_numbers(result, "vertex"), (std::vector<int32_t>{0, 1, 2, 3, 4, 5}));
        geometry.process({.flags = k_edge_flags}); // needs edges with two ends
        EXPECT_GE(geometry.get_mesh().edges.nb(), 4u);
    }

    // No facet is left: there is no geometry.
    Geometry_flat_data data = make_two_quads();
    data.facet_vertex_indices = {0, 1, 1, 0, 4, 4, 5, 5};
    Geometry geometry{"nothing"};
    EXPECT_FALSE(erhe::geometry::geometry_from_flat_data(data, geometry));
}

TEST(GeometrySerialization, EdgeWithOneVertexIsLeftOut)
{
    Geometry geometry{"two quads"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(make_two_quads(), geometry));
    geometry.process({.flags = k_edge_flags});
    const Geometry_flat_data good = erhe::geometry::geometry_to_flat_data(geometry);
    ASSERT_EQ(good.edge_count, 7u);

    Geometry_flat_data data = good;
    data.edge_vertex_indices.insert(data.edge_vertex_indices.begin(), {3, 3});
    data.edge_count = 8;
    for (Geometry_attribute_record& record : data.attributes) {
        if (record.element == "edge") {
            record.bytes.insert(record.bytes.begin(), record.dimension * record.element_size, std::byte{0});
            record.item_count = 8;
        }
    }
    add_numbers(data, "edge", 8);
    Geometry repaired{"repaired"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, repaired));
    repaired.update_connectivity();
    EXPECT_TRUE(repaired.restore_edge_connectivity());
    Geometry_flat_data result = erhe::geometry::geometry_to_flat_data(repaired);
    EXPECT_EQ(get_numbers(result, "edge"), (std::vector<int32_t>{1, 2, 3, 4, 5, 6, 7}));
    std::erase_if(result.attributes, [](const Geometry_attribute_record& record) -> bool { return record.name == "number"; });
    expect_flat_data_equal(good, result);
}
