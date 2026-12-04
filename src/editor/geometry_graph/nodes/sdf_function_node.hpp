#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"

#include <cstddef>
#include <optional>

namespace editor {

// One geometry graph node class for every erhe::sdf function descriptor
// (doc/editor/geometry_nodes.md "SDF"). Pins: the descriptor's function
// inputs, then one value input pin per float / vec3 parameter; one
// sdf_function output. The factory type name is the descriptor name.
class Sdf_function_node : public Geometry_graph_node
{
public:
    explicit Sdf_function_node(const erhe::sdf::Sdf_function_descriptor& descriptor);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    // One owner subtype per descriptor, allocated by register_sdf_function_properties().
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

    [[nodiscard]] auto get_descriptor     () const -> const erhe::sdf::Sdf_function_descriptor&;
    [[nodiscard]] auto get_parameter_value(std::size_t index) const -> const erhe::sdf::Sdf_parameter_value&;
    void set_parameter_value(std::size_t index, const erhe::sdf::Sdf_parameter_value& value);

private:
    // The input slot of the value pin of parameter `index`, or none for int / enum / bool.
    [[nodiscard]] auto get_value_pin_slot(std::size_t parameter_index) const -> std::optional<std::size_t>;
    // The index of the first function input that carries a function of a dimension it does not accept.
    [[nodiscard]] auto find_wrong_dimension_input() const -> std::optional<std::size_t>;

    const erhe::sdf::Sdf_function_descriptor& m_descriptor;
    erhe::sdf::Sdf_parameter_values           m_parameter_values;
};

// Registers the descriptor parameters as dependency properties, one owner
// subtype per descriptor. Call once from run_editor() while single-threaded,
// as register_texture_graph_properties(). Idempotent.
void register_sdf_function_properties();

}
