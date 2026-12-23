#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "level/kit_shape.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_piece_node.hpp"
#include "schematic/test/schematic_test_host.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The schematic of a scene without the editor: two shapes, no window and no undo stack.

namespace {

using namespace editor;
using schematic_test::make_layout;
using schematic_test::make_piece;
using schematic_test::Schematic_test_host;
using erhe::scene::Mesh;
using erhe::scene::Node;

[[nodiscard]] auto make_float(const char* const name, const float value) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name          = name;
    parameter.float_default = value;
    parameter.float_max     = 100.0f;
    return parameter;
}

[[nodiscard]] auto make_int(const char* const name, const int value) -> Kit_parameter
{
    Kit_parameter parameter;
    parameter.name        = name;
    parameter.type        = Kit_parameter_type::int_value;
    parameter.int_default = value;
    parameter.int_max     = 100;
    return parameter;
}

class Test_kits final : public ISchematic_piece_services
{
public:
    Test_kits()
    {
        Kit_shape_definition& block = shapes["block"];
        block.id         = "block";
        block.parameters = {make_float("width", 2.0f), make_float("height", 3.0f), make_int("steps", 4)};
        Kit_shape_definition& cylinder = shapes["cylinder"];
        cylinder.id         = "cylinder";
        cylinder.parameters = {make_float("radius", 1.0f), make_float("height", 5.0f), make_float("steps", 6.0f)}; // steps of another type
    }

    [[nodiscard]] auto find_shape(const std::string_view shape_id) const -> const Kit_shape_definition* override
    {
        const auto i = shapes.find(shape_id);
        return (i != shapes.end()) ? &i->second : nullptr;
    }
    [[nodiscard]] auto read_shown_values(const Node& node, Kit_parameter_values& out_values) const -> std::string override
    {
        const Kit_piece_data              record = read_kit_piece(node).value();
        const Kit_shape_definition* const shape  = find_shape(record.shape);
        if (shape == nullptr) {
            return "no shape '" + record.shape + "'";
        }
        out_values = make_default_values(*shape, 1.0f, 1.0f);
        return (record.parameters == "{}") ? std::string{} : parse_canonical_text(*shape, record.parameters, out_values);
    }
    [[nodiscard]] auto make_rows() -> std::unique_ptr<ISchematic_piece_rows> override { return {}; }

    std::map<std::string, Kit_shape_definition, std::less<>> shapes;
};

class Scene_schematic_test : public testing::Test
{
protected:
    Scene_schematic_test() : schematic{make_schematic(host)} {}
    ~Scene_schematic_test() noexcept override { schematic->detach(); }

    [[nodiscard]] auto make_schematic(Schematic_test_host& in_host) -> std::shared_ptr<Scene_schematic>
    {
        std::shared_ptr<Scene_schematic> result = std::make_shared<Scene_schematic>(context, std::make_unique<Test_kits>(), in_host.system);
        result->set_item_host(&in_host);
        return result;
    }

    auto place(const char* const name) -> std::shared_ptr<Mesh>
    {
        std::shared_ptr<Mesh> piece = make_piece(name);
        piece->set_parent(host.scene.get_root_node());
        return piece;
    }

    [[nodiscard]] static auto find(Scene_schematic& in, const Node& node) -> std::shared_ptr<Schematic_piece_node>
    {
        in.update();
        for (const std::shared_ptr<Geometry_graph_node>& graph_node : in.nodes()) {
            const std::shared_ptr<Schematic_piece_node> piece = std::dynamic_pointer_cast<Schematic_piece_node>(graph_node);
            if (piece && (piece->get_uid() == node.get_gltf_uid())) {
                return piece;
            }
        }
        return {};
    }
    [[nodiscard]] auto find(const Node& node) -> std::shared_ptr<Schematic_piece_node> { return find(*schematic, node); }

    auto add_value(const char* const type_name, const nlohmann::json& parameters) -> std::shared_ptr<Geometry_graph_node>
    {
        std::string refusal;
        const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(context, get_schematic_kind(), type_name, refusal);
        EXPECT_TRUE(node) << refusal;
        node->read_parameters(parameters);
        Schematic_node_insert_remove_operation{*schematic, schematic, node, Schematic_node_insert_remove_operation::Mode::insert}.execute(context);
        return node;
    }

    auto link(Geometry_graph_node& source, const std::size_t source_slot, Geometry_graph_node& sink, const std::size_t sink_slot) -> bool
    {
        return schematic->connect_pins(*schematic, &source.get_output_pins()[source_slot], &sink.get_input_pins()[sink_slot]);
    }

