#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geometry_serialization.hpp"
#include "erhe_geometry/operation/bake_transform.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/bridge_loops.hpp"
#include "erhe_geometry/operation/clip_tile_tree.hpp"
#include "erhe_geometry/operation/connect_vertices.hpp"
#include "erhe_geometry/operation/conway/ambo.hpp"
#include "erhe_geometry/operation/conway/chamfer3.hpp"
#include "erhe_geometry/operation/conway/dual.hpp"
#include "erhe_geometry/operation/conway/gyro.hpp"
#include "erhe_geometry/operation/conway/join.hpp"
#include "erhe_geometry/operation/conway/kis.hpp"
#include "erhe_geometry/operation/conway/meta.hpp"
#include "erhe_geometry/operation/conway/subdivide.hpp"
#include "erhe_geometry/operation/conway/truncate.hpp"
#include "erhe_geometry/operation/csg/difference.hpp"
#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/csg/union.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/fill.hpp"
#include "erhe_geometry/operation/flip_facets.hpp"
#include "erhe_geometry/operation/generate_frame_field_tangents.hpp"
#include "erhe_geometry/operation/generate_tangents.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/operation/knife_cut.hpp"
#include "erhe_geometry/operation/lattice_deform.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_geometry/operation/merge_faces.hpp"
#include "erhe_geometry/operation/merge_vertices.hpp"
#include "erhe_geometry/operation/mirror.hpp"
#include "erhe_geometry/operation/normalize.hpp"
#include "erhe_geometry/operation/project_texcoords.hpp"
#include "erhe_geometry/operation/remesh.hpp"
#include "erhe_geometry/operation/repair.hpp"
#include "erhe_geometry/operation/reverse.hpp"
#include "erhe_geometry/operation/smooth_normals.hpp"
#include "erhe_geometry/operation/split_components.hpp"
#include "erhe_geometry/operation/subdivide_edges.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"
#include "erhe_geometry/operation/subdivision/sqrt3_subdivision.hpp"
#include "erhe_geometry/operation/triangulate.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_surface_intersection.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using erhe::geometry::Facet_tag_names;
using erhe::geometry::Geometry;
using erhe::geometry::operation::Boolean_mode;
using erhe::geometry::operation::Geometry_component_selection;

namespace op = erhe::geometry::operation;

namespace {

using Names     = std::set<std::string>;
using Edge_set  = std::set<std::pair<GEO::index_t, GEO::index_t>>;
using Operation = std::function<void(const Geometry&, Geometry&)>;

constexpr uint64_t edge_flags         = Geometry::process_flag_connect | Geometry::process_flag_build_edges;
constexpr uint64_t full_process_flags = op::Geometry_operation::default_post_process_flags;

enum class Tagging : unsigned int { none = 0, sides };

[[nodiscard]] auto make_box(const GEO::vec3f lo, const GEO::vec3f hi, const Tagging tagging, const char* const extra = nullptr) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("box");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
    if (tagging == Tagging::sides) {
        erhe::geometry::shapes::tag_box_sides(*geometry);
    }
    if (extra != nullptr) {
        static_cast<void>(geometry->add_facet_tag({.end = geometry->get_mesh().facets.nb()}, extra));
    }
    geometry->process({.flags = edge_flags});
    return geometry;
}

[[nodiscard]] auto make_cube(const Tagging tagging = Tagging::sides) -> std::unique_ptr<Geometry>
{
    return make_box({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}, tagging);
}

[[nodiscard]] auto get_names(const Geometry& geometry, const GEO::index_t facet) -> Names
{
    Names                              names;
    const std::span<const uint64_t>    tags      = geometry.get_facet_tags();
    const std::span<const std::string> all_names = geometry.get_facet_tag_names().get_names();
    for (std::size_t i = 0; (i < all_names.size()) && !tags.empty(); ++i) {
        if ((tags[facet] & (uint64_t{1} << i)) != 0) {
            names.insert(all_names[i]);
        }
    }
    return names;
}

[[nodiscard]] auto count_facets(const Geometry& geometry, const char* const name) -> std::size_t
{
    std::size_t count = 0;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        count += get_names(geometry, facet).contains(name) ? 1 : 0;
    }
    return count;
}

[[nodiscard]] auto get_side(const Geometry& geometry, const GEO::index_t facet) -> std::string
{
    const GEO::vec3f n = GEO::normalize(erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), facet));
    if (n.x >  0.99f) { return "right";  }
    if (n.x < -0.99f) { return "left";   }
    if (n.y >  0.99f) { return "top";    }
    if (n.y < -0.99f) { return "bottom"; }
    if (n.z >  0.99f) { return "front";  }
    if (n.z < -0.99f) { return "back";   }
    return {};
}

