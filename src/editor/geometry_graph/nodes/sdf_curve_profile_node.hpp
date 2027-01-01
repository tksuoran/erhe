#pragma once

#include "geometry_graph/nodes/curve_outline_node.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace erhe::sdf { class Sdf_function_descriptor; }

namespace editor {

// sdf2d_from_curve: the closed path of a scene curve as a 2D profile (doc/editor/geometry_nodes.md "SDF").
class Sdf_curve_profile_node : public Curve_outline_node
{
public:
    explicit Sdf_curve_profile_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;

private:
    void take_outline  (const erhe::scene::Curve& curve, std::span<const glm::vec3> points) override;
    void clear_outline () override;
    void append_outline(erhe::asset_store::Key_builder& builder) const override;

    const erhe::sdf::Sdf_function_descriptor* m_descriptor;
    std::vector<glm::vec2>                    m_polyline;
};

}
