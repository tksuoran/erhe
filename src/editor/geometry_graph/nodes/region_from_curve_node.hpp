#pragma once

#include "geometry_graph/nodes/curve_outline_node.hpp"

#include "erhe_math/curve_path.hpp"

#include <string>
#include <vector>

namespace editor {

// region_from_curve: the inside of the closed path of a scene curve (doc/editor/geometry_nodes.md "Regions").
class Region_from_curve_node : public Curve_outline_node
{
public:
    explicit Region_from_curve_node(App_context& context);

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void capture_evaluation_state(const Geometry_graph_node& live_node) override;
    void take_evaluation_state   (const Geometry_graph_node& from) override;
    [[nodiscard]] auto get_warnings          () const -> std::vector<std::string> override;
    [[nodiscard]] auto get_evaluation_problem() const -> std::string override;

private:
    void take_outline  (const erhe::scene::Curve& curve, std::span<const glm::vec3> points) override;
    void clear_outline () override;
    void append_outline(erhe::asset_store::Key_builder& builder) const override;
    [[nodiscard]] auto make_region(erhe::geometry::Region_2d& out_region) const -> std::string; // the refusal, else empty

    std::vector<erhe::math::Curve_span> m_spans;
    std::string                         m_edge_name;
    float                               m_chord_error{0.001f};
    std::string                         m_problem; // of the last evaluation
    std::string                         m_summary; // of the region it gave
};

}
