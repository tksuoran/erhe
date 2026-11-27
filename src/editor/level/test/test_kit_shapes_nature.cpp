#include "kit_shape_test_support.hpp"

#include "level/kit_connector.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_geometry/geometry.hpp"

#include <glm/glm.hpp>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Tests of the rock, the land mass, the hill, the tree and the bush (kit_shapes_nature.cpp).
namespace {

using editor::Kit_agent;
using editor::Kit_connector;
using editor::Kit_mesh_report;
using editor::Kit_parameter;
using editor::Kit_parameter_values;
using editor::Kit_shape_definition;
using namespace editor::kit_test;

[[nodiscard]] auto point_of(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::vec3
{
    const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
    return glm::vec3{p.x, p.y, p.z};
}

// The mesh checks pass within the kit's ceiling and every slot has facets.
void expect_valid_with_every_slot(const Kit_parameter_values& values)
{
    SCOPED_TRACE(values.to_canonical_text());
    const Kit_mesh_report report = editor::check_kit_shape(values);
    EXPECT_TRUE(report.is_valid()) << describe(report);
    EXPECT_LE(report.triangle_count, get_library().find_kit("nature")->triangle_ceiling);
    const std::unique_ptr<GEO::Mesh> mesh = generate(values);
    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(*mesh, facet_slots);
    const std::set<uint32_t> used{facet_slots.begin(), facet_slots.end()};
    EXPECT_EQ(used.size(), values.get_shape()->material_slots.size());
}

// Every combination of the named parameters' range ends on the values, the others as given.
void for_each_corner(const Kit_parameter_values& values, const std::vector<std::string>& names, const auto& visit)
{
    const Kit_shape_definition& shape = *values.get_shape();
    for (std::size_t mask = 0; mask < (std::size_t{1} << names.size()); ++mask) {
        Kit_parameter_values corner = values;
        for (std::size_t i = 0; i < names.size(); ++i) {
            const Kit_parameter& parameter = shape.parameters[shape.find_parameter(names[i]).value()];
            const bool           at_max    = ((mask >> i) & 1u) != 0u;
            if (parameter.type == editor::Kit_parameter_type::float_value) {
                ASSERT_TRUE(corner.set_float(names[i], at_max ? parameter.float_max : parameter.float_min));
            } else {
                ASSERT_TRUE(corner.set_int(names[i], at_max ? parameter.int_max : parameter.int_min));
            }
        }
        visit(corner);
    }
}

// What a mesh's topology is: its counts and every facet's corner count and slot, in order.
[[nodiscard]] auto topology_of(const Kit_parameter_values& values) -> std::vector<uint32_t>
{
    const std::unique_ptr<GEO::Mesh> mesh = generate(values);
    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(*mesh, facet_slots);
    std::vector<uint32_t> topology{mesh->vertices.nb(), mesh->facets.nb()};
    for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
        topology.push_back(mesh->facets.nb_vertices(f));
        topology.push_back(facet_slots[f]);
        for (GEO::index_t c = 0; c < mesh->facets.nb_vertices(f); ++c) {
            topology.push_back(mesh->facets.vertex(f, c));
        }
    }
    return topology;
}

TEST(Kit_nature_shapes, rock_forms_pass_at_the_corners_over_seeds)
{
    const Kit_shape_definition& rock = get_shape("nature.rock");
    ASSERT_EQ(rock.material_slots, (std::vector<std::string>{"rock"}));
    for (const std::string& form : rock.parameters[rock.find_parameter("form").value()].enum_values) {
        for (const int seed : sweep_seeds(rock)) {
            Kit_parameter_values values = explicit_values(rock, seed);
            ASSERT_TRUE(values.set_enum("form", form));
            ASSERT_TRUE(values.set_int("pieces", 1 + (seed % 4)));
            for_each_corner(values, {"size", "roughness"}, expect_valid_with_every_slot);
        }
    }
}

// R3.7: a rock's facets and their order follow from the form, the piece count and the seed alone; the lengths and the
// roughness only move vertices, so no float comparison decides the topology.
TEST(Kit_nature_shapes, nature_topology_follows_from_integers_alone)
{
    const Kit_shape_definition& rock = get_shape("nature.rock");
    for (const std::string& form : rock.parameters[rock.find_parameter("form").value()].enum_values) {
        for (const int seed : {1, 3, 17, 4242}) {
            Kit_parameter_values values = explicit_values(rock, seed);
            ASSERT_TRUE(values.set_enum("form", form));
            const std::vector<uint32_t> topology = topology_of(values);
            for_each_corner(values, {"size", "roughness"}, [&topology](const Kit_parameter_values& corner) {
                EXPECT_EQ(topology_of(corner), topology) << corner.to_canonical_text();
            });
        }
    }
    const Kit_shape_definition& tree = get_shape("nature.tree");
    for (const std::string& species : tree.parameters[tree.find_parameter("species").value()].enum_values) {
        for (const int seed : {1, 3, 17, 4242}) {
            Kit_parameter_values values = explicit_values(tree, seed);
            ASSERT_TRUE(values.set_enum("species", species));
            const std::vector<uint32_t> topology = topology_of(values);
            for_each_corner(values, {"trunk_height", "canopy_size"}, [&topology](const Kit_parameter_values& corner) {
                EXPECT_EQ(topology_of(corner), topology) << corner.to_canonical_text();
            });
        }
    }
    for (const char* const id : {"nature.land_mass", "nature.hill", "nature.bush"}) {
        const Kit_shape_definition& shape = get_shape(id);
        std::vector<std::string> lengths;
        for (const Kit_parameter& parameter : shape.parameters) {
            // The detail scales the segments: the one float that sets a count.
            if ((parameter.type == editor::Kit_parameter_type::float_value) && (parameter.name != editor::c_kit_detail_parameter)) {
                lengths.push_back(parameter.name);
            }
        }
        for (const int seed : {1, 3, 17, 4242}) {
            const Kit_parameter_values  values   = explicit_values(shape, seed);
            const std::vector<uint32_t> topology = topology_of(values);
            for_each_corner(values, lengths, [&topology](const Kit_parameter_values& corner) {
                EXPECT_EQ(topology_of(corner), topology) << corner.to_canonical_text();
            });
        }
    }
}

// Seeds give a family: the side counts differ between seeds, so the vertex counts take several values.
TEST(Kit_nature_shapes, rock_seeds_give_several_topologies)
{
    const Kit_shape_definition& rock = get_shape("nature.rock");
    std::set<unsigned int> vertex_counts;
    for (int seed = 0; seed < 40; ++seed) {
        vertex_counts.insert(generate(explicit_values(rock, seed))->vertices.nb());
    }
    EXPECT_GE(vertex_counts.size(), 5u);
}

TEST(Kit_nature_shapes, land_mass_passes_at_the_corners_with_a_flat_walkable_top)
{
    const Kit_shape_definition& land_mass = get_shape("nature.land_mass");
    ASSERT_EQ(land_mass.material_slots, (std::vector<std::string>{"grass", "earth", "rock"}));
    for (const int seed : sweep_seeds(land_mass)) {
        for_each_corner(explicit_values(land_mass, seed), {"footprint", "height", "erosion", "segments"}, expect_valid_with_every_slot);
    }
    // The turf's top is the plane y = height, at least the agent's width across in every direction, over derived values.
    const Kit_agent agent{};
    const float     need = (2.0f * agent.radius) + editor::kit_opening_margin;
    for (const int seed : derive_seeds()) {
        const Kit_parameter_values values = all_derived(land_mass, seed);
        SCOPED_TRACE(values.to_canonical_text());
        EXPECT_EQ(land_mass.check_walkability(values, agent), "");
        const float                      height = values.get_float("height");
        const std::unique_ptr<GEO::Mesh> mesh   = generate(values);
        std::vector<uint32_t> facet_slots;
        editor::read_kit_facet_slots(*mesh, facet_slots);
        float nearest_rim = 1.0e9f;
        int   top_facets  = 0;
        for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
            const glm::vec3 a = point_of(*mesh, mesh->facets.vertex(f, 0));
            const glm::vec3 b = point_of(*mesh, mesh->facets.vertex(f, 1));
            const glm::vec3 c = point_of(*mesh, mesh->facets.vertex(f, 2));
            if ((a.y != height) || (b.y != height) || (c.y != height)) {
                continue;
            }
            ++top_facets;
            EXPECT_EQ(facet_slots[f], 0u);
            // A top facet is (rim, rim, center).
            EXPECT_EQ(c, (glm::vec3{0.0f, height, 0.0f}));
            nearest_rim = std::min(nearest_rim, std::min(glm::length(a - c), glm::length(b - c)));
        }
        EXPECT_EQ(top_facets, values.get_int("segments"));
        EXPECT_GE(2.0f * nearest_rim * std::cos(glm::radians(180.0f / static_cast<float>(top_facets))), need);
    }
}

