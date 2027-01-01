#include "geometry_graph/test/group_instance.hpp"

#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/nodes/boolean_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/math_node.hpp"
#include "graph_editor/embedded_group.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_log/log.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <optional>
#include <set>

namespace editor::test {

auto get_empty_context() -> App_context&
{
    static App_context s_context;
    return s_context;
}

void Group_builder::add_link_from_input(const std::string_view name, const std::size_t sink_node, const std::size_t sink_slot)
{
    for (std::size_t i = 0, end = m_nodes.size(); i < end; ++i) {
        if ((m_nodes[i]["type"] == "group_input") && (m_nodes[i]["parameters"].value("name", std::string{}) == name)) {
            add_link(i, sink_node, sink_slot);
            return;
        }
    }
}

void Group_builder::add_seed_links()
{
    for (std::size_t i = 0, end = m_nodes.size(); i < end; ++i) {
        if ((m_nodes[i]["type"] == "group_input") && m_nodes[i]["parameters"].contains("derive")) {
            add_link_from_input("seed", i, 0);
        }
    }
}

auto Group_builder::add_node(const std::string_view type, const nlohmann::json& parameters) -> std::size_t
{
    m_nodes.push_back(nlohmann::json{{"type", type}, {"parameters", parameters}});
    return m_nodes.size() - 1;
}

auto Group_builder::add_input(const std::string_view name, const float default_value) -> std::size_t
{
    return add_node("group_input", {{"name", name}, {"type", "float"}, {"order", m_pin_order++}, {"default", default_value}});
}

auto Group_builder::add_output(const std::string_view name, const std::string_view type, const std::size_t source_node) -> std::size_t
{
    const std::size_t node = add_node("group_output", {{"name", name}, {"type", type}, {"order", m_pin_order++}});
    add_link(source_node, node, 0);
    return node;
}

auto Group_builder::add_math(const int operation, const std::size_t a_node, const std::size_t b_node) -> std::size_t
{
    const std::size_t node = add_node("math", {{"operation", operation}});
    add_link(a_node, node, 0);
    add_link(b_node, node, 1);
    return node;
}

void Group_builder::add_link(const std::size_t source_node, const std::size_t sink_node, const std::size_t sink_slot, const std::size_t source_slot)
{
    m_links.push_back(nlohmann::json{{"source_node", source_node}, {"source_slot", source_slot}, {"sink_node", sink_node}, {"sink_slot", sink_slot}});
}

auto Group_builder::make(const std::string_view name, const std::vector<std::shared_ptr<const Embedded_group>>& nested) const -> std::shared_ptr<const Embedded_group>
{
    const std::shared_ptr<Embedded_group> group = std::make_shared<Embedded_group>();
    group->name   = name;
    group->asset  = nlohmann::json{{"version", 1}, {"nodes", m_nodes}, {"links", m_links}};
    group->groups = nested;
    return group;
}

auto get_mesh_content(const erhe::geometry::Geometry& geometry) -> Mesh_content
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Mesh_content     content;
    for (const GEO::index_t vertex : mesh.vertices) {
        const GEO::vec3f position = erhe::geometry::get_pointf(mesh.vertices, vertex);
        content.positions.insert(content.positions.end(), {position.x, position.y, position.z});
    }
    for (const GEO::index_t facet : mesh.facets) {
        content.facet_sizes.push_back(mesh.facets.nb_corners(facet));
    }
    for (const GEO::index_t corner : mesh.facet_corners) {
        content.corner_vertices.push_back(mesh.facet_corners.vertex(corner));
        const std::optional<GEO::vec2f> texcoord = geometry.get_attributes().corner_texcoord_0.try_get(corner);
        if (texcoord.has_value()) {
            content.corner_texcoords.insert(content.corner_texcoords.end(), {texcoord->x, texcoord->y});
        }
    }
    for (const GEO::index_t edge : mesh.edges) {
        content.edge_vertices.insert(content.edge_vertices.end(), {mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1)});
    }
    return content;
}

