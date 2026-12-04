#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/nodes/sdf_nodes.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"

#include "erhe_math/aabb.hpp"

#include <glm/glm.hpp>

namespace erhe::sdf { class Sdf_function; }

namespace editor {

// sdf_rasterize: an SDF function -> an sdf grid over a bounds box, and a
// clipped bool output (doc/editor/geometry_nodes.md "SDF").
class Sdf_rasterize_node : public Geometry_graph_node
{
public:
    Sdf_rasterize_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<float>     voxel_size_property;
    static const erhe::property::Property<bool>      auto_box_property;
    static const erhe::property::Property<glm::vec3> center_property;
    static const erhe::property::Property<glm::vec3> size_property;

private:
    using Plan = Sdf_box_plan;
    [[nodiscard]] auto make_plan(const erhe::sdf::Sdf_function* function) const -> Plan;

    Sdf_create_parameters m_create_parameters{};
    bool                  m_auto_box{true};
    glm::vec3             m_center  {0.0f};
    glm::vec3             m_size    {2.0f};
    Plan                  m_plan    {}; // of the last evaluate(), so the warnings walk no bounds per frame
};

}
