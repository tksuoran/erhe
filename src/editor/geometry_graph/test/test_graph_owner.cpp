#include "geometry_graph/test/group_instance.hpp"

#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "graph_editor/graph_asset.hpp"
#include "graph_editor/graph_operations.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_item/item_host.hpp"

#include <gtest/gtest.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <vector>

// A second owner of a graph of geometry nodes, beside Graph_mesh: an asset, the window its undo entries go through,
// its traits and its node types.

namespace {

using namespace editor;

class Plain_graph
    : public Graph_asset<Plain_graph, Geometry_graph, Geometry_graph_node>
    , public IGeometry_graph_owner
{
public:
    Plain_graph() : Graph_asset{"Plain"} {}

    static constexpr std::string_view static_type_name{"Plain_graph"};
    [[nodiscard]] static constexpr auto get_static_type() -> uint64_t { return erhe::Typed::get_static_type(); }

    // Implements IGeometry_graph_owner
    [[nodiscard]] auto get_owner_item() const -> const erhe::Item_base& override { return *this; }
    [[nodiscard]] auto make_parameter_operation(
        const std::shared_ptr<Geometry_graph_node>& node,
        std::string&&                               before_parameters,
        std::string&&                               after_parameters
    ) -> std::shared_ptr<Operation> override;
};

class Plain_window
{
public:
    void insert_node(Plain_graph& asset, const std::shared_ptr<Geometry_graph_node>& node)
    {
        node->set_owner(std::dynamic_pointer_cast<Plain_graph>(asset.shared_from_this()));
        asset.nodes().push_back(node);
        asset.graph().register_node(node.get());
        node->mark_dirty();
    }
    void erase_node(Plain_graph& asset, const std::shared_ptr<Geometry_graph_node>& node)
    {
        asset.graph().unregister_node(node.get());
        std::erase(asset.nodes(), node);
        node->on_removed_from_graph();
    }
    auto connect_pins(Plain_graph& asset, erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
    {
        const bool is_connected = (asset.graph().connect(source_pin, sink_pin) != nullptr);
        static_cast<Geometry_graph_node&>(*sink_pin->get_owner_node()).mark_dirty();
        return is_connected;
    }
    auto disconnect_pins(Plain_graph& asset, erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
    {
        asset.graph().disconnect(find_graph_link(source_pin, sink_pin));
        static_cast<Geometry_graph_node&>(*sink_pin->get_owner_node()).mark_dirty();
        return true;
    }
    [[nodiscard]] auto get_node_position(const Geometry_graph_node&) const -> ImVec2 { return ImVec2{0.0f, 0.0f}; }
    void set_node_position(Geometry_graph_node&, const ImVec2&) {}
};

class Plain_op_traits
{
public:
    using Window = Plain_window;
    using Asset  = Plain_graph;
    using Node   = Geometry_graph_node;
    static constexpr const char* label = "Plain graph";
};

auto Plain_graph::make_parameter_operation(
    const std::shared_ptr<Geometry_graph_node>& node,
    std::string&&                               before_parameters,
    std::string&&                               after_parameters
) -> std::shared_ptr<Operation>
{
    return std::make_shared<Graph_parameter_operation<Plain_op_traits>>(node, std::move(before_parameters), std::move(after_parameters));
}

constexpr Geometry_graph_kind c_plain_kind{
    .name   = "plain graph",
    .offers = [](const std::string_view type_name) {
        constexpr std::array types{std::string_view{"integer"}, std::string_view{"float"}, std::string_view{"math"}};
        return std::ranges::find(types, type_name) != types.end();
    }
};

// Keeps the operations a node records; the rest of the editor is not there.
class Recording_services final : public IGeometry_graph_services
{
public:
    [[nodiscard]] auto make_node    (std::string_view) -> std::shared_ptr<Geometry_graph_node> override { return {}; }
    [[nodiscard]] auto get_materials(const Geometry_graph_node&) -> const std::vector<std::shared_ptr<erhe::primitive::Material>>* override { return nullptr; }
    [[nodiscard]] auto is_shown     (const Graph_mesh&) -> bool override { return false; }
    auto record_applied(const std::shared_ptr<Operation>& operation) -> Operation_outcome override
    {
        operation->execute(context);
        operations.push_back(operation);
        return Operation_outcome::executed;
    }
    void record_designation (const Geometry_graph_node&, std::size_t, std::size_t) override {}
    void run_group_action   (const std::shared_ptr<Group_node>&, Geometry_group_action) override {}
    void close_group        (Group_node&) override {}
    void note_groups_changed() override {}

    App_context                             context;
    std::vector<std::shared_ptr<Operation>> operations;
};

class Geometry_graph_owner : public testing::Test
{
protected:
    ~Geometry_graph_owner() noexcept override
    {
        const std::vector<std::shared_ptr<Geometry_graph_node>> nodes = m_asset->nodes(); // a copy: erase_node() changes it
        for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
            m_window.erase_node(*m_asset, node);
        }
    }

    [[nodiscard]] auto make(const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
    {
        return make_geometry_graph_node(m_services.context, c_plain_kind, type_name, m_refusal);
    }

    auto add(const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
    {
        const std::shared_ptr<Geometry_graph_node> node = make(type_name);
        m_window.insert_node(*m_asset, node);
        return node;
    }

    std::shared_ptr<Plain_graph> m_asset{std::make_shared<Plain_graph>()};
    Plain_window                 m_window;
    Recording_services           m_services;
    std::string                  m_refusal;
};

} // anonymous namespace

TEST_F(Geometry_graph_owner, node_and_link_operations_name_the_owner_and_its_window)
{
    using Node_op = Graph_node_insert_remove_operation<Plain_op_traits>;
    using Link_op = Graph_link_insert_remove_operation<Plain_op_traits>;
    App_context&                               context = m_services.context;
    const std::shared_ptr<Geometry_graph_node> count   = make("integer");
    const std::shared_ptr<Geometry_graph_node> math    = add("math");
    count->read_parameters({{"value", 7}});
    Node_op insert{m_window, m_asset, count, Node_op::Mode::insert};
    insert.execute(context);
    EXPECT_EQ(insert.describe(), "Plain graph add node 'Integer'");
    EXPECT_EQ(count->get_owner(), m_asset);
    EXPECT_FALSE(count->get_owning_graph_mesh());

    Link_op link{m_window, m_asset, &count->get_output_pins()[0], &math->get_input_pins()[0], Link_op::Mode::insert}; // int to float
    link.execute(context);
    m_asset->graph().evaluate();
    EXPECT_EQ(math->get_output(0).get_float(), 7.0f);
    link.undo(context);
    EXPECT_TRUE(m_asset->graph().get_links().empty());
    link.execute(context);

    Node_op remove{m_window, m_asset, count, Node_op::Mode::remove};
    remove.execute(context);
    EXPECT_EQ(m_asset->nodes().size(), 1u);
    EXPECT_TRUE(m_asset->graph().get_links().empty());
    remove.undo(context);
    m_asset->graph().evaluate();
    EXPECT_EQ(m_asset->graph().get_links().size(), 1u);
    EXPECT_EQ(math->get_output(0).get_float(), 7.0f);
}

TEST_F(Geometry_graph_owner, a_parameter_record_is_an_entry_of_the_owner)
{
    const std::shared_ptr<Geometry_graph_node> count = add("integer");
    std::string before = count->dump_parameters();
    count->read_parameters({{"value", 5}});
    m_services.record_applied(count->make_parameter_operation(std::move(before), count->dump_parameters()));
    ASSERT_EQ(m_services.operations.size(), 1u);
    Operation& operation = *m_services.operations.front();
    EXPECT_EQ(operation.describe(), "Plain graph edit parameters of 'Integer'");
    operation.undo(m_services.context);
    m_asset->graph().evaluate();
    EXPECT_EQ(count->get_output(0).get_int(), 0);
    operation.execute(m_services.context);
    m_asset->graph().evaluate();
    EXPECT_EQ(count->get_output(0).get_int(), 5);
}

TEST_F(Geometry_graph_owner, a_graph_mesh_makes_its_own_entry)
{
    const std::shared_ptr<Graph_mesh>          graph_mesh = std::make_shared<Graph_mesh>("Mesh");
    const std::shared_ptr<Geometry_graph_node> number     = make("float");
    number->set_owner(graph_mesh);
    EXPECT_EQ(number->get_owning_graph_mesh(), graph_mesh);
    EXPECT_EQ(number->make_parameter_operation("{}", "{}")->describe(), "Geometry graph edit parameters of 'Float'");
}

TEST_F(Geometry_graph_owner, a_kind_refuses_what_it_does_not_offer_by_name)
{
    EXPECT_TRUE(make("math"));
    EXPECT_TRUE(m_refusal.empty());
    EXPECT_FALSE(make("mesh_box"));
    EXPECT_EQ(m_refusal, "a plain graph takes no 'mesh_box' node");
    EXPECT_FALSE(make("switch_float"));
    EXPECT_EQ(m_refusal, "a plain graph takes no 'switch_float' node");
    EXPECT_FALSE(make("no_such_type"));
    EXPECT_EQ(m_refusal, "Unknown plain graph node type: no_such_type");
    EXPECT_TRUE(make_geometry_graph_node(m_services.context, get_graph_mesh_kind(), "mesh_box", m_refusal));
}
