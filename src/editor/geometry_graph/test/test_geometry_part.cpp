#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/test/kit_mesh_bits.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace editor;
using json = nlohmann::json;

// Nodes in a row: the first output of each feeds the first input of the next.
class Chain
{
public:
    using Step = std::pair<std::string, json>;

    explicit Chain(const std::vector<Step>& steps)
    {
        for (const Step& step : steps) {
            add(step.first, step.second);
            if (m_nodes.size() > 1) {
                link(m_nodes.size() - 2, m_nodes.size() - 1, 0);
            }
        }
    }
    ~Chain() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            m_graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object()) -> std::size_t
    {
        const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(test::get_empty_context(), type);
        EXPECT_EQ(node->refuse_parameters(parameters), "") << type;
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        m_graph.register_node(node.get());
        return m_nodes.size() - 1;
    }
    void link(const std::size_t source, const std::size_t sink, const std::size_t slot)
    {
        ASSERT_NE(m_graph.connect(&m_nodes[source]->get_output_pins().at(0), &m_nodes[sink]->get_input_pins().at(slot)), nullptr);
    }
    void link_pin(const std::size_t source, const std::size_t sink, const std::string_view name)
    {
        const auto pin = std::ranges::find_if(m_nodes[sink]->get_input_pins(), [name](const erhe::graph::Pin& input) { return input.get_name() == name; });
        ASSERT_NE(pin, m_nodes[sink]->get_input_pins().end()) << name;
        ASSERT_NE(m_graph.connect(&m_nodes[source]->get_output_pins().at(0), &*pin), nullptr) << name;
    }
    auto run() -> Geometry_graph_node& // the last node
    {
        m_graph.evaluate();
        return *m_nodes.back();
    }
    [[nodiscard]] auto get_graph() const -> const Geometry_graph& { return m_graph; }
    [[nodiscard]] auto get_node(const std::size_t index) const -> Geometry_graph_node& { return *m_nodes[index]; }

private:
    Geometry_graph                                    m_graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

void write_part(const Geometry_graph_node& node, GEO::Mesh& mesh)
{
    const std::shared_ptr<const Kit_part_list> part = node.get_output(0).get_part();
    ASSERT_TRUE(part);
    Kit_mesh_builder builder;
    run_kit_part_list(*part, builder);
    builder.write(mesh);
}

} // anonymous namespace

// The canvas of a kit shape and its instances show the same mesh; a scene's own graph takes the fast way.
TEST(Geometry_part, a_graph_with_a_shape_output_cuts_repeatably)
{
    using erhe::geometry::operation::Boolean_mode;
    Chain scene_graph{{{"mesh_box", json::object()}}};
    scene_graph.run();
    EXPECT_EQ(scene_graph.get_graph().get_boolean_mode(), Boolean_mode::fast);
    Chain shape_graph{{{"mesh_box", json::object()}}};
    shape_graph.add("shape_output");
    shape_graph.run();
    EXPECT_EQ(shape_graph.get_graph().get_boolean_mode(), Boolean_mode::repeatable);
}

