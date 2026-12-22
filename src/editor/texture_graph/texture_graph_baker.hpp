#pragma once

#include "texture_graph/block_family.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe::graph {
    class Node;
}
namespace erhe::graphics {
    class Texture;
}

enum class Graph_bake_format : unsigned int; // scene/generated/graph_bake_format.hpp

namespace editor {

class App_context;
class Bake_compression_report;
enum class Bake_frame_state : unsigned int;
class Bake_encode_jobs;
class Bake_gpu_timers;
class Bake_run;
class Graph_bake_store;
class Graph_texture;
class Scene_root;
class Shared_encode;
class Texture_graph_node;
class Texture_graph_textures;
class Texture_graph_window;
class Texture_renderer;
class Texture_target_pool;

enum class Missing_blocks : unsigned int;

enum class Texture_program_wake : unsigned int
{
    none          = 0,
    waiting_nodes = 1 // a program arrived: the nodes waiting for one render again
};

enum class Graph_residency : unsigned int
{
    released = 0, // holds its final bakes, and its intermediates only while a bake runs
    shown    = 1  // a Texture Graph window draws it: every node keeps its texture
};

// The GPU memory of one graph (MCP get_texture_graph_memory).
class Texture_graph_memory
{
public:
    std::shared_ptr<Graph_texture> graph_texture;
    Graph_residency                residency{Graph_residency::released};
    bool                           bake_pending{false};
    bool                           compressed{false}; // the materials sample compressed bakes
    std::size_t                    final_count{0};
    std::size_t                    final_bytes{0};
    std::size_t                    intermediate_count{0};
    std::size_t                    intermediate_bytes{0};
};

// Evaluates and bakes the texture graphs of every open scene (doc/editor/graph_texture.md "Baking").
class Texture_graph_baker
{
public:
    explicit Texture_graph_baker(App_context& app_context);
    ~Texture_graph_baker() noexcept;

    Texture_graph_baker(const Texture_graph_baker&) = delete;
    void operator=     (const Texture_graph_baker&) = delete;

    // Main thread, once per frame; records into the frame command buffer.
    void update();

    // Null only without a graphics device.
    [[nodiscard]] auto get_renderer() -> Texture_renderer*;

    // Main thread, after the bakes were submitted (doc/editor/graph_texture.md "Compressed bakes"); returns once the
    // graph's encode jobs are done. Sets report.error on failure.
    void compress_graph_texture(Graph_texture& graph_texture, Bake_compression_report& report);

    // The format of the bakes the materials sample, and what leaves the GPU with it (doc/editor/graph_texture.md
    // "Bake format"), follows what changed: served by a later update(), one graph each. Main thread.
    void request_format_update(const std::weak_ptr<Graph_texture>& graph_texture);
    // The change site of Scene_settings::graph_bake_format (Properties, MCP set_scene_settings).
    void on_bake_format_changed(const Scene_root& scene_root);
    // The change site of Scene_settings::graph_bake_block_family: each compressed graph is compressed in the new family.
    void on_bake_family_changed(Scene_root& scene_root);
    // The change site of Scene_settings::graph_bake_encoder: each compressed graph is compressed again with the new choice.
    void on_bake_encoder_changed(Scene_root& scene_root);
    // The change site of Scene_settings::graph_evaluation: the graphs with a node that follows it bake again.
    void on_graph_evaluation_changed(Scene_root& scene_root);
    // Whether the backend has a GPU block encoder; without one the CPU encodes under either choice.
    [[nodiscard]] auto has_gpu_block_encoder() const -> bool;
    [[nodiscard]] auto get_sampled_block_families() -> const Sampled_block_families&;
    // The family of the compressed bakes of the scene, or of the graph's scene; nullopt where the device samples none.
    [[nodiscard]] auto get_block_family(const Scene_root& scene_root) -> std::optional<Block_family>;
    [[nodiscard]] auto get_block_family(const Graph_texture& graph_texture) -> std::optional<Block_family>;
    // Items of the scene's editor asset were dropped: a graph whose only uncompressed bake was one of them bakes again.
    void on_stored_bakes_dropped(const Scene_root& scene_root);
    // Graphs whose bakes are being encoded, or wait until others are (doc/editor/graph_texture.md "Encode jobs"); a term of App_context::is_idle().
    [[nodiscard]] auto get_encode_graph_count() const -> std::size_t;
    // Appends the encode jobs of the graph, for a store of its bakes. Main thread.
    void collect_encode_jobs(const Graph_texture& graph_texture, std::vector<Shared_encode>& out) const;
    // Drops the encode jobs of the scene's graphs. Main thread.
    void on_close_scene(const Scene_root& scene_root);
    // Shutdown, before the executors are waited for: the jobs no worker has started never run.
    void stop_encode_jobs();
    // Graphs waiting for request_format_update(); a term of get_async_status.
    [[nodiscard]] auto get_format_update_count() const -> std::size_t;
    // Uploads the node's released uncompressed bakes; false when one is not stored any more. Main thread.
    [[nodiscard]] auto restore_uncompressed(Texture_graph_node& node) -> bool;

