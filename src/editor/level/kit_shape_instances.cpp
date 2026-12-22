#include "level/kit_shape_instances.hpp"

#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <optional>

namespace editor {

class Kit_shape_instances::Instance
{
public:
    explicit Instance(App_context& context)
        : group{std::make_shared<Group_node>(context)}
    {
    }

    // On the thread that took the instance.
    [[nodiscard]] auto run(const std::vector<Kit_parameter_value>& run_inputs) -> std::shared_ptr<const Kit_shape_products>
    {
        Geometry_group_subgraph& subgraph = group->get_subgraph();
        for (std::size_t slot = 0, end = run_inputs.size(); slot < end; ++slot) {
            Group_input_node& node     = static_cast<Group_input_node&>(*subgraph.nodes[subgraph.input_nodes[slot].value()]);
            const bool        is_float = (node.get_group_pin().key == Geometry_pin_key::float_value);
            if (inputs.empty() || !(inputs[slot] == run_inputs[slot])) {
                node.set_group_value(is_float ? Geometry_payload{.value = run_inputs[slot].float_value} : Geometry_payload{.value = run_inputs[slot].int_value});
                node.mark_dirty();
            }
        }
        inputs = run_inputs;
        subgraph.graph.evaluate_if_dirty();
        return std::make_shared<const Kit_shape_products>(output->get_products());
    }

    std::shared_ptr<Group_node>               group;
    const Shape_output_node*                  output{nullptr};
    std::vector<Kit_parameter_value>          inputs;   // of the last run; empty: none
    std::shared_ptr<const Kit_shape_products> products; // null: never run, or running now
    bool                                      is_free{true};
};

Kit_shape_instances::Kit_shape_instances(
    App_context&                                 context,
    const std::shared_ptr<const Embedded_group>& definition,
    const std::size_t                            instance_count,
    std::string&                                 out_refusal
)
{
    ERHE_VERIFY(instance_count > 0);
    for (std::size_t i = 0; (i < instance_count) && out_refusal.empty(); ++i) {
        std::unique_ptr<Instance>& instance = m_instances.emplace_back(std::make_unique<Instance>(context));
        instance->group->set_embedded_group(definition);
        out_refusal = !instance->group->get_definition_error().empty() ? instance->group->get_definition_error() : instance->group->get_nested_error();
        for (const std::shared_ptr<Geometry_graph_node>& node : instance->group->get_subgraph_nodes()) {
            if (const Shape_output_node* const output = dynamic_cast<const Shape_output_node*>(node.get()); output != nullptr) {
                instance->output = output;
            }
        }
        ERHE_VERIFY((instance->output != nullptr) || !out_refusal.empty());
    }
    for (const Geometry_group_pin& pin : m_instances.front()->group->get_group_pins().inputs) {
        m_input_names.push_back(pin.name);
    }
}

Kit_shape_instances::~Kit_shape_instances() noexcept = default;

auto Kit_shape_instances::find_products(const std::vector<Kit_parameter_value>& inputs) const -> std::shared_ptr<const Kit_shape_products>
{
    for (const std::unique_ptr<Instance>& instance : m_instances) {
        if (instance->is_free && instance->products && (instance->inputs == inputs)) {
            return instance->products;
        }
    }
    return {};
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

auto Kit_shape_instances::evaluate(const Kit_parameter_values& values) -> std::shared_ptr<const Kit_shape_products>
{
    const Kit_shape_definition* const shape = values.get_shape();
    ERHE_VERIFY(shape != nullptr);
    std::vector<Kit_parameter_value> inputs;
    inputs.reserve(m_input_names.size());
    for (const std::string& name : m_input_names) {
        const std::optional<std::size_t> index = shape->find_parameter(name);
        ERHE_VERIFY(index.has_value()); // the values are of the shape the definition made
        inputs.push_back(values.get_values()[index.value()]);
    }

    Instance* instance = nullptr;
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        for (;;) {
            if (std::shared_ptr<const Kit_shape_products> products = find_products(inputs); products) {
                return products;
            }
            instance = find_free_instance(inputs);
            if (instance != nullptr) {
                break;
            }
            m_instance_freed.wait(lock);
        }
        instance->is_free = false;
        instance->products.reset(); // the holders of the old ones keep them
        ++m_run_count;
    }
    const std::shared_ptr<const Kit_shape_products> products = instance->run(inputs);
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        instance->products = products;
        instance->is_free  = true;
    }
    m_instance_freed.notify_all(); // a waiter may want these values, or an instance
    return products;
}

auto Kit_shape_instances::get_shape_output() const -> const Shape_output_node&
{
    return *m_instances.front()->output;
}

auto Kit_shape_instances::get_run_count() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_run_count;
}

} // namespace editor