TEST(Geometry_part, geometry_is_a_part_or_the_node_says_why)
{
    class Case
    {
    public:
        std::vector<Chain::Step> steps;
        const char*              problem; // null: a valid mesh
    };
    const json none = json::object();
    const std::vector<Case> cases{
        {{{"mesh_box", none}},                                                       nullptr},
        {{{"mesh_box", {{"subdivisions", {0, 0, 0}}}}, {"conway_chamfer", none}},     nullptr},
        {{{"mesh_sphere", none}, {"triangulate", none}},                             nullptr},
        {{{"mesh_torus", none}},                                                     nullptr},
        {{{"mesh_cone", none}},                                                      nullptr},
        {{{"prism", none}, {"part_to_geometry", none}, {"conway_kis", none}},        nullptr},
        {{{"mesh_box", none}, {"subdivide", none}, {"subdivide", none}},             "faces are not flat; put a Triangulate node before it"},
        {{{"mesh_box", none}, {"subdivide", {{"iterations", 2}}}, {"triangulate", none}}, nullptr},
        {{{"mesh_box", none}, {"subdivide", {{"iterations", 5}}}},                   "triangles; a part takes at most 4000"},
        {{{"mesh_disc", none}},                                                      "the geometry is open at 32 edges, where a part is closed all around"},
        {{{"mesh_box", none}, {"conway_gyro", none}},                                nullptr}, // faces with a straight corner, which are divided
        {{{"mesh_box", none}, {"reverse", none}},                                    "the faces look inward; put a Reverse node before it"},
        {{{"kit_map", none}},                                                        "no geometry reaches it"},
    };
    for (const Case& entry : cases) {
        std::vector<Chain::Step> steps = entry.steps;
        steps.push_back({"geometry_part", none});
        std::string name;
        for (const Chain::Step& step : steps) {
            name += step.first + " ";
        }
        Chain                      chain{steps};
        const Geometry_graph_node& node    = chain.run();
        const std::string          problem = node.get_evaluation_problem();
        const std::shared_ptr<const Kit_part_list> part = node.get_output(0).get_part();
        ASSERT_TRUE(part) << name;
        if (entry.problem != nullptr) {
            EXPECT_NE(problem.find(entry.problem), std::string::npos) << name << problem;
            ASSERT_NE(part->get_refusal(), nullptr) << name;
            EXPECT_EQ(*part->get_refusal(), problem) << name;
            EXPECT_EQ(node.get_warnings().size(), 1u) << name;
            continue;
        }
        EXPECT_EQ(problem, "") << name;
        GEO::Mesh mesh{3, true};
        write_part(node, mesh);
        const Kit_mesh_report report = check_kit_mesh(mesh);
        EXPECT_TRUE(report.is_valid()) << name << (report.problems.empty() ? "" : report.problems.front());
    }
    Chain surface{{{"mesh_disc", {{"inner_radius", 0.5f}}}, {"geometry_part", {{"mesh_kind", "surface"}}}}};
    EXPECT_EQ(surface.run().get_evaluation_problem(), "");
}

// The rims of a plate with a hole, beveled: the convex faces of its top get corners that are straight or point inward. The part
// divides them, with their slots and in their planes, so the graph needs no Triangulate node.
TEST(Geometry_part, concave_faces_are_divided)
{
    const auto get_areas = [](const GEO::Mesh& mesh) { // by slot
        std::vector<uint32_t> slots;
        read_kit_facet_slots(mesh, slots);
        std::vector<double> areas(4, 0.0);
        for (const GEO::index_t facet : mesh.facets) {
            const GEO::vec3f first = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
            GEO::vec3f       sum{0.0f, 0.0f, 0.0f};
            for (GEO::index_t i = 1; (i + 1) < mesh.facets.nb_vertices(facet); ++i) {
                const GEO::vec3f a = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i))     - first;
                const GEO::vec3f b = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i + 1)) - first;
                sum += GEO::cross(a, b);
            }
            areas.at(slots[facet]) += 0.5 * static_cast<double>(GEO::length(sum));
        }
        return areas;
    };
    for (const float width : {0.05f, 0.1f}) {
        Chain             chain{{}};
        const std::size_t outline = chain.add("region_rectangle", {{"size_x", 2.0f}});
        const std::size_t bore    = chain.add("region_circle",    {{"radius", 0.25f}, {"chord_error", 0.01f}});
        const std::size_t region  = chain.add("region_boolean",   {{"operation", "difference"}});
        const std::size_t solid   = chain.add("extrude_region",   {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}});
        const std::size_t plate   = chain.add("part_to_geometry");
        const std::size_t top     = chain.add("select_tag");
        const std::size_t painted = chain.add("set_material", {{"slot", 3}});
        const std::size_t beveled = chain.add("bevel_edges",  {{"width", width}});
        const std::size_t mapped  = chain.add("kit_map");
        const std::size_t part    = chain.add("geometry_part", {{"slots", "of_facets"}, {"edges", "hard"}});
        chain.link_pin(outline, region,  "a");
        chain.link_pin(bore,    region,  "b");
        chain.link_pin(region,  solid,   "region");
        chain.link_pin(solid,   plate,   "part");
        chain.link_pin(plate,   beveled, "geometry");
        chain.link_pin(top,     beveled, "selection");
        chain.link_pin(beveled, painted, "geometry");
        chain.link_pin(top,     painted, "selection");
        chain.link    (painted, mapped,  0);
        chain.link    (mapped,  part,    0);
        const Geometry_graph_node& node = chain.run();
        EXPECT_EQ(chain.get_node(beveled).get_warnings(), std::vector<std::string>{}) << width;
        const std::shared_ptr<erhe::geometry::Geometry> geometry = chain.get_node(mapped).get_output(0).get_geometry();
        ASSERT_TRUE(geometry);
        const Kit_mesh_report before = check_kit_mesh(geometry->get_mesh());
        ASSERT_GT(before.concave_facets, 0u) << width; // what the part refused
        EXPECT_EQ(before.uneven_facets + before.degenerate_facets + before.open_edges + before.folds, 0u) << width;

        EXPECT_EQ(node.get_evaluation_problem(), "") << width;
        GEO::Mesh mesh{3, true};
        write_part(node, mesh);
        const Kit_mesh_report after = check_kit_mesh(mesh);
        EXPECT_TRUE(after.is_valid()) << width << (after.problems.empty() ? "" : after.problems.front());
        EXPECT_EQ(after.vertex_count, before.vertex_count) << width;
        EXPECT_GT(after.facet_count,  before.facet_count)  << width;
        EXPECT_LT(after.facet_count,  before.triangle_count) << width; // convex faces, not triangles
        const std::vector<double> areas_before = get_areas(geometry->get_mesh());
        const std::vector<double> areas_after  = get_areas(mesh);
        EXPECT_GT(areas_before[3], 1.0) << width;
        for (std::size_t slot = 0; slot < areas_before.size(); ++slot) {
            EXPECT_NEAR(areas_after[slot], areas_before[slot], 1.0e-5) << width << " slot " << slot;
        }
        std::vector<Kit_texture_kind> kinds;
        read_kit_facet_texture_kinds(mesh, kinds);
        EXPECT_EQ(kinds, (std::vector<Kit_texture_kind>(mesh.facets.nb(), Kit_texture_kind::planar))) << width;
    }
}