auto get_facet_set(const erhe::geometry::Geometry& geometry) -> Mesh_content
{
    const GEO::Mesh&                               mesh = geometry.get_mesh();
    std::vector<std::vector<std::array<float, 3>>> facets;
    for (const GEO::index_t facet : mesh.facets) {
        std::vector<std::array<float, 3>>& corners = facets.emplace_back();
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::vec3f position = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
            corners.push_back({position.x, position.y, position.z});
        }
        std::sort(corners.begin(), corners.end());
    }
    std::sort(facets.begin(), facets.end());
    Mesh_content content;
    for (const std::vector<std::array<float, 3>>& corners : facets) {
        content.facet_sizes.push_back(static_cast<GEO::index_t>(corners.size()));
        for (const std::array<float, 3>& corner : corners) {
            content.positions.insert(content.positions.end(), corner.begin(), corner.end());
        }
    }
    return content;
}

Group_instance::Group_instance(const std::shared_ptr<const Embedded_group>& definition)
    : m_node{std::make_shared<Group_node>(get_empty_context())}
{
    m_run.set_outer_boolean_mode(erhe::geometry::operation::Boolean_mode::repeatable); // the results are compared
    m_node->set_embedded_group(definition);
    ERHE_VERIFY(m_node->is_loaded());
}

void Group_instance::set_values(const Values& values)
{
    m_node->read_parameters(nlohmann::json{{"values", values}});
}

void Group_instance::evaluate()
{
    m_node->evaluate(m_run);
    m_node->clear_dirty(); // as Geometry_graph::evaluate() does for a node it holds
}

auto Group_instance::get_result(const Mesh_comparison comparison) const -> Result
{
    Result result;
    for (std::size_t slot = 0, end = m_node->get_output_pins().size(); slot < end; ++slot) {
        const Geometry_payload&                         payload  = m_node->get_output(slot);
        const std::shared_ptr<erhe::geometry::Geometry> geometry = payload.get_geometry();
        if (geometry) {
            result.meshes.push_back((comparison == Mesh_comparison::exact) ? get_mesh_content(*geometry) : get_facet_set(*geometry));
        } else if (const std::shared_ptr<const erhe::geometry::Region_2d> region = payload.get_region(); region) {
            result.regions.push_back(*region);
        } else {
            result.numbers.push_back(payload.get_float(payload.get_bool() ? 1.0f : 0.0f));
        }
    }
    return result;
}

auto Group_instance::get_revisions() const -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> revisions;
    for (const std::shared_ptr<Geometry_graph_node>& node : get_inner_nodes()) {
        revisions.push_back(node->get_output_revision());
    }
    return revisions;
}

auto Group_instance::get_node() const -> Group_node&
{
    return *m_node;
}

auto Group_instance::get_inner_nodes() const -> const std::vector<std::shared_ptr<Geometry_graph_node>>&
{
    return m_node->get_subgraph_nodes();
}

auto find_dependents(const Embedded_group& definition, const std::string_view input_name) -> std::vector<std::size_t>
{
    const nlohmann::json  name(input_name);
    std::set<std::size_t> dependents;
    const nlohmann::json& nodes = definition.asset["nodes"];
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        if ((nodes[i]["type"] == "group_input") && (nodes[i]["parameters"]["name"] == name)) {
            dependents.insert(i);
        }
    }
    for (std::size_t count = 0; count != dependents.size(); ) {
        count = dependents.size();
        for (const nlohmann::json& link : definition.asset["links"]) {
            if (dependents.contains(link["source_node"].get<std::size_t>())) {
                dependents.insert(link["sink_node"].get<std::size_t>());
            }
        }
    }
    return std::vector<std::size_t>{dependents.begin(), dependents.end()};
}

