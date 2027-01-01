#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_timing.hpp"
#include "editor_log.hpp"

#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>

namespace editor {

auto Geometry_graph::are_keys_compatible(const std::size_t source_key, const std::size_t sink_key) const -> bool
{
    return are_geometry_pin_keys_compatible(source_key, sink_key);
}

void Geometry_graph::mark_dirty()
{
    m_dirty = true;
}

auto Geometry_graph::consume_forced_full() -> bool
{
    const bool forced_full = m_dirty;
    m_dirty = false;
    return forced_full;
}

auto Geometry_graph::is_forced_full() const -> bool
{
    return m_dirty;
}

auto Geometry_graph::is_evaluation_needed() const -> bool
{
    if (m_dirty) {
        return true;
    }
    for (erhe::graph::Node* node : m_nodes) {
        const Geometry_graph_node* geometry_graph_node = dynamic_cast<const Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && geometry_graph_node->is_dirty()) {
            return true;
        }
    }
    return false;
}

void Geometry_graph::set_display_node_id(const std::size_t id)
{
    if (m_display_node_id == id) {
        return;
    }
    m_display_node_id = id;
    mark_scene_output_nodes_dirty();
}

void Geometry_graph::set_ghost_node_id(const std::size_t id)
{
    if (m_ghost_node_id == id) {
        return;
    }
    m_ghost_node_id = id;
    mark_scene_output_nodes_dirty();
}

auto Geometry_graph::get_display_node_id() const -> std::size_t
{
    return m_display_node_id;
}

auto Geometry_graph::get_ghost_node_id() const -> std::size_t
{
    return m_ghost_node_id;
}

void Geometry_graph::copy_display_designation_from(const Geometry_graph& source)
{
    m_display_node_id = source.m_display_node_id;
    m_ghost_node_id   = source.m_ghost_node_id;
}

void Geometry_graph::handle_designated_node_removed(const std::size_t id)
{
    if ((id != 0) && ((id == m_display_node_id) || (id == m_ghost_node_id))) {
        mark_scene_output_nodes_dirty();
    }
}

auto Geometry_graph::find_node_by_log_id(const std::size_t id) const -> Geometry_graph_node*
{
    if (id == 0) {
        return nullptr;
    }
    for (erhe::graph::Node* node : m_nodes) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && (geometry_graph_node->get_log_id() == id)) {
            return geometry_graph_node;
        }
    }
    return nullptr;
}

void Geometry_graph::set_preview_mesh_memory(erhe::scene_renderer::Mesh_memory* mesh_memory)
{
    m_preview_mesh_memory = mesh_memory;
}

auto Geometry_graph::get_preview_mesh_memory() const -> erhe::scene_renderer::Mesh_memory*
{
    return m_preview_mesh_memory;
}

void Geometry_graph::set_render_geometries(Render_geometries* const render_geometries)
{
    m_render_geometries = render_geometries;
}

auto Geometry_graph::get_render_geometries() const -> Render_geometries*
{
    return m_render_geometries;
}

void Geometry_graph::set_mesh_reports(Mesh_reports* const mesh_reports)
{
    m_mesh_reports = mesh_reports;
}

auto Geometry_graph::get_mesh_reports() const -> Mesh_reports*
{
    return (m_mesh_reports != nullptr) ? m_mesh_reports : &m_own_mesh_reports;
}

void Geometry_graph::set_sdf_raymarch_renderer(Sdf_raymarch_renderer* renderer)
{
    m_sdf_raymarch_renderer = renderer;
}

auto Geometry_graph::get_sdf_raymarch_renderer() const -> Sdf_raymarch_renderer*
{
    return m_sdf_raymarch_renderer;
}

void Geometry_graph::mark_scene_output_nodes_dirty()
{
    for (erhe::graph::Node* node : m_nodes) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && geometry_graph_node->is_scene_output()) {
            geometry_graph_node->mark_dirty();
        }
    }
}

void Geometry_graph::set_evaluation_scope(const Evaluation_scope scope)
{
    m_scope = scope;
}

void Geometry_graph::debug_fail_at_node(const std::size_t log_id)
{
    m_debug_failing_node_id = log_id;
}

auto Geometry_graph::get_evaluation_scope() const -> Evaluation_scope
{
    return m_scope;
}

