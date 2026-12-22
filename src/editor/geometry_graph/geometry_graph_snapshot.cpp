#include "geometry_graph/geometry_graph_snapshot.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <unordered_map>

namespace editor {

namespace {

[[nodiscard]] auto make_shadow_node(App_context& context, Geometry_graph_node& live_node) -> std::shared_ptr<Geometry_graph_node>
{
    // A group's shadow gets its subgraph from the live one: no definition is read again.
    if (Group_node* const live_group = dynamic_cast<Group_node*>(&live_node); live_group != nullptr) {
        return live_group->make_shadow();
    }
    const std::shared_ptr<Geometry_graph_node> shadow = make_geometry_graph_node(context, live_node.get_factory_type_name());
    if (!shadow) {
        log_graph_editor->warn("Geometry graph evaluation: no factory for node type '{}'", live_node.get_factory_type_name());
        return {};
    }
    nlohmann::json parameters = nlohmann::json::object();
    live_node.write_parameters(parameters);
    shadow->read_parameters(parameters);
    return shadow;
}

} // anonymous namespace

void make_evaluation_snapshot(
    App_context&                                             context,
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes,
    Geometry_graph&                                          live_graph,
    Geometry_graph&                                          shadow_graph,
    std::vector<std::shared_ptr<Geometry_graph_node>>&       shadow_nodes
)
{
    std::unordered_map<const erhe::graph::Node*, Geometry_graph_node*> shadow_of_live;
    shadow_of_live.reserve(live_nodes.size());
    shadow_nodes.reserve(live_nodes.size());
    for (const std::shared_ptr<Geometry_graph_node>& live_node : live_nodes) {
        const std::shared_ptr<Geometry_graph_node> shadow = make_shadow_node(context, *live_node);
        shadow_nodes.push_back(shadow);
        if (!shadow) {
            continue;
        }
        shadow->set_log_source_id(live_node->get_id());
        shadow->capture_evaluation_state(*live_node);
        for (std::size_t slot = 0, end = live_node->get_input_pins().size(); slot < end; ++slot) {
            shadow->set_input(slot, live_node->get_input(slot));
        }
        for (std::size_t slot = 0, end = live_node->get_output_pins().size(); slot < end; ++slot) {
            shadow->set_output(slot, live_node->get_output(slot));
        }
        shadow->copy_residency(*live_node);
        // read_parameters() marked the shadow dirty; the live node decides.
        if (live_node->is_dirty()) {
            shadow->mark_dirty();
        } else {
            shadow->clear_dirty();
        }
        shadow_graph.register_node(shadow.get());
        shadow_of_live.emplace(live_node.get(), shadow.get());
    }
    for (const std::unique_ptr<erhe::graph::Link>& link : live_graph.get_links()) {
        const auto source = shadow_of_live.find(link->get_source()->get_owner_node());
        const auto sink   = shadow_of_live.find(link->get_sink  ()->get_owner_node());
        if ((source == shadow_of_live.end()) || (sink == shadow_of_live.end())) {
            continue;
        }
        shadow_graph.connect(
            &source->second->get_output_pins().at(link->get_source()->get_slot()),
            &sink  ->second->get_input_pins ().at(link->get_sink  ()->get_slot())
        );
    }
    // A graph is born with a forced full run requested; only the live request counts.
    static_cast<void>(shadow_graph.consume_forced_full());
    if (live_graph.consume_forced_full()) {
        shadow_graph.mark_dirty();
    }
    // Edits made while the run is in flight mark the live nodes dirty again.
    for (const std::shared_ptr<Geometry_graph_node>& live_node : live_nodes) {
        live_node->clear_dirty();
    }
}

auto find_live_node(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& live_nodes,
    const std::size_t                                        index,
    const Geometry_graph_node&                               shadow_node
) -> Geometry_graph_node*
{
    const std::size_t live_id = shadow_node.get_log_id();
    if ((index < live_nodes.size()) && (live_nodes[index]->get_id() == live_id)) {
        return live_nodes[index].get();
    }
    const std::vector<std::shared_ptr<Geometry_graph_node>>::const_iterator i = std::find_if(
        live_nodes.begin(), live_nodes.end(), [live_id](const std::shared_ptr<Geometry_graph_node>& node) { return node->get_id() == live_id; }
    );
    return (i != live_nodes.end()) ? i->get() : nullptr;
}

auto take_evaluation_results(Geometry_graph_node& live_node, Geometry_graph_node& shadow_node) -> bool
{
    if (!live_node.takes_results_of(shadow_node)) {
        return false;
    }
    const std::size_t input_count  = std::min(live_node.get_input_pins ().size(), shadow_node.get_input_pins ().size());
    const std::size_t output_count = std::min(live_node.get_output_pins().size(), shadow_node.get_output_pins().size());
    for (std::size_t slot = 0; slot < input_count; ++slot) {
        live_node.set_input(slot, shadow_node.get_input(slot));
    }
    for (std::size_t slot = 0; slot < output_count; ++slot) {
        live_node.set_output(slot, shadow_node.get_output(slot));
    }
    live_node.adopt_evaluation_state(shadow_node);
    live_node.copy_residency(shadow_node);
    return true;
}

} // namespace editor