namespace {

constexpr int add      = static_cast<int>(Math_node::Math_operation::add);
constexpr int subtract = static_cast<int>(Math_node::Math_operation::subtract);
constexpr int multiply = static_cast<int>(Math_node::Math_operation::multiply);
constexpr int maximum  = static_cast<int>(Math_node::Math_operation::maximum);

[[nodiscard]] auto add_box(Group_builder& builder, const std::size_t x_node, const std::size_t y_node, const std::size_t z_node) -> std::size_t
{
    const std::size_t box = builder.add_node("mesh_box");
    builder.add_link(x_node, box, 0);
    builder.add_link(y_node, box, 1);
    builder.add_link(z_node, box, 2);
    return box;
}

[[nodiscard]] auto add_operation(
    Group_builder&         builder,
    const std::string_view type,
    const std::size_t      source_node,
    const nlohmann::json&  parameters = nlohmann::json::object()
) -> std::size_t
{
    const std::size_t node = builder.add_node(type, parameters);
    builder.add_link(source_node, node, 0);
    return node;
}

[[nodiscard]] auto add_boolean(Group_builder& builder, const Boolean_node::Boolean_operation operation, const std::size_t a_node, const std::size_t b_node) -> std::size_t
{
    const std::size_t node = add_operation(builder, "mesh_boolean", a_node, {{"operation", static_cast<int>(operation)}});
    builder.add_link(b_node, node, 1);
    return node;
}

} // anonymous namespace

auto make_math_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder            builder;
    std::vector<std::size_t> branches;
    float                    constant = 0.5f;
    for (const char* const name : {"a", "b", "c", "d"}) {
        const std::size_t input = builder.add_input(name, 1.0f);
        const std::size_t value = builder.add_node("float", {{"value", constant}});
        const std::size_t scale = builder.add_math(multiply, input, value);
        const std::size_t sum   = builder.add_math(add,      scale, input);
        const std::size_t limit = builder.add_math(maximum,  sum,   value);
        branches.push_back(builder.add_math(multiply, limit, sum));
        constant += 0.25f;
    }
    const std::size_t ab      = builder.add_math(add,      branches[0], branches[1]);
    const std::size_t cd      = builder.add_math(add,      branches[2], branches[3]);
    const std::size_t all     = builder.add_math(add,      ab, cd);
    const std::size_t product = builder.add_math(multiply, ab, cd);
    builder.add_output("all",     "float", all);
    builder.add_output("product", "float", product);
    return builder.make("test_math");
}

auto make_geometry_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder     builder;
    const std::size_t width       = builder.add_input("width",  4.0f);
    const std::size_t height      = builder.add_input("height", 3.0f);
    const std::size_t depth       = builder.add_input("depth",  0.25f);
    const std::size_t post        = builder.add_input("post",   0.2f);
    const std::size_t two         = builder.add_node("float", {{"value", 2.0f}});
    const std::size_t half        = builder.add_node("float", {{"value", 0.5f}});
    const std::size_t margin      = builder.add_node("float", {{"value", 0.05f}});
    const std::size_t minimum     = builder.add_node("float", {{"value", 0.1f}});
    const std::size_t two_posts   = builder.add_math(multiply, post,       two);
    const std::size_t span        = builder.add_math(subtract, width,      two_posts);
    const std::size_t clear_span  = builder.add_math(maximum,  span,       minimum);
    const std::size_t half_height = builder.add_math(multiply, height,     half);
    const std::size_t rail_height = builder.add_math(subtract, height,     post);
    const std::size_t rail        = builder.add_math(maximum,  rail_height, minimum);
    const std::size_t cap_width   = builder.add_math(add,      post,       margin);
    const std::size_t cap_depth   = builder.add_math(add,      depth,      margin);
    const std::size_t foot        = builder.add_math(multiply, cap_width,  half);
    const std::size_t area        = builder.add_math(multiply, clear_span, rail);
    const std::size_t left_post   = add_box(builder, post,       height,      depth);
    const std::size_t right_post  = add_box(builder, cap_width,  height,      depth);
    const std::size_t panel       = add_box(builder, clear_span, rail,        depth);
    const std::size_t top_rail    = add_box(builder, clear_span, cap_width,   cap_depth);
    const std::size_t low_rail    = add_box(builder, clear_span, half_height, cap_depth);
    const std::size_t knob        = add_operation(builder, "mesh_sphere", foot);
    const std::size_t spike       = builder.add_node("mesh_cone");
    builder.add_link(cap_width, spike, 0);
    builder.add_link(foot,      spike, 1);
    const std::size_t posts = add_operation(builder, "join", left_post);
    builder.add_link(right_post, posts, 0);
    builder.add_link(knob,       posts, 0);
    builder.add_link(spike,      posts, 0);
    const std::size_t rails = add_operation(builder, "join", top_rail);
    builder.add_link(low_rail, rails, 0);
    const std::size_t whole = add_operation(builder, "join", posts);
    builder.add_link(rails, whole, 0);
    builder.add_link(panel, whole, 0);
    builder.add_output("mesh", "geometry", whole);
    builder.add_output("area", "float",    area);
    return builder.make("test_geometry");
}

