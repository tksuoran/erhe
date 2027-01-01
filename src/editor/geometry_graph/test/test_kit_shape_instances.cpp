#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "graph_editor/embedded_group.hpp"
#include "level/kit_connector.hpp"
#include "level/kit_graph_shape.hpp"
#include "level/kit_light.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_shape_checks.hpp"
#include "level/kit_shape_fields.hpp"
#include "level/kit_shape_instances.hpp"
#include "level/kit_shape_library.hpp"
#include "level/kit_shape_member.hpp"
#include "level/test/kit_mesh_bits.hpp"
#include "level/test/kit_shape_compare.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

namespace {

using namespace editor;
using editor::test::get_log;
using editor::test::get_mesh_content;
using editor::test::Group_builder;
using editor::test::Group_instance;
using editor::test::get_empty_context;
using json = nlohmann::json;
using Bits = std::vector<uint32_t>;

constexpr int c_multiply = 2;

[[nodiscard]] auto get_reference(const char* const id = "basic.block") -> const Kit_shape_definition&
{
    static const Kit_shape_library s_library;
    return *s_library.find(id);
}

// The lengths along x, y and z.
[[nodiscard]] auto block_inputs() -> std::array<json, 3>
{
    std::array<json, 3> inputs;
    for (std::size_t i = 0; i < 3; ++i) {
        inputs[i] = json{
            {"name", std::array{"width", "height", "depth"}[i]}, {"type", "float"}, {"order", i}, {"default", 1.0},
            {"description", std::array{"Size along X", "Size along Y", "Size along Z"}[i]}, {"unit", "m"}, {"min", 0.05}, {"max", 64.0},
            {"default_scale", "modules"}, {"derive", {{"min", 0.5}, {"max", 3.0}, {"step", 0.25}}}
        };
    }
    return inputs;
}

[[nodiscard]] auto wall_inputs() -> std::array<json, 3>
{
    std::array<json, 3> inputs = block_inputs();
    inputs[0].update({{"name", "length"}, {"default", 4.0}, {"min", 0.1}, {"derive", {{"min", 1.0}, {"max", 6.0}, {"step", 0.5}}}});
    inputs[1].update({{"min", 0.1}, {"max", 32.0}, {"default_scale", "wall_heights"}, {"derive", {{"min", 0.75}, {"max", 1.25}, {"step", 0.05}}}});
    inputs[2].update({{"name", "thickness"}, {"default", 0.25}, {"min", 0.02}, {"max", 4.0}, {"default_scale", "meters"}, {"derive", {{"min", 0.15}, {"max", 0.4}, {"step", 0.05}}}});
    return inputs;
}

[[nodiscard]] auto block_fields() -> json
{
    return json{
        {"id", "basic.block"}, {"kit", "basic"}, {"display_name", "Block"},
        {"description", "Box with its origin at the center of its base; tiles on the module grid."},
        {"tags", {"obstacle", "walkable", "tiles", "size:1x1x1"}}, {"material_slots", {"stone"}},
        {"collision", "box"}, {"mirror_planes", {"x", "z"}}, {"seam_sides", {"-x", "+x", "-y", "+y", "-z", "+z"}}
    };
}

[[nodiscard]] auto wall_fields() -> json
{
    json fields = block_fields();
    fields.update({
        {"id", "architecture.wall"}, {"kit", "architecture"}, {"display_name", "Wall"},
        {"description", "Straight wall along X with its faces toward +Z and -Z; origin at the center of its base."},
        {"tags", {"obstacle", "wall", "tiles", "size:4x1"}}, {"material_slots", {"wall"}},
        {"property_mappings", {
            {{"property", "room.height"}, {"target", "height"}}, {{"property", "child.length"}, {"target", "length"}},
            {{"property", "wall.material"}, {"target", "wall"}}, {{"property", "wall.thickness"}, {"target", "thickness"}}
        }}
    });
    return fields;
}

// A box shape such as basic.block as a group.
class Block_builder
{
public:
    explicit Block_builder(const json& fields = block_fields(), const std::array<json, 3>& inputs = block_inputs())
    {
        width  = builder.add_node("group_input", inputs[0]);
        height = builder.add_node("group_input", inputs[1]);
        depth  = builder.add_node("group_input", inputs[2]);
        seed   = builder.add_node(
            "group_input",
            {{"name", "seed"}, {"type", "int"}, {"order", 3}, {"default", 1}, {"min", 0}, {"max", kit_seed_max},
             {"description", "Random seed; equal seeds give equal meshes and equal derived values"}}
        );
        box    = builder.add_node("box", {{"lo", {0.0f, 0.0f, 0.0f}}});
        std::size_t slot = 1;
        for (const float factor : {-0.5f, 0.5f}) {
            for (const std::size_t axis : {std::size_t{0}, std::size_t{2}}) {
                const std::size_t scaled = builder.add_node("math", {{"operation", c_multiply}, {"b", factor}});
                builder.add_link((axis == 0) ? width : depth, scaled, 0);
                builder.add_link(scaled, box, slot + axis);
                ((axis == 0) ? half_width : half_depth)[(factor < 0.0f) ? 0 : 1] = scaled;
            }
            slot += 3;
        }
        builder.add_link(height, box, 5);
        json own_fields = fields;
        own_fields.erase("property_mappings");
        own_fields.erase("detail_counts");
        output = builder.add_node("shape_output", own_fields);
        for (const json& mapping : fields.value("property_mappings", json::array())) {
            const std::string property    = mapping["property"];
            const bool        is_material = property.ends_with(".material");
            add_member("map_property", {{"property", property}, {is_material ? "slot" : "parameter", mapping["target"]}});
        }
        for (const json& count : fields.value("detail_counts", json::array())) {
            add_member("detail_count", count);
        }
        builder.add_link(box, output, 0);
    }

    // The two nodes by which a shape without a mesh output of its shape_output gave its mesh. Returns the first one.
    auto add_own_mesh(const std::string_view name = "mesh") -> std::size_t
    {
        const std::size_t mesh = builder.add_node("part_to_geometry");
        builder.add_link(box, mesh, 0);
        builder.add_output(name, "geometry", mesh);
        return mesh;
    }

    // A member node with its link to the shape_output. What the parameters name - an input, a connector - becomes a link too,
    // by make(), so it may be added later; a name that nothing has gives no link.
    auto add_member(const std::string_view type, const json& parameters) -> std::size_t
    {
        class Name
        {
        public:
            const char* key;
            std::size_t slot;
        };
        static const std::map<std::string, std::vector<Name>, std::less<>> s_names{
            {"connector",    {}},
            {"handle",       {{"parameter", 0}, {"start_parameter", 1}, {"condition", 5}}},
            {"supply",       {{"connector", 0}}},
            {"map_property", {{"parameter", 0}}},
            {"detail_count", {{"parameter", 0}}},
            {"check",        {}},
            {"light_frame",  {}}
        };
        static const std::map<std::string, std::size_t, std::less<>> s_output_slots{{"connector", 9}, {"handle", 10}, {"supply", 11}, {"map_property", 12}, {"detail_count", 13}, {"check", 14}, {"light_frame", 15}};
        json                                          fields = parameters;
        std::vector<std::pair<std::string, std::size_t>> names;
        for (const Name& name : s_names.find(type)->second) {
            if (fields.contains(name.key)) {
                names.emplace_back(fields[name.key].get<std::string>(), name.slot);
                fields.erase(name.key);
            }
        }
        for (std::size_t axis = 0; (type == "handle") && fields.contains("at") && (axis < fields["at"].size()); ++axis) {
            if (fields["at"][axis].contains("parameter")) {
                names.emplace_back(fields["at"][axis]["parameter"].get<std::string>(), 2 + axis);
                fields["at"][axis].erase("parameter");
            }
        }
        const std::size_t node = builder.add_node(type, fields);
        if (type == "connector") {
            connectors[fields["name"]] = node;
        }
        builder.add_link(node, output, s_output_slots.find(type)->second);
        for (const auto& [name, slot] : names) {
            name_links.push_back(Name_link{.is_connector = type == "supply", .name = name, .node = node, .slot = slot});
        }
        return node;
    }

    [[nodiscard]] auto make(const std::vector<std::shared_ptr<const Embedded_group>>& nested = {}) const -> std::shared_ptr<const Embedded_group>
    {
        Group_builder linked = builder;
        for (const Name_link& link : name_links) {
            if (!link.is_connector) {
                linked.add_link_from_input(link.name, link.node, link.slot);
            } else if (const auto i = connectors.find(link.name); i != connectors.end()) {
                linked.add_link(i->second, link.node, link.slot);
            }
        }
        if (links_seed) {
            linked.add_seed_links();
        }
        return linked.make("test_block", nested);
    }

    // The connectors and handles of a box shape. The nodes are added in reverse, so that the orders alone sort them.
    void add_members(const std::vector<json>& members, const std::array<const char*, 3>& lengths)
    {
        for (std::size_t i = members.size(); i-- > 0; ) {
            json              fields = members[i];
            const std::string at     = fields["at"];
            fields.erase("at");
            fields["order"] = i;
            const std::size_t node = add_member("connector", fields);
            const std::map<std::string, std::pair<std::size_t, std::size_t>> sources{
                {"-x", {half_width[0], 1}}, {"+x", {half_width[1], 1}}, {"+y", {height, 2}}, {"-z", {half_depth[0], 3}}, {"+z", {half_depth[1], 3}}
            };
            if (at != "origin") {
                builder.add_link(sources.at(at).first, node, sources.at(at).second);
            }
        }
        int order = 5;
        for (const char* const side : {"-z", "+z", "+y", "-x", "+x"}) {
            const std::size_t axis = static_cast<std::size_t>(side[1] - 'x');
            add_member("handle", {{"order", --order}, {"parameter", lengths[axis]}, {"kind", "face"}, {"side", side}, {"span", (axis == 1) ? "from_base" : "centered"}});
        }
    }

    [[nodiscard]] auto refuse(const std::vector<std::shared_ptr<const Embedded_group>>& nested = {}) const -> std::string
    {
        Kit_graph_shape shape;
        return make_kit_shape_definition(get_empty_context(), make(nested), 1, shape);
    }

    class Name_link
    {
    public:
        bool        is_connector{false};
        std::string name;
        std::size_t node{0};
        std::size_t slot{0};
    };