    // Whether a Graph_texture of an open scene has a bake pending (Graph_texture::has_pending_bake()).
    [[nodiscard]] auto has_pending_bakes() const -> bool;

    // The renderer's compile tasks whose programs are not installed yet; a term of get_async_status.
    [[nodiscard]] auto get_pending_program_count() const -> std::size_t;
    // Iteration zones whose run continued in the last rendered frame; a term of get_async_status.
    [[nodiscard]] auto get_iteration_run_count() const -> std::size_t;

    // Graphs no window shows whose bake the last rendered frame did not finish; a term of get_async_status.
    [[nodiscard]] auto get_bake_run_count() const -> std::size_t;

    // Main thread. The graph a window draws, or null when it draws none.
    void set_shown_graph(const Texture_graph_window& window, const std::shared_ptr<Graph_texture>& graph_texture);
    [[nodiscard]] auto get_residency(const Graph_texture& graph_texture) const -> Graph_residency;

    // Main thread. Keeps the textures node's composition samples rendered while a caller reads node back: called
    // again in each frame it waits, and dropped a few frames after the last call.
    void hold_for_readback(Texture_graph_node& node);

    // The bakes of the editor assets; never null.
    [[nodiscard]] auto get_bake_store() -> Graph_bake_store&;
    // Graphs whose bakes are being stored; a term of get_async_status.
    [[nodiscard]] auto get_bake_store_count() const -> std::size_t;

    // Every graph of an open scene and every other graph that holds intermediates.
    void get_memory(std::vector<Texture_graph_memory>& out) const;
    // The most intermediate bytes the released graphs held in one update since the editor started.
    [[nodiscard]] auto get_peak_released_bytes() const -> std::size_t;

private:
    class Shown_graph
    {
    public:
        const Texture_graph_window*  window{nullptr}; // identity only
        std::weak_ptr<Graph_texture> graph_texture;
    };
    class Readback_hold
    {
    public:
        std::weak_ptr<Graph_texture>     graph_texture;
        std::weak_ptr<erhe::graph::Node> node;
        int                              idle_updates{0};
    };

    // The order in which render_preview_resizes() spends its budget.
    enum class Preview_resize_order : unsigned int
    {
        hovered = 0,
        grow    = 1, // the most stretched first
        shrink  = 2
    };
    class Preview_resize
    {
    public:
        Texture_graph_node*  node{nullptr};
        Preview_resize_order order{Preview_resize_order::shrink};
        float                stretch{0.0f};
    };

    enum class Stored_bake_result : unsigned int
    {
        wait      = 0, // looked up in a later update: nothing renders yet
        none      = 1, // the graph bakes
        installed = 2  // at least one output node shows stored bakes
    };