auto make_operator_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder     inner;
    const std::size_t inner_size = inner.add_input("size", 1.0f);
    const std::size_t inner_box  = add_box(inner, inner_size, inner_size, inner_size);
    inner.add_output("mesh", "geometry", inner_box);
    const std::shared_ptr<const Embedded_group> nested = inner.make("test_nested");

    Group_builder     builder;
    const std::size_t size   = builder.add_input("size",   1.0f);
    const std::size_t offset = builder.add_input("offset", 0.5f);
    const std::size_t box    = add_operation(builder, "test_nested", size);
    const std::size_t other  = add_operation(builder, "test_nested", offset); // a second nested instance
    const std::size_t disc   = add_operation(builder, "mesh_disc",  size);
    const std::size_t torus  = add_operation(builder, "mesh_torus", size);
    const std::size_t moved  = add_operation(builder, "transform", box, {{"translation", {1.0f, 2.0f, 3.0f}}, {"rotation", {10.0f, 20.0f, 30.0f}}});
    const std::size_t joined = add_operation(builder, "join", moved);
    std::vector<std::size_t> products{other, disc, torus};
    products.push_back(add_operation(builder, "subdivide", moved, {{"mode", 0}, {"iterations", 2}}));
    products.push_back(add_operation(builder, "subdivide", moved, {{"mode", 1}, {"iterations", 2}}));
    for (const char* const type : {
        "conway_ambo", "conway_dual", "conway_join", "conway_kis", "conway_meta", "conway_subdivide", "conway_truncate", "conway_chamfer", "conway_gyro",
        "triangulate", "normalize", "smooth_normals", "reverse", "passthrough"
    }) {
        products.push_back(add_operation(builder, type, moved)); // all read the one geometry
    }
    const std::size_t points    = add_operation(builder, "distribute", box, {{"count", 8}, {"seed", 3}});
    const std::size_t instances = add_operation(builder, "instance", points);
    builder.add_link(box,    instances, 1);
    builder.add_link(offset, instances, 2);
    products.push_back(add_operation(builder, "realize", instances));
    for (const std::size_t product : products) {
        builder.add_link(product, joined, 0);
    }
    builder.add_output("mesh", "geometry", joined);
    return builder.make("test_operators", {nested});
}