TEST(Geometry_part, bodies_of_one_point_are_named)
{
    // Two boxes that share a corner point only as positions.
    Chain chain{{{"box", json::object()}, {"part_to_geometry", json::object()}, {"join", json::object()}, {"geometry_part", json::object()}}};
    const std::size_t box  = chain.add("box", {{"lo", {0.5f, 1.0f, 0.5f}}, {"hi", {1.0f, 2.0f, 1.0f}}});
    const std::size_t mesh = chain.add("part_to_geometry");
    chain.link(box, mesh, 0);
    chain.link(mesh, 2, 0);
    static_cast<void>(chain.run());
    const std::string problem = chain.get_node(3).get_evaluation_problem();
    EXPECT_NE(problem.find("a Mesh Boolean node joins bodies that touch"), std::string::npos) << problem;
}

TEST(Geometry_part, polygons_slots_and_normals_stay)
{
    Chain chain{{
        {"box", {{"slot", 2}}}, {"part_to_geometry", json::object()}, {"kit_map", json::object()}, {"geometry_part", {{"slots", "of_facets"}, {"slot", 5}}}
    }};
    const Geometry_graph_node& node = chain.run();
    EXPECT_EQ(node.get_output(0).get_part()->get_slot_count(), 3u);
    GEO::Mesh mesh{3, true};
    write_part(node, mesh);
    EXPECT_EQ(mesh.facets.nb(), 6u);
    EXPECT_EQ(mesh.vertices.nb(), 8u);
    std::vector<uint32_t> slots;
    read_kit_facet_slots(mesh, slots);
    EXPECT_EQ(slots, (std::vector<uint32_t>(6, 2u)));
    std::vector<Kit_texture_kind> kinds;
    read_kit_facet_texture_kinds(mesh, kinds);
    EXPECT_EQ(kinds, (std::vector<Kit_texture_kind>(6, Kit_texture_kind::planar)));

    Chain no_slots{{{"mesh_box", json::object()}, {"geometry_part", {{"slots", "of_facets"}, {"slot", 5}}}}};
    EXPECT_EQ(no_slots.run().get_output(0).get_part()->get_slot_count(), 6u);

    // The normals of the geometry, turned with the frame.
    Chain smooth{{{"mesh_box", {{"subdivisions", {0, 0, 0}}}}, {"smooth_normals", json::object()}, {"geometry_part", {{"edges", "as_given"}}}}};
    const std::size_t frame = smooth.add("frame", {{"form", 1}, {"direction", {0.0f, 0.0f, -1.0f}}});
    smooth.link(frame, 2, 1);
    static_cast<void>(smooth.run());
    GEO::Mesh round{3, true};
    write_part(smooth.get_node(2), round);
    const erhe::geometry::Mesh_attributes attributes{round};
    for (const GEO::index_t corner : round.facet_corners) {
        ASSERT_TRUE(attributes.corner_normal.has(corner));
        const GEO::vec3f normal   = attributes.corner_normal.get(corner);
        const GEO::vec3f position = erhe::geometry::get_pointf(round.vertices, round.facet_corners.vertex(corner));
        EXPECT_NEAR(GEO::dot(normal, GEO::normalize(position)), 1.0f, 1.0e-5f); // a cube about the origin
    }
}

