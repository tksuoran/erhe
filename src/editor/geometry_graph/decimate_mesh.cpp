#include "geometry_graph/decimate_mesh.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/nodes/selection_consumer_node.hpp"
#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::operation::Decimate_options;
using erhe::geometry::operation::Decimate_result;
using erhe::geometry::operation::Decimate_target;

auto check_decimate_options(const Decimate_options& options) -> std::string
{
    if (!((options.ratio > 0.0f) && (options.ratio <= 1.0f))) {
        return fmt::format("The ratio is {}; it takes more than 0 and at most 1", options.ratio);
    }
    if (!(std::isfinite(options.error) && (options.error >= 0.0f))) {
        return fmt::format("The error is {}; it takes 0 or more", options.error);
    }
    return {};
}

auto decimate_shown_mesh(const Geometry& source, const erhe::primitive::Normal_style normal_style, const Decimate_options& options, Geometry& destination) -> Decimate_outcome
{
    Decimate_outcome outcome;
    const bool keeps_all = (options.target == Decimate_target::ratio) && (options.ratio == 1.0f);
    if (keeps_all || (source.get_mesh().facets.nb() == 0)) {
        return outcome;
    }
    const std::shared_ptr<Geometry> shown = make_mesh_copy(source, "decimate source");
    std::vector<uint32_t> groups; // one per material slot
    if (source.get_mesh().facets.attributes().is_defined(c_kit_slot_attribute)) {
        read_kit_facet_slots(source.get_mesh(), groups);
    }
    Decimate_result report;
    try {
        keep_shown_normals(source, normal_style, *shown);
        process_for_graph(*shown);
        erhe::geometry::operation::decimate_by_simplification(*shown, destination, options, groups, &report);
    } catch (const erhe::geometry::Geogram_input_error& error) {
        report.refusal = error.what();
    }
    if (!report.refusal.empty()) {
        outcome.refusal = std::move(report.refusal);
        return outcome;
    }
    finish_operation_geometry(destination);
    if ((options.target == Decimate_target::ratio) && (report.triangle_count > (report.target_triangle_count + 2))) {
        outcome.warning = fmt::format("The ratio asks for {} triangles; the mesh keeps {}", report.target_triangle_count, report.triangle_count);
    }
    outcome.is_made = true;
    return outcome;
}

} // namespace editor
