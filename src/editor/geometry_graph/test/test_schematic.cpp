#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "level/kit_shape.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_connector_rows.hpp"
#include "schematic/schematic_driver.hpp"
#include "schematic/schematic_handle_nodes.hpp"
#include "schematic/schematic_piece_node.hpp"
#include "schematic/test/schematic_test_host.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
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
    // A block is never higher than ten times its width.
    [[nodiscard]] auto settle_values(const Node&, Kit_parameter_values& io_values) const -> std::string override
    {
        io_values.resolve_derived(1.0f, 1.0f);
        const bool is_slender = (io_values.get_shape()->id == "block") && (io_values.get_float("height") > 10.0f * io_values.get_float("width"));
        return is_slender ? std::string{"too slender"} : io_values.validate();
    }
    // The records as they read; active when the target's uid names one node.
    void read_connections(const Node& node, const Kit_uid_finder& find, std::vector<Schematic_connection>& out) const override
    {
        ++connection_reads;
        out.clear();
        for (const Kit_attachment& attachment : read_kit_attachments(node)) {
            const Kit_uid_lookup target = find(attachment.target);
            out.push_back(Schematic_connection{
                .state            = (target.count == 1) ? Schematic_connection_state::active : Schematic_connection_state::dormant,
                .connector        = attachment.connector,
                .target_uid       = attachment.target,
                .target_connector = attachment.target_connector,
                .target           = (target.count == 1) ? target.node : std::shared_ptr<Node>{},
                .target_id        = (target.count == 1) ? target.node->get_id() : 0
            });
        }
    }
    void read_connectors(const Node&, std::vector<Schematic_connector>& out) const override { out.clear(); }
    mutable std::size_t connection_reads{0};
    [[nodiscard]] auto make_rows() -> std::unique_ptr<ISchematic_piece_rows> override { return {}; }
    [[nodiscard]] auto get_value_preview() -> IParameter_preview* override { return nullptr; }

    std::map<std::string, Kit_shape_definition, std::less<>> shapes;
};

class Scene_schematic_test : public testing::Test
{
protected:
    Scene_schematic_test() : schematic{make_schematic(host)} {}
    ~Scene_schematic_test() noexcept override { schematic->detach(); }

    [[nodiscard]] auto make_schematic(Schematic_test_host& in_host) -> std::shared_ptr<Scene_schematic>
    {
        std::unique_ptr<Test_kits> services = std::make_unique<Test_kits>();
        kits_of_schematic = services.get();
        std::shared_ptr<Scene_schematic> result = std::make_shared<Scene_schematic>(context, std::move(services), in_host.system);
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
    Test_kits*                       kits_of_schematic{nullptr}; // of the last one made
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

    // A hidden node without a link leaves the graph; it comes back at its place.
    ASSERT_TRUE(schematic->disconnect_pins(*schematic, &value->get_output_pins()[0], &node.lock()->get_input_pins()[0]));
    node.lock()->set_canvas_position(12.0f, 34.0f);
    piece->set_value(Schematic::shown_property, false);
    schematic->update();
    EXPECT_EQ(schematic->nodes().size(), 1u);
    EXPECT_TRUE(schematic->graph().get_links().empty());
    piece->clear_value(Schematic::shown_property);
    EXPECT_EQ(find(*piece), node.lock());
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
    EXPECT_FALSE(has_new_version());
    write_kit_piece(*piece, Kit_piece_data{.shape = "cylinder", .parameters = "{}"});
    schematic->update();
    EXPECT_TRUE(has_new_version());
    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_TRUE(has_new_version());
}

TEST_F(Scene_schematic_test, two_undos_without_a_read_between_them_take_the_link_away)
{
    const std::shared_ptr<Mesh>                 piece = place("piece");
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 7.0f}});
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    Schematic_link_insert_remove_operation connect{
        *schematic, schematic, &value->get_output_pins()[0], &node->get_input_pins()[0], Schematic_link_insert_remove_operation::Mode::insert
    };
    connect.execute(context);
    write_kit_piece(*piece, Kit_piece_data{.shape = "cylinder", .parameters = "{}"}); // has no width
    schematic->update();
    EXPECT_TRUE(schematic->graph().get_links().empty());
    write_kit_piece(*piece, Kit_piece_data{.shape = "block", .parameters = "{}"}); // the undo of the Replace
    connect.undo(context);
    schematic->update();
    EXPECT_TRUE(schematic->graph().get_links().empty());
}

TEST_F(Scene_schematic_test, a_hidden_piece_stays_in_the_graph_while_it_has_a_link)
{
    const std::shared_ptr<Mesh>                 piece = place("piece");
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 7.0f}});
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    Schematic_link_insert_remove_operation connect{
        *schematic, schematic, &value->get_output_pins()[0], &node->get_input_pins()[0], Schematic_link_insert_remove_operation::Mode::insert
    };
    connect.execute(context);
    piece->set_value(Schematic::shown_property, false);
    schematic->update();
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);
    EXPECT_EQ(find(*piece), node);
    EXPECT_FALSE(node->get_shown_scene_node());
    const nlohmann::json saved = schematic->write_graph();
    EXPECT_EQ(saved["nodes"].size(), 2u);

    // The last link takes the hidden piece out of the graph, its undo brings both back.
    connect.undo(context);
    EXPECT_EQ(schematic->nodes().size(), 1u);
    connect.execute(context);
    EXPECT_EQ(schematic->nodes().size(), 2u);
    EXPECT_EQ(schematic->graph().get_links().size(), 1u);

    // The removal of the hidden piece and its undo.
    piece->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_TRUE(node->is_dormant());
    piece->set_parent(host.scene.get_root_node());
    schematic->update();
    EXPECT_FALSE(node->is_dormant());

    // A load finds the scene node of a hidden piece.
    Schematic_test_host                    other_host;
    const std::shared_ptr<Scene_schematic> loaded = make_schematic(other_host);
    ASSERT_TRUE(loaded->read_graph(saved));
    const std::shared_ptr<Mesh> copy = make_piece("piece");
    copy->set_gltf_uid(piece->get_gltf_uid());
    copy->set_value(Schematic::shown_property, false);
    copy->set_parent(other_host.scene.get_root_node());
    const std::shared_ptr<Schematic_piece_node> loaded_node = find(*loaded, *copy);
    ASSERT_TRUE(loaded_node);
    EXPECT_FALSE(loaded_node->is_dormant());
    EXPECT_EQ(loaded->write_graph(), saved);
    loaded->detach();
}

