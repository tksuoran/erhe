#pragma once

#include "texture_graph/texture_renderer.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace erhe::graph {
    class Node;
}

namespace editor {

class App_context;
class Bake_gpu_timers;
class Graph_texture;
class Texture_graph_node;
class Texture_target_pool;

// What ended the passes of a frame.
enum class Bake_run_stop : unsigned int
{
    complete = 0,
    budget   = 1, // the frame has its texels, or an iteration run goes on
    programs = 2,
    memory   = 3
};

enum class Bake_pace : unsigned int
{
    spread = 0, // as many texels per frame as one large target has, and waits for memory
    whole  = 1  // everything the ready programs allow: an edit restarted the bake before it was done
};

// The bake of one graph no window shows (doc/editor/graph_texture.md "Bake schedule"): its passes in the order with the
// lowest peak of memory, over as many frames as they take. Main thread. An evaluation of the graph ends its validity.
class Bake_run
{
public:
    // The graph is evaluated. held_nodes: the nodes an MCP readback composes, whose sampled textures stay until it is done.
    Bake_run(const std::shared_ptr<Graph_texture>& graph_texture, std::vector<std::shared_ptr<erhe::graph::Node>>&& held_nodes, const Texture_renderer& renderer);
    ~Bake_run() noexcept;

    Bake_run(const Bake_run&)        = delete;
    void operator=(const Bake_run&) = delete;

    // Renders the next passes into the frame command buffer. gpu_timers: null when no profile is recorded.
    auto update(App_context& context, Texture_renderer& renderer, Texture_target_pool& pool, Bake_pace pace, Bake_gpu_timers* gpu_timers) -> Bake_run_stop;
    // The passes the last update() rendered; a part of an iteration run counts.
    [[nodiscard]] auto get_updated_pass_count() const -> std::size_t;

    // Every pass is done; the textures of the held nodes are still there.
    [[nodiscard]] auto is_complete() const -> bool;
    [[nodiscard]] auto holds(const erhe::graph::Node* node) const -> bool;
    [[nodiscard]] auto has_outputs() const -> bool;
    [[nodiscard]] auto get_graph_texture() const -> std::shared_ptr<Graph_texture>;

    // Gives every target back. An incomplete run asks its output nodes to bake again.
    void finish(Texture_target_pool& pool);

private:
    class Pass
    {
    public:
        Texture_graph_node*               node {nullptr};
        std::size_t                       index{0}; // of the node's bake passes
        std::vector<std::size_t>          reads;
        std::vector<std::size_t>          writes;
        std::vector<Texture_target_shape> shapes; // the targets it takes
        std::uint64_t                     texels{0};
    };
    class Resource
    {
    public:
        Texture_graph_node* node        {nullptr}; // null for a final bake
        std::size_t         byte_count  {0};
        std::size_t         reader_count{0}; // unfinished passes
        bool                keep        {false};
        bool                written     {false};
    };
    class Output
    {
    public:
        Texture_graph_node* node             {nullptr};
        std::size_t         unfinished_passes{0};
    };
    class Builder;

    // Room for the pass's targets under the planned peak; false while textures in flight take it.
    [[nodiscard]] auto reserve(const Pass& pass, Texture_target_pool& pool, Bake_pace pace) const -> bool;
    void finish_pass(const Pass& pass, Texture_target_pool& pool);

    std::weak_ptr<Graph_texture>                    m_graph_texture;
    std::vector<std::shared_ptr<erhe::graph::Node>> m_held_nodes;
    std::vector<Pass>                               m_passes; // in the order of the schedule
    std::vector<Resource>                           m_resources;
    std::vector<Output>                             m_outputs;
    std::size_t                                     m_next           {0};
    std::size_t                                     m_peak_byte_count{0};
    std::size_t                                     m_updated_pass_count{0};
    bool                                            m_requested_programs{false};
    bool                                            m_pass_continues    {false}; // an iteration run spans frames
};

// Requests the programs of the graph's pending bakes: their compiles need no render targets, so they run while other
// graphs bake. The graph is evaluated.
void request_bake_programs(const Graph_texture& graph_texture, Texture_renderer& renderer);
// Appends the sources of every program a bake of the graph's outputs uses, baked or not. The graph is evaluated.
void collect_bake_programs(const Graph_texture& graph_texture, Texture_renderer& renderer, std::vector<erhe::graphics::Portable_program_source>& out);

} // namespace editor