TEST(Kit_nature_shapes, land_mass_connectors_are_its_base_and_its_top)
{
    const Kit_shape_definition& land_mass = get_shape("nature.land_mass");
    Kit_parameter_values values = explicit_values(land_mass, 1);
    ASSERT_TRUE(values.set_float("height", 1.75f));
    std::vector<Kit_connector> connectors;
    land_mass.get_connectors(values, connectors);
    ASSERT_EQ(connectors.size(), 2u);
    EXPECT_STREQ(connectors[0].name, "base");
    EXPECT_STREQ(connectors[1].name, "top");
    EXPECT_EQ(connectors[1].position, (glm::vec3{0.0f, 1.75f, 0.0f}));
}

// The grass facets of the values' hill mesh: the steepest in degrees from level, and the highest vertex.
class Hill_grass
{
public:
    float steepest_degrees{0.0f};
    float top             {0.0f};
};

[[nodiscard]] auto measure_hill_grass(const Kit_parameter_values& values) -> Hill_grass
{
    const std::unique_ptr<GEO::Mesh> mesh = generate(values);
    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(*mesh, facet_slots);
    Hill_grass grass;
    for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
        if (facet_slots[f] != 0u) {
            continue;
        }
        const glm::vec3 a = point_of(*mesh, mesh->facets.vertex(f, 0));
        const glm::vec3 b = point_of(*mesh, mesh->facets.vertex(f, 1));
        const glm::vec3 c = point_of(*mesh, mesh->facets.vertex(f, 2));
        const glm::vec3 normal = glm::normalize(glm::cross(b - a, c - a));
        grass.top = std::max(grass.top, std::max(a.y, std::max(b.y, c.y)));
        if (normal.y > 0.0f) {
            grass.steepest_degrees = std::max(grass.steepest_degrees, glm::degrees(std::acos(std::min(1.0f, normal.y))));
        }
    }
    return grass;
}

