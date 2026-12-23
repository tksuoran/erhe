#pragma once

#include "geometry_graph/geometry_graph_node.hpp"
#include "level/kit_shape.hpp"

#include <array>

namespace editor {

// What a run of a kit shape has beside its inputs (doc/editor/level_kit_graph_shapes.md "The graph of a shape").
// Kit_shape_instances sets it in the instance it runs; every other graph has the defaults.

// The agent a walkability check is asked for.
class Agent_node : public Geometry_graph_node
{
public:
    Agent_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;

    void set_agent(const Kit_agent& agent);

private:
    [[nodiscard]] auto get_values() const -> std::array<float, 6>; // by output slot

    Kit_agent m_agent;
};

// A count that the level of detail of the piece scales, by kit_detail_count(), and the factor itself.
class Detail_node : public Geometry_graph_node
{
public:
    Detail_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;

    void set_factor(float factor); // get_kit_detail_factor()

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;

    int   m_own       {8};
    int   m_least     {3};
    int   m_most      {16};
    int   m_dimensions{1};
    int   m_step      {1};
    float m_factor    {1.0f}; // of the run, no field
};

}
