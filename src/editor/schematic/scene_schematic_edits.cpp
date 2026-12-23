#include "schematic/scene_schematic.hpp"
#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "graph_editor/graph_clipboard.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "operations/compound_operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/property_set_operation.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <optional>
#include <vector>

// The edits that go on the undo stack, apart from the graph itself, which the unit tests build without the stack.

namespace editor {

auto Scene_schematic::add_node_of_type(const std::string& type_name, const ImVec2* const position, std::string& out_refusal) -> Geometry_graph_node*
{
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(m_context, get_schematic_kind(), type_name, out_refusal);
    if (!node) {
        return nullptr;
    }
    if (position != nullptr) {
        set_node_position(*node, *position);
    }
    const std::shared_ptr<Scene_schematic> self      = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    const std::shared_ptr<Operation>       operation = std::make_shared<Schematic_node_insert_remove_operation>(
        *this, self, node, Schematic_node_insert_remove_operation::Mode::insert
    );
    if (m_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
        out_refusal = operation->get_error();
        return nullptr;
    }
    return node.get();
}

void Scene_schematic::remove_node(const std::shared_ptr<Geometry_graph_node>& node)
{
    ERHE_VERIFY(std::dynamic_pointer_cast<Schematic_piece_node>(node) == nullptr);
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    m_context.operation_stack->execute_now(
        std::make_shared<Schematic_node_insert_remove_operation>(*this, self, node, Schematic_node_insert_remove_operation::Mode::remove)
    );
}

namespace {

[[nodiscard]] auto make_shown_operation(const std::shared_ptr<erhe::scene::Node>& node, const std::optional<bool> after) -> std::shared_ptr<Operation>
{
    const erhe::property::Dependency_property& property = Schematic::shown_property.get();
    return std::make_shared<Property_set_operation>(
        node, property, node->read_local_state(property),
        after.has_value() ? std::optional<erhe::property::Local_state>{erhe::property::Property_value{after.value()}} : std::nullopt
    );
}

} // anonymous namespace

void Scene_schematic::remove_items(
    const std::vector<std::shared_ptr<Graph_editor_node>>& nodes,
    const std::span<erhe::graph::Link* const>              links,
    const std::span<const Kit_connection_record>           connections
)
{
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    std::vector<std::shared_ptr<Graph_editor_node>> value_nodes;
    std::vector<std::shared_ptr<Operation>>         hides;
    std::vector<erhe::graph::Link*>                 removed_links{links.begin(), links.end()};
    for (const std::shared_ptr<Graph_editor_node>& node : nodes) {
        const std::shared_ptr<Schematic_piece_node> piece = std::dynamic_pointer_cast<Schematic_piece_node>(node);
        if (!piece) {
            value_nodes.push_back(node);
        } else if (const std::shared_ptr<erhe::scene::Node> scene_node = piece->get_shown_scene_node(); scene_node) {
            hides.push_back(make_shown_operation(scene_node, false));
            for (const auto* const pins : {&piece->get_input_pins(), &piece->get_output_pins()}) {
                for (const erhe::graph::Pin& pin : *pins) {
                    removed_links.insert(removed_links.end(), pin.get_links().begin(), pin.get_links().end());
                }
            }
        }
    }
    Compound_operation::Parameters parameters;
    std::ranges::sort(removed_links); // a link between two of the pieces, or one also selected, is there twice
    removed_links.erase(std::ranges::unique(removed_links).begin(), removed_links.end());
    collect_graph_node_removals<Schematic_op_traits>(*this, self, value_nodes, removed_links, parameters.operations);
    parameters.operations.insert(parameters.operations.end(), hides.begin(), hides.end()); // undone first: the links find their piece
    if (!connections.empty()) {
        m_context.level_kits->append_record_removals(connections, parameters.operations);
    }
    if (!parameters.operations.empty()) {
        m_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters)));
    }
}

auto Scene_schematic::paste_nodes(const nlohmann::json& clipboard, const ImVec2& position) -> std::vector<std::size_t>
{
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    return paste_graph_nodes<Schematic_op_traits>(
        *this, m_context, self, clipboard, position,
        [](App_context& context, const std::string& type_name, const nlohmann::json&) {
            std::string refusal; // the paste names the type
            return make_geometry_graph_node(context, get_schematic_kind(), type_name, refusal);
        }
    );
}

auto Scene_schematic::show_all_kit_pieces() -> std::size_t
{
    erhe::scene::Scene_host* const host = dynamic_cast<erhe::scene::Scene_host*>(get_item_host());
    if (host == nullptr) {
        return 0;
    }
    Compound_operation::Parameters parameters;
    host->get_hosted_scene()->for_each_node(
        [&parameters](const std::shared_ptr<erhe::scene::Node>& node) -> bool {
            if (carries_kit_piece(*node) && (node->read_local_value(Schematic::shown_property) == std::optional<bool>{false})) {
                parameters.operations.push_back(make_shown_operation(node, {}));
            }
            return true;
        }
    );
    const std::size_t count = parameters.operations.size();
    if (count == 0) {
        return 0;
    }
    const Operation_outcome outcome = m_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(parameters)));
    return (outcome == Operation_outcome::refused) ? 0 : count;
}

auto Scene_schematic::set_node_parameters(
    const std::shared_ptr<Geometry_graph_node>& node,
    const nlohmann::json&                       parameters,
    std::string&                                out_refusal
) -> Operation_outcome
{
    return edit_geometry_graph_node_parameters(m_context, node, parameters, out_refusal);
}

auto Scene_schematic::connect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin) -> bool
{
    if (const std::string refusal = refuse_link(*source_pin, *sink_pin); !refusal.empty()) {
        m_context.operation_stack->note_refusal(refusal);
        return false;
    }
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    return connect_graph_pins<Schematic_op_traits>(*this, m_context, self, source_pin, sink_pin);
}

void Scene_schematic::disconnect(erhe::graph::Pin* const source_pin, erhe::graph::Pin* const sink_pin)
{
    const std::shared_ptr<Scene_schematic> self = std::dynamic_pointer_cast<Scene_schematic>(shared_from_this());
    m_context.operation_stack->execute_now(
        std::make_shared<Schematic_link_insert_remove_operation>(*this, self, source_pin, sink_pin, Schematic_link_insert_remove_operation::Mode::remove)
    );
}

} // namespace editor
