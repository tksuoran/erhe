#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <glm/glm.hpp>

namespace editor {

// A mat4 from an origin and axes, by the frame makers of the level kit (level/kit_frame.hpp).
class Frame_node : public Geometry_graph_node
{
public:
    // Saved by index: append only.
    enum class Frame_form : int {
        identity = 0,
        turned   = 1, // make_kit_frame_turned(): direction
        leaning  = 2, // make_kit_frame_leaning(): lean x, lean z
        sloping  = 3, // make_kit_frame_sloping(): slope
        rising   = 4, // make_kit_frame_rising(): rise
        along    = 5, // make_kit_frame_along(): direction
        beam     = 6  // make_kit_frame_beam(): direction
    };

    Frame_node();

    [[nodiscard]] auto get_form() const -> Frame_form { return m_form; }

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<Frame_form> form_property;
    static const erhe::property::Property<glm::vec3>  origin_property;
    static const erhe::property::Property<glm::vec3>  direction_property;
    static const erhe::property::Property<float>      lean_x_property;
    static const erhe::property::Property<float>      lean_z_property;
    static const erhe::property::Property<float>      slope_property;
    static const erhe::property::Property<float>      rise_property;

private:
    Frame_form m_form     {Frame_form::identity};
    glm::vec3  m_origin   {0.0f, 0.0f, 0.0f};
    glm::vec3  m_direction{1.0f, 0.0f, 0.0f};
    float      m_lean_x   {0.0f};
    float      m_lean_z   {0.0f};
    float      m_slope    {0.0f};
    float      m_rise     {0.0f};
};

}