auto make_general_definition() -> std::shared_ptr<const Embedded_group>
{
    constexpr int compare_greater = 2;
    constexpr int form_turned     = 1;
    constexpr int form_leaning    = 2;
    Group_builder     builder;
    const std::size_t size    = builder.add_input("size",   1.0f);
    const std::size_t offset  = builder.add_input("offset", 0.5f);
    const std::size_t half    = builder.add_node("float", {{"value", 0.5f}});
    const std::size_t scaled  = builder.add_math(multiply, size, half);
    const std::size_t rounded = builder.add_math(static_cast<int>(Math_node::Math_operation::round), size, half);
    const std::size_t larger  = builder.add_node("compare", {{"operation", compare_greater}, {"b", 1.0f}});
    builder.add_link(size, larger, 0);
    const std::size_t index   = builder.add_node("integer", {{"value", 1}});
    const std::size_t count   = builder.add_node("switch_int");
    builder.add_link(index, count, 0);
    builder.add_link(builder.add_node("integer", {{"value", 2}}), count, 1);
    builder.add_link(builder.add_node("integer", {{"value", 5}}), count, 2);
    const std::size_t draw    = builder.add_node("random", {{"seed", 7}, {"stream", "lean"}, {"index", 3}});
    builder.add_link(offset, draw, 2);
    builder.add_link(size,   draw, 3);
    const std::size_t chosen  = builder.add_node("switch_float", {{"index", 1}});
    builder.add_link(scaled, chosen, 1);
    builder.add_link(draw,   chosen, 2);
    const std::size_t origin  = builder.add_node("switch_vec3");
    builder.add_link(builder.add_node("vector", {{"value", {0.0f, 1.0f, 0.5f}}}), origin, 1);
    const std::size_t lean    = builder.add_node("frame", {{"form", form_leaning}, {"lean_z", 0.1f}});
    builder.add_link(origin, lean, 0);
    builder.add_link(chosen, lean, 2);
    const std::size_t turn    = builder.add_node("frame", {{"form", form_turned}, {"direction", {1.0f, 0.0f, 2.0f}}});
    const std::size_t box     = add_box(builder, size, scaled, offset);
    const std::size_t leaning = add_operation(builder, "transform", box);
    builder.add_link(lean, leaning, 4);
    const std::size_t mesh    = builder.add_node("switch_geometry", {{"index", 1}});
    builder.add_link(box,     mesh, 1);
    builder.add_link(leaning, mesh, 2);
    const std::size_t repeat  = add_operation(builder, "repeat", mesh);
    builder.add_link(count, repeat, 1);
    builder.add_link(turn,  repeat, 2);
    builder.add_output("mesh",    "geometry", add_operation(builder, "realize", repeat));
    builder.add_output("draw",    "float",    draw);
    builder.add_output("rounded", "float",    rounded);
    builder.add_output("larger",  "bool",     larger);
    return builder.make("test_general");
}

