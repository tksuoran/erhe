#include "geometry_graph/nodes/boolean_node.hpp"

#include "editor_log.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/csg/difference.hpp"
#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/csg/union.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <exception>

namespace editor {

namespace {
constexpr erhe::property::Enum_entry c_boolean_operation_entries[] = {
    {"Union",        static_cast<int32_t>(Boolean_node::Boolean_operation::union_operation)},
    {"Intersection", static_cast<int32_t>(Boolean_node::Boolean_operation::intersection)},
    {"Difference",   static_cast<int32_t>(Boolean_node::Boolean_operation::difference)},
};
const erhe::property::Enum_info c_boolean_operation_enum_info{"Boolean_operation", c_boolean_operation_entries};
} // anonymous namespace

auto Boolean_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Boolean_node");
    return s_id;
}

auto Boolean_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<Boolean_node::Boolean_operation> Boolean_node::operation_property =
    erhe::property::Property<Boolean_node::Boolean_operation>::register_member(
        "operation", Boolean_node::property_owner_type(),
        c_boolean_operation_enum_info, &Boolean_node::m_operation,
        erhe::property::Property_metadata{
            .flags  = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui     = erhe::property::Property_ui{.group = "Parameters", .label = "Operation"}
        },
        mark_node_dirty
    );

Boolean_node::Boolean_node()
    : Geometry_graph_node{"Mesh Boolean"}
{
    make_input_pin(Geometry_pin_key::geometry, "A");
    make_input_pin(Geometry_pin_key::geometry, "B");
    make_output_pin(Geometry_pin_key::geometry, "out");
}

void Boolean_node::evaluate(Geometry_graph& graph)
{
    pull_inputs();
    m_problem.clear();
    const std::shared_ptr<erhe::geometry::Geometry> lhs = get_input(0).get_geometry();
    const std::shared_ptr<erhe::geometry::Geometry> rhs = get_input(1).get_geometry();
    if (!lhs || !rhs) {
        // Pass through whichever side is connected so partial graphs stay visible
        set_output(0, lhs ? get_input(0) : get_input(1));
        return;
    }

    std::shared_ptr<erhe::geometry::Geometry> destination = std::make_shared<erhe::geometry::Geometry>("boolean");
    try {
        run(*lhs, *rhs, *destination, graph.get_boolean_mode());
    } catch (const erhe::geometry::Geogram_input_error& error) {
        log_graph_editor->warn("{} node: {}", get_name(), error.what());
        m_problem = error.what();
        set_output(0, Geometry_payload{});
        return;
    } catch (const std::exception& exception) { // Geogram's, for bodies that it cannot cut
        log_graph_editor->warn("{} node: {}", get_name(), exception.what());
        m_problem = "the two bodies cannot be cut or joined as they lie; move one a little";
        set_output(0, Geometry_payload{});
        return;
    }
    process_for_graph(*destination.get());
    set_output(0, Geometry_payload{.value = destination});
}

void Boolean_node::run(const erhe::geometry::Geometry& lhs, const erhe::geometry::Geometry& rhs, erhe::geometry::Geometry& destination, const erhe::geometry::operation::Boolean_mode mode) const
{
    switch (m_operation) {
        case Boolean_operation::union_operation: erhe::geometry::operation::union_      (lhs, rhs, destination, mode); break;
        case Boolean_operation::intersection:    erhe::geometry::operation::intersection(lhs, rhs, destination, mode); break;
        case Boolean_operation::difference:      erhe::geometry::operation::difference  (lhs, rhs, destination, mode); break;
    }
}

auto Boolean_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Boolean_node::take_evaluation_state(const Geometry_graph_node& from)
{
    m_problem = static_cast<const Boolean_node&>(from).m_problem;
}

auto Boolean_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (!m_problem.empty()) {
        warnings.push_back(m_problem);
    }
    return warnings;
}

void Boolean_node::imgui()
{
    const char* operation_names[] = { "Union", "Intersection", "Difference" };
    int operation = static_cast<int>(m_operation);
    graph_parameter_row("Operation");
    if (imgui_enum_combo("operation", operation, operation_names, IM_ARRAYSIZE(operation_names), content_scale())) {
        m_operation = static_cast<Boolean_operation>(operation);
        mark_dirty();
    }

    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
    graph_show_warnings(*this);
}

void Boolean_node::write_parameters(nlohmann::json& out) const
{
    out["operation"] = static_cast<int>(m_operation);
}

void Boolean_node::read_parameters(const nlohmann::json& in)
{
    m_operation = static_cast<Boolean_operation>(read_json_number(in, "operation", static_cast<int>(m_operation)));
    mark_dirty();
}

}
