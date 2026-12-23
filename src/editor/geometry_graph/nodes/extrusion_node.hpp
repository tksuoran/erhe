#pragma once

#include "geometry_graph/nodes/shown_text_node.hpp"
#include "level/kit_part_blocks.hpp"

#include "erhe_property/formula.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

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
    // A point of the outline by a formula over i, the repeat of the pieces, and n, the points of the outline.
    class Piece_point
    {
    public:
        std::string                              text; // a number, or a formula without spaces and commas outside of ( )
        std::unique_ptr<erhe::property::Formula> formula;
    };
    using Pieces = std::vector<std::vector<Piece_point>>;
    // "0 1 2 7, 7 2 3 4". Return the refusal, else empty.
    [[nodiscard]] static auto parse_pieces     (std::string_view text, Pieces& out_pieces) -> std::string;
    [[nodiscard]] static auto parse_piece_point(std::string_view text, Piece_point& out_point) -> std::string;
    // The points of each piece of each repeat; returns why there are none, else empty.
    [[nodiscard]] auto make_pieces(std::size_t outline_point_count, std::vector<std::vector<uint32_t>>& out_pieces) const -> std::string;
    [[nodiscard]] auto uses_repeat() const -> bool; // whether a point is a formula over i

    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The fields with the values of the inputs.
    [[nodiscard]] auto get_shape() const -> Kit_extrusion_shape;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;
    void set_pieces_text();

    Kit_extrusion_shape m_shape{.front = 0.5f, .back = -0.5f}; // but the pieces
    Pieces              m_pieces;
    int                 m_piece_count{1}; // how often the pieces repeat
    int                 m_slot{0};
    std::string         m_pieces_edit;    // the text field
    std::string         m_pieces_refusal; // of a text that was not taken
};

}