    Group_builder builder;
    std::vector<Name_link>             name_links;
    std::map<std::string, std::size_t> connectors;
    bool                               links_seed{true};
    std::size_t   width {0};
    std::size_t   height{0};
    std::size_t   depth {0};
    std::size_t   seed  {0};
    std::array<std::size_t, 2> half_width{}; // the nodes of -0.5 and 0.5 of the length
    std::array<std::size_t, 2> half_depth{};
    std::size_t   box   {0};
    std::size_t   output{0};
};

const json c_down{{"outward", {0, -1, 0}}, {"up", {0, 0, 1}}};
const json c_up  {{"outward", {0,  1, 0}}, {"up", {0, 0, 1}}};

[[nodiscard]] auto connector(const char* const name, const char* const at, const json& frame, const json& more = json::object()) -> json
{
    json fields{{"name", name}, {"at", at}};
    fields.update(frame);
    fields.update(more);
    return fields;
}

[[nodiscard]] auto make_full_block() -> Block_builder
{
    Block_builder block;
    block.add_members(
        {
            connector("base",  "origin", c_down), connector("top", "+y", c_up),
            connector("front", "+z", {{"outward", {0, 0, 1}}}), connector("back",  "-z", {{"outward", {0, 0, -1}}}),
            connector("left",  "-x", {{"outward", {-1, 0, 0}}}), connector("right", "+x", {{"outward", {1, 0, 0}}})
        },
        {"width", "height", "depth"}
    );
    return block;
}

[[nodiscard]] auto make_full_wall() -> Block_builder
{
    Block_builder wall{wall_fields(), wall_inputs()};
    const json    run{{"types", {"generic", "wall"}}};
    wall.add_members(
        {
            connector("start", "-x", {{"outward", {-1, 0, 0}}}, run), connector("end", "+x", {{"outward", {1, 0, 0}}}, run),
            connector("base",  "origin", c_down, {{"types", {"wall-floor"}}}), connector("top", "+y", c_up, {{"types", {"generic", "rail"}}, {"rail_end", "host"}}),
            connector("front", "+z", {{"outward", {0, 0, 1}}}), connector("back", "-z", {{"outward", {0, 0, -1}}})
        },
        {"length", "height", "thickness"}
    );
    for (const char* const over : {"start", "end", "top"}) {
        const bool is_top = std::string_view{over} == "top";
        wall.builder.add_link(wall.depth, wall.add_member("supply", {{"connector", over}, {"property", "wall.thickness"}}), 1);
        wall.builder.add_link(is_top ? wall.width : wall.height, wall.add_member("supply", {{"connector", over}, {"property", is_top ? "child.length" : "room.height"}}), 1);
        if (!is_top) {
            wall.add_member("supply", {{"connector", over}, {"property", "wall.material"}, {"slot", "wall"}});
        }
    }
    return wall;
}

[[nodiscard]] auto make_graph_shape(const Block_builder& block, const std::size_t instance_count) -> Kit_graph_shape
{
    Kit_graph_shape shape;
    EXPECT_EQ(make_kit_shape_definition(get_empty_context(), block.make(), instance_count, shape), "");
    return shape;
}

[[nodiscard]] auto make_shape(const Block_builder& block, const std::size_t instance_count) -> Kit_shape_definition
{
    return make_graph_shape(block, instance_count).definition;
}

[[nodiscard]] auto make_values(const Kit_shape_definition& shape, const float width, const float height, const float depth) -> Kit_parameter_values
{
    Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
    EXPECT_TRUE(values.set_float("width",  width));
    EXPECT_TRUE(values.set_float("height", height));
    EXPECT_TRUE(values.set_float("depth",  depth));
    return values;
}

[[nodiscard]] auto generate(const Kit_parameter_values& values) -> Bits
{
    GEO::Mesh mesh{3, true};
    values.get_shape()->generator(values, mesh);
    return kit_test::get_mesh_bits(mesh);
}

const std::vector<std::array<float, 3>>& get_sizes()
{
    static const std::vector<std::array<float, 3>> s_sizes{
        {1.0f, 1.0f, 1.0f}, {1.37f, 1.0f, 1.0f}, {1.37f, 2.713f, 1.0f}, {1.37f, 2.713f, 0.619f},
        {0.05f, 0.05f, 0.05f}, {64.0f, 0.05f, 0.05f}, {64.0f, 64.0f, 0.05f}, {64.0f, 64.0f, 64.0f}, {0.05f, 64.0f, 64.0f}
    };
    return s_sizes;
}

} // anonymous namespace

TEST(Kit_graph_shape, the_block_group_makes_the_mesh_of_basic_block)
{
    const Kit_shape_definition  shape     = make_shape(Block_builder{}, 1);
    const Kit_shape_definition& reference = get_reference();
    for (const std::array<float, 3>& size : get_sizes()) {
        const Kit_parameter_values values = make_values(shape, size[0], size[1], size[2]);
        Bits expected = generate(make_values(reference, size[0], size[1], size[2]));
        EXPECT_EQ(generate(values), expected);
        EXPECT_TRUE(check_kit_shape(values).is_valid());
        EXPECT_EQ(shape.get_seam_sides(values), reference.get_seam_sides(make_values(reference, size[0], size[1], size[2])));
    }
}

TEST(Kit_graph_shape, the_block_group_matches_basic_block)
{
    const Kit_shape_definition shape = make_shape(make_full_block(), 1);
    EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep(get_reference(), shape), "");
}

TEST(Kit_graph_shape, the_wall_group_matches_architecture_wall)
{
    const Kit_shape_definition shape = make_shape(make_full_wall(), 1);
    EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep(get_reference("architecture.wall"), shape), "");
}

// The names outlive the definition, as those of the C++ shapes do.
TEST(Kit_graph_shape, a_connector_outlives_its_shape)
{
    std::vector<Kit_connector> connectors;
    {
        const Kit_shape_definition shape = make_shape(make_full_block(), 1);
        get_shape_connectors(make_values(shape, 1.0f, 2.0f, 3.0f), connectors);
    }
    ASSERT_EQ(connectors.size(), 6u);
    EXPECT_EQ(connector_names_text(connectors), "base, top, front, back, left, right");
    EXPECT_EQ(connectors[2].position, (glm::vec3{0.0f, 0.0f, 1.5f}));
}

TEST(Kit_graph_shape, a_connector_without_a_frame_gives_a_message)
{
    Block_builder block = make_full_block();
    block.add_member("connector", {{"name", "odd"}, {"order", 6}, {"outward", {0, 1, 0}}, {"up", {0, 2, 0}}});
    EXPECT_NE(block.refuse().find("the up axis of the connector 'odd' is along its outward axis"), std::string::npos) << block.refuse();
}

// machine.worm: a wheel has connectors that a worm has not.
TEST(Kit_graph_shape, a_connector_is_there_only_if)
{
    const auto make_block = [](const json& changes) {
        Block_builder     block   = make_full_block();
        const std::size_t is_tall = block.builder.add_node("compare", {{"operation", 2}, {"b", 2.0f}});
        block.builder.add_link(block.height, is_tall, 0);
        json fields{{"name", "tall"}, {"order", 7}};
        fields.update(changes);
        block.builder.add_link(is_tall, block.add_member("connector", fields), 6);
        block.add_member("connector", {{"name", "last"}, {"order", 8}});
        // It has no direction where it is not there.
        const std::size_t over = block.builder.add_node("formulas", {{"inputs", {{{"name", "h"}}}}, {"rows", {"over = max(h - 2, 0)", "vec3 out = over; 0; 0"}}});
        block.builder.add_link(block.height, over, 0);
        block.builder.add_link(over, block.connectors["tall"], 1);
        block.builder.add_link(over, block.connectors["tall"], 4, 1);
        block.builder.add_link(over, block.add_member("supply", {{"connector", "tall"}, {"property", "room.height"}}), 1);
        block.add_member("supply", {{"connector", "last"}, {"property", "room.height"}, {"length", 5.0f}});
        return block;
    };
    const Kit_shape_definition shape  = make_shape(make_block(json::object()), 1);
    const auto                 supply = [&shape](const Kit_parameter_values& values, const char* const name) {
        Kit_supply_list list;
        shape.get_supply(Kit_piece_view{.values = &values, .slot_materials = {}}, name, list);
        const Kit_supplied_value* const value = list.find(Kit_standard_property::room_height);
        return (value != nullptr) ? value->length : -1.0f;
    };
    const Kit_parameter_values low  = make_values(shape, 1.0f, 1.0f, 1.0f);
    const Kit_parameter_values tall = make_values(shape, 1.0f, 6.0f, 1.0f);
    std::vector<Kit_connector> connectors;
    EXPECT_EQ(low.validate(), "");
    get_shape_connectors(low, connectors);
    EXPECT_EQ(connector_names_text(connectors), "base, top, front, back, left, right, last");
    EXPECT_EQ(supply(low, "tall"), -1.0f);
    EXPECT_EQ(supply(low, "last"), 5.0f);
    get_shape_connectors(tall, connectors);
    ASSERT_EQ(connector_names_text(connectors), "base, top, front, back, left, right, tall, last");
    EXPECT_EQ(connectors[6].position.x, 4.0f);
    EXPECT_EQ(supply(tall, "tall"), 4.0f);

    // Its name and types are of the declaration, though the defaults have it not; its condition is not.
    EXPECT_TRUE (is_same_kit_shape_declaration(shape, make_shape(make_block(json::object()), 1)));
    EXPECT_TRUE (is_same_kit_shape_declaration(shape, make_shape(make_block({{"outward", {1, 0, 0}}}), 1)));
    EXPECT_FALSE(is_same_kit_shape_declaration(shape, make_shape(make_block({{"types", {"wall"}}}), 1)));
    Block_builder renamed = make_full_block();
    renamed.add_member("connector", {{"name", "high"}, {"order", 7}});
    renamed.add_member("connector", {{"name", "last"}, {"order", 8}});
    EXPECT_FALSE(is_same_kit_shape_declaration(shape, make_shape(renamed, 1)));
}

// A name is one connector, whose place may follow the values; no condition makes two of it.
TEST(Kit_graph_shape, a_condition_allows_no_second_connector_of_a_name_or_order)
{
    for (const auto& [fields, cause] : {
        std::pair<json, const char*>{{{"name", "side"}, {"order", 8}}, "it has two connectors 'side'"},
        std::pair<json, const char*>{{{"name", "odd"},  {"order", 7}}, "the connectors 'side' and 'odd' have the same order 7"}
    }) {
        Block_builder block = make_full_block();
        for (const auto& [parameters, operation] : {std::pair<json, int>{{{"name", "side"}, {"order", 7}}, 2}, std::pair<json, int>{fields, 1}}) {
            const std::size_t condition = block.builder.add_node("compare", {{"operation", operation}, {"b", 2.0f}});
            block.builder.add_link(block.height, condition, 0);
            block.builder.add_link(condition, block.add_member("connector", parameters), 6);
        }
        EXPECT_NE(block.refuse().find(cause), std::string::npos) << block.refuse();
    }
    // Where it is there it needs a frame, at the defaults too.
    Block_builder     block     = make_full_block();
    const std::size_t condition = block.builder.add_node("compare", {{"operation", 1}, {"b", 2.0f}});
    block.builder.add_link(block.height, condition, 0);
    block.builder.add_link(condition, block.add_member("connector", {{"name", "odd"}, {"order", 7}, {"outward", {0, 0, 0}}}), 6);
    EXPECT_NE(block.refuse().find("the outward axis of the connector 'odd' has no direction"), std::string::npos) << block.refuse();
}

TEST(Kit_graph_shape, members_that_do_not_fit_are_refused)
{
    class Member
    {
    public:
        const char* type;
        json        parameters;
        const char* cause;
    };
    for (const Member& member : {
        Member{"connector", {{"name", ""}, {"order", 9}},                                                  "the connector name '' is empty"},
        Member{"connector", {{"name", "a,b"}, {"order", 9}},                                               "has a comma"},
        Member{"connector", {{"name", "top"}, {"order", 9}},                                               "it has two connectors 'top'"},
        Member{"connector", {{"name", "odd"}, {"order", 1}},                                               "the connectors 'top' and 'odd' have the same order 1"},
        Member{"connector", {{"name", "odd"}, {"order", 9}, {"types", json::array()}},                     "accepts no type"},
        Member{"connector", {{"name", "odd"}, {"order", 9}, {"types", {"door"}}},                          "'types' must be a list of one of generic, wall"},
        Member{"handle",    {{"parameter", "size"}, {"order", 9}},                                         "handle: the pin 'parameter' has no link"},
        Member{"handle",    {{"parameter", "seed"}, {"order", 9}},                                         "the input 'seed' is no float in meters"},
        Member{"handle",    {{"parameter", "width"}, {"side", "+y"}, {"order", 2}},                        "have the same order 2"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"start_parameter", "height"}},         "a start parameter needs a line from the base"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"kind", "line"}, {"span", "proportional"}}, "a proportional handle is a face"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"condition", "seed"}},                 "is no input with labels"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"condition_values", {"a"}}},           "its condition has values and no parameter"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"at", json::array()}},                 "'at' must be a list of three places"},
        Member{"handle",    {{"parameter", "width"}, {"order", 9}, {"at", {{{"value", 2}}, json::object(), json::object()}}}, "a place in shares of the bounds is 0 to 1"},
        Member{"supply",    {{"connector", "side"}},                                                       "supply: the pin 'connector' has no link"},
        Member{"supply",    {{"connector", "top"}, {"property", "wall.material"}},                         "a material needs a slot"},
        Member{"supply",    {{"connector", "top"}, {"property", "wall.material"}, {"slot", "wood"}},       "there is no slot 'wood'"},
        Member{"supply",    {{"connector", "top"}, {"property", "room.height"}, {"slot", "stone"}},        "a length has no slot"},
        Member{"check",     {{"order", 1}},                                                                "the check 1 has no message"},
        Member{"check",     {{"message", "{e}"}},                                                          "'message' must be a text in which braces stand around a, b, c or d alone"},
        Member{"check",     {{"message", "m"}, {"kind", "door"}},                                          "'kind' must be one of combination, walkability"},
        Member{"light_frame", {{"name", ""}},                                                              "the light frame 0 has no name"},
        Member{"light_frame", {{"range", 0.0f}},                                                           "light frame 'light': the range and the intensity must be positive"},
        Member{"light_frame", {{"direction", {0, 0, 0}}},                                                  "the light frame 'light' has no direction"},
        Member{"group_input", {{"name", "detail"}, {"type", "float"}, {"order", 9}, {"min", 0}, {"max", 1}}, "the input 'detail' has the name of one that every shape gets"}
    }) {
        Block_builder block = make_full_block();
        if (is_kit_shape_member_node_type(member.type)) {
            block.add_member(member.type, member.parameters);
        } else {
            block.builder.add_node(member.type, member.parameters);
        }
        EXPECT_NE(block.refuse().find(member.cause), std::string::npos) << block.refuse();
    }
}

