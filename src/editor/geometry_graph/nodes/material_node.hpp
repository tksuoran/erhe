#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/material_reference_parameter.hpp"

namespace erhe::primitive { class Material; }

namespace editor {

class App_context;

// One material output; the material is picked as the output node's is.
class Material_node : public Geometry_graph_node
{
public:
    explicit Material_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void prepare_for_evaluation() override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;

private:
    Material_reference_parameter               m_material_parameter;
    // Captured on the main thread before the run; evaluate() may run on a worker.
    std::shared_ptr<erhe::primitive::Material> m_captured_material;
};

}
