#pragma once

#include "geometry_graph/nodes/outline_pieces.hpp"
#include "geometry_graph/nodes/shown_text_node.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_ring_wall.hpp"

#include "erhe_property/formula.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Kit_field_reader;

// A formula over the cells of a loft: the ring i of n and the point j of the m around it.
class Loft_formula
{
public:
    // An empty text is no formula. Returns the refusal, else empty; then the formula is as it was.
    [[nodiscard]] auto set(std::string_view text) -> std::string;
    [[nodiscard]] auto read(Kit_field_reader& reader, const char* key) -> std::string;
    [[nodiscard]] auto get_text() const -> const std::string& { return m_text; }
    [[nodiscard]] auto is_empty() const -> bool { return !m_formula; }
    [[nodiscard]] auto uses_ring () const -> bool; // i
    [[nodiscard]] auto uses_point() const -> bool; // j
    // The nearest whole number.
    [[nodiscard]] auto evaluate(std::size_t ring, std::size_t ring_count, std::size_t point, std::size_t point_count) const -> double;
    // The row; true when an edit changed the formula.
    [[nodiscard]] auto imgui(const char* label, const char* tooltip) -> bool;

private:
    std::string                              m_text;
    std::unique_ptr<erhe::property::Formula> m_formula;
    std::string                              m_edit;    // the text field
    std::string                              m_refusal; // of a text that was not taken
};

// The loft building block of the level kit as a part: add_loft(), a skin over rings of points.
class Loft_part_node : public Shown_text_node
{
public:
    Loft_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    // Takes all or, with the refusal, nothing.
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The fields with the values of the inputs, but the lists.
    [[nodiscard]] auto get_shape() const -> Kit_loft_shape;
    // The pieces, the cells and the hard edges of rings of points; returns why there are none, else empty.
    [[nodiscard]] auto make_lists(std::size_t point_count, Kit_loft_shape& io_shape) const -> std::string;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    Kit_loft_shape     m_shape; // but the lists
    Outline_pieces     m_pieces;
    Outline_pieces_row m_pieces_row;
    int                m_piece_count{1}; // how often the pieces repeat
    Loft_formula       m_cells;
    Loft_formula       m_hard_rings;
    Loft_formula       m_hard_lines;
    int                m_slot{0};
};

// The sweep building block of the level kit as a part: add_sweep(), and add_kit_wire() where no section is linked.
class Sweep_part_node : public Shown_text_node
{
public:
    Sweep_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // The stations and the section of the inputs; returns why there are none, else empty.
    [[nodiscard]] auto make_shape(Kit_sweep_shape& out_shape) const -> std::string;
    [[nodiscard]] auto uses_pin(const erhe::graph::Pin& pin) const -> bool override;
    void make_shown(Shown& out) const override;

    glm::vec3        m_side      {0.0f, 0.0f, 1.0f}; // of every station, where no list gives them
    glm::vec3        m_up        {0.0f, 1.0f, 0.0f};
    float            m_side_scale{0.05f};
    float            m_up_scale  {0.05f};
    Kit_loft_cell    m_cell      {Kit_loft_cell::quad};
    Kit_loft_shading m_shading   {Kit_loft_shading::by_angle};
    Kit_along        m_along     {Kit_along::middle};
    int              m_slot      {0};
};

// The bored plate building block of the level kit as a part: add_kit_bored_plate(), an outline around a round bore.
class Bored_plate_part_node : public Shown_text_node
{
public:
    Bored_plate_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    [[nodiscard]] auto get_shape() const -> Kit_bored_plate_shape;
    void make_shown(Shown& out) const override;

    Kit_bored_plate_shape m_shape;
    int                   m_slot{0};
};

// The ring wall building block of the level kit as a part: add_kit_ring_wall(), a wall around a room with openings through it.
class Ring_wall_part_node : public Shown_text_node
{
public:
    Ring_wall_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto read_fields(const nlohmann::json& in) -> std::string;
    // Of the inputs, without its spans.
    [[nodiscard]] auto get_wall() const -> Kit_ring_wall;
    // Adds those of the points of the slot; returns why the points are none, else empty.
    [[nodiscard]] auto read_openings(std::size_t slot, std::vector<Kit_wall_opening>& out_openings) const -> std::string;
    void make_shown(Shown& out) const override;

    float m_low_y    {0.0f};
    float m_high_y   {1.0f};
    float m_clearance{0.05f};
    int   m_slot     {0};
};

}