class Schematic_connections_test : public Scene_schematic_test
{
protected:
    static void join(Node& node, const char* const connector, const Node& target, const char* const target_connector)
    {
        std::vector<Kit_attachment> attachments = read_kit_attachments(node);
        attachments.push_back(
            Kit_attachment{.owner = node.get_gltf_uid(), .target = target.get_gltf_uid(), .connector = connector, .target_connector = target_connector}
        );
        node.set_value(Kit_piece::attachment_property, make_attachments_text(attachments));
    }

    // "<connector> <other node>.<its connector>", with ! before a dormant one.
    [[nodiscard]] auto ends(const Node& node) -> std::vector<std::string>
    {
        const std::shared_ptr<Schematic_piece_node> piece = find(node);
        schematic->update_connections();
        std::vector<std::string> result;
        for (const Schematic_connection_end& end : piece->get_connector_rows().get_ends()) {
            const std::shared_ptr<Node> other = end.other.lock();
            result.push_back(
                std::string{(end.state == Schematic_connection_state::dormant) ? "!" : ""} + end.connector + " " + (other ? other->get_name() : "?") + "." + end.other_connector
            );
        }
        return result;
    }
    using Texts = std::vector<std::string>;
};

TEST_F(Schematic_connections_test, both_ends_have_the_connection_of_one_record)
{
    const std::shared_ptr<Mesh> a = place("a");
    const std::shared_ptr<Mesh> b = place("b");
    join(*b, "start", *a, "end");
    EXPECT_EQ(ends(*b), (Texts{"start a.end"}));
    EXPECT_EQ(ends(*a), (Texts{"end b.start"}));
    join(*a, "start", *b, "end"); // after the first reading; a cycle
    EXPECT_EQ(ends(*a), (Texts{"end b.start", "start b.end"}));
    EXPECT_EQ(ends(*b), (Texts{"end a.start", "start a.end"}));
    b->clear_value(Kit_piece::attachment_property);
    EXPECT_EQ(ends(*a), (Texts{"start b.end"}));
    EXPECT_EQ(ends(*b), (Texts{"end a.start"}));
}

TEST_F(Schematic_connections_test, a_target_that_goes_or_is_not_the_only_one_makes_it_dormant)
{
    const std::shared_ptr<Mesh> a = place("a");
    const std::shared_ptr<Mesh> b = place("b");
    join(*b, "start", *a, "end");
    EXPECT_EQ(ends(*b), (Texts{"start a.end"}));
    a->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_EQ(ends(*b), (Texts{"!start ?.end"}));
    a->set_parent(host.scene.get_root_node());
    EXPECT_EQ(ends(*b), (Texts{"start a.end"}));
    EXPECT_EQ(ends(*a), (Texts{"end b.start"}));
    const std::shared_ptr<Mesh> twin = make_piece("twin");
    twin->set_gltf_uid(a->get_gltf_uid());
    twin->set_parent(host.scene.get_root_node());
    schematic->update();
    EXPECT_EQ(ends(*b), (Texts{"!start ?.end"}));
    twin->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_EQ(ends(*b), (Texts{"start a.end"}));
}

TEST_F(Schematic_connections_test, a_change_reads_the_node_and_those_that_name_it)
{
    std::vector<std::shared_ptr<Mesh>> pieces;
    for (int i = 0; i < 50; ++i) {
        pieces.push_back(place("piece"));
        if (i > 0) {
            join(*pieces[i], "start", *pieces[i - 1], "end");
        }
    }
    schematic->update();
    schematic->update_connections();
    kits_of_schematic->connection_reads = 0;
    schematic->update_connections();
    EXPECT_EQ(kits_of_schematic->connection_reads, 0u);
    const std::uint64_t version_far = find(*pieces[30])->get_canvas_content().value().version;
    const std::uint64_t version     = find(*pieces[10])->get_canvas_content().value().version;
    pieces[10]->clear_value(Kit_piece::attachment_property);
    schematic->update_connections();
    EXPECT_EQ(kits_of_schematic->connection_reads, 2u);
    EXPECT_NE(find(*pieces[10])->get_canvas_content().value().version, version);
    EXPECT_EQ(find(*pieces[30])->get_canvas_content().value().version, version_far);
    EXPECT_TRUE(find(*pieces[10])->get_canvas_content().value().needs_pins);

    // A node that comes and goes between two readings is nothing to read.
    kits_of_schematic->connection_reads = 0;
    const std::shared_ptr<Mesh> passing = place("passing");
    passing->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update_connections();
    EXPECT_EQ(kits_of_schematic->connection_reads, 0u);
}

class Schematic_handle_test : public Scene_schematic_test
{
protected:
    auto add_handle(const nlohmann::json& parameters) -> std::shared_ptr<Handle_distance_node>
    {
        std::shared_ptr<Handle_distance_node> node = std::dynamic_pointer_cast<Handle_distance_node>(add_value("handle_distance", parameters));
        schematic->update();
        return node;
    }

    static void expect_near(const glm::vec3& a, const glm::vec3& b)
    {
        EXPECT_LT(glm::distance(a, b), 1.0e-5f) << a.x << ' ' << a.y << ' ' << a.z << ", not " << b.x << ' ' << b.y << ' ' << b.z;
    }
};