auto make_part_definition() -> std::shared_ptr<const Embedded_group>
{
    constexpr int     divide = static_cast<int>(Math_node::Math_operation::divide);
    constexpr int     form_leaning = 2;
    Group_builder     builder;
    const std::size_t width       = builder.add_input("width",  2.0f);
    const std::size_t height      = builder.add_input("height", 3.0f);
    const std::size_t depth       = builder.add_input("depth",  0.5f);
    const std::size_t lean        = builder.add_input("lean",   0.1f);
    const std::size_t half        = builder.add_node("float", {{"value",  0.5f}});
    const std::size_t minus_half  = builder.add_node("float", {{"value", -0.5f}});
    const std::size_t pitch       = builder.add_node("float", {{"value",  0.3f}});
    const std::size_t post_size   = builder.add_node("float", {{"value",  0.1f}});
    const std::size_t right       = builder.add_math(multiply, width, half);
    const std::size_t left        = builder.add_math(multiply, width, minus_half);
    const std::size_t front       = builder.add_math(multiply, depth, half);
    const std::size_t back        = builder.add_math(multiply, depth, minus_half);
    const std::size_t inner_right = builder.add_math(subtract, right, post_size);
    const std::size_t inner_left  = builder.add_math(add,      left,  post_size);
    const std::size_t rungs       = builder.add_math(static_cast<int>(Math_node::Math_operation::floor), builder.add_math(divide, height, pitch), half);
    const std::size_t leaning     = builder.add_node("frame", {{"form", form_leaning}});
    builder.add_link(lean, leaning, 3);
    const auto add_part = [&builder](const std::array<std::optional<std::size_t>, 6>& corners, const nlohmann::json& parameters) -> std::size_t {
        const std::size_t box = builder.add_node("box", parameters);
        for (std::size_t i = 0; i < corners.size(); ++i) {
            if (corners[i].has_value()) {
                builder.add_link(corners[i].value(), box, i + 1);
            }
        }
        return box;
    };
    const nlohmann::json at_ground{{"lo", {0.0f, 0.0f, 0.0f}}, {"hi", {0.0f, 0.05f, 0.0f}}};
    const std::size_t left_post  = add_part({left,        {}, back, inner_left,  height, front}, at_ground);
    const std::size_t right_post = add_part({inner_right, {}, back, right,       height, front}, at_ground);
    const std::size_t rung       = add_part({inner_left,  {}, back, inner_right, {},     front}, {{"hi", {0.0f, 0.05f, 0.0f}}, {"slot", 1}, {"map_mode", "along"}});
    const std::size_t plate      = add_part({left,        {}, back, right,       {},     front}, {{"lo", {0.0f, -0.1f, 0.0f}}, {"hi", {0.0f, 0.0f, 0.0f}}, {"slot", 2}});
    const std::size_t step       = builder.add_node("frame", {{"origin", {0.0f, 0.3f, 0.0f}}});
    const std::size_t ladder     = add_operation(builder, "repeat_part", rung);
    // The count is an int input; a switch on the bool of a compare gives 5 or 9.
    const std::size_t tall       = builder.add_node("compare", {{"operation", 2}, {"b", 9.0f}});
    builder.add_link(rungs, tall, 0);
    const std::size_t count      = builder.add_node("switch_int");
    builder.add_link(tall, count, 0);
    builder.add_link(builder.add_node("integer", {{"value", 5}}), count, 1);
    builder.add_link(builder.add_node("integer", {{"value", 9}}), count, 2);
    builder.add_link(count, ladder, 1);
    builder.add_link(step,  ladder, 2);
    const std::size_t leaned     = add_operation(builder, "transform_part", left_post);
    builder.add_link(right_post, leaned, 0);
    builder.add_link(ladder,     leaned, 0);
    builder.add_link(leaning,    leaned, 4);
    const std::size_t chosen     = builder.add_node("switch_part", {{"index", 1}});
    builder.add_link(plate,  chosen, 1);
    builder.add_link(leaned, chosen, 2);
    const std::size_t mesh       = add_operation(builder, "part_to_geometry", plate);
    builder.add_link(chosen, mesh, 0);
    builder.add_output("mesh", "geometry", mesh);
    return builder.make("test_parts");
}

