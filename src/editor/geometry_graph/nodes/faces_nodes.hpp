#pragma once

#include "geometry_graph/nodes/formula_rows_node.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace editor {

inline constexpr std::string_view c_faces_node_type{"faces"};

// Facets over a list of points as a part: formula rows of point numbers (doc/editor/geometry_nodes.md "Faces").
class Faces_part_node : public Formula_rows_node
{
public:
    Faces_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;

private:
    // Beside the lists and counts.
    class Fields
    {
    public:
        void read(Kit_field_reader& reader);

        Kit_faces_map   map      {Kit_faces_map::planar};
        Kit_faces_edges edges    {Kit_faces_edges::by_angle};
        Kit_map_space   map_space{Kit_map_space::part};
        float           s_period {0.0f};
        float           t_period {0.0f};
        int             slot     {0};
    };

    [[nodiscard]] auto get_count() const -> int;
    [[nodiscard]] auto get_shape() const -> Kit_faces_shape;
    // Why the inputs make no part, else empty; runs the rows.
    [[nodiscard]] auto make_facets(const Kit_faces_shape& shape) -> std::string;
    void begin_rows(std::size_t total) override;
    [[nodiscard]] auto take_row(const Row_result& result) -> std::string override;
    void check_own_fields(Kit_field_reader& reader) const override;
    void take_own_fields (Kit_field_reader& reader) override;
    [[nodiscard]] auto get_own_field(std::size_t slot) const -> nlohmann::json override;
    void make_shown(Shown& out) const override;

    Fields                          m_fields;
    std::shared_ptr<Kit_facet_list> m_facets; // of the last run; parts share it, so a run makes another
};

// Parts whose points at one place are one: Kit_mesh_builder::weld_from().
class Weld_part_node : public Shown_text_node
{
public:
    Weld_part_node();

    void evaluate(Geometry_graph&) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    void make_shown(Shown& out) const override;

    Kit_weld_edges m_edges{Kit_weld_edges::by_angle};
};

} // namespace editor
