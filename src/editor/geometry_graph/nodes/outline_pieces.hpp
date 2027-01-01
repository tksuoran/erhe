#pragma once

#include "erhe_property/formula.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Kit_field_reader;

// The convex pieces of a concave outline as a part node states them: lists of points, each a number or a formula over i, the
// repeat of the pieces, and n, the points of the outline (doc/editor/level_kit_graph_shapes.md "The graph of a shape").
class Outline_pieces
{
public:
    // "0 1 2 7, 7 2 3 4". Returns the refusal, else empty; then the pieces are as they were.
    [[nodiscard]] auto parse(std::string_view text) -> std::string;
    [[nodiscard]] auto get_text() const -> std::string;

    // The field 'pieces', which a refusal of a point (returned) or of the reader leaves as it was.
    [[nodiscard]] auto read (Kit_field_reader& reader) -> std::string;
    [[nodiscard]] auto write() const -> nlohmann::json;

    [[nodiscard]] auto is_empty   () const -> bool { return m_pieces.empty(); }
    [[nodiscard]] auto uses_repeat() const -> bool; // whether a point is a formula over i
    // The points of each piece of each repeat; returns why there are none, else empty.
    [[nodiscard]] auto make(std::size_t outline_point_count, int repeat_count, std::vector<std::vector<uint32_t>>& out_pieces) const -> std::string;

private:
    class Point
    {
    public:
        std::string                              text; // a number, or a formula without spaces and commas outside of ( )
        std::unique_ptr<erhe::property::Formula> formula;
    };
    using Pieces = std::vector<std::vector<Point>>;
    [[nodiscard]] static auto parse_point(std::string_view text, Point& out_point) -> std::string;

    Pieces m_pieces;
};

// The row of the pieces on the canvas and in Node Properties.
class Outline_pieces_row
{
public:
    void set_text(const Outline_pieces& pieces);
    // True when an edit changed the pieces; a refused text stays in the field.
    [[nodiscard]] auto imgui(Outline_pieces& io_pieces) -> bool;
    void refusal_imgui() const;

private:
    std::string m_edit;    // the text field
    std::string m_refusal; // of a text that was not taken
};

} // namespace editor
