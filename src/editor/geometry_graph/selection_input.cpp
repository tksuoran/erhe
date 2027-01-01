#include "geometry_graph/selection_input.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_payload.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>

#include <cstddef>

namespace editor {

namespace {

constexpr std::size_t c_shown_rule_length = 60;

} // anonymous namespace

auto check_selection_input(const erhe::graph::Pin& pin) -> std::string
{
    for (const erhe::graph::Link* const link : pin.get_links()) {
        const erhe::graph::Pin&    source_pin = *link->get_source();
        const Geometry_graph_node& source     = static_cast<const Geometry_graph_node&>(*source_pin.get_owner_node());
        if (!source.get_output(source_pin.get_slot()).get_selection()) {
            return fmt::format("The input {} is linked to {}, which gives no selection", pin.get_name(), source.get_name());
        }
    }
    return {};
}

auto describe_selection_input(const Geometry_payload& selection) -> std::string
{
    const erhe::geometry::Selection_rule_ptr rule = selection.get_selection();
    return rule ? erhe::geometry::describe_selection_rule(*rule, c_shown_rule_length) : std::string{"none"};
}

auto Taken_elements::get_count() const -> std::size_t
{
    return (form == erhe::geometry::Selection_form::facets) ? facets.size() : edges.size();
}

auto take_selected_elements(
    const Geometry_payload&              selection,
    const erhe::geometry::Geometry&      geometry,
    const erhe::geometry::Selection_form form,
    std::vector<std::string>&            out_warnings
) -> Taken_elements
{
    const erhe::geometry::Selection_rule_ptr selected = selection.get_selection();
    const erhe::geometry::Selection_rule_ptr rule     = selected ? selected : erhe::geometry::select_all();
    const bool                               is_facet = form == erhe::geometry::Selection_form::facets;
    erhe::geometry::Selection_scratch        scratch;
    std::vector<std::string>                 missing_tags;
    Taken_elements                           taken{.form = form, .facets = {}, .edges = {}};
    if (is_facet) {
        erhe::geometry::evaluate_facets(*rule, geometry, scratch, taken.facets, missing_tags);
        taken.total_count = scratch.facet_normals.size();
    } else {
        erhe::geometry::evaluate_edges(*rule, geometry, scratch, taken.edges, missing_tags);
        taken.total_count = scratch.edges.size();
    }
    if (geometry.get_mesh().facets.nb() == 0) {
        return taken; // nothing to take is no fault of the selection
    }
    for (const std::string& tag : missing_tags) {
        out_warnings.push_back(fmt::format("No face has the tag '{}'", tag));
    }
    if (taken.is_empty()) {
        out_warnings.push_back(fmt::format("The selection takes no {} of the mesh", is_facet ? "face" : "edge"));
    }
    return taken;
}

} // namespace editor