TEST(Kit_graph_shape, a_part_on_a_wind_branch_needs_the_wind_of_the_shape)
{
    for (const auto& [wind, is_taken] : {
        std::pair{json{}, false}, std::pair{json{{"flexibility", 0.5f}, {"data", "level0_only"}}, false}, std::pair{json{{"flexibility", 0.5f}, {"data", "branches"}}, true}
    }) {
        json fields = block_fields();
        fields["wind"] = wind;
        Block_builder     block{fields};
        const std::size_t post   = block.builder.add_node("box");
        const std::size_t branch = block.builder.add_node("wind_branch");
        block.builder.add_link(post, branch, 0);
        block.builder.add_link(branch, block.output, 0);
        if (is_taken) {
            EXPECT_EQ(make_shape(block, 1).wind->data, Kit_wind_data::branches);
        } else {
            EXPECT_NE(block.refuse().find("a part is on a wind branch, and the wind of the shape has no branches"), std::string::npos) << block.refuse();
        }
    }
}

TEST(Kit_graph_shape, a_member_without_a_link_to_the_output_is_not_of_the_shape)
{
    Block_builder block = make_full_block();
    block.builder.add_node("connector", {{"name", ""}}); // it would be refused
    block.builder.add_node("handle");
    block.builder.add_node("supply");
    EXPECT_EQ(kit_test::compare_kit_shapes_over_sweep(get_reference(), make_shape(block, 1)), "");
}

// The definition and the instances have the same connectors: those linked to the shape_output.
TEST(Kit_graph_shape, a_connector_that_only_a_supply_names_is_no_member)
{
    for (const char* const name : {"top", "odd"}) { // the name of a member, and another
        Block_builder     block = make_full_block();
        const std::size_t other = block.builder.add_node("connector", {{"name", name}, {"order", 9}, {"outward", {0, 1, 0}}, {"up", {0, 0, 1}}});
        block.builder.add_link(other, block.add_member("supply", {{"property", "room.height"}}), 0);
        EXPECT_NE(block.refuse().find(std::string{"the connector '"} + name + "' is not of the shape; link it to the shape_output"), std::string::npos) << block.refuse();
    }
}

// What a new link order changes: nothing where the order says nothing.
TEST(Kit_graph_shape, the_order_of_the_links_changes_no_declaration)
{
    const auto make = [](const bool is_reversed) {
        json              fields = wall_fields();
        std::vector<json> counts{{{"parameter", "rows"}, {"least", 2}}, {{"parameter", "columns"}}};
        json&             mappings = fields["property_mappings"];
        if (is_reversed) {
            std::reverse(mappings.begin(), mappings.end());
            std::reverse(counts.begin(), counts.end());
        }
        fields["detail_counts"] = counts;
        Block_builder block{fields, wall_inputs()};
        for (const char* const name : {"columns", "rows"}) {
            block.builder.add_node("group_input", {{"name", name}, {"type", "int"}, {"order", name[0] - 'a' + 10}, {"default", 3}, {"min", 1}, {"max", 9}});
        }
        block.add_member("connector", {{"name", "end"},   {"order", 1}});
        block.add_member("connector", {{"name", "start"}, {"order", 0}});
        std::vector<json> supplies{
            {{"connector", "start"}, {"property", "room.height"},   {"length", 1.0f}}, {{"connector", "start"}, {"property", "wall.thickness"}, {"length", 2.0f}},
            {{"connector", "end"},   {"property", "wall.material"}, {"slot", "wall"}}
        };
        if (is_reversed) {
            std::reverse(supplies.begin(), supplies.end());
        }
        for (const json& supply : supplies) {
            block.add_member("supply", supply);
        }
        return make_graph_shape(block, 1);
    };
    const Kit_graph_shape a = make(false);
    const Kit_graph_shape b = make(true);
    ASSERT_EQ(a.definition.property_mappings.size(), 4u);
    ASSERT_EQ(a.definition.detail_counts.size(), 2u);
    EXPECT_TRUE(is_same_kit_shape_declaration(a.definition, b.definition));
    const auto get_supply = [](const Kit_graph_shape& shape) {
        std::vector<std::string> supply;
        for (const Kit_shape_supply& entry : shape.instances->evaluate(make_default_values(shape.definition, 1.0f, 3.0f))->supply) {
            supply.push_back(std::string{entry.connector} + " " + c_str(entry.property));
        }
        return supply;
    };
    EXPECT_EQ(get_supply(a), (std::vector<std::string>{"start room.height", "start wall.thickness", "end wall.material"}));
    EXPECT_EQ(get_supply(b), get_supply(a));
}

TEST(Kit_graph_shape, two_members_that_state_the_same_are_refused_by_name)
{
    {
        Block_builder block;
        block.builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 4}, {"default", 3}, {"min", 1}, {"max", 9}});
        block.add_member("detail_count", {{"parameter", "count"}, {"least", 2}});
        block.add_member("detail_count", {{"parameter", "count"}});
        EXPECT_NE(block.refuse().find("the nodes 'Detail Count' and 'Detail Count' both scale the input 'count'"), std::string::npos) << block.refuse();
    }
    {
        Block_builder block{wall_fields(), wall_inputs()};
        block.add_member("map_property", {{"property", "room.height"}, {"parameter", "height"}});
        EXPECT_NE(block.refuse().find("the nodes 'Map Property' and 'Map Property' both map 'room.height' onto 'height'"), std::string::npos) << block.refuse();
    }
}

TEST(Kit_graph_shape, a_parameter_is_the_input_a_link_comes_from)
{
    {
        Block_builder     block  = make_full_block();
        const std::size_t handle = block.add_member("handle", {{"order", 9}});
        block.builder.add_link(block.half_width[1], handle, 0);
        EXPECT_NE(block.refuse().find("handle: the pin 'parameter' takes a parameter, so its link comes from a Group Input and not from 'Math'"), std::string::npos) << block.refuse();
    }
    {
        Block_builder block = make_full_block();
        block.links_seed = false;
        EXPECT_NE(block.refuse().find("the input 'width' can take its value from the seed: the pin 'seed' has no link"), std::string::npos) << block.refuse();
    }
    {
        Block_builder block = make_full_block();
        block.links_seed = false;
        const std::size_t other = block.builder.add_node("group_input", {{"name", "other"}, {"type", "int"}, {"order", 4}, {"min", 0}, {"max", 1}});
        for (const std::size_t input : {block.width, block.height, block.depth}) {
            block.builder.add_link(other, input, 0);
        }
        EXPECT_NE(block.refuse().find("its pin 'seed' is linked to the input 'other' and not to 'seed'"), std::string::npos) << block.refuse();
    }
}

// Lines, starts, places in meters and conditions, as other C++ shapes have them.
TEST(Kit_graph_shape, every_field_of_a_handle_reaches_the_definition)
{
    Block_builder block;
    block.builder.add_node("group_input", {{"name", "form"}, {"type", "int"}, {"order", 4}, {"labels", {"low", "high"}}});
    block.add_member(
        "handle",
        {
            {"order", 3}, {"parameter", "height"}, {"kind", "line"}, {"side", "+y"}, {"span", "from_base"}, {"start_parameter", "depth"},
            {"condition", "form"}, {"condition_values", {"high"}},
            {"at", {{{"unit", "from_origin"}, {"value", 0.25}, {"parameter", "width"}}, json::object(), {{"unit", "from_origin"}, {"value", 0.125}}}}
        }
    );
    const Kit_shape_definition shape = make_shape(block, 1);
    ASSERT_EQ(shape.handles.size(), 1u);
    const Kit_parameter_handle& handle = shape.handles.front();
    EXPECT_EQ(handle.parameter,           "height");
    EXPECT_EQ(handle.kind,                Kit_handle_kind::line);
    EXPECT_EQ(handle.side,                Kit_side::y_pos);
    EXPECT_EQ(handle.span,                Kit_handle_span::from_base);
    EXPECT_EQ(handle.start_parameter,     "depth");
    EXPECT_EQ(handle.condition.parameter, "form");
    EXPECT_EQ(handle.condition.values,    std::vector<std::string>{"high"});
    EXPECT_EQ(handle.at[0].unit,          Kit_handle_unit::from_origin);
    EXPECT_EQ(handle.at[0].value,         0.25f);
    EXPECT_EQ(handle.at[0].parameter,     "width");
    EXPECT_EQ(handle.at[1].unit,          Kit_handle_unit::bounds_share);
    EXPECT_EQ(handle.at[1].value,         0.5f);
    EXPECT_EQ(handle.at[2].value,         0.125f);
}

TEST(Kit_graph_shape, the_definition_has_the_fields_and_parameters)
{
    const Kit_shape_definition  shape     = make_shape(Block_builder{}, 1);
    const Kit_shape_definition& reference = get_reference();
    EXPECT_EQ(shape.id,             reference.id);
    EXPECT_EQ(shape.kit,            reference.kit);
    EXPECT_EQ(shape.display_name,   reference.display_name);
    EXPECT_EQ(shape.description,    reference.description);
    EXPECT_EQ(shape.tags,           reference.tags);
    EXPECT_EQ(shape.material_slots, reference.material_slots);
    EXPECT_EQ(shape.collision,      reference.collision);
    EXPECT_EQ(shape.mirror_planes,  reference.mirror_planes);
    EXPECT_EQ(shape.triangle_budget, 12u);
    EXPECT_EQ(shape.randomness,     Kit_randomness::none);
    EXPECT_FALSE(shape.get_collision);     // nothing is linked: the constant
    EXPECT_FALSE(shape.get_ceiling_scale);
    ASSERT_EQ(shape.parameters.size(), reference.parameters.size());
    for (std::size_t i = 0; i < shape.parameters.size(); ++i) {
        const Kit_parameter& a = shape.parameters[i];
        const Kit_parameter& b = reference.parameters[i];
        EXPECT_EQ(a.name,              b.name);
        EXPECT_EQ(a.description,       b.description);
        EXPECT_EQ(a.type,              b.type);
        EXPECT_EQ(a.unit,              b.unit);
        EXPECT_EQ(a.default_scale,     b.default_scale);
        EXPECT_EQ(a.float_default,     b.float_default);
        EXPECT_EQ(a.float_min,         b.float_min);
        EXPECT_EQ(a.float_max,         b.float_max);
        EXPECT_EQ(a.int_default,       b.int_default);
        EXPECT_EQ(a.int_min,           b.int_min);
        EXPECT_EQ(a.int_max,           b.int_max);
        EXPECT_EQ(a.derive,            b.derive);
        EXPECT_EQ(a.derive_float_min,  b.derive_float_min);
        EXPECT_EQ(a.derive_float_max,  b.derive_float_max);
        EXPECT_EQ(a.derive_float_step, b.derive_float_step);
        EXPECT_EQ(a.default_source,    b.default_source);
        EXPECT_EQ(a.text_presence,     b.text_presence);
    }
}

TEST(Kit_graph_shape, every_field_reads_back)
{
    json fields = block_fields();
    fields["normal_style"]      = "smooth";
    fields["hard_edge_angle"]   = 40.0f;
    fields["default_shading"]   = "smooth";
    fields["mesh_kind"]         = "surface";
    fields["origin_rule"]       = "bounds_contain_origin";
    fields["ceiling_scale"]     = 2.0f;
    fields["require_closed"]    = true;
    fields["foliage_radius"]    = 0.5f;
    fields["wind"]              = {{"flexibility", 0.5f}, {"c4_share", 0.25f}, {"level1_flexibility", 0.125f}, {"level1_c4_share", 0.75f}, {"leaf_amplitude", 1.5f}, {"data", "branches"}};
    Kit_shape_fields read;
    ASSERT_EQ(read_kit_shape_fields(fields, read), "");
    json written = json::object();
    write_kit_shape_fields(read, written);
    EXPECT_EQ(written, fields);
}

