#include "geometry_graph/nodes/material_node.hpp"

#include <nlohmann/json.hpp>

namespace editor {

Material_node::Material_node(App_context& context)
    : Geometry_graph_node{"Material"}
    , m_material_parameter{context, "graph material node"}
{
    make_output_pin(Geometry_pin_key::material, "material");
}

void Material_node::prepare_for_evaluation()
{
    m_material_parameter.resolve(*this);
    m_captured_material = m_material_parameter.get_material();
}

void Material_node::capture_evaluation_state(const Geometry_graph_node& live_node)
{
    // Shadows must not resolve assets: copy the live node's capture.
    const Material_node* live = dynamic_cast<const Material_node*>(&live_node);
    if (live != nullptr) {
        m_captured_material = live->m_captured_material;
    }
}

void Material_node::evaluate(Geometry_graph&)
{
    set_output(0, Geometry_payload{.value = m_captured_material});
}

void Material_node::imgui()
{
    m_material_parameter.imgui(*this);
}

void Material_node::write_parameters(nlohmann::json& out) const
{
    m_material_parameter.write(out);
}

void Material_node::read_parameters(const nlohmann::json& in)
{
    m_material_parameter.read(in);
    mark_dirty();
}

}