TEST(Kit_nature_shapes, hill_passes_at_the_corners_and_its_grass_is_walkable_over_seeds)
{
    const Kit_shape_definition& hill = get_shape("nature.hill");
    ASSERT_EQ(hill.material_slots, (std::vector<std::string>{"grass", "rock"}));
    for (const int seed : sweep_seeds(hill)) {
        for_each_corner(explicit_values(hill, seed), {"radius", "height", "rocks", "segments"}, expect_valid_with_every_slot);
    }
    const Kit_agent agent{};
    for (const int seed : derive_seeds()) {
        const Kit_parameter_values values = all_derived(hill, seed);
        SCOPED_TRACE(values.to_canonical_text());
        const Hill_grass grass = measure_hill_grass(values);
        EXPECT_LE(grass.steepest_degrees, agent.max_slope_degrees - 2.0f);
        EXPECT_EQ(grass.top, values.get_float("height")); // the crest is the top of the grass
        EXPECT_EQ(hill.check_walkability(values, agent), "");
    }
    // A hill as high as its radius is refused by the measured slope.
    Kit_parameter_values steep = explicit_values(hill, 1);
    ASSERT_TRUE(steep.set_float("height", steep.get_float("radius")));
    EXPECT_NE(hill.check_walkability(steep, agent), "");
}

TEST(Kit_nature_shapes, tree_species_pass_at_the_corners_and_stand_on_the_origin)
{
    const Kit_shape_definition& tree = get_shape("nature.tree");
    ASSERT_EQ(tree.material_slots, (std::vector<std::string>{"bark", "foliage"}));
    for (const std::string& species : tree.parameters[tree.find_parameter("species").value()].enum_values) {
        for (const int seed : sweep_seeds(tree)) {
            Kit_parameter_values values = explicit_values(tree, seed);
            ASSERT_TRUE(values.set_enum("species", species));
            for_each_corner(values, {"trunk_height", "canopy_size"}, expect_valid_with_every_slot);
            // The trunk's base is a fan about a vertex on the origin, and the canopy's base is no lower than a tenth of it.
            const std::unique_ptr<GEO::Mesh> mesh = generate(values);
            std::vector<uint32_t> facet_slots;
            editor::read_kit_facet_slots(*mesh, facet_slots);
            bool  origin_vertex = false;
            float foliage_low   = 1.0e9f;
            for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
                for (GEO::index_t c = 0; c < mesh->facets.nb_vertices(f); ++c) {
                    const glm::vec3 p = point_of(*mesh, mesh->facets.vertex(f, c));
                    origin_vertex = origin_vertex || ((facet_slots[f] == 0u) && (p == glm::vec3{0.0f}));
                    if (facet_slots[f] == 1u) {
                        foliage_low = std::min(foliage_low, p.y);
                    }
                }
            }
            EXPECT_TRUE(origin_vertex) << values.to_canonical_text();
            EXPECT_GT(foliage_low, 0.1f * values.get_float("trunk_height")) << values.to_canonical_text();
        }
    }
}

