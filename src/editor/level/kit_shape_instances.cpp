#include "level/kit_shape_instances.hpp"

#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_member_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "geometry_graph/nodes/shape_run_nodes.hpp"
#include "level/kit_shape_member.hpp"

#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>

namespace editor {

class Kit_shape_instances::Instance
{
public:
    Instance(App_context& context, const std::vector<std::size_t>& asset_node_indices_in)
        : group             {std::make_shared<Group_node>(context)}
        , asset_node_indices{asset_node_indices_in}
    {
    }

    // On the thread that took the instance.
    [[nodiscard]] auto run(const std::vector<Kit_parameter_value>& run_inputs) -> std::shared_ptr<const Kit_shape_products>
    {
        Geometry_group_subgraph& subgraph = group->get_subgraph();
        const std::size_t        input_count = subgraph.input_nodes.size();
        for (std::size_t slot = 0; slot < input_count; ++slot) {
            Group_input_node& node     = static_cast<Group_input_node&>(*subgraph.nodes[subgraph.input_nodes[slot].value()]);
            const bool        is_float = (node.get_group_pin().key == Geometry_pin_key::float_value);
            if (inputs.empty() || !(inputs[slot] == run_inputs[slot])) {
                node.set_group_value(is_float ? Geometry_payload{.value = run_inputs[slot].float_value} : Geometry_payload{.value = run_inputs[slot].int_value});
                node.mark_dirty();
            }
        }
        std::size_t next = input_count; // as evaluate() appends them
        if (!detail_nodes.empty()) {
            const float factor = run_inputs[next++].float_value;
            for (Detail_node* const node : detail_nodes) {
                node->set_factor(factor);
            }
        }
        if (!agent_nodes.empty()) {
            const Kit_agent agent{
                .height            = run_inputs[next    ].float_value,
                .radius            = run_inputs[next + 1].float_value,
                .max_climb         = run_inputs[next + 2].float_value,
                .max_slope_degrees = run_inputs[next + 3].float_value
            };
            for (Agent_node* const node : agent_nodes) {
                node->set_agent(agent);
            }
        }
        inputs = run_inputs;
        subgraph.graph.evaluate_if_dirty();
        Kit_shape_products run_products = make_products();
        find_problem(run_products); // before an error of the nodes it reached
        return std::make_shared<const Kit_shape_products>(std::move(run_products));
    }

    // The nodes that state the shape, the connectors in their order.
    void find_nodes()
    {
        connector_names       .clear();
        supply_connector_names.clear();
        light_frame_names     .clear();
        detail_nodes          .clear();
        agent_nodes           .clear();
        for (const std::shared_ptr<Geometry_graph_node>& node : group->get_subgraph_nodes()) {
            if (Detail_node* const detail = dynamic_cast<Detail_node*>(node.get()); detail != nullptr) {
                detail_nodes.push_back(detail);
            } else if (Agent_node* const agent = dynamic_cast<Agent_node*>(node.get()); agent != nullptr) {
                agent_nodes.push_back(agent);
            }
            if (const Shape_output_node* const shape_output = dynamic_cast<const Shape_output_node*>(node.get()); shape_output != nullptr) {
                output = shape_output;
            }
        }
        if (output == nullptr) {
            return; // the group did not load
        }
        const erhe::graph::Node* problem_node = nullptr;
        ERHE_VERIFY(find_shape_members(*output, members, problem_node).empty()); // the definition has the same links
        for (const Connector_node* const node : members.connectors) {
            connector_names.push_back(get_static_kit_name(node->get_fields().name));
        }
        for (const Light_frame_node* const node : members.light_frames) {
            light_frame_names.push_back(get_static_kit_name(node->get_fields().name));
        }
        for (const Supply_node* const node : members.supplies) {
            const Connector_node* connector = nullptr;
            ERHE_VERIFY(node->find_connector(connector).empty());
            supply_connector_names.push_back(get_static_kit_name(connector->get_fields().name));
        }
    }

    // Replaces the error with the first one of a node's evaluation.
    void find_problem(Kit_shape_products& io_products) const
    {
        const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = group->get_subgraph_nodes();
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            std::string found = find_evaluation_problem(*nodes[i]);
            if (!found.empty()) {
                io_products.error              = std::move(found);
                io_products.problem_node_index = get_asset_node_index(nodes[i].get());
                return;
            }
        }
    }