TEST(Kit_graph_shape, a_formula_with_a_draw_makes_a_random_shape)
{
    const auto get_randomness = [](const char* const type, const json& fields) {
        Block_builder block;
        block.builder.add_node(type, fields);
        return make_shape(block, 1).randomness;
    };
    const char* const draw = "draw(k, 2)";
    const json inputs{{{"name", "k"}, {"type", "int"}, {"value", 1}}};
    EXPECT_EQ(get_randomness("formulas",        {{"inputs", inputs}, {"rows", {"x = k", fmt::format("vec3 at = 0; {}; 0", draw)}}}),  Kit_randomness::seeded);
    EXPECT_EQ(get_randomness("formula_profile", {{"inputs", inputs}, {"rows", {fmt::format("if lt({}, 0.5): 0; 0", draw)}}}),         Kit_randomness::seeded);
    EXPECT_EQ(get_randomness("formula_points",  {{"inputs", inputs}, {"rows", {fmt::format("{}; 0; 0", draw)}}}),                     Kit_randomness::seeded);
    EXPECT_EQ(get_randomness("expression",      {{"formula", "draw(0 * a, 2)"}}),                                                     Kit_randomness::seeded);
    EXPECT_EQ(get_randomness("formulas",        {{"inputs", inputs}, {"rows", {"x = k + 2"}}}),                                       Kit_randomness::none);
}

TEST(Kit_graph_shape, the_inputs_give_the_callbacks_and_the_parameters_their_kinds)
{
    Block_builder block{[]() { json fields = block_fields(); fields["seam_sides"] = {"-y"}; return fields; }()};
    const std::size_t kind = block.builder.add_node(
        "group_input", {{"name", "body"}, {"type", "int"}, {"order", 4}, {"default", 1}, {"labels", {"hull", "mesh", "none", "box", "wrong"}}, {"derive", {{"by_default", true}}}}
    );
    const std::size_t tall = block.builder.add_node("compare", {{"operation", 2}, {"b", 2.0f}});
    block.builder.add_link(kind,         block.output, 1);
    block.builder.add_link(block.height, block.output, 2);
    block.builder.add_link(block.height, tall,         0);
    block.builder.add_link(tall,         block.output, 3); // -x
    const std::size_t draw = block.builder.add_node("random");
    block.builder.add_link(draw, block.builder.add_node("math"), 0); // of no use to the shape, and still a random shape
    const Kit_shape_definition shape = make_shape(block, 1);
    EXPECT_EQ(shape.randomness, Kit_randomness::seeded);
    const Kit_parameter& parameter = shape.parameters[4];
    EXPECT_EQ(parameter.type,           Kit_parameter_type::enum_value);
    EXPECT_EQ(parameter.enum_values,    (std::vector<std::string>{"hull", "mesh", "none", "box", "wrong"}));
    EXPECT_EQ(parameter.derive,         Kit_derive::derivable);
    EXPECT_EQ(parameter.derive_int_max, 4);
    EXPECT_EQ(parameter.default_source, Kit_value_source::seed);
    Kit_parameter_values values = make_values(shape, 1.0f, 3.0f, 1.0f);
    ASSERT_TRUE(values.set_enum("body", "none"));
    EXPECT_EQ(shape.get_collision(values),     Kit_collision::none);
    EXPECT_EQ(shape.get_ceiling_scale(values), 3.0f);
    EXPECT_EQ(shape.get_seam_sides(values),    (std::vector<Kit_side>{Kit_side::x_neg, Kit_side::y_neg}));
    ASSERT_TRUE(values.set_float("height", 1.0f));
    EXPECT_EQ(shape.get_seam_sides(values),    std::vector<Kit_side>{Kit_side::y_neg});
    ASSERT_TRUE(values.set_enum("body", "wrong"));
    EXPECT_NE(values.validate().find("collision 4 is not one of 0 to 3"), std::string::npos) << values.validate();
    EXPECT_FALSE(check_kit_shape(values).is_valid());
}

TEST(Kit_graph_shape, values_without_a_mesh_give_the_message_and_an_empty_mesh)
{
    const Kit_shape_definition shape  = make_shape(Block_builder{}, 1);
    Kit_parameter_values       values = make_values(shape, 1.0f, 1.0f, 1.0f);
    values.set_value(shape.find_parameter("height").value(), Kit_parameter_value{.float_value = 0.0f});
    EXPECT_NE(shape.check_combination(values).find("basic.block: The box has no thickness along y"), std::string::npos) << shape.check_combination(values);
    GEO::Mesh mesh{3, true};
    const Kit_mesh_report report = check_kit_shape(values, mesh);
    EXPECT_EQ(mesh.facets.nb(), 0u);
    EXPECT_FALSE(report.is_valid());
    EXPECT_EQ(generate(make_values(shape, 1.0f, 2.0f, 1.0f)), generate(make_values(get_reference(), 1.0f, 2.0f, 1.0f))); // and it recovers
}

TEST(Kit_graph_shape, a_formula_without_a_result_refuses_the_shape)
{
    Block_builder     block;
    const std::size_t inverse = block.builder.add_node("expression", {{"formula", "1 / (a - 2)"}});
    block.builder.add_link(block.height, inverse,      0);
    block.builder.add_link(inverse,      block.output, 2); // the ceiling scale has a constant that would hide it
    const Kit_shape_definition shape  = make_shape(block, 1);
    Kit_parameter_values       values = make_values(shape, 1.0f, 2.5f, 1.0f);
    EXPECT_EQ(values.validate(), "");
    EXPECT_EQ(shape.get_ceiling_scale(values), 2.0f);
    values = make_values(shape, 1.0f, 2.0f, 1.0f);
    EXPECT_NE(values.validate().find("the node 'Expression': the result is inf"), std::string::npos) << values.validate();
    EXPECT_FALSE(check_kit_shape(values).is_valid());
    EXPECT_EQ(make_values(shape, 1.0f, 2.5f, 1.0f).validate(), "");

    Block_builder broken;
    broken.builder.add_node("expression", {{"formula", "a +"}});
    EXPECT_NE(broken.refuse().find("syntax error near position 3 in 'a +'"), std::string::npos) << broken.refuse();
}

TEST(Kit_graph_shape, a_shape_holds_region_nodes_but_not_one_that_reads_the_scene)
{
    Block_builder     block;
    const std::size_t outline = block.builder.add_node("region_rectangle", {{"edge_name", "rim"}});
    const std::size_t hole    = block.builder.add_node("region_circle",    {{"radius", 0.25f}});
    const std::size_t plate   = block.builder.add_node("region_boolean",   {{"operation", "difference"}});
    block.builder.add_link(block.width, outline, 0);
    block.builder.add_link(outline,     plate,   0);
    block.builder.add_link(hole,        plate,   1);
    EXPECT_EQ(make_values(make_shape(block, 1), 1.0f, 2.5f, 1.0f).validate(), "");

    // A solid of them beside the box, closed as a shape can require it.
    json fields = block_fields();
    fields["require_closed"] = true;
    Block_builder     solid{fields};
    const std::size_t wall   = solid.builder.add_node("region_rectangle", {{"size_y", 2.0f}});
    const std::size_t window = solid.builder.add_node("region_circle",    {{"radius", 0.25f}});
    const std::size_t cut    = solid.builder.add_node("region_boolean",   {{"operation", "difference"}});
    const std::size_t thick  = solid.builder.add_node("extrude_region",   {{"front", 9.0f}, {"back", 8.75f}, {"taper", 0.01f}});
    solid.builder.add_link(wall,   cut,          0);
    solid.builder.add_link(window, cut,          1);
    solid.builder.add_link(cut,    thick,        1);
    solid.builder.add_link(thick,  solid.output, 0);
    const Kit_shape_definition shape  = make_shape(solid, 1);
    const Kit_parameter_values values = make_values(shape, 1.0f, 2.5f, 1.0f);
    EXPECT_EQ(values.validate(), "");
    GEO::Mesh mesh{3, true};
    values.get_shape()->generator(values, mesh);
    EXPECT_TRUE(check_kit_mesh(mesh).is_valid());
    EXPECT_GT(mesh.facets.nb(), 40u);

    Block_builder curve;
    curve.builder.add_node("region_from_curve");
    EXPECT_NE(curve.refuse().find("which a kit shape cannot hold"), std::string::npos) << curve.refuse();
}

TEST(Kit_graph_shape, a_shape_holds_selections_and_tags_the_faces_they_take)
{
    Block_builder     block;
    const std::size_t walls  = block.builder.add_node("select_slope");
    const std::size_t sharp  = block.builder.add_node("select_sharp");
    const std::size_t both   = block.builder.add_node("select_combine");
    const std::size_t box    = block.builder.add_node("mesh_box");
    const std::size_t tagged = block.builder.add_node("tag_faces", {{"tag", "wall"}});
    block.builder.add_link(walls, both,   0);
    block.builder.add_link(sharp, both,   1);
    block.builder.add_link(box,   tagged, 0);
    block.builder.add_link(both,  tagged, 1);
    EXPECT_EQ(make_values(make_shape(block, 1), 1.0f, 2.5f, 1.0f).validate(), "");
}

TEST(Kit_graph_shape, a_point_that_is_not_in_its_list_refuses_the_values)
{
    Block_builder     block;
    const std::size_t list  = block.builder.add_node("formula_points", {{"inputs", {{{"name", "h"}}}}, {"rows", {"if lt(h, 2): 3 * h; 0; 0"}}});
    const std::size_t point = block.builder.add_node("point_at");
    block.builder.add_link(block.height, list,         4);
    block.builder.add_link(list,         point,        0);
    block.builder.add_link(point,        block.output, 2); // the ceiling scale has a constant that would hide it
    const Kit_shape_definition shape  = make_shape(block, 1);
    Kit_parameter_values       values = make_values(shape, 1.0f, 1.5f, 1.0f);
    EXPECT_EQ(values.validate(), "");
    EXPECT_EQ(shape.get_ceiling_scale(values), 4.5f);
    values = make_values(shape, 1.0f, 2.5f, 1.0f);
    EXPECT_NE(values.validate().find("the node 'Point At': the list has 0 points and none at -1"), std::string::npos) << values.validate();
}

TEST(Kit_graph_shape, too_many_parts_give_a_message)
{
    Block_builder block;
    const std::size_t repeat = block.builder.add_node("repeat_part");
    const std::size_t count  = block.builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 4}, {"default", 1}, {"min", 1}, {"max", 20000}});
    const std::size_t step   = block.builder.add_node("frame", {{"origin", {0.0f, 1.0f, 0.0f}}});
    block.builder.add_link(block.box, repeat, 0);
    block.builder.add_link(count,     repeat, 1);
    block.builder.add_link(step,      repeat, 2);
    block.builder.add_link(repeat, block.output, 0);
    const Kit_shape_definition shape  = make_shape(block, 1);
    Kit_parameter_values       values = make_default_values(shape, 1.0f, 3.0f);
    ASSERT_TRUE(values.set_int("count", static_cast<int>(c_max_kit_part_count)));
    EXPECT_NE(values.validate().find("a mesh takes at most"), std::string::npos) << values.validate();
    EXPECT_FALSE(check_kit_shape(values).is_valid());
}

TEST(Kit_graph_shape, the_detail_scales_the_counts)
{
    json fields = block_fields();
    fields["detail_counts"] = {{{"parameter", "count"}, {"least", 2}}};
    Block_builder     block{fields};
    const std::size_t repeat = block.builder.add_node("repeat_part");
    block.builder.add_link(block.box, repeat, 0);
    block.builder.add_link(block.builder.add_node("group_input", {{"name", "count"}, {"type", "int"}, {"order", 4}, {"default", 10}, {"min", 1}, {"max", 40}}), repeat, 1);
    block.builder.add_link(block.builder.add_node("frame", {{"origin", {0.0f, 1.0f, 0.0f}}}), repeat, 2);
    block.builder.add_link(repeat, block.output, 0);
    const Kit_shape_definition shape = make_shape(block, 1);
    EXPECT_EQ(shape.detail_response, Kit_detail_response::scaled);
    Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
    for (const float detail : {0.1f, 0.25f, 0.5f, 1.0f}) {
        ASSERT_TRUE(values.set_float("detail", detail));
        GEO::Mesh mesh{3, true};
        shape.generator(values, mesh);
        // The box of the shape itself and the repeated ones.
        EXPECT_EQ(mesh.facets.nb(), 6u * static_cast<GEO::index_t>(1 + get_kit_detail_values(values).get_int("count"))) << detail;
        EXPECT_EQ(values.validate(), "");
    }
    EXPECT_EQ(get_kit_detail_values(values).get_int("count"), 20);
}

