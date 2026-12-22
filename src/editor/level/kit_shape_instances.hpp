#pragma once

#include "level/kit_shape_products.hpp"

#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Embedded_group;
class Shape_output_node;

// The detached instances of one graph shape, which its callbacks run at the values they are given
// (doc/plans/level_kit_graph_shapes.md D1).
class Kit_shape_instances
{
public:
    // Main thread, as it builds the subgraphs. The definition has one shape_output, and its inputs are float and int.
    // One instance for each thread that may ask at one time. out_refusal is empty when the definition loads.
    Kit_shape_instances(App_context& context, const std::shared_ptr<const Embedded_group>& definition, std::size_t instance_count, std::string& out_refusal);
    ~Kit_shape_instances() noexcept;
    Kit_shape_instances(const Kit_shape_instances&) = delete;
    void operator=(const Kit_shape_instances&) = delete;

    // Any thread. An input takes the parameter of its name; parameters without an input change nothing. Waits while
    // every instance runs; a run calls no callback of a shape, so it always ends.
    [[nodiscard]] auto evaluate(const Kit_parameter_values& values) -> std::shared_ptr<const Kit_shape_products>;

    // The node of the first instance, for what every run has alike: its fields and links. Main thread.
    [[nodiscard]] auto get_shape_output() const -> const Shape_output_node&;
    [[nodiscard]] auto get_run_count   () const -> std::size_t;

private:
    class Instance;

    // Under the mutex. Null: not there.
    [[nodiscard]] auto find_products     (const std::vector<Kit_parameter_value>& inputs) const -> std::shared_ptr<const Kit_shape_products>;
    [[nodiscard]] auto find_free_instance(const std::vector<Kit_parameter_value>& inputs) const -> Instance*;

    mutable std::mutex                     m_mutex;
    std::condition_variable                m_instance_freed;
    std::vector<std::unique_ptr<Instance>> m_instances;
    std::vector<std::string>               m_input_names; // in the order of the group's inputs
    std::size_t                            m_run_count{0};
};

} // namespace editor
