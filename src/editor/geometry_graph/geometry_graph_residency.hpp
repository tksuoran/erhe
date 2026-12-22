#pragma once

#include <memory>
#include <vector>

namespace editor {

class App_context;
class Geometry_graph_level;
class Geometry_graph_window;
class Graph_mesh;

// Which Graph_mesh graphs keep their previews and intermediate payloads
// (doc/editor/geometry_nodes.md "Residency"). Main thread.
class Geometry_graph_residency
{
public:
    explicit Geometry_graph_residency(App_context& context);

    // A window reports the level it draws when that changes; null when it draws none.
    void set_shown_level(const Geometry_graph_window& window, const std::shared_ptr<Geometry_graph_level>& level);

    // As shown, until no call has come for c_idle_frame_count frames (a reader outside the windows).
    void hold(const std::shared_ptr<Graph_mesh>& graph_mesh);

    // Shown by a window, or held.
    [[nodiscard]] auto is_resident(const Graph_mesh& graph_mesh) const -> bool;
    [[nodiscard]] auto is_shown   (const Graph_mesh& graph_mesh) const -> bool;
    [[nodiscard]] auto has_shown_graph() const -> bool { return !m_shown_levels.empty(); }

    // After a finished run, which left payloads: restarts the idle count of a graph that is not shown.
    void start_idle_count(const std::shared_ptr<Graph_mesh>& graph_mesh);

    // A resident graph whose nodes miss intermediates asks for a run that restores them.
    void restore_if_resident(Graph_mesh& graph_mesh);

    // The node previews were turned on: the resident graphs build theirs.
    void on_previews_enabled();

    // Once per frame: releases the graphs that became idle; `evaluating` is the graph of the run in flight.
    void update(const Graph_mesh* evaluating);

private:
    static constexpr int c_idle_frame_count = 60;

    class Shown_level
    {
    public:
        const Geometry_graph_window*          window{nullptr};
        std::shared_ptr<Geometry_graph_level> level;
    };
    // A graph that is not shown and still has intermediates.
    class Idle_graph
    {
    public:
        std::weak_ptr<Graph_mesh> graph_mesh;
        int                       frames_left{0};
        bool                      held{false};
    };

    [[nodiscard]] auto is_level_shown(const Geometry_graph_level& level) const -> bool;
    [[nodiscard]] auto find_idle(const Graph_mesh& graph_mesh) -> Idle_graph*;
    void request_restore(Graph_mesh& graph_mesh);

    App_context&             m_context;
    std::vector<Shown_level> m_shown_levels;
    std::vector<Idle_graph>  m_idle_graphs;
};

} // namespace editor