// What a user of the map gets: no seam on flat faces, whose edges are hard; on a round form a seam where the side changes.
TEST(Geometry_part, maps)
{
    const auto check = [](const std::vector<Chain::Step>& source, const char* const map, const char* const edges) -> Kit_texcoord_report {
        std::vector<Chain::Step> steps = source;
        steps.push_back({"kit_map", {{"map", map}}});
        steps.push_back({"geometry_part", {{"edges", edges}}});
        Chain chain{steps};
        const Geometry_graph_node& node = chain.run();
        EXPECT_EQ(node.get_evaluation_problem(), "");
        GEO::Mesh mesh{3, true};
        write_part(node, mesh);
        return check_kit_texcoords(mesh, c_kit_default_hard_edge_degrees);
    };
    const json none = json::object();
    for (const char* const type : {"conway_chamfer", "conway_kis", "conway_dual"}) {
        const Kit_texcoord_report report = check({{"mesh_box", {{"subdivisions", {0, 0, 0}}}}, {type, none}}, "planar", "hard");
        EXPECT_EQ(report.failure_count(), 0u) << type << (report.problems.empty() ? "" : report.problems.front());
    }
    const std::vector<Chain::Step> ball{{"mesh_box", none}, {"subdivide", {{"iterations", 2}}}, {"triangulate", none}};
    const Kit_texcoord_report round = check(ball, "projected", "by_angle");
    EXPECT_EQ(round.missing + round.zero_area + round.mirrored + round.extreme_stretch, 0u);
    EXPECT_GT(round.discontinuous, 0u);
    EXPECT_LT(round.discontinuous, round.facet_count / 5);
    EXPECT_GT(check(ball, "planar", "by_angle").discontinuous, 5 * round.discontinuous); // nearly every edge
}

TEST(Geometry_part, a_boolean_gives_one_mesh)
{
    const auto cut = [](const float x, const float low_y) -> std::vector<uint32_t> {
        Chain chain{{
            {"box", {{"lo", {-2.0f, 0.0f, -0.125f}}, {"hi", {2.0f, 3.0f, 0.125f}}}}, {"part_to_geometry", json::object()},
            {"mesh_boolean", {{"operation", 2}}}, {"kit_map", json::object()}, {"geometry_part", {{"edges", "hard"}}}
        }};
        const std::size_t box  = chain.add("box", {{"lo", {x - 0.5f, low_y, -0.25f}}, {"hi", {x + 0.5f, 2.0f, 0.25f}}});
        const std::size_t mesh = chain.add("part_to_geometry");
        chain.link(box, mesh, 0);
        chain.link(mesh, 2, 1);
        chain.add("shape_output"); // the graph is that of a kit shape
        static_cast<void>(chain.run());
        EXPECT_EQ(chain.get_node(4).get_evaluation_problem(), "") << x << " " << low_y;
        GEO::Mesh result{3, true};
        write_part(chain.get_node(4), result);
        EXPECT_TRUE(check_kit_mesh(result).is_valid()) << x << " " << low_y;
        const Kit_texcoord_report report = check_kit_texcoords(result, c_kit_default_hard_edge_degrees);
        EXPECT_EQ(report.failure_count(), 0u) << x << " " << low_y << (report.problems.empty() ? "" : report.problems.front());
        return kit_test::get_mesh_bits(result);
    };
    for (const float low_y : {0.75f, 0.0f, -0.5f}) { // a window, and a doorway flush with the base or cut through it
        for (const float x : {0.0f, 0.337f, -1.1f}) {
            const std::vector<uint32_t> expected = cut(x, low_y);
            for (int i = 0; i < 40; ++i) {
                ASSERT_EQ(cut(x, low_y), expected) << x << " " << low_y;
            }
        }
    }
}