    void evaluate_and_render(Graph_texture& graph_texture, Texture_program_wake wake);
    [[nodiscard]] auto is_held(const Graph_texture& graph_texture) const -> bool;
    // Every node a window shows whose picture changed renders its texture; true when one rendered. Collects the resizes.
    [[nodiscard]] auto render_shown_graph(Graph_texture& graph_texture, bool& out_baked) -> bool;
    enum class Node_render : unsigned int
    {
        products     = 0,
        preview_size = 1
    };
    void render_node(Texture_graph_node& node, Node_render what);
    // A few of the shown previews whose size alone changed, over all shown graphs.
    void render_preview_resizes();
    void release_finished_graphs();
    // One released graph bakes at a time (doc/editor/graph_texture.md "Bake schedule"), and the next one starts once
    // the former ones' uncompressed bakes have left the GPU, where their format lets them.
    [[nodiscard]] auto can_start_bake_run(const Graph_texture& graph_texture) const -> bool;
    void start_bake_run(const std::shared_ptr<Graph_texture>& graph_texture);
    // Once for each graph that waits for its turn.
    void request_waiting_programs(const Graph_texture& graph_texture);
    void end_bake_run();
    // Renders the next passes when the run is the graph's; true when its bakes are done.
    [[nodiscard]] auto update_bake_run(Graph_texture& graph_texture) -> bool;
    [[nodiscard]] auto get_unfinished_format_count() const -> std::size_t;
    // The frame's entry of a recorded bake profile.
    void record_frame();
    void update_bake_queue(Graph_texture& graph_texture);
    // Serves the oldest request whose graph has no bake pending.
    void update_formats();
    void update_format(const std::shared_ptr<Graph_texture>& graph_texture);
    [[nodiscard]] auto get_wanted_format(const Graph_texture& graph_texture) const -> Graph_bake_format;
    void compress_bakes(const std::shared_ptr<Graph_texture>& graph_texture, Missing_blocks missing_blocks, Bake_compression_report& report);
    void on_encode_finished(const std::weak_ptr<Graph_texture>& graph_texture);
    // Whether a format update of the graph may queue encode jobs now (the encode budget).
    [[nodiscard]] auto admit_encodes(const Graph_texture& graph_texture) const -> bool;
    // Requests the updates the encode budget held back, once there is room.
    void resume_held_format_updates();
    // Binds the uncompressed bakes where the compressed ones are of another family; false when one has to bake first.
    [[nodiscard]] auto leave_other_compression(Graph_texture& graph_texture, Block_family family) -> bool;
    // A setting the compressed versions of the scene's graphs are made with changed.
    void update_compressions(Scene_root& scene_root);
    void release_stored_bakes(Graph_texture& graph_texture);
    // Whether the graph's nodes may render in this update: its stored bakes were looked up.
    [[nodiscard]] auto take_stored_bakes(Graph_texture& graph_texture) -> Stored_bake_result;
    [[nodiscard]] auto measure(const std::shared_ptr<Graph_texture>& graph_texture) const -> Texture_graph_memory;

    App_context&                      m_app_context;
    std::unique_ptr<Texture_renderer> m_renderer;
    std::unique_ptr<Bake_encode_jobs> m_encode_jobs;
    std::unique_ptr<Graph_bake_store> m_bake_store; // after the jobs: its task may hold some
    std::optional<Sampled_block_families> m_sampled_block_families; // asked of the device once
    bool                              m_looked_up_stored_bakes{false}; // in this update: one graph per update reads them
    std::uint64_t                     m_woken_program_generation{0};
    std::size_t                       m_iteration_run_count{0};
    std::size_t                       m_bake_run_count{0};
    std::vector<Shown_graph>          m_shown_graphs;
    std::vector<Readback_hold>        m_readback_holds;
    std::vector<Preview_resize>       m_preview_resizes; // scratch of update()
    // The shown graphs that rendered since their intermediates were last released.
    std::vector<std::weak_ptr<Graph_texture>>     m_live_graphs;
    std::vector<const Graph_texture*>             m_running_graphs; // scratch of update(): released graphs that keep their intermediates
    std::vector<std::weak_ptr<Graph_texture>>     m_format_requests; // oldest first
    std::vector<std::weak_ptr<Graph_texture>>     m_held_format_requests; // until the encode budget has room
    std::vector<std::weak_ptr<Graph_texture>>     m_bake_queue;     // released graphs with a pending bake, oldest first
    std::size_t                                   m_peak_released_bytes{0};
    std::unique_ptr<Texture_target_pool>          m_target_pool;
    std::unique_ptr<Bake_run>                     m_bake_run;
    std::unique_ptr<Bake_gpu_timers>              m_gpu_timers; // while a bake profile is recorded
    std::optional<Bake_frame_state>               m_frame_state; // of the bake run's update in this frame
    bool                                          m_visited_bake_run_graph{false}; // in this update
    std::vector<std::weak_ptr<Graph_texture>>     m_program_requests; // queued graphs whose programs were requested
    std::weak_ptr<Graph_texture>                  m_interrupted_graph; // an edit ended its last bake early
};

} // namespace editor