void Geometry_graph::plan_evaluation()
{
    // The nodes are in topological order: a mark set on a sink is seen when its turn comes.
    for (erhe::graph::Node* node : m_nodes) {
        Geometry_graph_node* const geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if (geometry_graph_node == nullptr) {
            continue;
        }
        if (m_dirty) {
            geometry_graph_node->mark_all_dirty();
        }
        // A group asks for its outputs by a mark of its own (Group_node::evaluate()).
        geometry_graph_node->set_restoring(
            !geometry_graph_node->is_dirty() &&
            (
                geometry_graph_node->is_restoring() ||
                (
                    (m_scope == Evaluation_scope::missing) &&
                    (geometry_graph_node->has_released_output() || geometry_graph_node->has_released_inner())
                )
            )
        );
        if (!geometry_graph_node->is_dirty()) {
            continue;
        }
        for (erhe::graph::Pin& pin : geometry_graph_node->get_output_pins()) {
            for (erhe::graph::Link* link : pin.get_links()) {
                Geometry_graph_node* const sink_node = dynamic_cast<Geometry_graph_node*>(link->get_sink()->get_owner_node());
                if (sink_node != nullptr) {
                    sink_node->mark_dirty();
                }
            }
        }
    }

    // The scene outputs read the display / ghost nodes without a link.
    Geometry_graph_node* const designated_nodes[] = { find_node_by_log_id(m_display_node_id), find_node_by_log_id(m_ghost_node_id) };
    bool scene_output_runs = false;
    for (erhe::graph::Node* node : m_nodes) {
        const Geometry_graph_node* const geometry_graph_node = dynamic_cast<const Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && geometry_graph_node->is_scene_output() && geometry_graph_node->is_dirty()) {
            scene_output_runs = true;
        }
    }
    for (const Geometry_graph_node* const designated_node : designated_nodes) {
        if ((designated_node != nullptr) && designated_node->is_dirty()) {
            mark_scene_output_nodes_dirty(); // a re-evaluated designated node re-bakes the outputs
            scene_output_runs = true;
        }
    }
    if (scene_output_runs) {
        for (Geometry_graph_node* const designated_node : designated_nodes) {
            if ((designated_node != nullptr) && !designated_node->is_dirty() && designated_node->has_released_output()) {
                designated_node->set_restoring(true);
            }
        }
    }

    for (std::size_t i = m_nodes.size(); i > 0; --i) {
        Geometry_graph_node* const geometry_graph_node = dynamic_cast<Geometry_graph_node*>(m_nodes[i - 1]);
        if ((geometry_graph_node == nullptr) || (!geometry_graph_node->is_dirty() && !geometry_graph_node->is_restoring())) {
            continue;
        }
        for (const erhe::graph::Pin& pin : geometry_graph_node->get_input_pins()) {
            for (const erhe::graph::Link* link : pin.get_links()) {
                Geometry_graph_node* const source_node = dynamic_cast<Geometry_graph_node*>(link->get_source()->get_owner_node());
                if ((source_node != nullptr) && !source_node->is_dirty() && source_node->has_released_output()) {
                    source_node->set_restoring(true);
                }
            }
        }
    }
}

void Geometry_graph::evaluate_if_dirty()
{
    if (!is_evaluation_needed() && (m_scope == Evaluation_scope::edits)) {
        return;
    }
    evaluate();
}

void Geometry_graph::set_outer_boolean_mode(const erhe::geometry::operation::Boolean_mode mode)
{
    m_outer_boolean_mode = mode;
    m_boolean_mode       = mode;
}

auto Geometry_graph::get_boolean_mode() const -> erhe::geometry::operation::Boolean_mode
{
    return m_boolean_mode;
}