// Kit_generator's own counts: the detail scales them in the graph.
TEST(Kit_graph_shape, a_detail_node_reads_the_detail_of_a_piece)
{
    Block_builder     block;
    const std::size_t detail = block.builder.add_node("detail", {{"own", 10}, {"least", 4}, {"most", 16}});
    const std::size_t repeat = block.builder.add_node("repeat_part");
    block.builder.add_link(block.box, repeat, 0);
    block.builder.add_link(detail,    repeat, 1);
    block.builder.add_link(block.builder.add_node("frame", {{"origin", {0.0f, 70.0f, 0.0f}}}), repeat, 2);
    block.builder.add_link(repeat, block.output, 0);
    const Kit_shape_definition shape = make_shape(block, 1);
    EXPECT_EQ(shape.detail_response, Kit_detail_response::scaled);
    EXPECT_TRUE(shape.detail_counts.empty());
    Kit_parameter_values values = make_default_values(shape, 1.0f, 3.0f);
    for (const float value : {0.1f, 0.25f, 0.5f, 1.0f}) {
        ASSERT_TRUE(values.set_float("detail", value));
        GEO::Mesh mesh{3, true};
        shape.generator(values, mesh);
        EXPECT_EQ(mesh.facets.nb(), 6u * static_cast<GEO::index_t>(1 + kit_detail_count(values, 10, 4, 16))) << value;
    }
    EXPECT_EQ(make_shape(Block_builder{}, 1).detail_response, Kit_detail_response::fixed);
}

TEST(Kit_graph_shape, checks_give_the_first_message_that_fails)
{
    Block_builder block;
    const auto add_check = [&block](const json& fields, const std::size_t a, const std::optional<std::size_t> b = {}) {
        const std::size_t check = block.add_member("check", fields);
        block.builder.add_link(a, check, 0);
        if (b.has_value()) {
            block.builder.add_link(b.value(), check, 1);
        }
        return check;
    };
    // Added against their order.
    add_check({{"order", 2}, {"message", "depth {a} m is less than width {b} m"}}, block.depth, block.width);
    add_check({{"order", 1}, {"message", "height {a} m is over {b:1} m, by {c:2}"}, {"failure", "greater"}, {"b", 2.0f}, {"c", 0.25f}}, block.height);
    const std::size_t slim = add_check({{"order", 3}, {"message", "slim"}, {"b", 1.5f}}, block.width);
    const std::size_t tall = block.builder.add_node("compare", {{"operation", 2}, {"b", 1.0f}});
    block.builder.add_link(block.height, tall, 0);
    block.builder.add_link(tall, slim, 4); // only if
    const Kit_shape_definition shape = make_shape(block, 1);
    EXPECT_FALSE(static_cast<bool>(shape.check_walkability));
    EXPECT_EQ(make_values(shape, 1.0f, 1.0f, 1.0f).validate(),   "");
    EXPECT_EQ(make_values(shape, 1.0f, 2.5f, 0.5f).validate(),   "basic.block: height 2.500 m is over 2.0 m, by 0.25");
    EXPECT_EQ(make_values(shape, 1.1f, 1.0f, 0.7f).validate(),   "basic.block: depth 0.700 m is less than width 1.100 m");
    EXPECT_EQ(make_values(shape, 1.0f, 1.5f, 1.0f).validate(),   "basic.block: slim");
    EXPECT_EQ(make_values(shape, 1.1f, 1.0f, 1.0999f).validate(), "basic.block: depth 1.099 m is less than width 1.100 m");
}

TEST(Kit_graph_shape, a_walkability_check_takes_the_agent_it_is_asked_for)
{
    Block_builder     block = make_full_block();
    const std::size_t agent = block.builder.add_node("agent");
    const std::size_t width = block.add_member("check", {{"order", 0}, {"kind", "walkability"}, {"message", "'width' {a} m is narrower than the agent's {b} m"}});
    block.builder.add_link(block.width, width, 0);
    block.builder.add_link(agent,       width, 1, 4); // the clear width
    const std::size_t rise = block.add_member("check", {{"order", 1}, {"kind", "walkability"}, {"failure", "greater"}, {"message", "climb {b:2}"}});
    block.builder.add_link(block.height, rise, 0);
    block.builder.add_link(agent,        rise, 1, 2);
    Kit_graph_shape             graph  = make_graph_shape(block, 1);
    const Kit_shape_definition& shape  = graph.definition;
    const Kit_parameter_values  low    = make_values(shape, 1.0f, 0.3f, 1.0f);
    const Kit_parameter_values  narrow = make_values(shape, 0.5f, 0.3f, 1.0f);
    const Kit_agent             large{.radius = 0.5f};
    const Kit_agent             lazy {.max_climb = 0.25f};
    for (int i = 0; i < 2; ++i) { // the agents take turns on the one instance
        EXPECT_EQ(shape.check_walkability(low,    Kit_agent{}), "");
        EXPECT_EQ(shape.check_walkability(low,    large),       "basic.block: 'width' 1.000 m is narrower than the agent's 1.200 m");
        EXPECT_EQ(shape.check_walkability(low,    lazy),        "basic.block: climb 0.25");
        EXPECT_EQ(shape.check_walkability(narrow, Kit_agent{}), "basic.block: 'width' 0.500 m is narrower than the agent's 0.800 m");
        EXPECT_EQ(low.validate(), "");
    }
    // The mesh is of the values alone.
    const std::shared_ptr<const Kit_shape_products> a = graph.instances->evaluate(low);
    const std::shared_ptr<const Kit_shape_products> b = graph.instances->evaluate(low, large);
    EXPECT_EQ(a->mesh, b->mesh);
}

TEST(Kit_graph_shape, the_agent_reaches_walkability_checks_alone)
{
    const auto expect = [](const Block_builder& block, const std::string_view cause, const std::vector<std::shared_ptr<const Embedded_group>>& nested = {}) {
        EXPECT_NE(block.refuse(nested).find(cause), std::string::npos) << block.refuse(nested);
    };
    {
        Block_builder block;
        block.builder.add_link(block.builder.add_node("agent"), block.box, 6);
        expect(block, "the agent reaches 'Shape Output', and only a check of kind walkability may depend on it");
    }
    {
        Block_builder     block;
        const std::size_t check = block.add_member("check", {{"message", "m"}});
        const std::size_t twice = block.builder.add_node("math", {{"operation", c_multiply}, {"b", 2.0f}});
        block.builder.add_link(block.builder.add_node("agent"), twice, 0);
        block.builder.add_link(twice, check, 0);
        expect(block, "the agent reaches 'Check'");
    }
    for (const char* const type : {"agent", "detail"}) {
        Group_builder inner;
        inner.add_node(type);
        Block_builder block;
        block.builder.add_node("test_inner");
        expect(block, "belongs in the graph of the shape itself", {inner.make("test_inner")});
    }
}

// The beam of harbour.lighthouse, which has the inputs of its position in common with this block: radius, height, taper.
TEST(Kit_graph_shape, a_light_frame_is_that_of_the_lighthouse)
{
    Block_builder     block;
    const std::size_t light = block.add_member("light_frame", {
        {"type", "spot"}, {"direction", {1.0f, 0.0f, 0.0f}}, {"intensity", 4000.0f}, {"range", 100.0f}, {"inner_spot_angle", 0.15f}, {"outer_spot_angle", 0.3f}
    });
    const std::size_t x = block.builder.add_node("expression", {{"formula", "0.62 * a * b + max(0.15, 0.12 * a * b)"}});
    const std::size_t y = block.builder.add_node("expression", {{"formula", "0.836 * a"}}); // the middle of 0.772 and 0.9
    block.builder.add_link(block.width,  x, 0);
    block.builder.add_link(block.depth,  x, 1);
    block.builder.add_link(block.height, y, 0);
    block.builder.add_link(x, light, 1);
    block.builder.add_link(y, light, 2);
    const Kit_shape_definition  shape     = make_shape(block, 1);
    const Kit_shape_definition& reference = get_reference("harbour.lighthouse");
    for (const float radius : {1.0f, 2.0f, 10.0f}) {
        for (const float height : {6.0f, 12.0f, 60.0f}) {
            for (const float taper : {0.5f, 0.7f, 0.9f}) {
                Kit_parameter_values lighthouse = make_default_values(reference, 1.0f, 3.0f);
                ASSERT_TRUE(lighthouse.set_float("base_radius", radius));
                ASSERT_TRUE(lighthouse.set_float("height",      height));
                ASSERT_TRUE(lighthouse.set_float("taper",       taper));
                std::vector<Kit_light_frame> expected;
                std::vector<Kit_light_frame> frames;
                get_shape_light_frames(lighthouse, expected);
                get_shape_light_frames(make_values(shape, radius, height, taper), frames);
                ASSERT_EQ(frames.size(),   1u);
                ASSERT_EQ(expected.size(), 1u);
                EXPECT_STREQ(frames[0].name, expected[0].name);
                EXPECT_LT(glm::distance(frames[0].position, expected[0].position), 1.0e-5f);
                EXPECT_EQ(frames[0].direction,              expected[0].direction);
                EXPECT_EQ(frames[0].start.type,             expected[0].start.type);
                EXPECT_EQ(frames[0].start.color,            expected[0].start.color);
                EXPECT_EQ(frames[0].start.intensity,        expected[0].start.intensity);
                EXPECT_EQ(frames[0].start.range,            expected[0].start.range);
                EXPECT_EQ(frames[0].start.inner_spot_angle, expected[0].start.inner_spot_angle);
                EXPECT_EQ(frames[0].start.outer_spot_angle, expected[0].start.outer_spot_angle);
            }
        }
    }
}

// light.lamp_post: the head states the kind of the light and the arms the count.
TEST(Kit_graph_shape, a_light_frame_is_there_only_if)
{
    Block_builder     block;
    const std::size_t is_tall  = block.builder.add_node("compare", {{"operation", 2}, {"b", 2.0f}});
    const std::size_t is_small = block.builder.add_node("compare", {{"operation", 1}, {"b", 2.0f}});
    const std::size_t point    = block.add_member("light_frame", {{"order", 1}, {"name", "lamp"}});
    const std::size_t spot     = block.add_member("light_frame", {{"order", 0}, {"name", "lamp"}, {"type", "spot"}, {"outer_spot_angle", 1.0f}, {"direction", {0.0f, -2.0f, 0.0f}}});
    block.builder.add_link(block.height, is_tall,  0);
    block.builder.add_link(block.height, is_small, 0);
    block.builder.add_link(is_tall,      spot,     5);
    block.builder.add_link(is_small,     point,    5);
    const Kit_shape_definition   shape = make_shape(block, 1);
    std::vector<Kit_light_frame> frames;
    get_shape_light_frames(make_values(shape, 1.0f, 1.0f, 1.0f), frames);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].start.type, Kit_light_type::point);
    get_shape_light_frames(make_values(shape, 1.0f, 3.0f, 1.0f), frames);
    ASSERT_EQ(frames.size(), 1u);
    EXPECT_EQ(frames[0].start.type, Kit_light_type::spot);
    EXPECT_EQ(frames[0].direction, (glm::vec3{0.0f, -1.0f, 0.0f}));
    block.add_member("light_frame", {{"order", 2}, {"name", "lamp"}});
    EXPECT_NE(block.refuse().find("light frame name 'lamp' is repeated"), std::string::npos) << block.refuse();
}

