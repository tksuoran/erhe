#pragma once

#include "erhe_geometry/mesh_report.hpp"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace erhe::geometry { class Geometry; }

namespace editor {

// Why "require closed" refuses the mesh of the report; empty: it is closed.
[[nodiscard]] auto make_require_closed_problem(const erhe::geometry::Mesh_report& report) -> std::string;

// The mesh report of each payload geometry, made when first asked for (doc/editor/geometry_nodes.md "Mesh report").
// Used by the evaluation worker and by the main thread.
class Mesh_reports
{
public:
    [[nodiscard]] auto get(const std::shared_ptr<erhe::geometry::Geometry>& source) -> std::shared_ptr<const erhe::geometry::Mesh_report>;
    void remove_expired();

private:
    class Entry
    {
    public:
        std::weak_ptr<erhe::geometry::Geometry>            source;
        std::shared_ptr<const erhe::geometry::Mesh_report> report;
    };

    std::mutex                                                  m_mutex;
    erhe::geometry::Mesh_report_scratch                         m_scratch;
    std::unordered_map<const erhe::geometry::Geometry*, Entry>  m_entries;
};

} // namespace editor