TEST_F(Schematic_handle_test, is_placed_in_the_frame_of_its_anchor)
{
    const std::shared_ptr<Mesh> a = place("a");
    a->set_parent_from_node(glm::translate(glm::mat4{1.0f}, glm::vec3{5.0f, 0.0f, 0.0f}) * glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f, -2.0f, 1.0f}));
    host.scene.update_node_transforms();
    const std::shared_ptr<Handle_distance_node> node =
        add_handle({{"anchor", a->get_gltf_uid()}, {"value", 3.0f}, {"origin", {1.0f, 0.0f, 0.0f}}, {"meters_per_unit", 0.5f}});
    EXPECT_EQ(node->get_anchor(), a);
    const Schematic_handle handle = node->get_handle();
    ASSERT_EQ(handle.problem, nullptr) << handle.problem;
    expect_near(handle.start,     glm::vec3{6.0f,  0.0f, 0.0f});
    expect_near(handle.grip,      glm::vec3{6.0f, -3.0f, 0.0f}); // mirrored and twice as long
    expect_near(handle.direction, glm::vec3{0.0f, -1.0f, 0.0f});
    EXPECT_FLOAT_EQ(handle.world_per_unit,  1.0f);
    EXPECT_FLOAT_EQ(handle.meters_per_unit, 0.5f);

    a->set_parent_from_node(glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f, 0.0f, 1.0f}));
    host.scene.update_node_transforms();
    EXPECT_NE(node->get_handle().problem, nullptr);
    EXPECT_FALSE(node->get_warnings().empty());
    EXPECT_FLOAT_EQ(node->get_output(0).get_float(), 3.0f); // the value stands without a handle
}

TEST_F(Schematic_handle_test, an_anchor_that_goes_leaves_no_handle_until_it_is_back)
{
    const std::shared_ptr<Mesh>                 a    = place("a");
    const std::shared_ptr<Handle_distance_node> node = add_handle({{"anchor", a->get_gltf_uid()}});
    EXPECT_EQ(node->get_handle().problem, nullptr);
    a->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    EXPECT_NE(node->get_handle().problem, nullptr);
    EXPECT_FALSE(node->get_anchor());
    a->set_parent(host.scene.get_root_node());
    EXPECT_EQ(node->get_handle().problem, nullptr);
}

TEST_F(Schematic_handle_test, an_anchor_read_before_its_scene_node_is_found_when_that_arrives)
{
    const std::shared_ptr<Mesh>                 a    = make_piece("a");
    const std::shared_ptr<Handle_distance_node> node = add_handle({{"anchor", a->get_gltf_uid()}});
    EXPECT_NE(node->get_handle().problem, nullptr);
    place("other");
    schematic->update();
    EXPECT_FALSE(node->get_anchor());
    a->set_parent(host.scene.get_root_node());
    schematic->update();
    EXPECT_EQ(node->get_anchor(), a);
    node->read_parameters({{"anchor", ""}});
    schematic->update();
    EXPECT_EQ(node->get_handle().problem, nullptr); // in the frame of the scene
    EXPECT_FALSE(node->get_anchor());
}

TEST_F(Schematic_handle_test, two_scene_nodes_of_the_uid_are_no_anchor)
{
    const std::shared_ptr<Mesh> a    = place("a");
    const std::shared_ptr<Mesh> twin = make_piece("twin");
    twin->set_gltf_uid(a->get_gltf_uid());
    twin->set_parent(host.scene.get_root_node());
    EXPECT_FALSE(add_handle({{"anchor", a->get_gltf_uid()}})->get_anchor());
}

// As a file imported twice gives them; the user deletes either.
TEST_F(Schematic_handle_test, the_node_left_of_two_with_the_uid_is_the_anchor)
{
    const std::shared_ptr<Mesh> a     = place("a");
    const std::shared_ptr<Mesh> other = place("other");
    const std::shared_ptr<Mesh> twin  = make_piece("twin");
    twin->set_gltf_uid(a->get_gltf_uid());
    twin->set_parent(host.scene.get_root_node());
    const std::shared_ptr<Handle_distance_node> node = add_handle({{"anchor", a->get_gltf_uid()}});
    EXPECT_NE(node->get_handle().problem, nullptr);

    other->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_FALSE(node->get_anchor()); // there are still two

    a->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_EQ(node->get_anchor(), twin);
    EXPECT_EQ(node->get_handle().problem, nullptr);

    a->set_parent(host.scene.get_root_node()); // the undo: the anchor that was found stays
    schematic->update();
    EXPECT_EQ(node->get_anchor(), twin);
}

TEST_F(Schematic_handle_test, a_second_node_of_the_uid_that_came_and_went_is_no_other)
{
    const std::shared_ptr<Mesh>                 a    = make_piece("a");
    const std::shared_ptr<Mesh>                 twin = make_piece("twin");
    const std::shared_ptr<Handle_distance_node> node = add_handle({{"anchor", a->get_gltf_uid()}});
    twin->set_gltf_uid(a->get_gltf_uid());
    a   ->set_parent(host.scene.get_root_node());
    twin->set_parent(host.scene.get_root_node());
    twin->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    schematic->update();
    EXPECT_EQ(node->get_anchor(), a);
}

TEST_F(Schematic_handle_test, inputs_with_a_link_beat_the_parameters)
{
    const std::shared_ptr<Handle_distance_node> node   = add_handle({{"value", 2.0f}, {"max", 10.0f}});
    const std::shared_ptr<Geometry_graph_node>  origin = add_value("vector", {{"value", {0.0f, 7.0f, 0.0f}}});
    ASSERT_TRUE(link(*origin, 0, *node, 1));
    schematic->update();
    expect_near(node->get_handle().grip, glm::vec3{0.0f, 9.0f, 0.0f});
    EXPECT_EQ(node->get_value_driver(), nullptr);
    const std::shared_ptr<Geometry_graph_node> value = add_value("float", {{"value", 40.0f}});
    ASSERT_TRUE(link(*value, 0, *node, 0));
    schematic->update();
    EXPECT_NE(node->get_value_driver(), nullptr);
    EXPECT_FLOAT_EQ(node->get_output(0).get_float(), 10.0f);
    expect_near(node->get_handle().grip, glm::vec3{0.0f, 17.0f, 0.0f});
}

