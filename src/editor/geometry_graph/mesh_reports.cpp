#include "geometry_graph/mesh_reports.hpp"

#include <fmt/format.h>

namespace editor {

auto make_require_closed_problem(const erhe::geometry::Mesh_report& report) -> std::string
{
    if (report.closed) {
        return {};
    }
    if (report.facet_count == 0) {
        return "not closed: the mesh has no faces";
    }
    std::string problem = fmt::format(
        "not closed: {} boundary edges, {} non-manifold edges", report.boundary_edge_count, report.non_manifold_edge_count
    );
    if (report.inconsistent_edge_count > 0) {
        problem += fmt::format(", {} inconsistently oriented edges", report.inconsistent_edge_count);
    }
    return problem;
}

auto Mesh_reports::get(const std::shared_ptr<erhe::geometry::Geometry>& source) -> std::shared_ptr<const erhe::geometry::Mesh_report>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    Entry& entry = m_entries[source.get()];
    if (!entry.report || (entry.source.lock() != source)) { // another geometry had this address
        const std::shared_ptr<erhe::geometry::Mesh_report> report = std::make_shared<erhe::geometry::Mesh_report>();
        erhe::geometry::compute_mesh_report(*source, m_scratch, *report);
        entry = Entry{.source = source, .report = report};
    }
    return entry.report;
}

void Mesh_reports::remove_expired()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    std::erase_if(
        m_entries,
        [](const std::pair<const erhe::geometry::Geometry* const, Entry>& entry) -> bool {
            return entry.second.source.expired();
        }
    );
}

} // namespace editor