// The facets that face as a side of the box have its tag, and the others `other`.
void expect_sides(const Geometry& geometry, const Names& other, const std::string& what)
{
    ASSERT_GT(geometry.get_mesh().facets.nb(), 0u) << what;
    ASSERT_TRUE(geometry.has_facet_tags()) << what;
    std::set<std::string> seen;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        const std::string side = get_side(geometry, facet);
        seen.insert(side);
        EXPECT_EQ(get_names(geometry, facet), side.empty() ? other : Names{side}) << what << " facet " << facet;
    }
    EXPECT_EQ(seen.size(), other.empty() ? 6u : 7u) << what;
}

[[nodiscard]] auto get_content(const Geometry& geometry) -> std::vector<float>
{
    const GEO::Mesh&   mesh = geometry.get_mesh();
    std::vector<float> content;
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        content.insert(content.end(), {p.x, p.y, p.z});
    }
    for (const GEO::index_t facet : mesh.facets) {
        content.push_back(static_cast<float>(mesh.facets.nb_vertices(facet)));
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            content.push_back(static_cast<float>(mesh.facet_corners.vertex(corner)));
        }
    }
    return content;
}

[[nodiscard]] auto get_all_edges(const Geometry& geometry) -> Edge_set
{
    Edge_set edges;
    for (const GEO::index_t edge : geometry.get_mesh().edges) {
        edges.emplace(geometry.get_mesh().edges.vertex(edge, 0), geometry.get_mesh().edges.vertex(edge, 1));
    }
    return edges;
}

[[nodiscard]] auto find_side(const Geometry& geometry, const char* const side) -> GEO::index_t
{
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        if (get_side(geometry, facet) == side) {
            return facet;
        }
    }
    return GEO::NO_FACET;
}

[[nodiscard]] auto without_facet(const Geometry& source, const char* const side) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> result = std::make_unique<Geometry>("open");
    op::delete_components(source, *result, Geometry_component_selection{.vertices = {}, .facets = {find_side(source, side)}, .edges = {}}, erhe::geometry::Delete_context::only_faces);
    return result;
}

void subdivide_once(const Geometry& source, Geometry& destination)
{
    op::subdivide(source, destination);
}

// Cuts the front of the box in two, from the left to the right edge.
void knife_front(const Geometry& source, Geometry& destination)
{
    op::Knife_view view;
    view.clip_from_mesh.load_zero();
    view.clip_from_mesh(0, 0) = 0.5;
    view.clip_from_mesh(1, 1) = 0.5;
    view.clip_from_mesh(2, 2) = -0.1;
    view.clip_from_mesh(3, 3) = 1.0;
    view.viewport_width       = 1000.0f;
    view.viewport_height      = 1000.0f;
    view.eye_in_mesh          = GEO::vec3f{0.0f, 0.0f, 10.0f};
    view.perspective          = false;
    const GEO::index_t front = find_side(source, "front");
    const GEO::Mesh&   mesh  = source.get_mesh();
    std::vector<op::Knife_point> points;
    for (const GEO::index_t corner : mesh.facets.corners(front)) {
        const GEO::index_t v0 = mesh.facet_corners.vertex(corner);
        const GEO::index_t v1 = mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(front, corner));
        const GEO::vec3f   p  = 0.5f * (erhe::geometry::get_pointf(mesh.vertices, v0) + erhe::geometry::get_pointf(mesh.vertices, v1));
        if (std::abs(p.y) < 0.5f) { // the left and the right edge
            points.push_back({.position = p, .snap = op::Knife_snap::edge, .vertex = GEO::NO_INDEX, .edge_v0 = v0, .edge_v1 = v1});
        }
    }
    op::knife_cut(source, destination, view, points, {});
    EXPECT_EQ(destination.get_mesh().facets.nb(), 7u);
}

} // anonymous namespace

TEST(Facet_tags, names)
{
    Facet_tag_names names;
    EXPECT_TRUE(names.is_empty());
    EXPECT_EQ(names.get_mask("top"), 0u);
    EXPECT_EQ(names.add("top"),  1u);
    EXPECT_EQ(names.add("Top"),  2u); // case counts
    EXPECT_EQ(names.add("top"),  1u);
    EXPECT_EQ(names.add("left edge"), 4u);
    EXPECT_EQ(names.get_mask("Top"), 2u);
    EXPECT_TRUE(names.get_left_out().empty());
    EXPECT_TRUE(erhe::geometry::describe_left_out_facet_tags(names).empty());

    const std::string longest(erhe::geometry::max_facet_tag_name_length, 'a');
    EXPECT_NE(names.add(longest), 0u);
    for (const std::string& name : {std::string{}, std::string{" a"}, std::string{"a "}, std::string{"a\nb"}, longest + "a"}) {
        EXPECT_FALSE(erhe::geometry::check_facet_tag_name(name).empty()) << name;
        EXPECT_EQ(names.add(name), 0u) << name;
    }
    EXPECT_EQ(names.get_names().size(), 4u);
    EXPECT_EQ(names.get_left_out().size(), 5u);
    EXPECT_NE(erhe::geometry::describe_left_out_facet_tags(names).find("and 2 more"), std::string::npos);
}

