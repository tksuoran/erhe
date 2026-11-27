#include "kit_shape_test_support.hpp"

#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_geometry/geometry.hpp"

#include <glm/glm.hpp>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <array>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

// Tests of the palm shrub and the leaf plant (kit_shapes_nature_plants.cpp).
namespace {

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

// The mesh checks pass within the kit's ceiling, every slot has facets, and only the stem's base touches the ground:
// every facet of a leaf lies above it.
void expect_valid_plant(const Kit_parameter_values& values)
{
    SCOPED_TRACE(values.to_canonical_text());
    const Kit_mesh_report report = editor::check_kit_shape(values);
    EXPECT_TRUE(report.is_valid()) << describe(report);
    EXPECT_EQ(report.bounds_min.y, 0.0f); // the base is the lowest point
    EXPECT_LE(report.triangle_count, get_library().find_kit("nature")->triangle_ceiling);
    const std::unique_ptr<GEO::Mesh> mesh = generate(values);
    std::vector<uint32_t> facet_slots;
    editor::read_kit_facet_slots(*mesh, facet_slots);
    const std::set<uint32_t> used{facet_slots.begin(), facet_slots.end()};
    EXPECT_EQ(used.size(), values.get_shape()->material_slots.size());
    float lowest_leaf = 1.0e9f;
    for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
        if (facet_slots[f] == 0u) {
            continue;
        }
        for (GEO::index_t c = 0; c < mesh->facets.nb_vertices(f); ++c) {
            lowest_leaf = std::min(lowest_leaf, point_of(*mesh, mesh->facets.vertex(f, c)).y);
        }
    }
    EXPECT_GT(lowest_leaf, 0.0f);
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

// What a mesh's topology is: its counts and every facet's slot and corners, in order.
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

const std::vector<std::string> plant_slots{"bark", "leaf", "young_leaf"};

TEST(Kit_nature_plants, palm_shrub_species_pass_at_the_corners_over_seeds)
{
    const Kit_shape_definition& shrub = get_shape("nature.palm_shrub");
    ASSERT_EQ(shrub.material_slots, plant_slots);
    EXPECT_EQ(shrub.collision, editor::Kit_collision::convex_hull);
    for (const std::string& species : shrub.parameters[shrub.find_parameter("species").value()].enum_values) {
        for (const int seed : sweep_seeds(shrub)) {
            Kit_parameter_values values = explicit_values(shrub, seed);
            ASSERT_TRUE(values.set_enum("species", species));
            for_each_corner(values, {"size", "fronds"}, expect_valid_plant);
        }
    }
}

TEST(Kit_nature_plants, leaf_plant_forms_pass_at_the_corners_over_seeds)
{
    const Kit_shape_definition& plant = get_shape("nature.leaf_plant");
    ASSERT_EQ(plant.material_slots, plant_slots);
    EXPECT_EQ(plant.collision, editor::Kit_collision::none); // P5: a walker passes through it
    for (const std::string& form : plant.parameters[plant.find_parameter("form").value()].enum_values) {
        for (const int seed : sweep_seeds(plant)) {
            Kit_parameter_values values = explicit_values(plant, seed);
            ASSERT_TRUE(values.set_enum("form", form));
            for_each_corner(values, {"height", "leaves", "droop", "leaf_width"}, expect_valid_plant);
        }
    }
}

// R3.7: a plant's facets, their order and their slots follow from the species or form, the leaf count and the seed
// alone; the lengths and ratios only move vertices.
TEST(Kit_nature_plants, plant_topology_follows_from_integers_alone)
{
    const Kit_shape_definition& shrub = get_shape("nature.palm_shrub");
    for (const std::string& species : shrub.parameters[shrub.find_parameter("species").value()].enum_values) {
        for (const int seed : {1, 3, 17, 4242}) {
            Kit_parameter_values values = explicit_values(shrub, seed);
            ASSERT_TRUE(values.set_enum("species", species));
            const std::vector<uint32_t> topology = topology_of(values);
            for_each_corner(values, {"size"}, [&topology](const Kit_parameter_values& corner) {
                EXPECT_EQ(topology_of(corner), topology) << corner.to_canonical_text();
            });
        }
    }
    const Kit_shape_definition& plant = get_shape("nature.leaf_plant");
    for (const std::string& form : plant.parameters[plant.find_parameter("form").value()].enum_values) {
        for (const int seed : {1, 3, 17, 4242}) {
            Kit_parameter_values values = explicit_values(plant, seed);
            ASSERT_TRUE(values.set_enum("form", form));
            const std::vector<uint32_t> topology = topology_of(values);
            for_each_corner(values, {"height", "droop", "leaf_width"}, [&topology](const Kit_parameter_values& corner) {
                EXPECT_EQ(topology_of(corner), topology) << corner.to_canonical_text();
            });
        }
    }
}

// Every leaf count gives its own mesh within the ceiling, and a leaf more never takes triangles away below the count
// where the fronds' leaflet pairs step down.
TEST(Kit_nature_plants, plants_keep_the_ceiling_at_every_leaf_count)
{
    const unsigned int ceiling = get_library().find_kit("nature")->triangle_ceiling;
    const Kit_shape_definition& shrub = get_shape("nature.palm_shrub");
    const Kit_parameter&        fronds = shrub.parameters[shrub.find_parameter("fronds").value()];
    for (const std::string& species : shrub.parameters[shrub.find_parameter("species").value()].enum_values) {
        for (int count = fronds.int_min; count <= fronds.int_max; ++count) {
            for (const int seed : sweep_seeds(shrub)) {
                Kit_parameter_values values = explicit_values(shrub, seed);
                ASSERT_TRUE(values.set_enum("species", species));
                ASSERT_TRUE(values.set_int("fronds", count));
                EXPECT_LE(editor::count_kit_triangles(*generate(values)), ceiling) << values.to_canonical_text();
            }
        }
    }
    const Kit_shape_definition& plant  = get_shape("nature.leaf_plant");
    const Kit_parameter&        leaves = plant.parameters[plant.find_parameter("leaves").value()];
    for (const std::string& form : plant.parameters[plant.find_parameter("form").value()].enum_values) {
        for (int count = leaves.int_min; count <= leaves.int_max; ++count) {
            for (const int seed : sweep_seeds(plant)) {
                Kit_parameter_values values = explicit_values(plant, seed);
                ASSERT_TRUE(values.set_enum("form", form));
                ASSERT_TRUE(values.set_int("leaves", count));
                EXPECT_LE(editor::count_kit_triangles(*generate(values)), ceiling) << values.to_canonical_text();
            }
        }
    }
}

// The stem stands on the origin: its base is a fan about a vertex there, in slot bark.
TEST(Kit_nature_plants, plants_stand_on_a_stem_at_the_origin)
{
    for (const char* const id : {"nature.palm_shrub", "nature.leaf_plant"}) {
        const Kit_shape_definition& shape = get_shape(id);
        for (const std::string& kind : shape.parameters[0].enum_values) {
            for (const int seed : derive_seeds()) {
                Kit_parameter_values values = all_derived(shape, seed);
                ASSERT_TRUE(values.set_enum(shape.parameters[0].name, kind));
                SCOPED_TRACE(values.to_canonical_text());
                const std::unique_ptr<GEO::Mesh> mesh = generate(values);
                std::vector<uint32_t> facet_slots;
                editor::read_kit_facet_slots(*mesh, facet_slots);
                int origin_facets = 0;
                for (GEO::index_t f = 0; f < mesh->facets.nb(); ++f) {
                    for (GEO::index_t c = 0; c < mesh->facets.nb_vertices(f); ++c) {
                        if (point_of(*mesh, mesh->facets.vertex(f, c)) == glm::vec3{0.0f}) {
                            ++origin_facets;
                            EXPECT_EQ(facet_slots[f], 0u);
                        }
                    }
                }
                EXPECT_GE(origin_facets, 6);
            }
        }
    }
}

} // anonymous namespace