TEST(Kit_nature_shapes, bush_passes_at_the_corners_over_seeds)
{
    const Kit_shape_definition& bush = get_shape("nature.bush");
    ASSERT_EQ(bush.material_slots, (std::vector<std::string>{"foliage", "bark"}));
    for (const int seed : sweep_seeds(bush)) {
        for_each_corner(explicit_values(bush, seed), {"size", "twigs"}, expect_valid_with_every_slot);
    }
}

// The vertex and facet counts, the sums of the position components and an index-weighted sum (a reordering or a
// swapped pair changes it): a fingerprint that holds across math libraries.
[[nodiscard]] auto position_fingerprint(const GEO::Mesh& mesh) -> std::array<double, 7>
{
    std::array<double, 7> sums{static_cast<double>(mesh.vertices.nb()), static_cast<double>(mesh.facets.nb()), 0.0, 0.0, 0.0, 0.0, 0.0};
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        const glm::vec3 p = point_of(mesh, v);
        sums[2] += p.x;
        sums[3] += p.y;
        sums[4] += p.z;
        sums[5] += glm::length(p);
        sums[6] += static_cast<double>(v) * (static_cast<double>(p.x) + (2.0 * p.y) + (3.0 * p.z));
    }
    return sums;
}

void expect_fingerprint(const Kit_parameter_values& values, const std::array<double, 7>& expected)
{
    const std::array<double, 7> actual = position_fingerprint(*generate(values));
    for (std::size_t i = 0; i < actual.size(); ++i) {
        EXPECT_NEAR(actual[i], expected[i], 1.0e-3 + (1.0e-6 * std::abs(expected[i])))
            << values.to_canonical_text() << " component " << i << " is " << std::hexfloat << actual[i];
    }
}

// The wind data draws from a random stream of its own: the positions of a fixed seed are those of the generators
// before they emitted wind data.
TEST(Kit_nature_shapes, wind_data_leaves_tree_and_bush_positions_unchanged)
{
    const Kit_shape_definition& tree = get_shape("nature.tree");
    const std::vector<std::pair<std::string, std::array<double, 7>>> species_fingerprints{
        {"broadleaf", {0x1.f2p+7, 0x1.cap+8, -0x1.5e85e9ecc8p+4, 0x1.d8e87ba4p+8, 0x1.2759a736a4p+4, 0x1.e952fbb8p+8, 0x1.1482614fba36cp+17}},
        {"conifer",   {0x1.3cp+7, 0x1.28p+8, 0x1.2549a6738p+0,  0x1.42fc4ed2p+8, 0x1.3d408c205p+0,  0x1.4a0b9bdbcp+8, 0x1.ddcf1046dceacp+15}},
        {"bare",      {0x1p+8,    0x1.dp+8,  0x1.2d4e53337cp+4, 0x1.0d2ec843p+9, 0x1.c6a924f13p+4,  0x1.13de5517cp+9, 0x1.4adbc765e0398p+17}}
    };
    for (const std::pair<std::string, std::array<double, 7>>& entry : species_fingerprints) {
        Kit_parameter_values values = explicit_values(tree, 7);
        ASSERT_TRUE(values.set_enum("species", entry.first));
        expect_fingerprint(values, entry.second);
    }
    expect_fingerprint(explicit_values(get_shape("nature.bush"), 7), {0x1.f4p+7, 0x1.c8p+8, -0x1.1b42a17f4p+3, 0x1.629088228p+6, 0x1.069a44c54p+2, 0x1.fe5f7d438p+6, 0x1.ad1a00baf7dp+14});
}

// The wind values of one vertex.
class Vertex_wind
{
public:
    glm::vec3 root  {0.0f};
    float     w1    {0.0f};
    glm::vec3 axis  {0.0f};
    float     phase {0.0f};
    float     flex  {0.0f};
};