TEST(Facet_tags, a_mesh_takes_64_names)
{
    const std::unique_ptr<Geometry> box = make_cube(Tagging::none);
    for (std::size_t i = 0; i < 64; ++i) {
        EXPECT_EQ(box->add_facet_tag({.first = static_cast<GEO::index_t>(i % 6), .end = static_cast<GEO::index_t>((i % 6) + 1)}, fmt::format("tag {}", i)), uint64_t{1} << i);
    }
    EXPECT_EQ(box->add_facet_tag({.end = 6}, "one more"), 0u);
    EXPECT_EQ(box->get_facet_tag_names().get_left_out().size(), 1u);
    EXPECT_TRUE(get_names(*box, 3).contains("tag 63"));
    EXPECT_EQ(get_names(*box, 3).size(), 11u);

    // A merge keeps those it has, in their order, and names what found no room.
    const std::unique_ptr<Geometry> other = make_box({2.0f, 0.0f, 0.0f}, {3.0f, 1.0f, 1.0f}, Tagging::sides, "tag 7");
    GEO::mat4f identity;
    identity.load_identity();
    Geometry merged{"merged"};
    merged.merge_with_transform(*box,   identity);
    merged.merge_with_transform(*other, identity);
    EXPECT_EQ(merged.get_facet_tag_names().get_names().size(), 64u);
    EXPECT_EQ(merged.get_facet_tag_names().get_left_out().size(), 7u);
    EXPECT_EQ(get_names(merged, 3), get_names(*box, 3));
    EXPECT_EQ(get_names(merged, 9), Names{"tag 7"});
}