    App_context                      context;
    Schematic_test_host              host;
    std::shared_ptr<Scene_schematic> schematic;
};

} // anonymous namespace

TEST_F(Scene_schematic_test, a_piece_has_a_pin_pair_and_a_live_value_per_parameter)
{
    const std::shared_ptr<Mesh> before = place("placed before the first update");
    const std::shared_ptr<Mesh> cube   = std::make_shared<Mesh>("cube");
    cube->set_parent(host.scene.get_root_node());
    const std::shared_ptr<Schematic_piece_node> node = find(*before);
    ASSERT_TRUE(node);
    EXPECT_EQ(schematic->nodes().size(), 1u);
    ASSERT_EQ(node->get_input_pins().size(), 3u);
    ASSERT_EQ(node->get_output_pins().size(), 3u);
    EXPECT_EQ(node->get_input_pins()[1].get_name(), "height");
    EXPECT_EQ(node->get_input_pins()[1].get_key(), Geometry_pin_key::float_value);
    EXPECT_EQ(node->get_output_pins()[2].get_key(), Geometry_pin_key::int_value);
    EXPECT_EQ(node->get_output(1).get_float(), 3.0f);
    EXPECT_EQ(node->get_output(2).get_int(), 4);

    // A change of the record reaches what reads the output.
    const std::shared_ptr<Geometry_graph_node> math = add_value("math", nlohmann::json::object());
    ASSERT_TRUE(link(*node, 1, *math, 0));
    const Test_kits      kits; // the values point at the shape
    Kit_parameter_values values = make_default_values(*kits.find_shape("block"), 1.0f, 1.0f);
    ASSERT_TRUE(values.set_float("height", 7.0f));
    before->set_value(Kit_piece::parameters_property, values.to_canonical_text());
    schematic->update();
    EXPECT_EQ(node->get_output(1).get_float(), 7.0f);
    EXPECT_EQ(math->get_output(0).get_float(), 7.0f);

    // A node of another kind shows without pins; a renamed one by its new name.
    cube->set_value(Schematic::shown_property, true);
    const std::shared_ptr<Schematic_piece_node> other = find(*cube);
    ASSERT_TRUE(other);
    EXPECT_TRUE(other->get_input_pins().empty());
    cube->set_name("renamed");
    EXPECT_EQ(other->get_title(), "renamed");
}

TEST_F(Scene_schematic_test, a_replaced_shape_keeps_the_links_of_the_same_name_and_type)
{
    const std::shared_ptr<Mesh>                 piece = place("piece");
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    const std::shared_ptr<Geometry_graph_node>  count = add_value("integer", {{"value", 7}});
    for (std::size_t slot = 0; slot < 3; ++slot) {
        ASSERT_TRUE(link(*count, 0, *node, slot));
    }
    write_kit_piece(*piece, Kit_piece_data{.shape = "cylinder", .parameters = "{}"});
    schematic->update();
    EXPECT_EQ(node->get_shape_id(), "cylinder");
    EXPECT_EQ(node->get_output(2).get_float(), 6.0f);
    ASSERT_EQ(schematic->graph().get_links().size(), 1u);
    EXPECT_EQ(schematic->graph().get_links().front()->get_sink()->get_name(), "height");
    write_kit_piece(*piece, Kit_piece_data{.shape = "block", .parameters = "{}"}); // the undo of the replace
    schematic->update();
    EXPECT_EQ(schematic->graph().get_links().size(), 3u);

    write_kit_piece(*piece, Kit_piece_data{.shape = "sphere", .parameters = "{}"});
    schematic->update();
    EXPECT_TRUE(node->get_input_pins().empty());
    EXPECT_EQ(node->get_shape_id(), "sphere");
    EXPECT_EQ(node->get_problem(), "no shape 'sphere'");
}

TEST_F(Scene_schematic_test, a_node_that_leaves_is_dormant_until_it_returns_or_is_destroyed)
{
    std::shared_ptr<Mesh>                       piece = place("piece");
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 7.0f}});
    const std::weak_ptr<Schematic_piece_node>   node  = find(*piece);
    ASSERT_TRUE(link(*value, 0, *node.lock(), 0));

    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_EQ(node.lock()->get_state(), Schematic_piece_state::absent);
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);
    piece->set_parent(host.scene.get_root_node());
    EXPECT_EQ(find(*piece), node.lock());
    EXPECT_EQ(node.lock()->get_state(), Schematic_piece_state::active);

    // A hidden node leaves the graph; it comes back with its links and place.
    node.lock()->set_canvas_position(12.0f, 34.0f);
    piece->set_value(Schematic::shown_property, false);
    schematic->update();
    EXPECT_EQ(schematic->nodes().size(), 1u);
    EXPECT_TRUE(schematic->graph().get_links().empty());
    piece->clear_value(Schematic::shown_property);
    EXPECT_EQ(find(*piece), node.lock());
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);
    EXPECT_EQ(node.lock()->get_canvas_y(), 34.0f);

    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    piece.reset();
    place("another"); // the next change finds it gone
    schematic->update();
    EXPECT_TRUE(node.expired());
    EXPECT_EQ(schematic->nodes().size(), 2u);
}