// Every vertex's wind values; fails when a vertex lacks an attribute.
[[nodiscard]] auto read_vertex_wind(const GEO::Mesh& mesh) -> std::vector<Vertex_wind>
{
    const erhe::geometry::Mesh_attributes attributes{mesh};
    std::vector<Vertex_wind> out;
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        EXPECT_TRUE(attributes.vertex_wind_branch_origin.has(v) && attributes.vertex_wind_branch_axis.has(v) && attributes.vertex_wind_leaf.has(v)) << "vertex " << v;
        const GEO::vec4f origin = attributes.vertex_wind_branch_origin.try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        const GEO::vec4f axis   = attributes.vertex_wind_branch_axis  .try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        const GEO::vec4f leaf   = attributes.vertex_wind_leaf         .try_get(v).value_or(GEO::vec4f{0.0f, 0.0f, 0.0f, 0.0f});
        out.push_back(Vertex_wind{
            .root  = glm::vec3{origin.x, origin.y, origin.z},
            .w1    = origin.w,
            .axis  = glm::vec3{axis.x, axis.y, axis.z},
            .phase = axis.w,
            .flex  = leaf.z
        });
    }
    return out;
}

// The slot of every vertex, from the facets that use it.
[[nodiscard]] auto read_vertex_slots(const GEO::Mesh& mesh) -> std::vector<uint32_t>
{
    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(mesh, facet_slots);
    std::vector<uint32_t> vertex_slots(mesh.vertices.nb(), 0u);
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        for (GEO::index_t c = 0; c < mesh.facets.nb_vertices(f); ++c) {
            vertex_slots[mesh.facets.vertex(f, c)] = facet_slots[f];
        }
    }
    return vertex_slots;
}

// The vertices of each branch (same root and axis), in index order, in the order the branches first appear.
[[nodiscard]] auto group_branches(const std::vector<Vertex_wind>& wind) -> std::vector<std::vector<uint32_t>>
{
    std::vector<std::vector<uint32_t>> groups;
    for (uint32_t v = 0; v < wind.size(); ++v) {
        if (glm::length(wind[v].axis) == 0.0f) {
            continue;
        }
        bool found = false;
        for (std::vector<uint32_t>& group : groups) {
            if ((wind[group.front()].root == wind[v].root) && (wind[group.front()].axis == wind[v].axis)) {
                group.push_back(v);
                found = true;
                break;
            }
        }
        if (!found) {
            groups.push_back({v});
        }
    }
    return groups;
}

// A limb's branch: its first ring (the leading w1 = 0 vertices) is centred on the root at w1 = 0, its rings keep one w1
// each rising to 1 at the last ring, whose centre is the tip; what follows the limb (clumps, forks) has one w1 each part.
void expect_limb_branch(const GEO::Mesh& mesh, const std::vector<Vertex_wind>& wind, const std::vector<uint32_t>& group, const std::size_t attached_bark_ring)
{
    const Vertex_wind& branch = wind[group.front()];
    std::size_t sides = 0;
    while ((sides < group.size()) && (wind[group[sides]].w1 == 0.0f)) {
        ++sides;
    }
    ASSERT_GE(sides, 3u);
    ASSERT_GE(group.size(), (3 * sides) + 2);
    const float scale = 1.0e-4f * (1.0f + glm::length(branch.root) + glm::length(branch.axis));
    std::array<glm::vec3, 3> ring_centers{};
    std::array<float, 3>     ring_w1{};
    for (std::size_t r = 0; r < 3; ++r) {
        ring_w1[r] = wind[group[r * sides]].w1;
        for (std::size_t i = 0; i < sides; ++i) {
            const uint32_t v = group[(r * sides) + i];
            EXPECT_EQ(group[(r * sides) + i], group.front() + static_cast<uint32_t>((r * sides) + i)) << "the limb's rings are consecutive";
            EXPECT_EQ(wind[v].w1, ring_w1[r]) << "ring " << r;
            ring_centers[r] += point_of(mesh, v) / static_cast<float>(sides);
        }
    }
    EXPECT_EQ(ring_w1[0], 0.0f);
    EXPECT_GT(ring_w1[1], 0.0f);
    EXPECT_LT(ring_w1[1], 1.0f);
    EXPECT_EQ(ring_w1[2], 1.0f);
    EXPECT_LT(glm::length(ring_centers[0] - branch.root), scale) << "the root is the first ring's centre";
    EXPECT_LT(glm::length(ring_centers[2] - (branch.root + branch.axis)), scale) << "the tip is the last ring's centre";
    EXPECT_EQ(wind[group[3 * sides]].w1, 0.0f);       // the bottom cap point
    EXPECT_EQ(wind[group[(3 * sides) + 1]].w1, 1.0f); // the top cap point
    EXPECT_GE(branch.root.y, 0.0f);
    EXPECT_GE(branch.phase, 0.0f);
    EXPECT_LT(branch.phase, 1.0f);
    EXPECT_EQ(branch.flex, 1.0f);
    const std::vector<uint32_t> slots = read_vertex_slots(mesh);
    for (std::size_t k = (3 * sides) + 2; k < group.size(); ++k) {
        const uint32_t v = group[k];
        const float expected = (slots[v] == slots[group.front()]) ? ring_w1[attached_bark_ring] : 1.0f;
        EXPECT_EQ(wind[v].w1, expected) << "attached vertex " << v;
    }
}