    [[nodiscard]] auto get_asset_node_index(const Geometry_graph_node* const node) const -> std::optional<std::size_t>
    {
        const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = group->get_subgraph_nodes();
        const std::size_t i = static_cast<std::size_t>(std::ranges::find(nodes, node, &std::shared_ptr<Geometry_graph_node>::get) - nodes.begin());
        return (i < asset_node_indices.size()) ? std::optional<std::size_t>{asset_node_indices[i]} : std::optional<std::size_t>{};
    }

    [[nodiscard]] auto make_products() const -> Kit_shape_products
    {
        Kit_shape_products result = output->get_products();
        if (!result.error.empty()) {
            result.problem_node_index = get_asset_node_index(output);
        }
        const std::vector<const Connector_node*>& connectors = members.connectors;
        const std::vector<const Supply_node*>&    supplies   = members.supplies;
        for (std::size_t i = 0, end = connectors.size(); i < end; ++i) {
            if (std::string refusal = connectors[i]->add_connector(connector_names[i], result.connectors); !refusal.empty() && result.error.empty()) {
                result.error              = std::move(refusal);
                result.problem_node_index = get_asset_node_index(connectors[i]);
            }
        }
        const std::vector<std::string>& slots = output->get_fields().material_slots;
        for (std::size_t i = 0, end = supplies.size(); i < end; ++i) {
            if (find_connector(result.connectors, supply_connector_names[i]) == nullptr) {
                continue; // the values have not its connector
            }
            const Kit_supply_fields& fields      = supplies[i]->get_fields();
            const bool               is_material = get_kind(fields.property) == Kit_property_kind::material;
            result.supply.push_back(
                Kit_shape_supply{
                    .connector = supply_connector_names[i],
                    .property  = fields.property,
                    .priority  = fields.priority,
                    .length    = is_material ? 0.0f : supplies[i]->get_length(),
                    .slot      = is_material ? std::optional<std::size_t>{static_cast<std::size_t>(std::ranges::find(slots, fields.slot) - slots.begin())} : std::nullopt
                }
            );
            if (!std::isfinite(result.supply.back().length) && result.error.empty()) {
                result.error              = fmt::format("the length supplied over '{}' is not finite", supply_connector_names[i]);
                result.problem_node_index = get_asset_node_index(supplies[i]);
            }
        }
        for (std::size_t i = 0, end = members.light_frames.size(); i < end; ++i) {
            const std::string refusal = members.light_frames[i]->add_frame(light_frame_names[i], result.light_frames);
            if (!refusal.empty() && result.error.empty()) {
                result.error              = refusal;
                result.problem_node_index = get_asset_node_index(members.light_frames[i]);
            }
        }
        for (const Check_node* const check : members.checks) {
            std::string& failure = (check->get_fields().kind == Kit_check_kind::combination) ? result.combination_failure : result.walkability_failure;
            if (failure.empty()) {
                failure = check->get_failure();
            }
        }
        return result;
    }

    std::shared_ptr<Group_node>               group;
    const std::vector<std::size_t>&           asset_node_indices; // of the pool
    const Shape_output_node*                  output{nullptr};
    Shape_member_nodes                        members;
    std::vector<const char*>                  connector_names;
    std::vector<const char*>                  supply_connector_names;
    std::vector<const char*>                  light_frame_names;
    std::vector<Detail_node*>                 detail_nodes;
    std::vector<Agent_node*>                  agent_nodes;
    std::vector<Kit_parameter_value>          inputs; // of the last run; empty: none
    bool                                      is_free{true};
};

Kit_shape_instances::Kit_shape_instances(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& definition,
    std::vector<std::size_t>&&                   asset_node_indices,
    const std::size_t                            instance_count,
    std::string&                                 out_refusal
)
    : m_group             {definition}
    , m_asset_node_indices{std::move(asset_node_indices)}
{
    ERHE_VERIFY(instance_count > 0);
    for (std::size_t i = 0; (i < instance_count) && out_refusal.empty(); ++i) {
        std::unique_ptr<Instance>& instance = m_instances.emplace_back(std::make_unique<Instance>(context, m_asset_node_indices));
        instance->group->set_embedded_group(definition);
        out_refusal = !instance->group->get_definition_error().empty() ? instance->group->get_definition_error() : instance->group->get_nested_error();
        instance->find_nodes();
        ERHE_VERIFY((instance->output != nullptr) || !out_refusal.empty());
    }
    m_input_count  = m_instances.front()->group->get_group_pins().inputs.size();
    m_reads_detail = !m_instances.front()->detail_nodes.empty();
    m_reads_agent  = !m_instances.front()->agent_nodes .empty();
}

