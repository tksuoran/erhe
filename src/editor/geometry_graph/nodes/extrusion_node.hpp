#pragma once

#include "geometry_graph/nodes/outline_pieces.hpp"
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
    // The block of the region or of the outline and its pieces; returns why there is none, else empty.
    [[nodiscard]] auto make_region_block (std::shared_ptr<const Kit_part_block>& out_block) const -> std::string;
    [[nodiscard]] auto make_outline_block(std::shared_ptr<const Kit_part_block>& out_block) const -> std::string;
    // The fields with the values of the inputs.
    [[nodiscard]] auto get_shape() const -> Kit_extrusion_shape;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    Kit_extrusion_shape m_shape{.front = 0.5f, .back = -0.5f}; // but the pieces
    Outline_pieces      m_pieces;
    Outline_pieces_row  m_pieces_row;
    int                 m_piece_count{1}; // how often the pieces repeat
    int                 m_slot{0};
};

}
