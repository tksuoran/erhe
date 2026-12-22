#include "geometry_graph/geometry_graph_residency.hpp"

#include "app_context.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "preview/preview_texture_pool.hpp"

#include <algorithm>

namespace editor {

Geometry_graph_residency::Geometry_graph_residency(App_context& context)
    : m_context{context}
{
}

void Geometry_graph_residency::set_shown_level(const Geometry_graph_window& window, const std::shared_ptr<Geometry_graph_level>& level)
{
    std::shared_ptr<Geometry_graph_level> left;
    for (const Shown_level& entry : m_shown_levels) {
        if (entry.window == &window) {
            left = entry.level;
        }
    }
    std::erase_if(m_shown_levels, [&window](const Shown_level& entry) -> bool { return entry.window == &window; });
    if (level) {
        m_shown_levels.push_back(Shown_level{.window = &window, .level = level});
        request_restore(*level->get_graph_mesh());
    }
    if (left) {
        if (!is_level_shown(*left)) {
            for (const std::shared_ptr<Geometry_graph_node>& node : left->nodes()) {
                node->note_preview_hidden();
            }
        }
        start_idle_count(left->get_graph_mesh());
    }
    m_context.preview_texture_pool->set_graph_state(
        Preview_texture_user::geometry_graph,
        m_shown_levels.empty() ? Preview_graph_state::hidden : Preview_graph_state::shown
    );
}

void Geometry_graph_residency::hold(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    if (!graph_mesh || is_shown(*graph_mesh)) {
        return;
    }
    Idle_graph* idle = find_idle(*graph_mesh);
    if (idle == nullptr) {
        m_idle_graphs.push_back(Idle_graph{.graph_mesh = graph_mesh});
        idle = &m_idle_graphs.back();
    }
    idle->frames_left = c_idle_frame_count;
    idle->held        = true;
    request_restore(*graph_mesh);
}

auto Geometry_graph_residency::is_shown(const Graph_mesh& graph_mesh) const -> bool
{
    return std::any_of(
        m_shown_levels.begin(), m_shown_levels.end(),
        [&graph_mesh](const Shown_level& entry) -> bool { return entry.level->get_graph_mesh().get() == &graph_mesh; }
    );
}

auto Geometry_graph_residency::is_level_shown(const Geometry_graph_level& level) const -> bool
{
    return std::any_of(
        m_shown_levels.begin(), m_shown_levels.end(),
        [&level](const Shown_level& entry) -> bool {
            return (entry.level->get_graph_mesh() == level.get_graph_mesh()) && (entry.level->get_group() == level.get_group());
        }
    );
}

auto Geometry_graph_residency::is_resident(const Graph_mesh& graph_mesh) const -> bool
{
    return is_shown(graph_mesh) || std::any_of(
        m_idle_graphs.begin(), m_idle_graphs.end(),
        [&graph_mesh](const Idle_graph& entry) -> bool { return entry.held && (entry.graph_mesh.lock().get() == &graph_mesh); }
    );
}

void Geometry_graph_residency::start_idle_count(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    if (is_shown(*graph_mesh)) {
        return;
    }
    Idle_graph* const idle = find_idle(*graph_mesh);
    if (idle != nullptr) {
        idle->frames_left = c_idle_frame_count;
        return;
    }
    m_idle_graphs.push_back(Idle_graph{.graph_mesh = graph_mesh, .frames_left = c_idle_frame_count});
}

void Geometry_graph_residency::restore_if_resident(Graph_mesh& graph_mesh)
{
    if (is_resident(graph_mesh)) {
        request_restore(graph_mesh);
    }
}

void Geometry_graph_residency::on_previews_enabled()
{
    for (const Shown_level& entry : m_shown_levels) {
        request_restore(*entry.level->get_graph_mesh());
    }
    for (const Idle_graph& entry : m_idle_graphs) {
        const std::shared_ptr<Graph_mesh> graph_mesh = entry.graph_mesh.lock();
        if (entry.held && graph_mesh) {
            request_restore(*graph_mesh);
        }
    }
}

void Geometry_graph_residency::update(const Graph_mesh* const evaluating)
{
    std::erase_if(
        m_idle_graphs,
        [this, evaluating](Idle_graph& entry) -> bool {
            const std::shared_ptr<Graph_mesh> graph_mesh = entry.graph_mesh.lock();
            if (!graph_mesh || is_shown(*graph_mesh)) {
                return true;
            }
            if ((graph_mesh.get() == evaluating) || (--entry.frames_left > 0)) {
                return false; // the run in flight brings payloads: finishing it restarts the count
            }
            graph_mesh->release_intermediates();
            return true;
        }
    );
}

auto Geometry_graph_residency::find_idle(const Graph_mesh& graph_mesh) -> Idle_graph*
{
    for (Idle_graph& entry : m_idle_graphs) {
        if (entry.graph_mesh.lock().get() == &graph_mesh) {
            return &entry;
        }
    }
    return nullptr;
}

void Geometry_graph_residency::request_restore(Graph_mesh& graph_mesh)
{
    const bool previews = (m_context.editor_settings != nullptr) && m_context.editor_settings->graph_node_previews.enabled;
    if (graph_mesh.is_missing_intermediates(previews ? Geometry_graph_previews::built : Geometry_graph_previews::off)) {
        graph_mesh.set_restore_requested(Restore_request::requested);
    }
}

} // namespace editor