Kit_shape_instances::~Kit_shape_instances() noexcept = default;

auto Kit_shape_instances::find_kept(const std::vector<Kit_parameter_value>& inputs) -> Kept_products*
{
    const std::vector<Kept_products>::iterator i = std::ranges::find(m_kept, inputs, &Kept_products::inputs);
    return (i != m_kept.end()) ? &*i : nullptr;
}

auto Kit_shape_instances::keep(const std::vector<Kit_parameter_value>& inputs, const std::shared_ptr<const Kit_shape_products>& products) -> std::shared_ptr<const Kit_shape_products>
{
    if (find_kept(inputs) != nullptr) {
        return {}; // another thread ran the same values
    }
    Kept_products& entry = (m_kept.size() < c_kept_kit_shape_products_limit)
        ? m_kept.emplace_back()
        : *std::ranges::min_element(m_kept, {}, &Kept_products::last_use);
    entry.inputs   = inputs;
    entry.last_use = ++m_use_count;
    return std::exchange(entry.products, products);
}

// The one with the fewest inputs to change: a drag stays on the instance that has the rest of its values.
auto Kit_shape_instances::find_free_instance(const std::vector<Kit_parameter_value>& inputs) const -> Instance*
{
    Instance*   best       = nullptr;
    std::size_t best_count = 0;
    for (const std::unique_ptr<Instance>& instance : m_instances) {
        if (!instance->is_free) {
            continue;
        }
        std::size_t count = 0;
        for (std::size_t i = 0, end = std::min(inputs.size(), instance->inputs.size()); i < end; ++i) {
            count += (instance->inputs[i] == inputs[i]) ? 1 : 0;
        }
        if ((best == nullptr) || (count > best_count)) {
            best       = instance.get();
            best_count = count;
        }
    }
    return best;
}

auto Kit_shape_instances::evaluate(const Kit_parameter_values& values, const Kit_agent& agent) -> std::shared_ptr<const Kit_shape_products>
{
    ERHE_VERIFY(values.get_values().size() >= m_input_count); // the values are of the shape the definition made
    static thread_local std::vector<Kit_parameter_value> inputs; // the run below calls no shape callback, so nothing nests
    inputs.assign(values.get_values().begin(), values.get_values().begin() + static_cast<std::ptrdiff_t>(m_input_count));
    if (m_reads_detail) {
        inputs.push_back(Kit_parameter_value{.float_value = get_kit_detail_factor(values)});
    }
    if (m_reads_agent) {
        for (const float value : {agent.height, agent.radius, agent.max_climb, agent.max_slope_degrees}) {
            inputs.push_back(Kit_parameter_value{.float_value = value});
        }
    }

    Instance* instance = nullptr;
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        for (;;) {
            if (m_is_applying) {
                m_state_changed.wait(lock);
                continue;
            }
            if (Kept_products* const kept = find_kept(inputs); kept != nullptr) {
                kept->last_use = ++m_use_count;
                return kept->products;
            }
            instance = find_free_instance(inputs);
            if (instance != nullptr) {
                break;
            }
            m_state_changed.wait(lock);
        }
        instance->is_free = false;
        ++m_run_count;
    }
    const std::shared_ptr<const Kit_shape_products> products = instance->run(inputs);
    std::shared_ptr<const Kit_shape_products> displaced; // destroyed after the lock
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        displaced         = keep(inputs, products);
        instance->is_free = true;
    }
    m_state_changed.notify_all(); // a waiter may want these values, an instance, or all of them
    return products;
}

void Kit_shape_instances::apply(const std::function<void(const Find_node& find_node)>& change)
{
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        ERHE_VERIFY(!m_is_applying);
        m_is_applying = true; // no run starts from here on, so the wait is for the runs of now alone
        m_state_changed.wait(lock, [this]() {
            return std::ranges::all_of(m_instances, [](const std::unique_ptr<Instance>& instance) { return instance->is_free; });
        });
        for (const std::unique_ptr<Instance>& instance : m_instances) {
            const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = instance->group->get_subgraph_nodes();
            change(
                [this, &nodes](const std::size_t asset_node_index) -> Geometry_graph_node* {
                    const std::size_t i = static_cast<std::size_t>(std::ranges::find(m_asset_node_indices, asset_node_index) - m_asset_node_indices.begin());
                    return (i < nodes.size()) ? nodes[i].get() : nullptr;
                }
            );
            instance->find_nodes(); // names and orders may be new; the inputs stay, as the input nodes hold them
        }
        m_kept.clear();
        m_is_applying         = false;
        m_has_applied_changes = true;
    }
    m_state_changed.notify_all();
}