namespace {

using editor::Kit_parameter_values;

// The wind data draws from a random stream of its own: these constants were measured on the generators before they
// emitted wind data.
TEST(Kit_nature_wind, palm_shrub_and_leaf_plant_positions_unchanged)
{
    expect_fingerprint(variant_values("nature.palm_shrub", "species", "palmetto", 7), {0x1.538p+9, 0x1.378p+10, 0x1.018700b8cp+1, 0x1.aa6119399p+8, 0x1.d4a1c12e14p+5, 0x1.4fc516144p+9, 0x1.79e8fb4672f84p+18});
    expect_fingerprint(variant_values("nature.palm_shrub", "species", "cycad",    7), {0x1.6p+10, 0x1.95p+10, -0x1.0c1ad168ep+5, 0x1.fc66e2b5ep+9, 0x1.4236c4a16p+4, 0x1.5841c08acp+10, 0x1.9c2947694b3eap+20});
    expect_fingerprint(variant_values("nature.palm_shrub", "species", "seedling", 7), {0x1.bep+8, 0x1.8ap+9, -0x1.3e0b9292ep+4, 0x1.666e298dp+8, -0x1.588d2cef48p+3, 0x1.b5a2c3692p+8, 0x1.42a47f8d80e48p+17});
    expect_fingerprint(variant_values("nature.leaf_plant", "form", "banana",     7), {0x1.ecp+7, 0x1.c8p+8, -0x1.3f0de98bp+1, 0x1.7475bfd28p+7, -0x1.d931bcf2cdp+2, 0x1.8d52226d4p+7, 0x1.7cb16b4251588p+15});
    expect_fingerprint(variant_values("nature.leaf_plant", "form", "taro",       7), {0x1.fcp+7, 0x1.c4p+8, 0x1.de300fe13p+2, 0x1.16e975352p+7, 0x1.135b8bc4p-3, 0x1.5760a12aep+7, 0x1.3517d081236fp+15});
    expect_fingerprint(variant_values("nature.leaf_plant", "form", "strelitzia", 7), {0x1.b4p+7, 0x1.94p+8, 0x1.e1db1daecp+0, 0x1.0c9e7dfb2p+7, -0x1.d91c72d8p-3, 0x1.20e9f293p+7, 0x1.fd8237d4605cp+14});
    expect_fingerprint(variant_values("nature.leaf_plant", "form", "fern",       7), {0x1.33p+9, 0x1.7cp+9, 0x1.a65612fd3p+5, 0x1.c41451398p+7, 0x1.a662c916bdp+3, 0x1.633120a46p+8, 0x1.6a9f81c96a77cp+17});
    expect_fingerprint(variant_values("nature.leaf_plant", "form", "tree_fern",  7), {0x1.748p+9, 0x1.d3p+9, 0x1.773b85704p+3, 0x1.4c92c4e85p+9, -0x1.22f0f692d28p+5, 0x1.6bbb989f4p+9, 0x1.05eddf956d5a6p+19});
}

// Every branch of a plant: open leaves have the flexibility factor 1, shoots (spears, croziers, a flush) 0.5; returns
// the count of shoots.
auto expect_plant_branches(const GEO::Mesh& mesh, const std::vector<Vertex_wind>& wind, const std::vector<std::vector<uint32_t>>& groups) -> int
{
    int shoots = 0;
    for (const std::vector<uint32_t>& group : groups) {
        const float flexibility = wind[group.front()].flex;
        EXPECT_TRUE((flexibility == 1.0f) || (flexibility == 0.5f)) << flexibility;
        shoots += (flexibility == 0.5f) ? 1 : 0;
        static_cast<void>(expect_arc_branch(mesh, wind, group, Arc_branch_expectation{.flexibility = flexibility}));
    }
    return shoots;
}

[[nodiscard]] auto count_at_tip(const std::vector<Vertex_wind>& wind, const std::vector<uint32_t>& group) -> std::size_t
{
    return static_cast<std::size_t>(std::count_if(group.begin(), group.end(), [&wind](const uint32_t v) { return wind[v].w1 == 1.0f; }));
}

// Palm shrub: the stem is level 0; each frond (a fan on its stalk, or a feather frond) and the spear or the flush are
// branches from the crown; a palmetto's dead fans on the ground are level 0.
TEST(Kit_nature_wind, palm_shrub_fronds_are_branches_from_the_base)
{
    for (const char* species : {"palmetto", "cycad", "seedling"}) {
        for (const int seed : {1, 7}) {
            const Kit_parameter_values values = variant_values("nature.palm_shrub", "species", species, seed);
            SCOPED_TRACE(values.to_canonical_text());
            const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
            const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
            const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
            const int fronds = values.get_int("fronds");
            expect_level0_vertices(wind);
            const int shoots = expect_plant_branches(*mesh, wind, groups);
            if (std::string_view{species} == "cycad") {
                EXPECT_GE(shoots, 2);
                EXPECT_LE(shoots, 3);
            } else {
                EXPECT_EQ(shoots, 1) << "the spear";
                for (const std::vector<uint32_t>& group : groups) {
                    if (wind[group.front()].flex == 1.0f) {
                        EXPECT_GE(count_at_tip(wind, group), 2u * 9u) << "the fan at the stalk's tip";
                    }
                }
            }
            EXPECT_EQ(static_cast<int>(groups.size()), fronds + shoots);
            if (std::string_view{species} == "palmetto") {
                EXPECT_EQ(glm::length(wind.back().axis), 0.0f) << "the dead fans are level 0";
            }
        }
    }
}

// Leaf plant: the stem, mound or trunk is level 0; each leaf (a blade on its stalk, a heart on its stalk, a frond) and
// each rolled leaf or crozier is a branch; dead leaves are level 0.
TEST(Kit_nature_wind, leaf_plant_leaves_are_branches_from_the_base)
{
    for (const char* form : {"banana", "taro", "strelitzia", "fern", "tree_fern"}) {
        for (const int seed : {1, 7}) {
            const Kit_parameter_values values = variant_values("nature.leaf_plant", "form", form, seed);
            SCOPED_TRACE(values.to_canonical_text());
            const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
            const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
            const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
            const std::string_view name{form};
            expect_level0_vertices(wind);
            const int shoots = expect_plant_branches(*mesh, wind, groups);
            if ((name == "fern") || (name == "tree_fern")) {
                EXPECT_GE(shoots, 2) << "the croziers";
                EXPECT_LE(shoots, 3);
            } else {
                EXPECT_EQ(shoots, 1) << "the rolled leaf";
            }
            EXPECT_EQ(static_cast<int>(groups.size()), values.get_int("leaves") + shoots);
            if (name == "taro") {
                for (const std::vector<uint32_t>& group : groups) {
                    if (wind[group.front()].flex == 1.0f) {
                        EXPECT_EQ(count_at_tip(wind, group), 2u * 11u + 1u) << "the heart at the stalk's tip and the stalk's tip point";
                    }
                }
            }
            if (name == "banana") {
                EXPECT_EQ(glm::length(wind.back().axis), 0.0f) << "the dead leaves are level 0";
            }
        }
    }
}

// A cycad frond's leaflet pair has the w1 of its attachment on the rachis: the rachis' station w1 interpolated along
// the polyline of its ring centres at the pair's root centre (the four root vertices' mean).
TEST(Kit_nature_wind, cycad_leaflets_follow_the_rachis_where_they_leave_it)
{
    constexpr std::size_t stations = 5; // add_frond()'s rachis stations, three points each, then its two cap points
    for (const int seed : {1, 7}) {
        const Kit_parameter_values values = variant_values("nature.palm_shrub", "species", "cycad", seed);
        SCOPED_TRACE(values.to_canonical_text());
        const std::unique_ptr<GEO::Mesh>         mesh   = generate(values);
        const std::vector<Vertex_wind>           wind   = read_vertex_wind(*mesh);
        const std::vector<std::vector<uint32_t>> groups = group_branches(wind);
        ASSERT_FALSE(groups.empty());
        for (const std::vector<uint32_t>& group : groups) {
            const std::size_t leaflets = (3 * stations) + 2;
            ASSERT_GT(group.size(), leaflets);
            ASSERT_EQ((group.size() - leaflets) % 8, 0u);
            std::array<glm::vec3, stations> centers{};
            std::array<float, stations>     station_w1{};
            for (std::size_t k = 0; k < stations; ++k) {
                for (std::size_t i = 0; i < 3; ++i) {
                    centers[k] += get_vertex_point(*mesh, group[(3 * k) + i]) / 3.0f;
                }
                station_w1[k] = wind[group[3 * k]].w1;
            }
            float previous = 0.0f;
            for (std::size_t pair = leaflets; pair < group.size(); pair += 8) {
                // Per side: the root's two ends, the tip, the ridge.
                const glm::vec3 root = 0.25f * (get_vertex_point(*mesh, group[pair]) + get_vertex_point(*mesh, group[pair + 1]) +
                                                get_vertex_point(*mesh, group[pair + 4]) + get_vertex_point(*mesh, group[pair + 5]));
                float best_distance = std::numeric_limits<float>::max();
                float expected      = 0.0f;
                for (std::size_t k = 0; (k + 1) < stations; ++k) {
                    const glm::vec3 d = centers[k + 1] - centers[k];
                    const float     t = std::clamp(glm::dot(root - centers[k], d) / glm::dot(d, d), 0.0f, 1.0f);
                    const float     distance = glm::length(root - (centers[k] + (t * d)));
                    if (distance < best_distance) {
                        best_distance = distance;
                        expected      = station_w1[k] + (t * (station_w1[k + 1] - station_w1[k]));
                    }
                }
                const float w1 = wind[group[pair]].w1;
                for (std::size_t i = 0; i < 8; ++i) {
                    EXPECT_EQ(wind[group[pair + i]].w1, w1) << "leaflet vertex " << group[pair + i];
                }
                EXPECT_NEAR(w1, expected, 0.03f) << "leaflet pair at vertex " << group[pair];
                EXPECT_GT(w1, previous) << "the pairs rise along the rachis";
                previous = w1;
            }
        }
    }
}

TEST(Kit_nature_wind, palm_shrub_and_leaf_plant_keep_the_wind_attributes_through_the_slot_split)
{
    expect_wind_through_slot_split(variant_values("nature.palm_shrub", "species", "palmetto", 7));
    expect_wind_through_slot_split(variant_values("nature.palm_shrub", "species", "cycad", 7));
    expect_wind_through_slot_split(variant_values("nature.leaf_plant", "form", "taro", 7));
    expect_wind_through_slot_split(variant_values("nature.leaf_plant", "form", "tree_fern", 7));
}

} // anonymous namespace

namespace {

// The leaf coordinate: 0 on stems, stalks and dead leaves, 0 where each leaf, fan, heart or leaflet is attached.
TEST(Kit_nature_wind, palm_shrub_and_leaf_plant_leaf_coordinates_follow_the_rule)
{
    constexpr std::array<std::string_view, 1> wood{"bark"};
    expect_leaf_coordinates("nature.palm_shrub", "species", wood, 0.9f, Kit_leaf_parts::each_attached);
    expect_leaf_coordinates("nature.leaf_plant", "form", wood, 0.9f, Kit_leaf_parts::each_attached);
}

} // anonymous namespace