TEST_F(Schematic_handle_test, odd_values_have_a_defined_result)
{
    const std::shared_ptr<Handle_distance_node> no_axis = add_handle({{"axis", {0.0f, 0.0f, 0.0f}}, {"value", 2.0f}});
    EXPECT_NE(no_axis->get_handle().problem, nullptr);
    EXPECT_FLOAT_EQ(no_axis->get_output(0).get_float(), 2.0f);

    const std::shared_ptr<Handle_distance_node> no_number = add_handle({{"value", nullptr}});
    EXPECT_FALSE(no_number->get_output(0).has_value());
    EXPECT_NE(no_number->get_handle().problem, nullptr);
    nlohmann::json written;
    no_number->write_parameters(written);
    EXPECT_TRUE(no_number->refuse_parameters(written).empty()); // it can be undone and loaded

    const std::shared_ptr<Handle_distance_node> crossed = add_handle({{"value", 5.0f}, {"min", 4.0f}, {"max", 1.0f}});
    EXPECT_FLOAT_EQ(crossed->get_output(0).get_float(), 5.0f);
    EXPECT_EQ(crossed->get_handle().problem, nullptr);
    EXPECT_FALSE(crossed->get_warnings().empty());
    EXPECT_FALSE(crossed->refuse_parameters({{"no_field", 1.0f}}).empty());

    std::string refusal;
    EXPECT_FALSE(make_geometry_graph_node(context, get_graph_mesh_kind(), "handle_distance", refusal));
}

TEST_F(Schematic_handle_test, an_angle_turns_right_handed_in_the_frame_of_its_anchor)
{
    const auto add_angle = [this](const nlohmann::json& parameters) -> std::shared_ptr<Handle_angle_node> {
        std::shared_ptr<Handle_angle_node> node = std::dynamic_pointer_cast<Handle_angle_node>(add_value("handle_angle", parameters));
        schematic->update();
        return node;
    };
    // The reference counts with its part across the axis, whatever the lengths.
    const std::shared_ptr<Handle_angle_node> plain = add_angle({{"value", 90.0f}, {"axis", {0.0f, 3.0f, 0.0f}}, {"reference", {5.0f, 9.0f, 0.0f}}, {"radius", 2.0f}});
    ASSERT_EQ(plain->get_handle().problem, nullptr) << plain->get_handle().problem;
    expect_near(plain->get_handle().grip,   glm::vec3{0.0f, 0.0f, -2.0f});
    expect_near(plain->get_handle().axis_u, glm::vec3{2.0f, 0.0f,  0.0f});

    const std::shared_ptr<Mesh> a = place("a");
    a->set_parent_from_node(glm::scale(glm::mat4{1.0f}, glm::vec3{1.0f, 1.0f, -1.0f}));
    host.scene.update_node_transforms();
    const std::shared_ptr<Handle_angle_node> mirrored = add_angle({{"anchor", a->get_gltf_uid()}, {"value", 90.0f}});
    expect_near(mirrored->get_handle().grip,      glm::vec3{0.0f, 0.0f, 1.0f}); // as the piece's own points turn
    expect_near(mirrored->get_handle().direction, glm::vec3{0.0f, -1.0f, 0.0f});

    const nlohmann::json odd[] = {
        {{"axis",      {0.0f, 0.0f, 0.0f}}},
        {{"reference", {0.0f, 0.0f, 0.0f}}},
        {{"reference", {0.0f, 2.0f, 0.0f}}},
        {{"radius",    0.0f}},
        {{"radius",    -1.0f}},
        {{"value",     nullptr}}
    };
    for (const nlohmann::json& parameters : odd) {
        const std::shared_ptr<Handle_angle_node> node = add_angle(parameters);
        EXPECT_NE(node->get_handle().problem, nullptr) << parameters.dump();
        EXPECT_FALSE(node->get_warnings().empty())     << parameters.dump();
    }
    const std::shared_ptr<Handle_angle_node> turns = add_angle({{"value", 700.0f}, {"max", 720.0f}});
    EXPECT_FLOAT_EQ(turns->get_output(0).get_float(), 700.0f);
}

TEST_F(Schematic_handle_test, a_point_moves_in_its_plane_in_the_frame_of_its_anchor)
{
    const std::shared_ptr<Mesh> a = place("a");
    a->set_parent_from_node(glm::scale(glm::mat4{1.0f}, glm::vec3{2.0f, 1.0f, -1.0f}));
    host.scene.update_node_transforms();
    const std::shared_ptr<Handle_point_node> node = std::dynamic_pointer_cast<Handle_point_node>(add_value(
        "handle_point", {{"anchor", a->get_gltf_uid()}, {"value", {1.0f, 2.0f, 3.0f}}, {"origin", {0.0f, 1.0f, 0.0f}}, {"plane", "xz"}, {"max", {5.0f, 100.0f, 100.0f}}, {"snap", {0.5f, 0.0f, 0.0f}}}
    ));
    schematic->update();
    const Schematic_handle pressed = node->get_handle();
    ASSERT_EQ(pressed.problem, nullptr) << pressed.problem;
    expect_near(pressed.grip, glm::vec3{2.0f, 3.0f, -3.0f});
    const auto drag = [&](const glm::vec3& offset, const int part, const Schematic_drag_snap& snap) -> glm::vec3 {
        node->begin_drag();
        node->drag_to(pressed, Schematic_handle_motion{.offset = offset, .part = part}, snap);
        const glm::vec3 value = node->get_value();
        node->read_parameters({{"value", {1.0f, 2.0f, 3.0f}}});
        return value;
    };
    const Schematic_drag_snap free_drag{};
    expect_near(drag({1.0f, 1.0f, 1.0f}, c_kit_handle_whole, free_drag), glm::vec3{1.5f, 2.0f, 2.0f});
    expect_near(drag({1.0f, 1.0f, 1.0f}, 2, free_drag),                  glm::vec3{1.0f, 2.0f, 2.0f});
    expect_near(drag({40.0f, 0.0f, 0.0f}, c_kit_handle_whole, free_drag), glm::vec3{5.0f, 2.0f, 3.0f});
    const Schematic_drag_snap editor_snap{.mode = Kit_handle_snap::absolute, .step = 0.2f, .module = 4.0f};
    expect_near(drag({0.6f, 0.0f, 0.05f}, c_kit_handle_whole, editor_snap), glm::vec3{1.5f, 2.0f, 3.0f});
    expect_near(drag({0.6f, 0.0f, 0.0f}, c_kit_handle_whole, Schematic_drag_snap{.mode = Kit_handle_snap::absolute, .step = 0.2f, .source = Schematic_snap_step::given}), glm::vec3{1.2f, 2.0f, 3.0f});
    node->read_parameters({{"snap_to", "module"}, {"max", {100.0f, 100.0f, 100.0f}}});
    expect_near(drag({3.0f, 0.0f, 0.0f}, c_kit_handle_whole, editor_snap), glm::vec3{4.0f, 2.0f, 3.0f}); // z rests

    nlohmann::json written;
    node->write_parameters(written);
    EXPECT_TRUE(node->refuse_parameters(written).empty());
    EXPECT_FALSE(node->refuse_parameters({{"plane", "zx"}}).empty());
    node->read_parameters({{"min", {0.0f, 200.0f, 0.0f}}});
    EXPECT_FALSE(node->get_warnings().empty());

    const std::shared_ptr<Geometry_graph_node> parts = add_value("components", {});
    ASSERT_TRUE(link(*node, 0, *parts, 0));
    schematic->update();
    EXPECT_FLOAT_EQ(parts->get_output(2).get_float(), 3.0f);
}