TEST(Kit_graph_shape, refusals_name_the_cause)
{
    const auto expect = [](const std::string& refusal, const std::string_view cause) {
        EXPECT_NE(refusal.find(cause), std::string::npos) << refusal;
    };
    expect(Block_builder{}.refuse({}).empty() ? "none" : "refused", "none");
    for (const char* const type : {"repair", "material", "brush", "scene_mesh", "transform_from_node", "lattice", "sdf3d_sphere", "output"}) {
        Block_builder block;
        block.builder.add_node(type);
        expect(block.refuse(), std::string{"kit shape 'test_block': the node '"} + type + "' is of type '" + type + "', which a kit shape cannot hold");
    }
    {
        Group_builder inner;
        inner.add_node("repair");
        const std::shared_ptr<const Embedded_group> deep = inner.make("test_deep");
        Group_builder middle;
        middle.add_node("test_deep");
        Block_builder block;
        block.builder.add_node("test_middle");
        expect(block.refuse({middle.make("test_middle", {deep})}), "the node 'repair' in the group 'test_deep' is of type");
    }
    {
        Block_builder block;
        block.builder.add_node("group", {{"path", "res/some_group.json"}});
        expect(block.refuse(), "the node 'group' takes a group from a file");
    }
    {
        Block_builder block;
        block.builder.add_node("math", {{"operation", 14}});
        expect(block.refuse(), "(Math) of '' takes 'operation' 14 as 0");
    }
    {
        Group_builder inner;
        inner.add_node("float", {{"valeu", 3.0f}});
        Block_builder block;
        block.builder.add_node("test_inner");
        expect(block.refuse({inner.make("test_inner")}), "has no field 'valeu'");
    }
    {
        Block_builder block;
        const auto add_inputs = [&block](const int first, const int end) {
            for (int i = first; i < end; ++i) {
                block.builder.add_node("group_input", {{"name", "p" + std::to_string(i)}, {"type", "float"}, {"order", i}, {"min", 0}, {"max", 1}});
            }
        };
        add_inputs(4, 30);
        EXPECT_EQ(block.refuse(), "");
        add_inputs(30, 31); // the schematic node of a piece has a pin for each parameter
        expect(block.refuse(), "kit shape 'basic.block': it has 33 parameters with 'shading' and 'detail', over the limit of 32");
        add_inputs(31, 33);
        expect(block.refuse(), "kit shape 'basic.block': the group has 33 inputs, over the limit of 32");
    }
    {
        Block_builder block;
        block.builder.add_node("shape_output", block_fields());
        expect(block.refuse(), "more than one 'shape_output' node");
    }
    {
        Group_builder builder;
        builder.add_node("box");
        Kit_graph_shape shape;
        expect(make_kit_shape_definition(get_empty_context(), builder.make("test_none"), 1, shape), "has no 'shape_output' node");
    }
    class Input
    {
    public:
        json        parameters;
        const char* cause;
    };
    for (const Input& input : {
        Input{{{"name", "p"}, {"type", "float"}},                         "the input 'p' has no range"},
        Input{{{"name", "p"}, {"type", "vec3"}},                          "the input 'p' is a vec3"},
        Input{{{"name", "p"}, {"type", "material"}},                      "the input 'p' is a material"},
        Input{{{"name", "p"}, {"type", "int"}, {"min", 2}, {"max", 3}},   "its default values give no shape"},
    }) {
        Block_builder block;
        block.builder.add_node("group_input", input.parameters);
        expect(block.refuse(), input.cause);
    }
    class Field
    {
    public:
        const char* key;
        json        value;
        const char* cause;
    };
    for (const Field& field : {
        Field{"id",                "block",                                                                 "is not '<kit>.<shape>'"},
        Field{"material_slots",    json::array(),                                                           "no material slot"},
        Field{"normal_style",      "faceted",                                                               "the normal style"},
        Field{"collision",         "sphere",                                                                "'collision' must be one of convex_hull"},
        Field{"detail_counts",     {{{"parameter", "width"}}},                                              "link rejected (pin key mismatch or cycle)"},
        Field{"property_mappings", {{{"property", "wall.material"}, {"target", "wood"}}},                   "maps onto 'wood'"},
    }) {
        json fields = block_fields();
        fields[field.key] = field.value;
        expect(Block_builder{fields}.refuse(), field.cause);
    }
}

TEST(Kit_shape_instances, a_run_serves_every_callback_and_a_change_runs_its_dependents)
{
    Block_builder block;
    block.builder.add_link(block.builder.add_node("box", {{"hi", {0.1f, 0.1f, 0.1f}}}), block.output, 0);
    const std::shared_ptr<const Embedded_group> group = block.make();
    std::string         refusal;
    Kit_shape_instances instances{get_empty_context(), group, {}, 2, refusal};
    ASSERT_EQ(refusal, "");
    const Kit_shape_definition shape = make_shape(Block_builder{}, 1);
    const std::shared_ptr<const Kit_shape_products> first = instances.evaluate(make_values(shape, 1.0f, 1.0f, 1.0f));
    EXPECT_EQ(instances.get_run_count(), 1u);
    EXPECT_EQ(instances.evaluate(make_values(shape, 1.0f, 1.0f, 1.0f)), first);
    EXPECT_EQ(instances.get_run_count(), 1u);
    const std::shared_ptr<const Kit_shape_products> second = instances.evaluate(make_values(shape, 1.0f, 2.0f, 1.0f));
    EXPECT_EQ(instances.get_run_count(), 2u);
    const Kit_part_list::Joined& old_parts = std::get<Kit_part_list::Joined>(first ->mesh->get_content());
    const Kit_part_list::Joined& new_parts = std::get<Kit_part_list::Joined>(second->mesh->get_content());
    EXPECT_NE(new_parts.first,  old_parts.first);
    EXPECT_EQ(new_parts.second, old_parts.second); // of the box no parameter reaches: it did not run
    EXPECT_TRUE(first->error.empty()); // the holder keeps what the instance dropped
}

namespace {

// A block whose state shows in two nodes: the ceiling scale and the position of the connector "mark" are both the state.
class Marked_block
{
public:
    explicit Marked_block(const float state)
    {
        json fields = block_fields();
        fields["ceiling_scale"] = state;
        block  = Block_builder{fields};
        marker = block.add_member("connector", {{"name", "mark"}, {"position", {state, 0.0f, 0.0f}}});
    }

