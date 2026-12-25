// Bit-exact Geometry <-> Geometry_flat_data round-trip
// (doc/editor/gltf_scene_roundtrip.md phase 2). The flat form is what the
// glTF exporter maps onto accessors + the ERHE_geometry extension; the
// round-trip must preserve every geogram attribute byte-exact (attribute
// bytes are compared with memcmp, satisfying the hexfloat discipline).

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_geometry/shapes/regular_polyhedron.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <string>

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
        broken.facet_vertex_indices[1] = broken.facet_vertex_indices[0];
        expect_refused(broken, "repeated corner");
    }
    {
        Geometry_flat_data broken = flat;
        broken.facet_vertex_indices[3] = broken.facet_vertex_indices[0]; // the last corner of a quad and its first
        expect_refused(broken, "repeated corner at the end");
    }
    {
        Geometry_flat_data broken = flat;
        broken.facet_vertex_indices[2] = broken.facet_vertex_indices[0]; // opposite corners of a quad
        expect_refused(broken, "repeated corner across");
    }
    {
        Geometry_flat_data broken = flat;
        broken.edge_vertex_indices[1] = broken.edge_vertex_indices[0];
        expect_refused(broken, "edge without length");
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
        record.element = "face";
        expect_record_refused(record, "element");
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

    // A type this program does not know: the attribute is skipped, the rest is read.
    flat.attributes.back().element_type = "a_type_of_the_future";
    Geometry without{"without"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(flat, without));
    flat.attributes.pop_back();
    expect_flat_data_equal(flat, erhe::geometry::geometry_to_flat_data(without));
}