TEST_F(Schematic_handle_test, a_property_write_is_the_start_of_the_next_edit)
{
    const std::shared_ptr<Handle_distance_node> node = add_handle({{"value", 2.0f}});
    node->set_value(Handle_distance_node::value_property, 5.0f); // a property of the class it derives from
    EXPECT_EQ(node->get_committed_parameters(), node->dump_parameters());
}

TEST(Schematic_connector_ids, name_the_node_and_are_no_addresses)
{
    const std::uintptr_t left  = make_connector_pin_id(123456, "end",   Schematic_side::left);
    const std::uintptr_t right = make_connector_pin_id(123456, "end",   Schematic_side::right);
    const std::uintptr_t other = make_connector_pin_id(123456, "start", Schematic_side::left);
    EXPECT_NE(left, right);
    EXPECT_NE(left, other);
    EXPECT_TRUE(is_connector_id(left));
    EXPECT_TRUE(is_connector_id(right));
    EXPECT_EQ(get_connector_scene_node_id(right), 123456u);
    EXPECT_EQ(get_connection_side(0.0f, 500.0f), Schematic_side::right);
    EXPECT_EQ(get_connection_side(0.0f, -500.0f), Schematic_side::left);
    EXPECT_EQ(get_connection_side(0.0f, -20.0f), Schematic_side::right); // above each other
}

class Schematic_driver_test : public Scene_schematic_test
{
protected:
    // What an undo entry ends in, without the undo: the pieces take the values of their links.
    auto drive() -> std::vector<std::string>
    {
        Schematic_driver driver{*schematic};
        return drive(driver);
    }
    auto drive(Schematic_driver& driver) -> std::vector<std::string>
    {
        std::vector<std::string>            changed;
        std::vector<Schematic_piece_values> driven;
        driver.begin();
        driver.evaluate({}, driven);
        for (int round = 0; !driven.empty(); ++round) {
            EXPECT_LT(round, 10);
            for (const Schematic_piece_values& entry : driven) {
                changed.push_back(entry.piece->get_title());
                entry.piece->get_referenced_scene_node()->set_value(Kit_piece::parameters_property, entry.values.to_canonical_text());
            }
            const std::vector<Schematic_piece_values> taken = driven;
            driver.evaluate(taken, driven);
        }
        return changed;
    }
    static void set(Geometry_graph_node& node, const nlohmann::json& parameters) { node.read_parameters(parameters); }
    [[nodiscard]] auto read(const Node& node, const char* const name) const -> float
    {
        Kit_parameter_values values;
        EXPECT_EQ(kits.read_shown_values(node, values), "");
        return values.get_float(name);
    }

    // Of a parameter of the block shape, asked without an update of the schematic.
    [[nodiscard]] auto get_driver_text(const Node& node, const std::size_t parameter_index, std::string& out) const -> bool
    {
        const erhe::graph::Pin* const pin = schematic->find_driver(node, kits.find_shape("block")->parameters[parameter_index]);
        if (pin != nullptr) {
            write_schematic_pin_name(*pin, out);
        }
        return pin != nullptr;
    }

    Test_kits kits;
};

TEST_F(Schematic_driver_test, a_driver_is_known_without_an_evaluation)
{
    const std::shared_ptr<Mesh>                 wall  = place("wall");
    const std::shared_ptr<Geometry_graph_node>  value = add_value("float", {{"value", 2.0f}});
    const std::shared_ptr<Schematic_piece_node> node  = find(*wall);
    std::string                                 driver;
    ASSERT_TRUE(link(*value, 0, *node, 1));
    EXPECT_TRUE(get_driver_text(*wall, 1, driver));
    EXPECT_EQ(driver, "Float.value");
    drive();
    Schematic_link_insert_remove_operation disconnect{
        *schematic, schematic, &value->get_output_pins()[0], &node->get_input_pins()[1], Schematic_link_insert_remove_operation::Mode::remove
    };
    disconnect.execute(context);
    EXPECT_FALSE(get_driver_text(*wall, 1, driver));
    drive();
    disconnect.undo(context);
    EXPECT_TRUE(get_driver_text(*wall, 1, driver));

    // Inside the entry of a Replace the graph node has the pins of the old shape; the parameters are found by name.
    write_kit_piece(*wall, Kit_piece_data{.shape = "cylinder", .parameters = "{}"});
    const std::vector<Kit_parameter>& cylinder = kits.find_shape("cylinder")->parameters; // radius, height, steps
    EXPECT_EQ(schematic->find_driver(*wall, cylinder[0]), nullptr);
    EXPECT_NE(schematic->find_driver(*wall, cylinder[1]), nullptr);
    write_kit_piece(*wall, Kit_piece_data{.shape = "block", .parameters = "{}"});
    schematic->update();
    ASSERT_TRUE(link(*value, 0, *node, 0));
    write_kit_piece(*wall, Kit_piece_data{.shape = "cylinder", .parameters = "{}"});
    schematic->update(); // the link into width waits
    write_kit_piece(*wall, Kit_piece_data{.shape = "block", .parameters = "{}"});
    EXPECT_TRUE(get_driver_text(*wall, 0, driver));
}

