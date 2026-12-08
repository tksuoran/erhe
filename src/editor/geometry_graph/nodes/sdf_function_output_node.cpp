#include "geometry_graph/nodes/sdf_function_output_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "app_context.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"

#include "erhe_sdf/sdf_function.hpp"

#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <cfloat>

namespace editor {

namespace {

const ImVec4 c_warning_color{1.0f, 0.5f, 0.2f, 1.0f};

constexpr const char* c_wrong_dimension_text = "Input function needs a 3D function";

} // anonymous namespace

auto Sdf_function_output_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_function_output_node");
    return s_id;
}

auto Sdf_function_output_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<std::string> Sdf_function_output_node::name_property =
    erhe::property::Property<std::string>::register_member(
        "name", Sdf_function_output_node::property_owner_type(), &Sdf_function_output_node::m_name,
        erhe::property::Property_metadata{
            .default_value = std::string{"output"},
            .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui            = erhe::property::Property_ui{.group = "Parameters", .label = "Name"}
        },
        mark_node_dirty
    );

Sdf_function_output_node::Sdf_function_output_node(App_context& context)
    : Geometry_graph_node{"SDF Function Output"}
    , m_context          {context}
{
    make_input_pin(Geometry_pin_key::sdf_function, "function");
}

void Sdf_function_output_node::evaluate(Geometry_graph&)
{
    // Worker thread on a shadow clone; the tree is immutable, so the live node takes the pointer.
    pull_inputs();
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(0).get_sdf_function();
    m_wrong_dimension = function && (function->get_dimension() != 3);
    m_function        = m_wrong_dimension ? std::shared_ptr<const erhe::sdf::Sdf_function>{} : function;
}

void Sdf_function_output_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Sdf_function_output_node& shadow = static_cast<const Sdf_function_output_node&>(from);
    m_function        = shadow.m_function;
    m_wrong_dimension = shadow.m_wrong_dimension;
    publish();
}

void Sdf_function_output_node::publish()
{
    const std::shared_ptr<Graph_mesh> owning_graph_mesh = get_owning_graph_mesh();
    if (owning_graph_mesh && (m_context.app_message_bus != nullptr)) {
        owning_graph_mesh->set_sdf_function_output(*m_context.app_message_bus, get_id(), m_name, m_function);
    }
}

void Sdf_function_output_node::on_removed_from_graph()
{
    Geometry_graph_node::on_removed_from_graph();
    // Re-insertion (undo) marks the node dirty, which publishes again.
    m_function.reset();
    publish();
}

void Sdf_function_output_node::imgui()
{
    // Committed when the input defocuses, not on every keystroke.
    graph_line();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputText("##sdf_function_output_name", &m_name);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        mark_dirty();
    }
    if (m_wrong_dimension) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", c_wrong_dimension_text);
    }
}

auto Sdf_function_output_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (m_wrong_dimension) {
        warnings.emplace_back(c_wrong_dimension_text);
    }
    return warnings;
}

void Sdf_function_output_node::write_parameters(nlohmann::json& out) const
{
    out["name"] = m_name;
}

void Sdf_function_output_node::read_parameters(const nlohmann::json& in)
{
    m_name = in.value("name", m_name);
    mark_dirty();
}

}