[[nodiscard]] auto tree_values(const std::string& species, const int seed) -> Kit_parameter_values
{
    Kit_parameter_values values = explicit_values(get_shape("nature.tree"), seed);
    EXPECT_TRUE(values.set_enum("species", species));
    return values;
}

// The trunk is built first and stays level 0: every vertex before the first branch vertex has a zero axis.
void expect_level0_trunk(const std::vector<Vertex_wind>& wind, const std::vector<std::vector<uint32_t>>& groups)
{
    ASSERT_FALSE(groups.empty());
    const uint32_t first_branch_vertex = groups.front().front();
    EXPECT_GE(first_branch_vertex, (5u * 4u) + 2u); // five trunk stations of at least four points and the caps
    for (uint32_t v = 0; v < first_branch_vertex; ++v) {
        EXPECT_EQ(glm::length(wind[v].axis), 0.0f) << "trunk vertex " << v;
    }
}

// Broadleaf and bare: every limb from the trunk is a branch; its clump (and the bare tree's fork) follows it.
TEST(Kit_nature_wind, tree_limbs_are_branches_their_clumps_follow)
{
    for (const std::string species : {"broadleaf", "bare"}) {
        for (const int seed : {1, 7, 23}) {
            const Kit_parameter_values values = tree_values(species, seed);
            SCOPED_TRACE(values.to_canonical_text());
            const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
            const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
            const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
            EXPECT_GE(groups.size(), 3u);
            expect_level0_trunk(wind, groups);
            for (const std::vector<uint32_t>& group : groups) {
                // The bare tree's fork leaves the limb's elbow (ring 1).
                expect_limb_branch(*mesh, wind, group, 1);
            }
        }
    }
}

// Conifer: each column of a tier's skirt is a branch from the trunk's axis to its rim point.
TEST(Kit_nature_wind, conifer_tier_columns_are_branches_from_the_trunk)
{
    for (const int seed : {1, 7, 23}) {
        const Kit_parameter_values values = tree_values("conifer", seed);
        SCOPED_TRACE(values.to_canonical_text());
        const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
        const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
        const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
        EXPECT_GE(groups.size(), 4u * 5u);
        expect_level0_trunk(wind, groups);
        // The tiers: columns sharing one root, in index order.
        std::vector<std::vector<const std::vector<uint32_t>*>> tiers;
        for (const std::vector<uint32_t>& group : groups) {
            ASSERT_EQ(group.size(), 3u);
            if (tiers.empty() || (wind[tiers.back().front()->front()].root != wind[group.front()].root)) {
                tiers.emplace_back();
            }
            tiers.back().push_back(&group);
        }
        EXPECT_GE(tiers.size(), 4u);
        for (const std::vector<const std::vector<uint32_t>*>& tier : tiers) {
            const std::size_t sides       = tier.size();
            const Vertex_wind& first      = wind[tier.front()->front()];
            const float        tier_length = glm::length(first.axis);
            float              longest_rim = 0.0f;
            EXPECT_GT(first.root.y, 0.0f);
            for (std::size_t i = 0; i < sides; ++i) {
                const std::vector<uint32_t>& group  = *tier[i];
                const Vertex_wind&           branch = wind[group.front()];
                // One axis length per tier: one resonance and amplitude scale around the closed skirt.
                EXPECT_NEAR(glm::length(branch.axis), tier_length, 1.0e-5f * tier_length) << "column " << i;
                // The phase runs one turn around the tier.
                const float turns = branch.phase - first.phase - (static_cast<float>(i) / static_cast<float>(sides));
                EXPECT_NEAR(turns - std::round(turns), 0.0f, 1.0e-5f) << "column " << i;
                // The rim point lies on the column's axis at its w1.
                const glm::vec3 rim = point_of(*mesh, group[1]);
                EXPECT_LT(glm::length(rim - (branch.root + (wind[group[1]].w1 * branch.axis))), 1.0e-4f * tier_length) << "column " << i;
                longest_rim = std::max(longest_rim, wind[group[1]].w1);
                for (const uint32_t v : group) {
                    EXPECT_GE(wind[v].w1, 0.0f);
                    EXPECT_LE(wind[v].w1, 1.0f);
                }
            }
            EXPECT_FLOAT_EQ(longest_rim, 1.0f);
        }
    }
}