TEST_F(Schematic_driver_test, a_kept_value_is_tried_again_when_what_was_asked_changes)
{
    const std::shared_ptr<Mesh>                 piece = place("piece"); // width 2, height 3
    const std::shared_ptr<Mesh>                 other = place("other");
    const std::shared_ptr<Geometry_graph_node>  width = add_value("float", {{"value", 3.0f}});
    const std::shared_ptr<Schematic_piece_node> node  = find(*piece);
    ASSERT_TRUE(link(*width, 0, *node, 0));
    schematic->update();
    node->keep_values("the floor refuses");
    EXPECT_TRUE(drive().empty());
    write_kit_piece(*other, Kit_piece_data{.shape = "cylinder", .parameters = "{}"}); // another edit
    EXPECT_TRUE(drive().empty());
    EXPECT_EQ(node->get_refusal(0), "the floor refuses");
    set(*width, {{"value", 3.5f}});
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_TRUE(node->get_refusal(0).empty());
    EXPECT_EQ(read(*piece, "width"), 3.5f);
    set(*width, {{"value", 4.0f}});
    schematic->update();
    node->keep_values("the floor refuses");
    EXPECT_TRUE(drive().empty());
    Kit_parameter_values values;
    ASSERT_EQ(kits.read_shown_values(*piece, values), "");
    ASSERT_TRUE(values.set_float("height", 5.0f)); // the piece's own value
    piece->set_value(Kit_piece::parameters_property, values.to_canonical_text());
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_EQ(read(*piece, "width"), 4.0f);
}

TEST_F(Schematic_driver_test, a_value_through_math_drives_three_pieces_and_nothing_else)
{
    const std::vector<std::shared_ptr<Mesh>>   walls{place("a"), place("b"), place("c")};
    const std::shared_ptr<Mesh>                other  = place("other");
    const std::shared_ptr<Geometry_graph_node> value  = add_value("float", {{"value", 2.0f}});
    const std::shared_ptr<Geometry_graph_node> twice  = add_value("math",  {{"operation", 2}, {"b", 2.0f}});
    const std::shared_ptr<Geometry_graph_node> count  = add_value("integer", {{"value", 9}});
    ASSERT_TRUE(link(*value, 0, *twice, 0));
    for (const std::shared_ptr<Mesh>& wall : walls) {
        ASSERT_TRUE(link(*twice, 0, *find(*wall), 1));
    }
    ASSERT_TRUE(link(*count, 0, *find(*other), 2));
    EXPECT_EQ(drive().size(), 4u);
    EXPECT_EQ(read(*walls[2], "height"), 4.0f);
    EXPECT_TRUE(drive().empty()); // the change of the scene that update() reads finds equal values

    set(*value, {{"value", 5.0f}});
    std::vector<std::string> changed = drive();
    std::ranges::sort(changed);
    EXPECT_EQ(changed, (std::vector<std::string>{"a", "b", "c"}));
    EXPECT_EQ(read(*walls[0], "height"), 10.0f);
    EXPECT_EQ(find(*walls[0])->get_output(1).get_float(), 10.0f);
    std::string driver;
    EXPECT_TRUE(get_driver_text(*walls[0], 1, driver));
    EXPECT_EQ(driver, "Math.out");
    EXPECT_FALSE(get_driver_text(*walls[0], 0, driver));

    // Any other writer: the link's value comes back in the same entry.
    walls[1]->set_value(Kit_piece::parameters_property, make_default_values(*kits.find_shape("block"), 1.0f, 1.0f).to_canonical_text());
    EXPECT_EQ(drive(), std::vector<std::string>{"b"});
    EXPECT_EQ(read(*walls[1], "height"), 10.0f);

    // Without the link the value stays.
    const std::shared_ptr<Schematic_piece_node> b = find(*walls[1]); // find() evaluates
    ASSERT_TRUE(schematic->disconnect_pins(*schematic, &twice->get_output_pins()[0], &b->get_input_pins()[1]));
    EXPECT_FALSE(get_driver_text(*walls[1], 1, driver)); // before the next evaluation too
    EXPECT_TRUE(drive().empty());
    EXPECT_EQ(read(*walls[1], "height"), 10.0f);
}

TEST_F(Schematic_driver_test, a_refused_value_leaves_the_last_one_and_says_why)
{
    const std::shared_ptr<Mesh>                 piece  = place("piece"); // width 2, height 3
    const std::shared_ptr<Geometry_graph_node>  width  = add_value("float", {{"value", 1.0f}});
    const std::shared_ptr<Geometry_graph_node>  height = add_value("float", {{"value", 5.0f}});
    const std::shared_ptr<Schematic_piece_node> node   = find(*piece);
    ASSERT_TRUE(link(*width,  0, *node, 0));
    ASSERT_TRUE(link(*height, 0, *node, 1));
    EXPECT_EQ(drive().size(), 1u);
    set(*height, {{"value", 15.0f}});
    EXPECT_TRUE(drive().empty());
    EXPECT_EQ(node->get_refusal(1), "too slender");
    EXPECT_TRUE(node->get_refusal(0).empty());
    EXPECT_EQ(node->get_output(1).get_float(), 5.0f);
    set(*width, {{"value", 2.0f}}); // now both fit
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_TRUE(node->get_refusal(1).empty());
    EXPECT_EQ(read(*piece, "height"), 15.0f);

    // A change of both that no order of single changes reaches.
    set(*width, {{"value", 90.0f}});
    set(*height, {{"value", 90.0f}});
    drive();
    set(*width, {{"value", 1.0f}});
    set(*height, {{"value", 10.0f}});
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_EQ(read(*piece, "width"), 1.0f);

    // A value refused where it is applied leaves the one the piece has.
    set(*width, {{"value", 3.0f}});
    schematic->update();
    node->keep_values("the floor refuses");
    schematic->update();
    EXPECT_FALSE(node->is_asked_for_other_values());
    EXPECT_EQ(node->get_refusal(0), "the floor refuses");
    EXPECT_EQ(node->get_output(0).get_float(), 1.0f);
    EXPECT_TRUE(drive().empty());
}

