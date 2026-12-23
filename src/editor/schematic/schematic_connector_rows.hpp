#pragma once

#include "schematic/schematic_connections.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Schematic_piece_node;
enum class Graph_canvas_pin_form : unsigned int;

// The keys of the canvas pins of both for the pin filter, over every Geometry_pin_key.
inline constexpr std::size_t c_join_pin_key    = 1000;
inline constexpr std::size_t c_surface_pin_key = 1001;
inline constexpr ImU32 c_connector_color = IM_COL32(245, 170,  50, 255); // links and pins of connector joins
inline constexpr ImU32 c_surface_color   = IM_COL32( 80, 205, 185, 255); // of a piece and what it rests on

// The side a link leaves a node on, to a node at the other place: the one toward it, and the right one when the nodes are
// above each other.
[[nodiscard]] auto get_connection_side(float own_x, float other_x) -> Schematic_side;
// The connectors section of a piece node: its connections, and, unfolded, the connectors that are free.
class Schematic_connector_rows
{
public:
    enum class Change : unsigned int { none = 0, changed };
    auto set_ends(const std::vector<Schematic_connection_end>& ends) -> Change;
    [[nodiscard]] auto get_ends() const -> const std::vector<Schematic_connection_end>&;
    void mark_connectors_dirty(); // read again when they are drawn

    void imgui(Schematic_piece_node& node);
    [[nodiscard]] auto get_line_count() const -> int; // about, before it is drawn
    [[nodiscard]] auto is_unfolded() const -> bool;

    // While a link is dragged from a free connector of these types, folded nodes show the free connectors that take it.
    void set_drag(const std::optional<Kit_connector_types>& types);
    [[nodiscard]] auto is_drawn_for_drag() const -> bool; // the drag lasts, and the last draw showed them
    [[nodiscard]] auto find_connector(std::string_view name) const -> const Schematic_connector*; // as read for the last draw
    [[nodiscard]] auto is_connected  (std::string_view connector) const -> bool;

    // The connectors of the pins at the last draw.
    [[nodiscard]] auto get_pin_names() const -> const std::vector<std::string>&;

private:
    void header(Schematic_piece_node& node);
    void end_row(Schematic_piece_node& node, const Schematic_connection_end& end);
    void carried_row(Schematic_piece_node& node, std::size_t first);
    void free_row(Schematic_piece_node& node, const Schematic_connector& connector);
    void add_pins(const Schematic_piece_node& node, std::string_view name, ImU32 color, Graph_canvas_pin_form left, Graph_canvas_pin_form right);

    std::vector<Schematic_connection_end> m_ends;
    std::vector<Schematic_connector>      m_connectors;
    std::vector<std::string>              m_pin_names;
    std::string                           m_text; // scratch
    bool                                  m_is_dirty   {true}; // m_connectors
    bool                                  m_is_unfolded{false};
    std::optional<Kit_connector_types>    m_drag_types;
    bool                                  m_is_drawn_for_drag{false};
};

} // namespace editor