    Block_builder block;
    std::size_t   marker{0};
};

// Two threads ask for ever new values while the main thread runs edit(state) for the states 2, 3, 2, ... and checks what
// it gets after each. Each product has one state in both nodes, and that of its own values. The edits go on until each
// thread has had one begin while it evaluated.
void expect_whole_states(Kit_shape_instances_holder& instances, const Kit_shape_definition& shape, const std::function<void(int state)>& edit)
{
    constexpr std::size_t thread_count = 2;
    constexpr int         edit_count   = 200;
    std::mutex            mutex;
    bool                  is_done = false;
    std::array<std::size_t, thread_count> torn_counts{};
    int                                   begun_edit_count = 0;    // guarded by mutex
    std::array<bool, thread_count>        has_overlap{};           // guarded by mutex
    const auto is_whole = [](const Kit_shape_products& products, const float height) {
        Kit_mesh_builder builder;
        run_kit_part_list(*products.mesh, builder);
        GEO::Mesh mesh{3, true};
        builder.write(mesh);
        float top = 0.0f;
        for (const GEO::index_t vertex : mesh.vertices) {
            top = std::max(top, erhe::geometry::get_pointf(mesh.vertices, vertex).y);
        }
        return products.error.empty() && (products.connectors.at(0).position.x == products.ceiling_scale) && (top == height);
    };
    std::array<std::thread, thread_count> threads;
    for (std::size_t t = 0; t < thread_count; ++t) {
        threads[t] = std::thread{[&, t]() {
            for (std::size_t i = 0; ; ++i) {
                int edit_count_before = 0;
                {
                    const std::lock_guard<std::mutex> lock{mutex};
                    if (is_done) {
                        return;
                    }
                    edit_count_before = begun_edit_count;
                }
                const float height = 1.0f + (0.25f * static_cast<float>((i * (t + 1)) % 7));
                const std::shared_ptr<const Kit_shape_products> products = instances.evaluate(make_values(shape, 1.0f, height, 1.0f));
                {
                    const std::lock_guard<std::mutex> lock{mutex};
                    has_overlap[t] = has_overlap[t] || (begun_edit_count != edit_count_before);
                }
                torn_counts[t] += is_whole(*products, height) ? 0 : 1;
            }
        }};
    }
    const Kit_parameter_values values = make_values(shape, 1.0f, 1.0f, 1.0f);
    std::size_t                stale_count = 0;
    const auto begin_edit = [&](const int index) -> bool {
        const std::lock_guard<std::mutex> lock{mutex};
        if ((index >= edit_count) && has_overlap[0] && has_overlap[1]) {
            return false;
        }
        ++begun_edit_count;
        return true;
    };
    for (int i = 0; begin_edit(i); ++i) {
        const int state = 2 + (i % 2);
        edit(state);
        const std::shared_ptr<const Kit_shape_products> products = instances.evaluate(values);
        stale_count += (is_whole(*products, 1.0f) && (products->ceiling_scale == static_cast<float>(state))) ? 0 : 1;
    }
    {
        const std::lock_guard<std::mutex> lock{mutex};
        is_done = true;
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(stale_count, 0u);
    EXPECT_EQ(torn_counts, (std::array<std::size_t, thread_count>{}));
}

} // anonymous namespace

// A drag step asks for its values, those of its start and its own again; a placement checks all its pieces twice before it makes any.
TEST(Kit_shape_instances, each_value_set_of_a_drag_and_of_a_placement_runs_once)
{
    std::string         refusal;
    Kit_shape_instances instances{get_empty_context(), Block_builder{}.make(), {}, 2, refusal};
    ASSERT_EQ(refusal, "");
    const Kit_shape_definition shape    = make_shape(Block_builder{}, 1);
    const auto                 evaluate = [&](const float width) { return instances.evaluate(make_values(shape, width, 1.0f, 1.0f)); };
    constexpr std::size_t      step_count = 40;
    bool                       is_kept    = true;
    const std::shared_ptr<const Kit_shape_products> start = evaluate(1.0f);
    for (std::size_t step = 1; step <= step_count; ++step) {
        const float width = 1.0f + (0.01f * static_cast<float>(step));
        const std::shared_ptr<const Kit_shape_products> made = evaluate(width);
        is_kept = is_kept && (evaluate(1.0f) == start) && (evaluate(width) == made) && (made != start);
    }
    EXPECT_TRUE(is_kept);
    EXPECT_EQ(instances.get_run_count(), 1 + step_count);

    constexpr std::size_t piece_count = 500;
    const std::size_t     before      = instances.get_run_count();
    for (int round = 0; round < 3; ++round) {
        for (std::size_t piece = 0; piece < piece_count; ++piece) {
            static_cast<void>(evaluate(2.0f + (0.01f * static_cast<float>(piece))));
        }
    }
    EXPECT_EQ(instances.get_run_count(), before + piece_count);

    // The least recently used go first.
    for (std::size_t piece = 0; piece < c_kept_kit_shape_products_limit; ++piece) {
        static_cast<void>(evaluate(10.0f + (0.01f * static_cast<float>(piece))));
        static_cast<void>(evaluate(2.0f));
    }
    const std::size_t after = instances.get_run_count();
    EXPECT_EQ(after, before + piece_count + c_kept_kit_shape_products_limit);
    static_cast<void>(evaluate(2.0f));
    EXPECT_EQ(instances.get_run_count(), after);
    static_cast<void>(evaluate(2.01f));
    EXPECT_EQ(instances.get_run_count(), after + 1);
    instances.apply([](const Kit_shape_instances::Find_node&) {});
    static_cast<void>(evaluate(2.0f));
    EXPECT_EQ(instances.get_run_count(), after + 2);
}

TEST(Kit_shape_instances, a_swap_gives_whole_states_while_two_threads_evaluate)
{
    const Marked_block    block{4.0f}; // a scale of 1 has no callback
    const Kit_graph_shape shape = make_graph_shape(block.block, 2);
    const std::array<Kit_graph_shape, 2> edited{make_graph_shape(Marked_block{2.0f}.block, 2), make_graph_shape(Marked_block{3.0f}.block, 2)};
    const std::weak_ptr<Kit_shape_instances> first = shape.instances->get_instances();
    expect_whole_states(*shape.instances, shape.definition, [&](const int state) { shape.instances->swap(edited[static_cast<std::size_t>(state - 2)].instances->get_instances()); });
    shape.instances->swap(edited[0].instances->get_instances()); // no call runs any more
    EXPECT_TRUE(first.expired());
    EXPECT_EQ(shape.definition.get_ceiling_scale(make_values(shape.definition, 1.0f, 1.0f, 1.0f)), 2.0f); // the callbacks follow
}

TEST(Kit_shape_instances, an_applied_change_gives_whole_states_while_two_threads_evaluate)
{
    // With one instance the threads keep it taken all the time.
    for (const std::size_t instance_count : {std::size_t{3}, std::size_t{1}}) {
        Marked_block          block{1.0f};
        const std::size_t     own_mesh = block.block.add_own_mesh();
        const Kit_graph_shape shape    = make_graph_shape(block.block, instance_count);
        expect_whole_states(*shape.instances, shape.definition, [&](const int state) {
            shape.instances->get_instances()->apply([&](const Kit_shape_instances::Find_node& find_node) {
                find_node(block.block.output)->read_parameters({{"ceiling_scale", state}});
                find_node(block.marker)      ->read_parameters({{"position", {state, 0, 0}}});
                EXPECT_EQ(find_node(own_mesh), nullptr); // not of the shape
            });
            EXPECT_NE(shape.instances->get_instances()->make_content_key(), ""); // reads the nodes while they run
        });
    }
}

TEST(Kit_shape_instances, an_applied_change_runs_its_dependents_alone)
{
    Block_builder block;
    block.builder.add_link(block.builder.add_node("box", {{"hi", {0.1f, 0.1f, 0.1f}}}), block.output, 0);
    const Kit_graph_shape                      shape     = make_graph_shape(block, 1);
    const std::shared_ptr<Kit_shape_instances> instances = shape.instances->get_instances();
    const Kit_parameter_values                 values    = make_values(shape.definition, 2.0f, 3.0f, 4.0f);
    const std::shared_ptr<const Kit_shape_products> first = instances->evaluate(values);
    instances->apply([&](const Kit_shape_instances::Find_node& find_node) { find_node(block.output)->read_parameters({{"ceiling_scale", 2.0f}}); });
    const std::shared_ptr<const Kit_shape_products> second = instances->evaluate(values);
    EXPECT_EQ(second->ceiling_scale, 2.0f);
    const Kit_part_list::Joined& old_parts = std::get<Kit_part_list::Joined>(first ->mesh->get_content());
    const Kit_part_list::Joined& new_parts = std::get<Kit_part_list::Joined>(second->mesh->get_content());
    EXPECT_EQ(new_parts.first,  old_parts.first); // neither box ran
    EXPECT_EQ(new_parts.second, old_parts.second);
    // An edited default of an input is not what the piece has.
    instances->apply([&](const Kit_shape_instances::Find_node& find_node) { find_node(block.height)->read_parameters({{"default", 9.0f}}); });
    const std::shared_ptr<const Kit_shape_products> third = instances->evaluate(values);
    EXPECT_EQ(third->connectors.size(), second->connectors.size());
    Kit_mesh_builder old_builder;
    Kit_mesh_builder new_builder;
    run_kit_part_list(*second->mesh, old_builder);
    run_kit_part_list(*third ->mesh, new_builder);
    GEO::Mesh old_mesh{3, true};
    GEO::Mesh new_mesh{3, true};
    old_builder.write(old_mesh);
    new_builder.write(new_mesh);
    ASSERT_EQ(new_mesh.vertices.nb(), old_mesh.vertices.nb());
    for (const GEO::index_t vertex : new_mesh.vertices) {
        EXPECT_EQ(erhe::geometry::get_pointf(new_mesh.vertices, vertex).y, erhe::geometry::get_pointf(old_mesh.vertices, vertex).y);
    }
}

TEST(Kit_shape_instances, the_content_key_tells_what_the_shape_is_made_of)
{
    const Block_builder   block;
    const Kit_graph_shape shape = make_graph_shape(block, 2);
    const std::string     key   = shape.instances->get_instances()->make_content_key();
    Block_builder         other;
    other.builder.add_node("math", {{"b", 3.0f}}); // nothing depends on it
    EXPECT_EQ(make_graph_shape(other, 1).instances->get_instances()->make_content_key(), key);
    other.builder.add_link(other.height, other.output, 2);
    EXPECT_NE(make_graph_shape(other, 1).instances->get_instances()->make_content_key(), key);

    // An applied change is in the key and in the group, which makes the same instances again.
    const std::shared_ptr<Kit_shape_instances> instances = shape.instances->get_instances();
    const auto give_factor = [&](const float factor) {
        instances->apply([&](const Kit_shape_instances::Find_node& find_node) {
            json parameters = json::object();
            find_node(block.half_width[1])->write_parameters(parameters);
            parameters["b"] = factor;
            find_node(block.half_width[1])->read_parameters(parameters);
            find_node(block.half_width[1])->mark_dirty();
        });
    };
    EXPECT_FALSE(instances->has_applied_changes());
    EXPECT_EQ(instances->make_current_group(), instances->get_group());
    give_factor(0.75f);
    EXPECT_TRUE(instances->has_applied_changes());
    const std::string changed_key = instances->make_content_key();
    EXPECT_NE(changed_key, key);
    std::string         refusal;
    Kit_shape_instances again{get_empty_context(), instances->make_current_group(), std::vector<std::size_t>{instances->get_asset_node_indices()}, 1, refusal};
    EXPECT_EQ(refusal, "");
    EXPECT_EQ(again.make_content_key(), changed_key);
    const Kit_parameter_values values = make_values(shape.definition, 2.0f, 3.0f, 4.0f);
    const Kit_part_list&       made   = *again.evaluate(values)->mesh;
    const Kit_part_list&       given  = *instances->evaluate(values)->mesh;
    Kit_mesh_builder made_builder;
    Kit_mesh_builder given_builder;
    run_kit_part_list(made,  made_builder);
    run_kit_part_list(given, given_builder);
    GEO::Mesh made_mesh {3, true};
    GEO::Mesh given_mesh{3, true};
    made_builder .write(made_mesh);
    given_builder.write(given_mesh);
    EXPECT_EQ(kit_test::get_mesh_bits(made_mesh), kit_test::get_mesh_bits(given_mesh));
    give_factor(0.5f);
    EXPECT_EQ(instances->make_content_key(), key);
}

TEST(Kit_graph_shape, a_refusal_has_the_node_it_is_of)
{
    const auto find_node = [](const Block_builder& block) {
        Kit_graph_shape            shape;
        std::optional<std::size_t> index;
        EXPECT_NE(make_kit_shape_definition(get_empty_context(), block.make(), 1, shape, &index), "");
        return index;
    };
    Block_builder bad_type;
    const std::size_t sphere = bad_type.builder.add_node("sphere");
    EXPECT_EQ(find_node(bad_type), sphere);
    Block_builder flat;
    const std::size_t inverse = flat.builder.add_node("expression", {{"formula", "1 / (a - 1)"}});
    flat.builder.add_link(flat.height, inverse, 0);
    flat.builder.add_link(inverse, flat.output, 2);
    EXPECT_EQ(find_node(flat), inverse);
    std::array<json, 3> inputs = block_inputs();
    inputs[1].erase("min");
    inputs[1].erase("max");
    const Block_builder no_range{block_fields(), inputs};
    EXPECT_EQ(find_node(no_range), no_range.height);
    json fields = block_fields();
    fields["material_slots"] = json::array();
    const Block_builder no_slot{fields};
    EXPECT_EQ(find_node(no_slot), no_slot.output);
}

TEST(Kit_shape_instances, two_threads_get_the_meshes_of_one_definition)
{
    constexpr std::size_t thread_count    = 2;
    constexpr std::size_t iteration_count = 400;
    // The second has fewer instances than threads: one of them waits.
    for (const std::size_t instance_count : {std::size_t{2}, std::size_t{1}}) {
        const Kit_shape_definition shape = make_shape(Block_builder{}, instance_count);
        std::vector<Bits> expected;
        for (const std::array<float, 3>& size : get_sizes()) {
            expected.push_back(generate(make_values(get_reference(), size[0], size[1], size[2])));
        }
        std::array<std::size_t, thread_count> difference_counts{};
        std::array<std::thread, thread_count> threads;
        for (std::size_t t = 0; t < thread_count; ++t) {
            threads[t] = std::thread{[&, t]() {
                for (std::size_t i = 0; i < iteration_count; ++i) {
                    const std::size_t           index  = (t + (i * (t + 1))) % get_sizes().size();
                    const std::array<float, 3>& size   = get_sizes()[index];
                    const Kit_parameter_values  values = make_values(shape, size[0], size[1], size[2]);
                    const bool is_equal = shape.check_combination(values).empty() && (shape.get_seam_sides(values).size() == 6) && (generate(values) == expected[index]);
                    difference_counts[t] += is_equal ? 0 : 1;
                }
            }};
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        EXPECT_EQ(difference_counts, (std::array<std::size_t, thread_count>{})) << instance_count;
    }
}

// The outputs of the group as "name type".
[[nodiscard]] auto get_output_names(const Block_builder& block) -> std::vector<std::string>
{
    Geometry_group_interface pins;
    EXPECT_EQ(read_geometry_group_interface(block.make()->asset, pins), "");
    std::vector<std::string> names;
    for (const Geometry_group_pin& pin : pins.outputs) {
        names.push_back(pin.name + " " + geometry_pin_type_name(pin.key));
    }
    return names;
}

// The graph of a shape shows what a new piece has: the inputs run with the defaults of make_default_values().
TEST(Kit_graph_shape, the_inputs_of_an_open_shape_run_with_the_defaults_of_a_piece)
{
    editor::test::Group_builder builder;
    const auto add_input = [&builder](const char* const name, const json& fields) {
        json parameters{{"name", name}, {"type", "float"}, {"default", 1.0f}, {"min", 0.0f}, {"max", 100.0f}};
        parameters.update(fields);
        return builder.add_node("group_input", parameters);
    };
    const std::size_t width  = add_input("width",  {{"order", 0}, {"default_scale", "modules"}});
    const std::size_t height = add_input("height", {{"order", 1}, {"default_scale", "wall_heights"}});
    const std::size_t depth  = add_input("depth",  {{"order", 2}, {"default_scale", "modules"}, {"derive", {{"min", 1.0f}, {"max", 9.0f}, {"step", 0.5f}, {"by_default", true}}}});
    const std::size_t plain  = add_input("plain",  {{"order", 3}});
    static_cast<void>(add_input("seed", {{"order", 4}, {"type", "int"}, {"default", 5}, {"min", 0}, {"max", 100}}));
    builder.add_seed_links();
    Group_instance instance{builder.make("defaults")};
    Group_node&    node = instance.get_node();
    const auto get = [&instance](const std::size_t index) { return instance.get_inner_nodes()[index]->get_output(0).get_float(); };
    instance.evaluate();
    EXPECT_FLOAT_EQ(get(height), 1.0f) << "an ordinary group takes the number";

    node.set_shape_lengths(editor::Kit_lengths{.module = 2.0f, .wall_height = 3.5f});
    EXPECT_TRUE(node.is_dirty());
    instance.evaluate();
    const editor::Kit_parameter derived{
        .name = "depth", .default_scale = editor::Kit_default_scale::modules, .float_max = 100.0f, .derive = editor::Kit_derive::derivable,
        .derive_float_min = 1.0f, .derive_float_max = 9.0f, .derive_float_step = 0.5f
    };
    EXPECT_FLOAT_EQ(get(width),  2.0f);
    EXPECT_FLOAT_EQ(get(height), 3.5f);
    EXPECT_FLOAT_EQ(get(depth),  derive_parameter_value(derived, 5, 2.0f, 3.5f).float_value);
    EXPECT_FLOAT_EQ(get(plain),  1.0f);

    // An edit of a default that is in no definition yet, other lengths, and a value of the instance.
    instance.get_inner_nodes()[height]->read_parameters({{"default", 2.0f}});
    instance.evaluate();
    EXPECT_FLOAT_EQ(get(height), 7.0f);
    node.set_shape_lengths(editor::Kit_lengths{.module = 2.0f, .wall_height = 4.0f});
    instance.evaluate();
    EXPECT_FLOAT_EQ(get(height), 8.0f);
    instance.set_values({{"height", 6.0f}});
    instance.evaluate();
    EXPECT_FLOAT_EQ(get(height), 6.0f);
    const std::vector<std::uint64_t> revisions = instance.get_revisions();
    instance.evaluate();
    EXPECT_EQ(instance.get_revisions(), revisions) << "equal values ran again";
}

TEST(Shape_mesh_output, an_instance_gives_the_mesh_of_the_parts_of_the_shape)
{
    Block_builder block = make_full_block();
    block.builder.add_link(block.builder.add_node("box", {{"lo", {2.0f, 0.0f, 0.0f}}, {"hi", {3.0f, 1.0f, 1.0f}}}), block.output, 0);
    Group_instance instance{block.make()};
    Group_node&    node = instance.get_node();
    ASSERT_EQ(node.get_output_pins().size(), 1u);
    EXPECT_EQ(node.get_output_pins()[0].get_name(), "mesh");
    instance.set_values({{"width", 2.0f}, {"height", 3.0f}, {"depth", 4.0f}});
    instance.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> mesh = node.get_output(0).get_geometry();
    ASSERT_NE(mesh, nullptr);
    EXPECT_EQ(node.get_output(0).normal_style, erhe::primitive::Normal_style::corner_normals);

    // The same vertices and facets as a piece of those values has.
    const Kit_shape_definition shape = make_shape(block, 1);
    GEO::Mesh                  piece{3, true};
    shape.generator(make_values(shape, 2.0f, 3.0f, 4.0f), piece);
    EXPECT_EQ(mesh->get_mesh().vertices.nb(), piece.vertices.nb());
    EXPECT_EQ(mesh->get_mesh().facets.nb(),   piece.facets.nb());
    EXPECT_GT(piece.facets.nb(),  0u);

    instance.evaluate();
    EXPECT_EQ(node.get_output(0).get_geometry(), mesh) << "equal values made the mesh again";
    node.release_intermediates();
    EXPECT_EQ(node.get_output(0).get_geometry(), nullptr);
    instance.evaluate();
    ASSERT_NE(node.get_output(0).get_geometry(), nullptr);
    EXPECT_EQ(get_mesh_content(*node.get_output(0).get_geometry()), get_mesh_content(*mesh));
}

TEST(Shape_mesh_output, the_kit_makes_no_mesh_for_other_graphs)
{
    const Kit_graph_shape shape = make_graph_shape(make_full_block(), 1);
    EXPECT_FALSE(generate(make_values(shape.definition, 2.0f, 3.0f, 4.0f)).empty());
    EXPECT_FALSE(shape.instances->get_instances()->get_shape_output().is_mesh_made());
}

// A group_output that gives a mesh or parts, or has the name, stands for the output of the shape_output.
TEST(Shape_mesh_output, the_group_outputs_of_a_shape_come_first)
{
    using Names = std::vector<std::string>;
    EXPECT_EQ(get_output_names(Block_builder{}), (Names{"mesh geometry"}));
    for (const char* const name : {"mesh", "body"}) {
        Block_builder block;
        block.add_own_mesh(name);
        EXPECT_EQ(get_output_names(block), (Names{std::string{name} + " geometry"}));
    }
    Block_builder parts;
    parts.builder.add_output("parts", "part", parts.box);
    EXPECT_EQ(get_output_names(parts), (Names{"parts part"}));
    Block_builder named;
    named.builder.add_output("mesh", "float", named.width);
    EXPECT_EQ(get_output_names(named), (Names{"mesh float"}));
    Block_builder size;
    size.builder.add_output("size", "float", size.width);
    EXPECT_EQ(get_output_names(size), (Names{"size float", "mesh geometry"}));
}

TEST(Shape_mesh_output, a_shape_with_its_own_mesh_nodes_works_as_before)
{
    const Block_builder block = make_full_block();
    Block_builder       old   = block;
    old.add_own_mesh();
    const Kit_shape_definition shape     = make_shape(block, 1);
    const Kit_shape_definition old_shape = make_shape(old,   1);
    EXPECT_EQ(generate(make_values(old_shape, 2.0f, 3.0f, 4.0f)), generate(make_values(shape, 2.0f, 3.0f, 4.0f)));

    Group_instance instance    {block.make()};
    Group_instance old_instance{old  .make()};
    instance    .evaluate();
    old_instance.evaluate();
    EXPECT_EQ(old_instance.get_result(), instance.get_result());
}

// A link to the old output goes to that of the shape_output when the two nodes leave the shape, also at another slot.
TEST(Shape_mesh_output, a_link_stays_when_a_shape_loses_its_own_mesh_nodes)
{
    Block_builder old;
    old.add_own_mesh();
    old.builder.add_output("size", "float", old.width);
    Block_builder block;
    block.builder.add_output("size", "float", block.width);
    const std::shared_ptr<Group_node>          group = std::make_shared<Group_node>(get_empty_context());
    const std::shared_ptr<Geometry_graph_node> sink  = make_geometry_graph_node(get_empty_context(), "join");
    group->set_embedded_group(old.make());
    ASSERT_EQ(group->get_definition_error(), "");
    Geometry_graph graph;
    graph.register_node(group.get());
    graph.register_node(sink.get());
    ASSERT_NE(graph.connect(&group->get_output_pins()[0], &sink->get_input_pins()[0]), nullptr);
    EXPECT_EQ(group->replace_definition(Geometry_group_definition{.path = {}, .entry = block.make(), .file = {}}, Lost_link_policy::keep_definition), "");
    ASSERT_EQ(sink->get_input_pins()[0].get_links().size(), 1u);
    const erhe::graph::Pin* const source = sink->get_input_pins()[0].get_links().front()->get_source();
    EXPECT_EQ(source->get_name(), "mesh");
    EXPECT_EQ(source->get_slot(), 1u);
    graph.evaluate();
    EXPECT_NE(sink->get_output(0).get_geometry(), nullptr);
    graph.unregister_node(sink.get());
    graph.unregister_node(group.get());
}

// A box with a hole along z that a kit map covers, as a part.
[[nodiscard]] auto make_cut_block() -> Block_builder
{
    Block_builder     block;
    const std::size_t hole      = block.builder.add_node("box", {{"lo", {-1.0f, 0.0f, -50.0f}}, {"hi", {1.0f, 1.0f, 50.0f}}});
    const std::size_t meshes[2] = {block.builder.add_node("part_to_geometry"), block.builder.add_node("part_to_geometry")};
    const std::size_t cut       = block.builder.add_node("mesh_boolean", {{"operation", 2}});
    const std::size_t map       = block.builder.add_node("kit_map");
    const std::size_t part      = block.builder.add_node("geometry_part", {{"edges", "hard"}});
    const auto add_share = [&block, hole](const std::size_t source, const float share, const std::size_t slot) {
        const std::size_t node = block.builder.add_node("math", {{"operation", c_multiply}, {"b", share}});
        block.builder.add_link(source, node, 0);
        block.builder.add_link(node,   hole, slot);
    };
    add_share(block.width,  -0.25f, 1);
    add_share(block.height,  0.25f, 2);
    add_share(block.width,   0.25f, 4);
    add_share(block.height,  0.75f, 5);
    block.builder.add_link(block.box,   meshes[0],    0);
    block.builder.add_link(hole,        meshes[1],    0);
    block.builder.add_link(meshes[0],   cut,          0);
    block.builder.add_link(meshes[1],   cut,          1);
    block.builder.add_link(cut,         map,          0);
    block.builder.add_link(map,         part,         0);
    block.builder.add_link(part,        block.output, 0);
    return block;
}

// Both threads generate from products that are shared, while the instances run on.
TEST(Kit_shape_instances, two_threads_share_the_parts_of_a_geometry)
{
    constexpr std::size_t      thread_count    = 2;
    constexpr std::size_t      iteration_count = 60;
    const Kit_shape_definition shape           = make_shape(make_cut_block(), 2);
    std::vector<Bits>          expected;
    for (const std::array<float, 3>& size : get_sizes()) {
        expected.push_back(generate(make_values(shape, size[0], size[1], size[2])));
        EXPECT_GT(expected.back().size(), generate(make_values(get_reference(), size[0], size[1], size[2])).size());
    }
    std::array<std::size_t, thread_count> difference_counts{};
    std::array<std::thread, thread_count> threads;
    for (std::size_t t = 0; t < thread_count; ++t) {
        threads[t] = std::thread{[&, t]() {
            for (std::size_t i = 0; i < iteration_count; ++i) {
                const std::size_t           index = (i / 2) % get_sizes().size(); // the same values on both threads
                const std::array<float, 3>& size  = get_sizes()[index];
                difference_counts[t] += (generate(make_values(shape, size[0], size[1], size[2])) == expected[index]) ? 0 : 1;
            }
        }};
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT_EQ(difference_counts, (std::array<std::size_t, thread_count>{}));
}

TEST(Kit_graph_shape, a_geometry_that_is_no_part_names_its_node)
{
    Block_builder     block = make_cut_block();
    const std::size_t open  = block.builder.add_node("mesh_disc");
    const std::size_t part  = block.builder.add_node("geometry_part");
    block.builder.add_link(open, part, 0);
    block.builder.add_link(part, block.output, 0);
    Kit_graph_shape            shape;
    std::optional<std::size_t> index;
    const std::string          refusal = make_kit_shape_definition(get_empty_context(), block.make(), 1, shape, &index);
    EXPECT_NE(refusal.find("the node 'Geometry Part': the geometry is open at 32 edges, where a part is closed all around"), std::string::npos) << refusal;
    EXPECT_EQ(index, part);

    Block_builder     heavy;
    const std::size_t repeat = heavy.builder.add_node("repeat_part", {{"count", 200}});
    const std::size_t step   = heavy.builder.add_node("frame", {{"origin", {2.0f, 0.0f, 0.0f}}});
    heavy.builder.add_link(heavy.box, repeat,       0);
    heavy.builder.add_link(step,      repeat,       2);
    heavy.builder.add_link(repeat,    heavy.output, 0);
    EXPECT_NE(heavy.refuse().find("its default values make 2412 triangles; a shape takes at most 2000"), std::string::npos) << heavy.refuse();
}

// Logs only: a time is no pass condition.
TEST(Kit_shape_timing, DISABLED_one_changed_parameter)
{
    const Kit_shape_definition shape = make_shape(make_full_block(), 1);
    for (const Kit_shape_definition* const definition : {&shape, &get_reference()}) {
        constexpr std::size_t step_count = 200;
        std::vector<double> evaluate_times;
        std::vector<double> generate_times;
        for (std::size_t i = 0; i < step_count; ++i) {
            const Kit_parameter_values values = make_values(*definition, 1.0f + (0.001f * static_cast<float>(i)), 1.0f, 1.0f);
            const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
            if (definition->check_combination) {
                EXPECT_EQ(definition->check_combination(values), "");
            }
            const std::chrono::steady_clock::time_point checked = std::chrono::steady_clock::now();
            GEO::Mesh mesh{3, true};
            definition->generator(values, mesh);
            const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
            evaluate_times.push_back(std::chrono::duration<double, std::micro>{checked - begin}.count());
            generate_times.push_back(std::chrono::duration<double, std::micro>{end - checked}.count());
        }
        std::ranges::sort(evaluate_times);
        std::ranges::sort(generate_times);
        get_log().info("{}: run median {:.1f} us, mesh median {:.1f} us", (definition == &shape) ? "graph block" : "basic.block", evaluate_times[step_count / 2], generate_times[step_count / 2]);
    }
}

// Logs only. The connectors are asked for often: by a drag's snapping, by connection rounds.
TEST(Kit_shape_timing, DISABLED_connectors)
{
    const Kit_shape_definition block = make_shape(make_full_block(), 1);
    const Kit_shape_definition wall  = make_shape(make_full_wall(), 1);
    for (const Kit_shape_definition* const definition : {&block, &get_reference(), &wall, &get_reference("architecture.wall")}) {
        constexpr std::size_t step_count = 200;
        constexpr std::size_t call_count = 100;
        std::vector<double>        new_times;
        std::vector<double>        last_times;
        std::vector<Kit_connector> connectors;
        for (std::size_t i = 0; i < step_count; ++i) {
            Kit_parameter_values values = make_default_values(*definition, 1.0f, 3.0f);
            ASSERT_TRUE(values.set_float("height", 1.0f + (0.001f * static_cast<float>(i))));
            const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
            get_shape_connectors(values, connectors);
            const std::chrono::steady_clock::time_point first = std::chrono::steady_clock::now();
            for (std::size_t call = 0; call < call_count; ++call) {
                get_shape_connectors(values, connectors);
            }
            const std::chrono::steady_clock::time_point end = std::chrono::steady_clock::now();
            new_times .push_back(std::chrono::duration<double, std::micro>{first - begin}.count());
            last_times.push_back(std::chrono::duration<double, std::micro>{end - first}.count() / static_cast<double>(call_count));
        }
        std::ranges::sort(new_times);
        std::ranges::sort(last_times);
        const bool is_graph = (definition == &block) || (definition == &wall);
        get_log().info("{} {}: connectors at new values {:.2f} us, at the last values {:.2f} us", is_graph ? "graph" : "C++", definition->id, new_times[step_count / 2], last_times[step_count / 2]);
    }
}