// Bush: each twig is a branch like a limb, each lower clump a branch up from its base on the ground.
TEST(Kit_nature_wind, bush_twigs_and_lower_clumps_are_branches)
{
    const Kit_shape_definition& bush = get_shape("nature.bush");
    for (const int seed : {1, 7, 23}) {
        const Kit_parameter_values values = explicit_values(bush, seed);
        SCOPED_TRACE(values.to_canonical_text());
        const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
        const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
        const std::vector<uint32_t>              slots  = read_vertex_slots(*mesh);
        const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
        int twig_count = 0;
        for (const std::vector<uint32_t>& group : groups) {
            const Vertex_wind& branch = wind[group.front()];
            EXPECT_GE(branch.root.y, 0.0f);
            if (slots[group.front()] == 1u) {
                expect_limb_branch(*mesh, wind, group, 1);
                ++twig_count;
            } else {
                EXPECT_EQ(branch.root.y, 0.0f);
                float lowest_w1 = 1.0f;
                for (const uint32_t v : group) {
                    EXPECT_GE(wind[v].w1, 0.0f);
                    EXPECT_LE(wind[v].w1, 1.0f);
                    if (point_of(*mesh, v).y == 0.0f) {
                        lowest_w1 = std::min(lowest_w1, wind[v].w1);
                        EXPECT_EQ(wind[v].w1, 0.0f) << "a base vertex on the ground";
                    }
                }
                EXPECT_EQ(lowest_w1, 0.0f);
            }
        }
        EXPECT_EQ(twig_count, values.get_int("twigs"));
        // The heart clump on the origin is level 0.
        EXPECT_EQ(glm::length(wind[0].axis), 0.0f);
    }
}

// make_kit_geometry() and make_kit_part_geometries() keep the wind attributes on every vertex.
TEST(Kit_nature_wind, kit_geometry_keeps_the_wind_attributes_through_the_slot_split)
{
    std::vector<Kit_parameter_values> cases{tree_values("broadleaf", 7), tree_values("conifer", 7), tree_values("bare", 7), explicit_values(get_shape("nature.bush"), 7)};
    for (const Kit_parameter_values& values : cases) {
        SCOPED_TRACE(values.to_canonical_text());
        const std::shared_ptr<erhe::geometry::Geometry> whole = editor::make_kit_geometry(values);
        std::vector<std::shared_ptr<erhe::geometry::Geometry>> parts;
        EXPECT_EQ(editor::make_kit_part_geometries(values, parts), "");
        std::size_t whole_branch_vertices = 0;
        for (const Vertex_wind& vertex : read_vertex_wind(whole->get_mesh())) {
            whole_branch_vertices += (glm::length(vertex.axis) > 0.0f) ? 1u : 0u;
        }
        std::size_t branch_vertices = 0;
        for (const std::shared_ptr<erhe::geometry::Geometry>& part : parts) {
            for (const Vertex_wind& vertex : read_vertex_wind(part->get_mesh())) {
                branch_vertices += (glm::length(vertex.axis) > 0.0f) ? 1u : 0u;
                EXPECT_GE(vertex.root.y, 0.0f);
            }
        }
        EXPECT_GT(branch_vertices, 0u);
        // Every slot keeps the branch vertices of its facets: no vertex is shared between the slots of these shapes.
        EXPECT_EQ(branch_vertices, whole_branch_vertices);
    }
}

} // anonymous namespace