void Geometry_graph::evaluate()
{
    // A node that follows can select the new facets of an operation by their tag, also of a mesh that came without tags.
    const erhe::geometry::operation::Tag_new_facets_scope tag_new_facets_scope;
    m_boolean_mode = m_outer_boolean_mode;
    for (erhe::graph::Node* const node : m_nodes) {
        const Geometry_graph_node* const geometry_graph_node = dynamic_cast<const Geometry_graph_node*>(node);
        if ((geometry_graph_node != nullptr) && geometry_graph_node->needs_repeatable_meshes()) {
            m_boolean_mode = erhe::geometry::operation::Boolean_mode::repeatable;
        }
    }
    m_own_mesh_reports.remove_expired();
    sort();
    plan_evaluation();
    // The phases are recorded only when the trace line that lists them is written.
    const bool          is_traced = log_graph_editor->should_log(spdlog::level::trace);
    Run_phase_collector phase_collector{is_traced ? Phase_collection::on : Phase_collection::off};

    // Phase 1: every node except the scene outputs, in topological order.
    // The scene outputs are deferred to phase 2 because the display / ghost
    // designation lets them read ANOTHER node's cached output payload, and
    // that node may be an unconnected subtree the topological sort placed
    // after them (sort() only constrains linked nodes).
    for (erhe::graph::Node* node : m_nodes) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if (geometry_graph_node == nullptr) {
            continue;
        }
        if (geometry_graph_node->is_scene_output()) {
            continue; // phase 2
        }
        const bool evaluates = geometry_graph_node->is_dirty() || geometry_graph_node->is_restoring();
        Node_timer timer;
        if (evaluates) {
            if (is_traced) {
                log_graph_editor->trace(
                    "Geometry_graph: {} node '{}' {}",
                    geometry_graph_node->is_dirty() ? "evaluating" : "restoring", geometry_graph_node->get_name(), geometry_graph_node->get_log_id()
                );
            }
            if ((m_debug_failing_node_id != 0) && (geometry_graph_node->get_log_id() == m_debug_failing_node_id)) {
                throw std::runtime_error{"debug_fail_geometry_graph_node"};
            }
            const std::chrono::steady_clock::time_point evaluate_begin = std::chrono::steady_clock::now();
            geometry_graph_node->evaluate(*this);
            geometry_graph_node->find_mesh_problem();
            geometry_graph_node->set_evaluate_ms(Node_timer::milliseconds_since(evaluate_begin));
            geometry_graph_node->mark_evaluated();
            geometry_graph_node->clear_dirty();
            geometry_graph_node->set_restoring(false);
        } else if (m_scope == Evaluation_scope::edits) {
            continue; // a clean node keeps its cached output payloads
        } else if (geometry_graph_node->has_released_input()) {
            geometry_graph_node->pull_inputs();
        }
        if (m_preview_mesh_memory == nullptr) {
            if (evaluates) {
                geometry_graph_node->mark_preview_missing();
            }
        } else if (evaluates || geometry_graph_node->is_preview_missing()) {
            const std::chrono::steady_clock::time_point preview_begin = std::chrono::steady_clock::now();
            geometry_graph_node->build_preview_primitive(*m_preview_mesh_memory, *m_render_geometries, m_sdf_raymarch_renderer);
            geometry_graph_node->set_preview_ms(Node_timer::milliseconds_since(preview_begin));
        }
        if (evaluates && is_traced) {
            const std::optional<double>& preview_ms = geometry_graph_node->get_preview_ms();
            log_graph_editor->trace(
                "Geometry_graph: timed node '{}' {}: evaluate={:.3f} ms preview={} ms phases (ms):{}",
                geometry_graph_node->get_name(), geometry_graph_node->get_log_id(), geometry_graph_node->get_evaluate_ms().value_or(0.0),
                preview_ms.has_value() ? fmt::format("{:.3f}", preview_ms.value()) : std::string{"-"}, timer.format_phases()
            );
        }
        phase_collector.end_node();
    }

    // Phase 2: scene-output nodes. Every phase-1 payload is final now, so a
    // display / ghost designation resolves to fresh data; a re-evaluated
    // designated node forces a re-bake even when the output's wired input
    // did not change (plan_evaluation()).
    for (erhe::graph::Node* node : m_nodes) {
        Geometry_graph_node* geometry_graph_node = dynamic_cast<Geometry_graph_node*>(node);
        if ((geometry_graph_node == nullptr) || !geometry_graph_node->is_scene_output()) {
            continue;
        }
        if (!geometry_graph_node->is_dirty()) {
            if ((m_scope == Evaluation_scope::missing) && geometry_graph_node->has_released_input()) {
                geometry_graph_node->pull_inputs();
            }
            continue;
        }
        log_graph_editor->trace("Geometry_graph: evaluating node '{}' {}", geometry_graph_node->get_name(), geometry_graph_node->get_log_id());
        Node_timer timer;
        const std::chrono::steady_clock::time_point evaluate_begin = std::chrono::steady_clock::now();
        geometry_graph_node->evaluate(*this);
        geometry_graph_node->set_evaluate_ms(Node_timer::milliseconds_since(evaluate_begin));
        geometry_graph_node->mark_evaluated();
        geometry_graph_node->clear_dirty();
        log_graph_editor->trace(
            "Geometry_graph: timed node '{}' {}: evaluate={:.3f} ms phases (ms):{}",
            geometry_graph_node->get_name(), geometry_graph_node->get_log_id(), geometry_graph_node->get_evaluate_ms().value_or(0.0), timer.format_phases()
        );
        phase_collector.end_node();
    }

    m_dirty = false;
}

}