TEST_F(Scene_schematic_test, a_layout_child_is_no_node_and_a_changed_layout_reaches_the_schematic)
{
    const std::shared_ptr<erhe::scene::Xform> layout = make_layout(host);
    const std::shared_ptr<Mesh>               piece  = place("piece");
    ASSERT_TRUE(find(*piece));
    piece->set_parent(layout);
    EXPECT_FALSE(find(*piece));
    layout->clear_value(Kit_layout::pattern_property);
    EXPECT_TRUE(find(*piece));
}

TEST_F(Scene_schematic_test, nodes_of_one_uid_are_dormant_until_one_is_left)
{
    const std::shared_ptr<Mesh> first  = place("first");
    const std::shared_ptr<Mesh> second = make_piece("second");
    second->set_gltf_uid(first->get_gltf_uid());
    second->set_parent(host.scene.get_root_node());
    schematic->update();
    ASSERT_EQ(schematic->nodes().size(), 2u);
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic->nodes()) {
        EXPECT_EQ(std::dynamic_pointer_cast<Schematic_piece_node>(node)->get_state(), Schematic_piece_state::ambiguous);
        node->set_canvas_position(1.0f, 2.0f);
    }
    EXPECT_TRUE(schematic->write_graph().is_null());
    second->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_EQ(find(*first)->get_title(), "first");
    EXPECT_EQ(find(*first)->get_state(), Schematic_piece_state::active);
}

TEST_F(Scene_schematic_test, a_node_removal_and_its_undo_keep_the_links)
{
    const std::shared_ptr<Mesh>                piece = place("piece");
    const std::shared_ptr<Geometry_graph_node> value = add_value("float", {{"value", 7.0f}});
    ASSERT_TRUE(link(*value, 0, *find(*piece), 1));
    Schematic_node_insert_remove_operation remove{*schematic, schematic, value, Schematic_node_insert_remove_operation::Mode::remove};
    remove.execute(context);
    EXPECT_EQ(schematic->nodes().size(), 1u);
    EXPECT_FALSE(link(*value, 0, *find(*piece), 1)); // it is in no graph
    remove.undo(context);
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);
}

TEST_F(Scene_schematic_test, a_saved_graph_finds_its_scene_nodes_by_uid)
{
    const std::shared_ptr<Mesh> linked   = place("linked");
    const std::shared_ptr<Mesh> moved    = place("moved");
    const std::shared_ptr<Mesh> untouched = place("untouched");
    schematic->update();
    EXPECT_TRUE(schematic->write_graph().is_null()); // no value node, link or layout edit
    const std::shared_ptr<Geometry_graph_node> count = add_value("integer", {{"value", 7}});
    ASSERT_TRUE(link(*count, 0, *find(*linked), 2));
    find(*moved)->set_canvas_position(12.0f, 34.0f);
    const nlohmann::json saved = schematic->write_graph();
    EXPECT_EQ(saved["nodes"].size(), 3u);

    Schematic_test_host                    other_host;
    const std::shared_ptr<Scene_schematic> loaded = make_schematic(other_host);
    ASSERT_TRUE(loaded->read_graph(saved));
    std::vector<std::shared_ptr<Mesh>> copies;
    for (const std::shared_ptr<Mesh>& original : {linked, moved, untouched}) {
        copies.push_back(make_piece(original->get_name().c_str()));
        copies.back()->set_gltf_uid(original->get_gltf_uid());
        copies.back()->set_parent(other_host.scene.get_root_node());
    }
    EXPECT_EQ(find(*loaded, *moved)->get_canvas_x(), 12.0f);
    EXPECT_EQ(find(*loaded, *linked)->get_state(), Schematic_piece_state::active);
    EXPECT_EQ(loaded->nodes().size(), 4u);
    ASSERT_EQ(loaded->graph().get_links().size(), 1u);
    EXPECT_EQ(loaded->graph().get_links().front()->get_sink()->get_name(), "steps");
    EXPECT_EQ(loaded->write_graph(), saved);
    loaded->detach();
}

