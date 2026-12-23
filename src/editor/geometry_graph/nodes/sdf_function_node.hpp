#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_sdf/sdf_descriptor.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace editor {

// The geometry graph node of every erhe::sdf function descriptor (doc/editor/geometry_nodes.md "SDF").
class Sdf_function_node : public Geometry_graph_node
{
public:
    explicit Sdf_function_node(const erhe::sdf::Sdf_function_descriptor& descriptor);

    [[nodiscard]] static auto make_label(const erhe::sdf::Sdf_function_descriptor& descriptor) -> std::string;

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value> override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    void take_evaluation_state(const Geometry_graph_node& from) override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;

    // One owner subtype per descriptor, allocated by register_sdf_function_properties().
    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;

    [[nodiscard]] auto get_descriptor     () const -> const erhe::sdf::Sdf_function_descriptor&;
    [[nodiscard]] auto get_parameter_value(std::size_t index) const -> const erhe::sdf::Sdf_parameter_value&;
    void set_parameter_value(std::size_t index, const erhe::sdf::Sdf_parameter_value& value);

private:
    // D6: a function input whose link sources mix 2D and 3D (or whose any-dimension inputs together do), or carry a dimension it does not accept.
    class Dimension_problem
    {
    public:
        std::size_t input{0};
        bool        mixed{false};
    };

    // The input slot of the value pin of parameter `index`, or none for int / enum / bool.
    [[nodiscard]] auto get_value_pin_slot(std::size_t parameter_index) const -> std::optional<std::size_t>;
    // Read from the link sources, so a multi-link mix is seen whatever the link order.
    [[nodiscard]] auto find_dimension_problem() const -> std::optional<Dimension_problem>;

    // An input has a trusted band (a grid function below it) and the output's is used up.
    class Band_problem
    {
    public:
        float band{0.0f}; // the smallest trusted band of the inputs
    };

    [[nodiscard]] auto find_band_problem(
        std::span<const std::shared_ptr<const erhe::sdf::Sdf_function>> inputs,
        const erhe::sdf::Sdf_function&                                  output
    ) const -> std::optional<Band_problem>;

    const erhe::sdf::Sdf_function_descriptor& m_descriptor;
    erhe::sdf::Sdf_parameter_values           m_parameter_values;
    std::optional<Dimension_problem>          m_dimension_problem; // set by evaluate()
    std::optional<Band_problem>               m_band_problem;      // set by evaluate()
};

// Registers the descriptor parameters as properties, one owner subtype per descriptor; once, single-threaded.
void register_sdf_function_properties();

}
