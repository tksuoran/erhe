#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"
#include "level/kit_part_blocks.hpp"

#include <string>

namespace editor {

// The extrusion building block of the level kit as a part: add_extrusion(), an outline moved along an axis of its frame, or
// brought to a point.
class Extrusion_part_node : public Shown_text_node
{
public:
    Extrusion_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The fields with the values of the inputs.
    [[nodiscard]] auto get_shape() const -> Kit_extrusion_shape;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;
    void set_pieces_text();

    Kit_extrusion_shape m_shape{.front = 0.5f, .back = -0.5f};
    int                 m_slot{0};
    std::string         m_pieces_edit;    // the text field
    std::string         m_pieces_refusal; // of a text that was not taken
};

}