TEST(Facet_tags, merge_remaps_the_bits)
{
    GEO::mat4f mirror = GEO::create_scaling_matrix(1.0f);
    mirror(0, 0) = -1.0f;
    const std::unique_ptr<Geometry> a     = make_box({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, Tagging::none, "a");
    const std::unique_ptr<Geometry> sides = make_box({2.0f, 0.0f, 0.0f}, {3.0f, 1.0f, 1.0f}, Tagging::sides, "b");
    const std::unique_ptr<Geometry> bare  = make_box({4.0f, 0.0f, 0.0f}, {5.0f, 1.0f, 1.0f}, Tagging::none);
    static_cast<void>(sides->get_facet_tag_names().add("unused"));
    Geometry merged{"merged"};
    merged.merge_with_transform(*bare,  GEO::create_scaling_matrix(1.0f));
    EXPECT_FALSE(merged.has_facet_tags());
    EXPECT_FALSE(merged.get_mesh().facets.attributes().is_defined(erhe::geometry::c_facet_tags_attribute));
    merged.merge_with_transform(*a,     GEO::create_scaling_matrix(1.0f));
    merged.merge_with_transform(*sides, mirror);
    merged.merge_with_transform(*bare,  mirror);
    ASSERT_EQ(merged.get_mesh().facets.nb(), 24u);
    EXPECT_EQ(merged.get_facet_tag_names().get_mask("unused"), 0u); // no facet has it
    for (GEO::index_t i = 0; i < 6; ++i) {
        EXPECT_TRUE(get_names(merged, i).empty());
        EXPECT_EQ(get_names(merged, 6 + i), Names{"a"});
        EXPECT_EQ(get_names(merged, 12 + i), get_names(*sides, i));
        EXPECT_TRUE(get_names(merged, 18 + i).empty());
    }
    Geometry copy{"copy"};
    copy.copy_with_transform(merged, mirror);
    for (GEO::index_t i = 0; i < 24; ++i) {
        EXPECT_EQ(get_names(copy, i), get_names(merged, i));
    }
}

// What geogram's boolean keeps of the attributes of its operands: nothing. A change of this is a reason to look at run_tagged_boolean().
TEST(Facet_tags, geogram_boolean_keeps_no_facet_attribute)
{
    for (const GEO::MeshBooleanOperationFlags flags : {GEO::MESH_BOOL_OPS_DEFAULT, GEO::MESH_BOOL_OPS_NO_SIMPLIFY, GEO::MESH_BOOL_OPS_ATTRIBS}) {
        GEO::Mesh a;
        GEO::Mesh b;
        GEO::Mesh result;
        for (GEO::Mesh* const mesh : {&a, &b}) {
            const std::unique_ptr<Geometry> box = (mesh == &a) ? make_cube() : make_box({0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, Tagging::sides);
            mesh->copy(box->get_mesh(), true);
            mesh->vertices.set_double_precision();
        }
        GEO::mesh_boolean_operation(result, a, b, "A-B", flags);
        EXPECT_GT(result.facets.nb(), 0u);
        EXPECT_FALSE(result.facets.attributes().is_defined(erhe::geometry::c_facet_tags_attribute)) << static_cast<int>(flags);
    }
}

// Operations whose facets lie in the sides of the box, and what the others get.
TEST(Facet_tags, operations_keep_the_sides)
{
    class Case
    {
    public:
        const char* name;
        Operation   operation;
        Names       other{};
        bool        is_repeatable{true}; // geogram's workers triangulate differently each run
    };
    const Edge_set            edges = get_all_edges(*make_cube());
    const std::vector<Case>   cases{
        {"transform",      [](const Geometry& s, Geometry& d) { op::bake_transform(s, d, GEO::create_scaling_matrix(2.0f)); }},
        {"triangulate",    [](const Geometry& s, Geometry& d) { op::triangulate(s, d); }},
        {"subdivide",      subdivide_once},
        {"kis",            [](const Geometry& s, Geometry& d) { op::kis(s, d); }},
        {"meta",           [](const Geometry& s, Geometry& d) { op::meta(s, d); }},
        {"ambo",           [](const Geometry& s, Geometry& d) { op::ambo(s, d); }, {"cap"}},
        {"truncate",       [](const Geometry& s, Geometry& d) { op::truncate(s, d); }, {"cap"}},
        {"chamfer",        [](const Geometry& s, Geometry& d) { op::chamfer3(s, d); }, {"bevel"}},
        {"bevel",          [&edges](const Geometry& s, Geometry& d) { op::bevel_edges(s, d, edges, {.amount = 0.2f}); }, {"bevel"}},
        {"bevel rounded",  [&edges](const Geometry& s, Geometry& d) { op::bevel_edges(s, d, edges, {.amount = 0.2f, .segments = 3}); }, {"bevel"}},
        {"subdivide edges", [&edges](const Geometry& s, Geometry& d) { op::subdivide_edges(s, d, edges, {.cuts = 2}); }},
        {"connect",        [](const Geometry& s, Geometry& d) { op::connect_vertices(s, d, {0, 1, 2, 3, 4, 5, 6, 7}); }},
        {"merge by distance", [](const Geometry& s, Geometry& d) { op::merge_by_distance(s, d, nullptr, {}); }},
        {"split facets",   [](const Geometry& s, Geometry& d) { op::split_facets(s, d, {.vertices = {}, .facets = {1}, .edges = {}}); }},
        {"split edges",    [&edges](const Geometry& s, Geometry& d) { op::split_edges(s, d, edges); }},
        {"rip vertices",   [](const Geometry& s, Geometry& d) { op::rip_vertices(s, d, {.vertices = {0}, .facets = {}, .edges = {}}); }},
        {"dissolve flat",  [](const Geometry& s, Geometry& d) { Geometry fine{"fine"}; op::subdivide(s, fine); op::dissolve_limited(fine, d, nullptr); }},
        {"merge flat",     [](const Geometry& s, Geometry& d) { Geometry fine{"fine"}; op::subdivide(s, fine); op::merge_faces(fine, d); }},
        {"flip",           [](const Geometry& s, Geometry& d) { op::recalculate_facet_normals(s, d, {}, op::Normal_side::outside); }},
        {"knife",          knife_front},
        {"atlas",          [](const Geometry& s, Geometry& d) { op::make_atlas(s, d, 0, 45.0, op::Atlas_parameterizer::per_facet, op::Atlas_packer{}); }},
        {"tangents",       [](const Geometry& s, Geometry& d) { op::generate_tangents(s, d); }},
        {"frame field",    [](const Geometry& s, Geometry& d) { op::generate_frame_field_tangents(s, d, 45.0); }},
        {"smooth normals", [](const Geometry& s, Geometry& d) { op::smooth_normals(s, d); }},
        {"project",        [](const Geometry& s, Geometry& d) { op::project_texcoords(s, d, {}); }},
        {"normalize",      [](const Geometry& s, Geometry& d) { op::normalize(s, d); }},
        {"smooth",         [](const Geometry& s, Geometry& d) { op::smooth(s, d, 1, 0.5f, true); }},
        {"lattice",        [](const Geometry& s, Geometry& d) { op::lattice_deform(s, d, {}); }},
        {"weld",           [](const Geometry& s, Geometry& d) { op::weld(s, d); }},
        {"repair",         [](const Geometry& s, Geometry& d) { Geometry fine{"fine"}; op::subdivide(s, fine); op::repair(fine, d); }, {}, false},
        {"decimate",       [](const Geometry& s, Geometry& d) { Geometry large{"large"}; Geometry fine{"fine"}; op::subdivide(s, large); op::subdivide(large, fine); op::decimate(fine, d, 20, true); }}
    };
    for (const Case& test_case : cases) {
        const std::unique_ptr<Geometry> box = make_cube();
        Geometry result{"result"};
        test_case.operation(*box, result);
        expect_sides(result, test_case.other, test_case.name);

        // Without tags the same mesh, and no attribute.
        const std::unique_ptr<Geometry> bare = make_cube(Tagging::none);
        Geometry bare_result{"result"};
        test_case.operation(*bare, bare_result);
        if (test_case.is_repeatable) {
            EXPECT_EQ(get_content(bare_result), get_content(result)) << test_case.name;
        }
        EXPECT_FALSE(bare_result.get_mesh().facets.attributes().is_defined(erhe::geometry::c_facet_tags_attribute)) << test_case.name;
        EXPECT_TRUE(bare_result.get_facet_tag_names().is_empty()) << test_case.name;
    }
}

TEST(Facet_tags, operations_that_leave_the_sides)
{
    const std::unique_ptr<Geometry> box = make_cube();

    // Six facets from each side; those of a dual and a join lie between several.
    for (const auto& [name, operation] : std::map<std::string, Operation>{
        {"gyro",          [](const Geometry& s, Geometry& d) { op::gyro(s, d); }},
        {"catmull clark", [](const Geometry& s, Geometry& d) { op::catmull_clark_subdivision(s, d, nullptr, nullptr, full_process_flags, full_process_flags); }},
        {"sqrt3",         [](const Geometry& s, Geometry& d) { op::sqrt3_subdivision(s, d, nullptr, nullptr, full_process_flags, full_process_flags); }},
        {"remesh",        [](const Geometry& s, Geometry& d) { op::remesh(s, d, 200, 0.0, true); }}
    }) {
        Geometry result{"result"};
        operation(*box, result);
        for (const GEO::index_t facet : result.get_mesh().facets) {
            EXPECT_EQ(get_names(result, facet).size(), 1u) << name << " " << facet;
        }
        for (const char* const side : {"left", "right", "top", "bottom", "front", "back"}) {
            EXPECT_GT(count_facets(result, side), 0u) << name << " " << side;
        }
    }
    Geometry dual{"dual"};
    op::dual(*box, dual);
    ASSERT_EQ(dual.get_mesh().facets.nb(), 8u);
    Geometry joined{"join"};
    op::join(*box, joined);
    ASSERT_EQ(joined.get_mesh().facets.nb(), 12u);
    for (const GEO::index_t facet : dual.get_mesh().facets) {
        EXPECT_EQ(get_names(dual, facet).size(), 3u);
    }
    for (const GEO::index_t facet : joined.get_mesh().facets) {
        EXPECT_EQ(get_names(joined, facet).size(), 2u);
    }
    Geometry reversed{"reversed"};
    op::reverse(*box, reversed);
    Geometry flipped{"flipped"};
    op::flip_facets(*box, flipped, {0, 1});
    for (const GEO::index_t facet : box->get_mesh().facets) {
        EXPECT_EQ(get_names(reversed, facet), get_names(*box, facet));
        EXPECT_EQ(get_names(flipped,  facet), get_names(*box, facet));
    }
}

TEST(Facet_tags, selective_operations)
{
    const std::unique_ptr<Geometry> box = make_cube();
    const std::set<GEO::index_t>    top{find_side(*box, "top")};
    Geometry inset{"inset"};
    op::inset_faces(*box, inset, top, {.thickness = 0.25f});
    EXPECT_EQ(count_facets(inset, "top"), 5u); // the rim lies in the side
    EXPECT_EQ(count_facets(inset, "rim"), 4u);
    EXPECT_EQ(count_facets(inset, "left"), 1u);

    for (const auto& [name, operation] : std::map<std::string, Operation>{
        {"chamfer",  [&top](const Geometry& s, Geometry& d) { op::chamfer3(s, d, 0.25f, &top); }},
        {"truncate", [&top](const Geometry& s, Geometry& d) { op::truncate(s, d, 0.3f, &top); }},
        {"kis",      [&top](const Geometry& s, Geometry& d) { op::kis(s, d, 0.0f, &top); }},
        {"gyro",     [&top](const Geometry& s, Geometry& d) { op::gyro(s, d, 0.3f, &top); }},
        {"join",     [&top](const Geometry& s, Geometry& d) { op::join(s, d, &top); }}
    }) {
        Geometry result{"result"};
        operation(*box, result);
        EXPECT_EQ(count_facets(result, "left"), 1u) << name;
        EXPECT_GT(count_facets(result, "top"), 0u) << name;
        for (const GEO::index_t facet : result.get_mesh().facets) {
            EXPECT_EQ(get_names(result, facet).size(), 1u) << name;
        }
    }

    // Facets joined into one have the tags of all of them.
    const std::set<GEO::index_t> pair{find_side(*box, "top"), find_side(*box, "left")};
    Geometry merged{"merged"};
    op::merge_faces(*box, merged, &pair);
    Geometry dissolved{"dissolved"};
    op::dissolve_faces(*box, dissolved, pair);
    for (const Geometry* const geometry : {&merged, &dissolved}) {
        ASSERT_EQ(geometry->get_mesh().facets.nb(), 5u);
        std::size_t joined_count = 0;
        for (const GEO::index_t facet : geometry->get_mesh().facets) {
            joined_count += (get_names(*geometry, facet) == Names{"left", "top"}) ? 1 : 0;
        }
        EXPECT_EQ(joined_count, 1u);
    }
}

TEST(Facet_tags, parts_and_dissolved_facets)
{
    const std::unique_ptr<Geometry> box = make_cube();
    const GEO::index_t top = find_side(*box, "top");
    Geometry kept{"kept"};
    Geometry extracted{"extracted"};
    op::extract_facets(*box, kept, extracted, {top});
    EXPECT_EQ(count_facets(kept, "top"), 0u);
    EXPECT_EQ(count_facets(kept, "left"), 1u);
    ASSERT_EQ(extracted.get_mesh().facets.nb(), 1u);
    EXPECT_EQ(get_names(extracted, 0), Names{"top"});

    Geometry by_edge{"by edge"};
    op::dissolve_edges(*box, by_edge, {*get_all_edges(*box).begin()});
    Geometry by_vertex{"by vertex"};
    op::dissolve_vertices(*box, by_vertex, {0});
    EXPECT_EQ(by_edge  .get_mesh().facets.nb(), 5u);
    EXPECT_EQ(by_vertex.get_mesh().facets.nb(), 4u);
    for (const auto& [geometry, count] : {std::pair<const Geometry*, std::size_t>{&by_edge, 2}, {&by_vertex, 3}}) {
        std::size_t joined_count = 0;
        for (const GEO::index_t facet : geometry->get_mesh().facets) {
            const std::size_t name_count = get_names(*geometry, facet).size();
            EXPECT_TRUE((name_count == 1) || (name_count == count));
            joined_count += (name_count == count) ? 1 : 0;
        }
        EXPECT_EQ(joined_count, 1u);
    }
    Geometry collapsed{"collapsed"};
    op::merge_vertices(*box, collapsed, {.vertices = {}, .facets = {top}, .edges = {}});
    EXPECT_EQ(count_facets(collapsed, "top"), 0u);
    EXPECT_EQ(count_facets(collapsed, "left"), 1u);
}

TEST(Facet_tags, new_facets_have_the_tag_of_the_operation_alone)
{
    const std::unique_ptr<Geometry> open = without_facet(*make_cube(), "top");
    ASSERT_EQ(open->get_mesh().facets.nb(), 5u);
    EXPECT_EQ(count_facets(*open, "top"), 0u);
    Edge_set boundary;
    for (const GEO::index_t edge : open->get_mesh().edges) {
        if (open->get_edge_facets(edge).size() == 1) {
            boundary.emplace(open->get_mesh().edges.vertex(edge, 0), open->get_mesh().edges.vertex(edge, 1));
        }
    }
    Geometry filled{"filled"};
    op::fill_selection(*open, filled, Geometry_component_selection{.vertices = {}, .facets = {}, .edges = boundary});
    ASSERT_EQ(filled.get_mesh().facets.nb(), 6u);
    EXPECT_EQ(get_names(filled, find_side(filled, "top")), Names{"cap"});

    const std::unique_ptr<Geometry> pair = make_cube();
    pair->merge_with_transform(*make_box({-1.0f, 2.0f, -1.0f}, {1.0f, 3.0f, 1.0f}, Tagging::sides), GEO::create_scaling_matrix(1.0f));
    pair->process({.flags = edge_flags});
    Geometry bridged{"bridged"};
    op::bridge_loops(*pair, bridged, Geometry_component_selection{.vertices = {}, .facets = {1, 10}, .edges = {}}); // the sides that face each other
    ASSERT_EQ(bridged.get_mesh().facets.nb(), 14u);
    EXPECT_EQ(count_facets(bridged, "side"), 4u);
    EXPECT_EQ(count_facets(bridged, "left"), 2u);
}

// A mesh without tags stays so, except inside a Tag_new_facets_scope (the geometry graph), where the new facets get theirs.
TEST(Facet_tags, new_facets_of_a_mesh_without_tags)
{
    const std::unique_ptr<Geometry> box = make_cube(Tagging::none);
    const std::set<GEO::index_t>    one{0};
    {
        Geometry inset{"inset"};
        op::inset_faces(*box, inset, one, {.thickness = 0.25f});
        EXPECT_FALSE(inset.has_facet_tags());
    }
    const op::Tag_new_facets_scope scope;
    Geometry inset{"inset"};
    op::inset_faces(*box, inset, one, {.thickness = 0.25f});
    EXPECT_EQ(count_facets(inset, "rim"), 4u);
    EXPECT_EQ(inset.get_facet_tag_names().get_names().size(), 1u);
    Geometry mirrored{"mirrored"};
    op::mirror(*make_box({0.5f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}, Tagging::none), mirrored, {});
    EXPECT_EQ(count_facets(mirrored, "mirrored") * 2, mirrored.get_mesh().facets.nb());
    {
        const op::Tag_new_facets_scope inner;
    }
    Geometry again{"again"};
    op::inset_faces(*box, again, one, {.thickness = 0.25f});
    EXPECT_EQ(count_facets(again, "rim"), 4u);
}

TEST(Facet_tags, tile_pieces)
{
    const std::unique_ptr<Geometry> box = make_cube();
    const std::vector<op::Clip_tree_node> tree{
        {.axis = 0,  .value = 0.25f, .child = {1, 2},   .tile = -1},
        {.axis = -1, .value = 0.0f,  .child = {-1, -1}, .tile = 0},
        {.axis = -1, .value = 0.0f,  .child = {-1, -1}, .tile = 1}
    };
    std::vector<op::Clip_tile_piece> pieces;
    op::clip_by_tile_tree(*box, tree, -1, pieces);
    ASSERT_EQ(pieces.size(), 2u);
    for (const op::Clip_tile_piece& piece : pieces) {
        for (const GEO::index_t facet : piece.geometry->get_mesh().facets) {
            EXPECT_EQ(get_names(*piece.geometry, facet), Names{get_side(*piece.geometry, facet)});
        }
    }
}

TEST(Facet_tags, boolean)
{
    const std::unique_ptr<Geometry> a      = make_box({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}, Tagging::sides, "a");
    const std::unique_ptr<Geometry> b      = make_box({-0.5f, -0.5f, 0.0f},  {0.5f, 0.5f, 2.0f}, Tagging::sides, "b");
    const std::unique_ptr<Geometry> bare_a = make_box({-1.0f, -1.0f, -1.0f}, {1.0f, 1.0f, 1.0f}, Tagging::none);
    const std::unique_ptr<Geometry> bare_b = make_box({-0.5f, -0.5f, 0.0f},  {0.5f, 0.5f, 2.0f}, Tagging::none);
    using Boolean = void (*)(const Geometry&, const Geometry&, Geometry&, Boolean_mode);
    class Case
    {
    public:
        const char* name;
        Boolean     boolean;
        bool        has_seam;
        bool        is_inside_out; // the facets of b
    };
    for (const Case& test_case : {Case{"difference", op::difference, true, true}, Case{"intersection", op::intersection, true, false}, Case{"union", op::union_, false, false}}) {
        for (const Boolean_mode mode : {Boolean_mode::fast, Boolean_mode::repeatable}) {
            Geometry result{"result"};
            test_case.boolean(*a, *b, result, mode);
            result.process({.flags = edge_flags});
            ASSERT_GT(result.get_mesh().facets.nb(), 0u);
            static const std::map<std::string, std::string> c_opposite{{"left", "right"}, {"right", "left"}, {"top", "bottom"}, {"bottom", "top"}, {"front", "back"}, {"back", "front"}};
            std::size_t b_count = 0;
            for (const GEO::index_t facet : result.get_mesh().facets) {
                const Names       names = get_names(result, facet);
                const std::string side  = get_side(result, facet);
                const GEO::vec3f  p     = erhe::geometry::mesh_facet_centerf(result.get_mesh(), facet);
                const bool        is_a  = std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) > 0.999f && std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)}) < 1.001f && !(names.contains("b"));
                if (is_a) {
                    EXPECT_EQ(names, (Names{"a", side})) << test_case.name;
                    continue;
                }
                ++b_count;
                Names expected{"b", test_case.is_inside_out ? c_opposite.at(side) : side};
                if (test_case.has_seam) {
                    expected.insert("seam");
                }
                EXPECT_EQ(names, expected) << test_case.name;
            }
            EXPECT_GT(b_count, 0u) << test_case.name;

            if (mode == Boolean_mode::repeatable) {
                Geometry again{"again"};
                test_case.boolean(*a, *b, again, mode);
                EXPECT_TRUE(std::ranges::equal(again.get_facet_tags(), result.get_facet_tags()));
                Geometry bare{"bare"};
                test_case.boolean(*bare_a, *bare_b, bare, mode);
                bare.process({.flags = edge_flags});
                EXPECT_EQ(get_content(bare), get_content(result)) << test_case.name; // the tags do not change the mesh
                EXPECT_FALSE(bare.has_facet_tags());
                Geometry half{"half"};
                test_case.boolean(*bare_a, *b, half, mode);
                EXPECT_EQ(count_facets(half, "b"), b_count);
                EXPECT_EQ(count_facets(half, "a"), 0u);
            }
        }
    }
}