TEST_F(Scene_schematic_test, a_load_drops_what_does_not_read_and_keeps_the_rest)
{
    const std::shared_ptr<Mesh>                piece = place("piece"); // a block: width, height, steps
    const std::shared_ptr<Geometry_graph_node> count = add_value("integer", {{"value", 7}});
    const std::shared_ptr<Geometry_graph_node> math  = add_value("math", nlohmann::json::object());
    for (std::size_t slot = 0; slot < 3; ++slot) {
        ASSERT_TRUE(link(*count, 0, *find(*piece), slot));
    }
    ASSERT_TRUE(link(*count, 0, *math, 0));
    nlohmann::json saved = schematic->write_graph();
    ASSERT_EQ(saved["links"].size(), 4u);
    for (nlohmann::json& node : saved["nodes"]) {
        if (node["type"] == "math") {
            node["type"] = "of a later version";
        } else if (node["type"] == "schematic_piece") {
            node["parameters"]["shape"] = "cylinder"; // radius, height, steps of another type: as if the shape had changed
        }
    }
    Schematic_test_host                    other_host;
    const std::shared_ptr<Scene_schematic> loaded = make_schematic(other_host);
    ASSERT_TRUE(loaded->read_graph(saved));
    EXPECT_EQ(loaded->nodes().size(), 2u);
    ASSERT_EQ(loaded->graph().get_links().size(), 2u); // width is gone; height is found by its name, steps too: an int feeds a float
    for (const std::unique_ptr<erhe::graph::Link>& loaded_link : loaded->graph().get_links()) {
        EXPECT_NE(loaded_link->get_sink()->get_name(), "radius");
    }

    // Without names the slot says which pin.
    for (nlohmann::json& saved_link : saved["links"]) {
        saved_link.erase("sink_pin");
        saved_link["sink_slot"] = 9;
    }
    const std::shared_ptr<Scene_schematic> by_slot = make_schematic(other_host);
    ASSERT_TRUE(by_slot->read_graph(saved));
    EXPECT_EQ(by_slot->nodes().size(), 2u);
    EXPECT_TRUE(by_slot->graph().get_links().empty());
    loaded->detach();
    by_slot->detach();
}

TEST_F(Scene_schematic_test, a_link_undone_while_its_piece_is_hidden_returns_with_the_piece)
{
    const std::shared_ptr<Mesh>                 piece = place("piece");
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 7.0f}});
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    ASSERT_TRUE(link(*value, 0, *node, 0));
    Schematic_link_insert_remove_operation remove{
        *schematic, schematic, &value->get_output_pins()[0], &node->get_input_pins()[0], Schematic_link_insert_remove_operation::Mode::remove
    };
    remove.execute(context);
    piece->set_value(Schematic::shown_property, false);
    schematic->update();
    remove.undo(context);
    EXPECT_TRUE(schematic->graph().get_links().empty());
    remove.execute(context); // a redo takes the waiting link away
    remove.undo(context);
    piece->clear_value(Schematic::shown_property);
    schematic->update();
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);
}

TEST_F(Scene_schematic_test, the_canvas_version_changes_with_size_and_pins)
{
    const std::shared_ptr<Mesh>                 piece = place("piece");
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 7.0f}});
    std::uint64_t version = node->get_canvas_content()->version;
    const auto has_new_version = [&node, &version]() -> bool {
        const std::uint64_t before = std::exchange(version, node->get_canvas_content()->version);
        return before != version;
    };
    piece->set_name("renamed");
    schematic->update();
    EXPECT_FALSE(has_new_version());
    ASSERT_TRUE(link(*value, 0, *node, 0));
    EXPECT_TRUE(has_new_version());
    write_kit_piece(*piece, Kit_piece_data{.shape = "cylinder", .parameters = "{}"});
    schematic->update();
    EXPECT_TRUE(has_new_version());
    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_TRUE(has_new_version());
}

TEST_F(Scene_schematic_test, no_kind_offers_the_piece_node)
{
    std::string refusal;
    EXPECT_FALSE(make_geometry_graph_node(context, get_schematic_kind(), "schematic_piece", refusal));
    EXPECT_EQ(refusal, "a schematic takes no 'schematic_piece' node");
    EXPECT_FALSE(make_geometry_graph_node(context, get_graph_mesh_kind(), "schematic_piece", refusal));
    EXPECT_EQ(refusal, "a geometry graph takes no 'schematic_piece' node");
    EXPECT_FALSE(make_geometry_graph_node(context, get_schematic_kind(), "mesh_box", refusal));
    EXPECT_FALSE(make_geometry_graph_node(context, get_schematic_kind(), "output", refusal));
}