TEST_F(Schematic_driver_test, a_step_of_a_drag_starts_from_the_state_before_it_and_keeps_what_was_accepted)
{
    const std::shared_ptr<Mesh>                 piece  = place("piece"); // width 2, height 3
    const std::shared_ptr<Geometry_graph_node>  height = add_value("float", {{"value", 3.0f}});
    const std::shared_ptr<Schematic_piece_node> node   = find(*piece);
    ASSERT_TRUE(link(*height, 0, *node, 1));
    EXPECT_TRUE(drive().empty());
    const auto                    before = piece->get_value(Kit_piece::parameters_property);
    Schematic_accepted_values     accepted;
    const auto                    step   = [&](const float value) {
        piece->set_value(Kit_piece::parameters_property, before); // the last step is taken back
        set(*height, {{"value", value}});
        Schematic_driver  driver{*schematic};
        const std::size_t changed = drive(driver).size();
        driver.accept_linked_values(accepted);
        return changed;
    };
    EXPECT_EQ(step(12.0f), 1u);
    EXPECT_EQ(read(*piece, "height"), 12.0f);
    EXPECT_EQ(step(25.0f), 1u);
    EXPECT_EQ(read(*piece, "height"), 12.0f);
    EXPECT_EQ(node->get_refusal(1), "too slender");
    EXPECT_EQ(step(26.0f), 1u);
    EXPECT_EQ(read(*piece, "height"), 12.0f);

    // What the release records: the same.
    piece->set_value(Kit_piece::parameters_property, before);
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_EQ(read(*piece, "height"), 12.0f);

    // Without the drag the refused value leaves the piece as it is.
    accepted = Schematic_accepted_values{};
    piece->set_value(Kit_piece::parameters_property, before);
    EXPECT_TRUE(drive().empty());
    EXPECT_EQ(read(*piece, "height"), 3.0f);
}

TEST_F(Schematic_driver_test, a_chain_of_pieces_settles_and_a_dormant_source_drives_nothing)
{
    const std::shared_ptr<Mesh>                first  = place("first");
    const std::shared_ptr<Mesh>                second = place("second");
    const std::shared_ptr<Geometry_graph_node> value  = add_value("float", {{"value", 7.0f}});
    ASSERT_TRUE(link(*value, 0, *find(*first), 1));
    ASSERT_TRUE(link(*find(*first), 1, *find(*second), 1));
    EXPECT_EQ(drive(), (std::vector<std::string>{"first", "second"}));
    EXPECT_EQ(read(*second, "height"), 7.0f);

    first->set_parent(std::shared_ptr<erhe::Hierarchy>{});
    set(*value, {{"value", 8.0f}});
    EXPECT_TRUE(drive().empty());
    EXPECT_EQ(read(*second, "height"), 7.0f);
    std::string driver;
    EXPECT_FALSE(get_driver_text(*second, 1, driver));
    first->set_parent(host.scene.get_root_node());
    EXPECT_EQ(drive().size(), 2u);
    EXPECT_EQ(read(*second, "height"), 8.0f);

    // Hidden pieces drive and are driven.
    first ->set_value(Schematic::shown_property, false);
    second->set_value(Schematic::shown_property, false);
    set(*value, {{"value", 9.0f}});
    EXPECT_EQ(drive().size(), 2u);
    EXPECT_EQ(read(*second, "height"), 9.0f);
}

TEST_F(Schematic_driver_test, a_loaded_graph_evaluates_and_drives)
{
    const std::shared_ptr<Mesh>                piece = place("piece");
    const std::shared_ptr<Geometry_graph_node> value = add_value("float", {{"value", 7.0f}});
    ASSERT_TRUE(link(*value, 0, *find(*piece), 1));
    const nlohmann::json saved = schematic->write_graph();
    schematic->detach();
    schematic = make_schematic(host);
    ASSERT_TRUE(schematic->read_graph(saved));
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_EQ(read(*piece, "height"), 7.0f);
    for (const std::shared_ptr<Geometry_graph_node>& node : schematic->nodes()) {
        if (!std::dynamic_pointer_cast<Schematic_piece_node>(node)) {
            set(*node, {{"value", 8.0f}});
        }
    }
    EXPECT_EQ(drive().size(), 1u);
    EXPECT_EQ(read(*piece, "height"), 8.0f);
}

TEST_F(Schematic_driver_test, only_what_depends_on_a_change_is_evaluated)
{
    std::vector<std::shared_ptr<Mesh>> chain;
    for (int i = 0; i < 20; ++i) {
        chain.push_back(place(("chain " + std::to_string(i)).c_str()));
        if (i > 0) {
            ASSERT_TRUE(link(*find(*chain[i - 1]), 1, *find(*chain[i]), 1));
        }
    }
    const std::shared_ptr<Mesh> other = place("other");
    EXPECT_TRUE(drive().empty()); // all are 3 high
    const auto set_height = [this](Node& node, const float height) {
        Kit_parameter_values values = make_default_values(*kits.find_shape("block"), 1.0f, 1.0f);
        ASSERT_TRUE(values.set_float("height", height));
        node.set_value(Kit_piece::parameters_property, values.to_canonical_text());
        schematic->update();
    };
    const Scene_schematic::Drive_state& state = schematic->get_drive_state();
    set_height(*other, 4.0f);
    EXPECT_TRUE(state.evaluated.empty());
    set_height(*chain[10], 4.0f);
    EXPECT_EQ(state.evaluated.size(), 10u);
    EXPECT_EQ(drive().size(), 1u); // the link into it wins, and those after it never saw the 4
    set_height(*chain[0], 5.0f);
    EXPECT_EQ(state.evaluated.size(), 19u);
    EXPECT_EQ(drive().size(), 19u);
    EXPECT_EQ(read(*chain[19], "height"), 5.0f);
}