// Geogram joins coplanar neighbours, also of both operands, and triangulates them anew.
TEST(Facet_tags, boolean_of_flush_boxes)
{
    const std::unique_ptr<Geometry> a = make_box({0.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 1.0f}, Tagging::sides, "a");
    const std::unique_ptr<Geometry> b = make_box({2.0f, 0.0f, 0.0f}, {3.0f, 1.0f, 1.0f}, Tagging::sides, "b");
    for (const Boolean_mode mode : {Boolean_mode::fast, Boolean_mode::repeatable}) {
        Geometry result{"result"};
        op::union_(*a, *b, result, mode);
        double a_area = 0.0;
        double b_area = 0.0;
        for (const GEO::index_t facet : result.get_mesh().facets) {
            const Names  names = get_names(result, facet);
            const double area  = 0.5 * GEO::length(erhe::geometry::mesh_facet_normalf(result.get_mesh(), facet));
            EXPECT_TRUE(names.contains(get_side(result, facet)));
            EXPECT_TRUE(names.contains("a") || names.contains("b"));
            a_area += names.contains("a") ? area : 0.0;
            b_area += names.contains("b") ? area : 0.0;
        }
        EXPECT_GE(a_area, 2.0 * 4.0 + 1.0 - 1e-4);
        EXPECT_GE(b_area, 1.0 * 4.0 + 1.0 - 1e-4);
    }
    // A side that both have is of both, and no seam.
    const std::unique_ptr<Geometry> c = make_box({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, Tagging::sides, "c");
    for (const Boolean_mode mode : {Boolean_mode::fast, Boolean_mode::repeatable}) {
        Geometry result{"result"};
        op::intersection(*a, *c, result, mode);
        for (const GEO::index_t facet : result.get_mesh().facets) {
            const std::string side = get_side(result, facet);
            EXPECT_EQ(get_names(result, facet), (side == "right") ? (Names{"c", "right", "seam"}) : (Names{"a", "c", side}));
        }
    }
}

TEST(Facet_tags, box_subdivide_boolean_transform)
{
    const std::unique_ptr<Geometry> box    = make_cube();
    const std::unique_ptr<Geometry> cutter = make_box({-0.3f, -2.0f, -0.3f}, {0.3f, 2.0f, 0.3f}, Tagging::none);
    Geometry once {"once"};
    Geometry fine {"fine"};
    Geometry cut  {"cut"};
    Geometry moved{"moved"};
    op::subdivide(*box, once);
    op::subdivide(once, fine);
    op::difference(fine, *cutter, cut, Boolean_mode::repeatable);
    cut.process({.flags = edge_flags});
    GEO::mat4f matrix = GEO::create_scaling_matrix(1.0f);
    matrix(0, 3) = 10.0f;
    moved.copy_with_transform(cut, matrix);
    std::size_t seam_count = 0;
    for (const GEO::index_t facet : moved.get_mesh().facets) {
        const GEO::vec3f p = erhe::geometry::mesh_facet_centerf(moved.get_mesh(), facet);
        const bool is_seam = (std::abs(p.x - 10.0f) < 0.301f) && (std::abs(p.z) < 0.301f);
        seam_count += is_seam ? 1 : 0;
        EXPECT_EQ(get_names(moved, facet), is_seam ? Names{"seam"} : Names{get_side(moved, facet)});
    }
    EXPECT_GE(seam_count, 8u);
}

TEST(Facet_tags, flat_data)
{
    const std::unique_ptr<Geometry>          box  = make_box({0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, Tagging::sides, "every \"side\"");
    const erhe::geometry::Geometry_flat_data data = erhe::geometry::geometry_to_flat_data(*box);
    EXPECT_EQ(data.facet_tag_names.size(), 7u);
    Geometry loaded{"loaded"};
    ASSERT_TRUE(erhe::geometry::geometry_from_flat_data(data, loaded));
    for (const GEO::index_t facet : box->get_mesh().facets) {
        EXPECT_EQ(get_names(loaded, facet), get_names(*box, facet));
    }
    EXPECT_TRUE(erhe::geometry::geometry_to_flat_data(*make_cube(Tagging::none)).facet_tag_names.empty());

    // A name that no facet has is kept, also without the attribute.
    const std::unique_ptr<Geometry> bare = make_cube(Tagging::none);
    static_cast<void>(bare->get_facet_tag_names().add("unused"));
    Geometry bare_loaded{"bare"};
    EXPECT_TRUE(erhe::geometry::geometry_from_flat_data(erhe::geometry::geometry_to_flat_data(*bare), bare_loaded));
    EXPECT_FALSE(bare_loaded.has_facet_tags());

    const auto is_refused = [&data](const std::function<void(erhe::geometry::Geometry_flat_data&)>& change) -> bool {
        erhe::geometry::Geometry_flat_data changed = data;
        change(changed);
        Geometry geometry{"refused"};
        return !erhe::geometry::geometry_from_flat_data(changed, geometry);
    };
    EXPECT_TRUE(is_refused([](erhe::geometry::Geometry_flat_data& changed) { changed.facet_tag_names.pop_back(); }));
    EXPECT_TRUE(is_refused([](erhe::geometry::Geometry_flat_data& changed) { changed.facet_tag_names[1] = changed.facet_tag_names[0]; }));
    EXPECT_TRUE(is_refused([](erhe::geometry::Geometry_flat_data& changed) { changed.facet_tag_names[1].clear(); }));
    EXPECT_TRUE(is_refused([](erhe::geometry::Geometry_flat_data& changed) {
        for (std::size_t i = changed.facet_tag_names.size(); i < 65; ++i) {
            changed.facet_tag_names.push_back(fmt::format("more {}", i));
        }
    }));
}

TEST(Facet_tags, clear)
{
    const std::unique_ptr<Geometry> box = make_cube();
    box->clear_facet_tags();
    EXPECT_FALSE(box->has_facet_tags());
    EXPECT_TRUE(box->get_facet_tag_names().is_empty());
    box->clear_facet_tags();
}