auto Kit_shape_instances::get_group() const -> const std::shared_ptr<const Embedded_group>&
{
    return m_group;
}

auto Kit_shape_instances::get_asset_node_indices() const -> const std::vector<std::size_t>&
{
    return m_asset_node_indices;
}

auto Kit_shape_instances::get_instance_count() const -> std::size_t
{
    return m_instances.size();
}

auto Kit_shape_instances::has_applied_changes() const -> bool
{
    return m_has_applied_changes;
}

auto Kit_shape_instances::make_current_group() const -> std::shared_ptr<const Embedded_group>
{
    if (!m_has_applied_changes) {
        return m_group;
    }
    const std::shared_ptr<Embedded_group>                    group = std::make_shared<Embedded_group>(*m_group);
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = m_instances.front()->group->get_subgraph_nodes();
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        nlohmann::json parameters = nlohmann::json::object();
        nodes[i]->write_parameters(parameters);
        group->asset["nodes"][i]["parameters"] = std::move(parameters);
    }
    return group;
}

// The nodes write what they read, so a number or a default states itself one way; the places of the nodes are left out.
auto Kit_shape_instances::make_content_key() const -> std::string
{
    std::string text;
    visit_geometry_graph_nodes(m_instances.front()->group->get_subgraph_nodes(), [&text](const Geometry_graph_node& node) {
        fmt::format_to(std::back_inserter(text), "{} {}\n", node.get_factory_type_name(), node.dump_parameters());
        if (const Group_node* const group = dynamic_cast<const Group_node*>(&node); group != nullptr) {
            const Geometry_group_definition definition = group->get_definition();
            if (definition.file) {
                fmt::format_to(std::back_inserter(text), "{}\n", definition.file->hash.to_hex());
            }
        }
    });
    const nlohmann::json links = m_group->asset.value("links", nlohmann::json::array());
    for (const nlohmann::json& link : links) {
        for (const char* const name : {"source_node", "source_slot", "sink_node", "sink_slot"}) {
            fmt::format_to(std::back_inserter(text), "{} ", link.value(name, std::size_t{0}));
        }
    }
    return text;
}

auto Kit_shape_instances::get_input_count() const -> std::size_t
{
    return m_input_count;
}

auto Kit_shape_instances::get_shape_output() const -> const Shape_output_node&
{
    return *m_instances.front()->output;
}

auto Kit_shape_instances::reads_detail() const -> bool
{
    return m_reads_detail;
}

auto Kit_shape_instances::get_run_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_run_count;
}

Kit_shape_instances_holder::Kit_shape_instances_holder(const std::shared_ptr<Kit_shape_instances>& instances)
{
    m_entries.push_back(std::make_unique<Entry>(Entry{.instances = instances}));
}

auto Kit_shape_instances_holder::evaluate(const Kit_parameter_values& values, const Kit_agent& agent) -> std::shared_ptr<const Kit_shape_products>
{
    Entry* entry = nullptr;
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        entry = m_entries.back().get();
        ++entry->call_count;
    }
    std::shared_ptr<const Kit_shape_products> products = entry->instances->evaluate(values, agent);
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        --entry->call_count;
    }
    return products;
}

void Kit_shape_instances_holder::swap(const std::shared_ptr<Kit_shape_instances>& instances)
{
    std::vector<std::unique_ptr<Entry>> unused; // destroyed here, on the main thread, after the lock
    const std::lock_guard<std::mutex>   lock{m_mutex};
    ERHE_VERIFY(instances->get_input_count() == m_entries.back()->instances->get_input_count());
    m_entries.push_back(std::make_unique<Entry>(Entry{.instances = instances}));
    for (std::size_t i = m_entries.size() - 1; i-- > 0; ) {
        if (m_entries[i]->call_count == 0) {
            unused.push_back(std::move(m_entries[i]));
            m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
}

auto Kit_shape_instances_holder::get_instances() const -> std::shared_ptr<Kit_shape_instances>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_entries.back()->instances;
}

auto Kit_shape_instances_holder::get_mesh_revision() const -> std::uint64_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_mesh_revision;
}

void Kit_shape_instances_holder::set_mesh_revision(const std::uint64_t revision)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_mesh_revision = revision;
}

} // namespace editor