TEST_F(Scene_schematic_test, a_link_that_closes_a_cycle_is_refused_with_its_path)
{
    const std::shared_ptr<Mesh> a = place("a");
    const std::shared_ptr<Mesh> b = place("b");
    const std::shared_ptr<Mesh> c = place("c");
    ASSERT_TRUE(link(*find(*a), 0, *find(*b), 1));
    ASSERT_TRUE(link(*find(*b), 1, *find(*c), 0));
    const auto refuse = [this](const Node& source, const std::size_t source_slot, const Node& sink, const std::size_t sink_slot) {
        return schematic->refuse_link(find(source)->get_output_pins()[source_slot], find(sink)->get_input_pins()[sink_slot]);
    };
    EXPECT_EQ(refuse(*a, 0, *c, 1), "");
    EXPECT_EQ(
        refuse(*c, 1, *a, 0),
        "the link would close a cycle, and a node cannot depend on itself: a.width -> b.height, b.height -> c.width, c.height -> a.width"
    );
    EXPECT_EQ(
        refuse(*a, 0, *a, 1), // another parameter of the same piece: a cycle per node
        "the link would close a cycle, and a node cannot depend on itself: a.width -> a.height"
    );
}

TEST_F(Scene_schematic_test, a_returning_link_waits_while_another_closes_a_cycle_with_it)
{
    const std::shared_ptr<Mesh>                 a      = place("a");
    const std::shared_ptr<Mesh>                 b      = place("b");
    const std::shared_ptr<Schematic_piece_node> node_a = find(*a);
    const std::shared_ptr<Schematic_piece_node> node_b = find(*b);
    const auto count = [this]() { schematic->update(); return schematic->graph().get_links().size(); };
    ASSERT_TRUE(link(*node_a, 0, *node_b, 0));
    write_kit_piece(*b, Kit_piece_data{.shape = "cylinder", .parameters = "{}"}); // parks the link: no width
    EXPECT_EQ(count(), 0u);
    Schematic_link_insert_remove_operation back{
        *schematic, schematic, &node_b->get_output_pins()[1], &node_a->get_input_pins()[1], Schematic_link_insert_remove_operation::Mode::insert
    };
    back.execute(context);
    EXPECT_EQ(count(), 1u);
    write_kit_piece(*b, Kit_piece_data{.shape = "block", .parameters = "{}"}); // another edit, not the undo
    EXPECT_EQ(count(), 1u);
    EXPECT_FALSE(node_a->get_input_pins()[1].get_links().empty());

    // The later link goes: the parked one returns with the next change, and the redo of the later one then waits.
    back.undo(context);
    place("c");
    EXPECT_EQ(count(), 1u);
    EXPECT_FALSE(node_b->get_input_pins()[0].get_links().empty());
    back.execute(context);
    EXPECT_EQ(count(), 1u);
    EXPECT_TRUE(node_a->get_input_pins()[1].get_links().empty());
    ASSERT_TRUE(schematic->disconnect_pins(*schematic, &node_a->get_output_pins()[0], &node_b->get_input_pins()[0]));
    place("d");
    EXPECT_EQ(count(), 1u);
    EXPECT_FALSE(node_a->get_input_pins()[1].get_links().empty());
    // An undo of a link that waits takes it off the list.
    back.undo(context);
    place("e");
    EXPECT_EQ(count(), 0u);
}

TEST_F(Schematic_driver_test, a_driven_seed_moves_what_derives_from_it_and_a_link_ends_the_derivation)
{
    // The block's height derives from the seed.
    Kit_shape_definition& block = kits_of_schematic->shapes["block"];
    Kit_parameter seed = make_int("seed", 1);
    seed.int_max = 1000;
    block.parameters.push_back(seed);
    block.parameters[1].derive           = Kit_derive::derivable;
    block.parameters[1].derive_float_min = 1.0f;
    block.parameters[1].derive_float_max = 9.0f;
    block.parameters[1].derive_float_step = 0.25f;
    const std::shared_ptr<Mesh> piece = place("piece");
    Kit_parameter_values values = make_default_values(block, 1.0f, 1.0f);
    values.set_value_source(1, Kit_value_source::seed);
    values.resolve_derived(1.0f, 1.0f);
    piece->set_value(Kit_piece::parameters_property, values.to_canonical_text());
    const std::shared_ptr<Geometry_graph_node> number = add_value("integer", {{"value", 77}});
    ASSERT_TRUE(link(*number, 0, *find(*piece), 3));
    EXPECT_EQ(drive().size(), 1u);
    Kit_parameter_values now;
    ASSERT_EQ(kits_of_schematic->read_shown_values(*piece, now), "");
    EXPECT_EQ(now.get_seed(), 77);
    EXPECT_NE(now.get_float("height"), values.get_float("height"));
    EXPECT_EQ(now.get_value_source(1), Kit_value_source::seed);

    const std::shared_ptr<Geometry_graph_node> height = add_value("float", {{"value", now.get_float("height")}});
    ASSERT_TRUE(link(*height, 0, *find(*piece), 1));
    EXPECT_EQ(drive().size(), 1u); // the same value, no longer derived
    ASSERT_EQ(kits_of_schematic->read_shown_values(*piece, now), "");
    EXPECT_EQ(now.get_value_source(1), Kit_value_source::explicit_value);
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
