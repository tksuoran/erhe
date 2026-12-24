#pragma once

#include "level/kit_shape_products.hpp"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Embedded_group;
class Geometry_graph_node;
class Shape_output_node;

// The value sets a shape keeps the products of: more than the pieces of a large placement, which asks for each more than once.
inline constexpr std::size_t c_kept_kit_shape_products_limit = 512;

// The detached instances of one graph shape, which its callbacks run at the values they are given
// (doc/plans/level_kit_graph_shapes.md D1).
class Kit_shape_instances
{
public:
    // Main thread, as it builds the subgraphs. The definition has one shape_output, and its inputs are float and int.
    // One instance for each thread that may ask at one time. out_refusal is empty when the definition loads.
    // asset_node_indices: what apply() names the nodes of the definition by, in their order.
    Kit_shape_instances(
        App_context&                                 context,
        const std::shared_ptr<const Embedded_group>& definition,
        std::vector<std::size_t>&&                   asset_node_indices,
        std::size_t                                  instance_count,
        std::string&                                 out_refusal
    );
    ~Kit_shape_instances() noexcept;
    Kit_shape_instances(const Kit_shape_instances&) = delete;
    void operator=(const Kit_shape_instances&) = delete;

    // Any thread. The inputs are the shape's first parameters, in their order, and the detail and the agent when nodes of the
    // shape read them; nothing else changes a product. Waits while every instance runs; a run calls no callback of a shape, so it always ends.
    // Allocates nothing when the products of the values are kept.
    [[nodiscard]] auto evaluate(const Kit_parameter_values& values, const Kit_agent& agent = {}) -> std::shared_ptr<const Kit_shape_products>;

    using Find_node = std::function<Geometry_graph_node*(std::size_t asset_node_index)>; // null: the shape does not depend on it
    // Main thread. Waits until no instance runs, while evaluate() starts none, then has the change made to the nodes of
    // each instance and drops the kept products: a later evaluate() gives the new state alone, running the nodes the change
    // marked dirty and what depends on them. The change calls no evaluate().
    void apply(const std::function<void(const Find_node& find_node)>& change);

    // What the instances were made of, apply() not counted; its nodes are those the shape needs.
    [[nodiscard]] auto get_group             () const -> const std::shared_ptr<const Embedded_group>&;
    [[nodiscard]] auto get_asset_node_indices() const -> const std::vector<std::size_t>&;
    [[nodiscard]] auto get_instance_count    () const -> std::size_t;
    [[nodiscard]] auto has_applied_changes   () const -> bool;
    // The same with what apply() changed; the text is the same for groups that give the same shape. Main thread.
    [[nodiscard]] auto make_current_group() const -> std::shared_ptr<const Embedded_group>;
    [[nodiscard]] auto make_content_key  () const -> std::string;

    // The node of the first instance, for what every run has alike: its fields and links. Main thread.
    [[nodiscard]] auto get_shape_output() const -> const Shape_output_node&;
    [[nodiscard]] auto get_input_count () const -> std::size_t;
    [[nodiscard]] auto reads_detail    () const -> bool;
    [[nodiscard]] auto get_run_count   () const -> std::size_t;

private:
    class Instance;
    class Kept_products
    {
    public:
        std::vector<Kit_parameter_value>          inputs;
        std::shared_ptr<const Kit_shape_products> products;
        std::uint64_t                             last_use{0};
    };

    // Under the mutex. Null: not there.
    [[nodiscard]] auto find_kept         (const std::vector<Kit_parameter_value>& inputs) -> Kept_products*;
    // Returns the least recently used products, which these displace; null: none.
    [[nodiscard]] auto keep              (const std::vector<Kit_parameter_value>& inputs, const std::shared_ptr<const Kit_shape_products>& products) -> std::shared_ptr<const Kit_shape_products>;
    [[nodiscard]] auto find_free_instance(const std::vector<Kit_parameter_value>& inputs) const -> Instance*;

    mutable std::mutex                     m_mutex;
    std::condition_variable                m_state_changed; // an instance is free, or apply() is done
    std::vector<std::unique_ptr<Instance>> m_instances;
    std::vector<Kept_products>             m_kept;
    std::uint64_t                          m_use_count{0};
    std::size_t                            m_input_count{0};
    bool                                   m_reads_detail{false};
    bool                                   m_reads_agent {false};
    std::shared_ptr<const Embedded_group>  m_group;
    std::vector<std::size_t>               m_asset_node_indices;
    bool                                   m_has_applied_changes{false};
    std::size_t                            m_run_count{0};
    bool                                   m_is_applying{false}; // evaluate() waits
};

// The instances the callbacks of one definition use now: an edit of the shape swaps them while threads evaluate.
class Kit_shape_instances_holder
{
public:
    explicit Kit_shape_instances_holder(const std::shared_ptr<Kit_shape_instances>& instances);
    Kit_shape_instances_holder(const Kit_shape_instances_holder&) = delete;
    void operator=(const Kit_shape_instances_holder&) = delete;

    // Any thread.
    [[nodiscard]] auto evaluate(const Kit_parameter_values& values, const Kit_agent& agent = {}) -> std::shared_ptr<const Kit_shape_products>;

    // Main thread. The new ones have as many inputs: another interface is another definition. A call that runs ends on the
    // old ones, which this or a later swap, or the destructor, destroys.
    void swap(const std::shared_ptr<Kit_shape_instances>& instances);
    [[nodiscard]] auto get_instances() const -> std::shared_ptr<Kit_shape_instances>;

    // What the callers that keep a mesh by its values keep beside them: it is raised with a change of the shape, and is
    // of this session alone.
    [[nodiscard]] auto get_mesh_revision() const -> std::uint64_t;
    void set_mesh_revision(std::uint64_t revision); // main thread

private:
    class Entry
    {
    public:
        std::shared_ptr<Kit_shape_instances> instances;
        std::size_t                          call_count{0}; // evaluate() calls that run on them
    };

    mutable std::mutex                  m_mutex;
    std::vector<std::unique_ptr<Entry>> m_entries; // the last is the current one
    std::uint64_t                       m_mesh_revision{0};
};

} // namespace editor