auto make_region_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder     builder;
    const std::size_t size      = builder.add_input("size",   1.0f);
    const std::size_t offset    = builder.add_input("offset", 0.5f);
    const std::size_t rectangle = builder.add_node("region_rectangle", {{"size_y", 1.5f}, {"corner_radius", 0.125f}, {"edge_name", "rim"}});
    const std::size_t circle    = builder.add_node("region_circle",    {{"edge_name", "bore"}});
    const std::size_t ellipse   = builder.add_node("region_ellipse");
    const std::size_t slot      = builder.add_node("region_slot",      {{"length", 4.0f}});
    const std::size_t polygon   = builder.add_node("region_polygon",   {{"sides", 7}});
    const std::size_t points    = builder.add_node("formula_profile",  {{"rows", {"r = 1 + 0.2 * (i % 2)", "r * cos(2 * pi * i / n); r * sin(2 * pi * i / n)"}}, {"count", 40}});
    const std::size_t outline   = builder.add_node("region_from_profile");
    const std::size_t turned    = builder.add_node("region_transform", {{"rotation", 30.0f}, {"mirror", "x"}});
    const std::size_t boolean   = builder.add_node("region_boolean",   {{"operation", "difference"}});
    const std::size_t grown     = builder.add_node("region_offset",    {{"delta", 0.05f}, {"join", "round"}});
    const std::size_t rounded   = builder.add_node("region_fillet",    {{"radius", 0.01f}});
    const std::size_t simple    = builder.add_node("region_simplify");
    const std::size_t chosen    = builder.add_node("switch_region",    {{"index", 1}});
    builder.add_link(size,      rectangle, 0);
    builder.add_link(offset,    circle,    0);
    builder.add_link(offset,    ellipse,   0);
    builder.add_link(offset,    slot,      1);
    builder.add_link(size,      polygon,   1);
    builder.add_link(points,    outline,   0);
    builder.add_link(outline,   turned,    0);
    builder.add_link(offset,    turned,    1);
    builder.add_link(polygon,   boolean,   0);
    builder.add_link(circle,    boolean,   1);
    builder.add_link(ellipse,   boolean,   1);
    builder.add_link(slot,      boolean,   1);
    builder.add_link(rectangle, grown,     0);
    builder.add_link(turned,    rounded,   0);
    builder.add_link(boolean,   simple,    0);
    builder.add_link(rounded,   chosen,    1);
    builder.add_link(simple,    chosen,    2);
    // Solids of them, in one mesh.
    const std::size_t beside    = builder.add_node("region_transform", {{"x", 4.0f}});
    const std::size_t path      = builder.add_node("formula_points",   {{"rows", {"i; 0.25 * i * i; 0"}}, {"count", 4}});
    const std::size_t extruded  = builder.add_node("extrude_region",   {{"taper", 0.001f}});
    const std::size_t turned_by = builder.add_node("lathe",            {{"segments", 12}});
    const std::size_t swept     = builder.add_node("sweep");
    const std::size_t mesh      = builder.add_node("part_to_geometry");
    builder.add_link(boolean,   extruded,  1);
    builder.add_link(grown,     beside,    0);
    builder.add_link(beside,    turned_by, 7);
    builder.add_link(path,      swept,     1);
    builder.add_link(simple,    swept,     8);
    builder.add_link(extruded,  mesh,      0);
    builder.add_link(turned_by, mesh,      0);
    builder.add_link(swept,     mesh,      0);
    builder.add_output("solids",  "geometry", mesh);
    builder.add_output("grown",   "region", grown);
    builder.add_output("rounded", "region", rounded);
    builder.add_output("chosen",  "region", chosen);
    return builder.make("test_regions");
}

auto make_boolean_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder     builder;
    const std::size_t size         = builder.add_input("size",   1.0f);
    const std::size_t offset       = builder.add_input("offset", 0.5f);
    const std::size_t box          = add_box(builder, size, size, size);
    const std::size_t bar          = add_box(builder, offset, offset, builder.add_node("float", {{"value", 4.0f}}));
    const std::size_t union_node   = add_boolean(builder, Boolean_node::Boolean_operation::union_operation, box, bar);
    const std::size_t difference   = add_boolean(builder, Boolean_node::Boolean_operation::difference,      box, bar);
    const std::size_t intersection = add_boolean(builder, Boolean_node::Boolean_operation::intersection,    box, bar);
    builder.add_output("union",        "geometry", union_node);
    builder.add_output("difference",   "geometry", difference);
    builder.add_output("intersection", "geometry", intersection);
    return builder.make("test_boolean");
}

auto make_repair_definition() -> std::shared_ptr<const Embedded_group>
{
    Group_builder     builder;
    const std::size_t size = builder.add_input("size", 1.0f);
    builder.add_output("repaired", "geometry", add_operation(builder, "repair", add_box(builder, size, size, size)));
    return builder.make("test_repair");
}

auto get_log() -> spdlog::logger&
{
    static const std::shared_ptr<spdlog::logger> s_log = erhe::log::make_logger("editor.geometry_graph.test");
    return *s_log;
}

} // namespace editor::test
