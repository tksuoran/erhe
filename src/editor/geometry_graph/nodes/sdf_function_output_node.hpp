#pragma once

#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_property/dependency_property.hpp"

#include <memory>
#include <string>
#include <vector>

namespace erhe::sdf { class Sdf_function; }

namespace editor {

class App_context;

// sdf_function_output: a sink that publishes its 3D input function under its name to the owning
// Graph_mesh, for the texture graph's sdf_render (doc/editor/geometry_nodes.md "SDF"). Built in every configuration.
class Sdf_function_output_node : public Geometry_graph_node
{
public:
    explicit Sdf_function_output_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto get_warnings() const -> std::vector<std::string> override;
    void on_removed_from_graph() override;
    // Main thread, when the run finishes: adopts the shadow's function and publishes it.
    void take_evaluation_state(const Geometry_graph_node& from) override;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;
    [[nodiscard]] auto get_property_owner_type() const -> erhe::property::Owner_type override;
    static const erhe::property::Property<std::string> name_property;

private:
    void publish();

    App_context&                                   m_context;
    std::string                                    m_name{"output"};
    std::shared_ptr<const erhe::sdf::Sdf_function> m_function;        // the published one; null when the input is none or 2D
    bool                                           m_wrong_dimension{false};
};

}
