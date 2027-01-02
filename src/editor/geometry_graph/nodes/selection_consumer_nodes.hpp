#pragma once

#include "geometry_graph/nodes/selection_consumer_node.hpp"

#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"

#include <glm/glm.hpp>

// The mesh operations that work on a selection (doc/editor/geometry_nodes.md "Nodes that change a selection").

namespace editor {

class Bevel_edges_node : public Selection_consumer_node
{
public:
    Bevel_edges_node();

    void write_parameters (nlohmann::json& out) const override;
    void read_parameters  (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        float                                        width      {0.1f};
        int                                          segments   {1};
        float                                        profile    {0.5f};
        erhe::geometry::operation::Bevel_offset_type offset_type{erhe::geometry::operation::Bevel_offset_type::offset};
        bool                                         loop_slide {false}; // doc/editor/geometry_nodes.md "Nodes that change a selection"
        erhe::geometry::operation::Bevel_corner      corner     {erhe::geometry::operation::Bevel_corner::sharp};
        float                                        spread     {1.0f};
    };

    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto check_fields(const Fields& fields) -> std::string;
    // The constants with the linked values in their place.
    [[nodiscard]] auto get_used() const -> Fields;

    Fields m_fields;
};

class Inset_faces_node : public Selection_consumer_node
{
public:
    Inset_faces_node();

    void write_parameters (nlohmann::json& out) const override;
    void read_parameters  (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    enum class Mode : unsigned int { region = 0, individual };
    class Fields
    {
    public:
        float thickness      {0.1f};
        float depth          {0.0f};
        Mode  mode           {Mode::region};
        bool  even_offset    {true};
        bool  relative_offset{false};
        bool  boundary       {true};
        bool  edge_rail      {true};
        bool  outset         {false};
    };

    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto check_fields(const Fields& fields) -> std::string;
    [[nodiscard]] auto get_used() const -> Fields;

    Fields m_fields;
};

// Takes the faces and the vertices that no face is left to use; the mesh stays open.
class Delete_faces_node : public Selection_consumer_node
{
public:
    Delete_faces_node();

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto get_unlinked_selection() const -> Unlinked_selection override { return Unlinked_selection::refused; }
    [[nodiscard]] auto get_taken_faces() const -> Taken_faces override { return Taken_faces::removed; }
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override {}
};

// Why an extrusion with cut has side faces instead, and what helps; facet is of the input, or none.
[[nodiscard]] auto describe_cut_fallback(erhe::geometry::operation::Extrude_cut_state state, GEO::index_t facet) -> std::string;

class Extrude_faces_node : public Selection_consumer_node
{
public:
    Extrude_faces_node();

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        float                                   distance {0.1f};
        erhe::geometry::operation::Extrude_mode mode     {erhe::geometry::operation::Extrude_mode::region};
        glm::vec3                               direction{0.0f, 1.0f, 0.0f}; // of Extrude_mode::vector, of any length
        bool                                    cut      {false};            // Extrude_inward::cut
    };

    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto check_fields(const Fields& fields) -> std::string;
    [[nodiscard]] auto get_used() const -> Fields;

    Fields m_fields;
};

// Gives the faces a material slot of a level kit shape.
class Set_material_node : public Selection_consumer_node
{
public:
    Set_material_node();

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_slot(const nlohmann::json& in, int& io_slot) -> std::string;
    [[nodiscard]] auto get_used() const -> int;

    int m_slot{0};
};

// Gives the edges the sharpness that a Catmull-Clark subdivision reads.
class Set_crease_node : public Selection_consumer_node
{
public:
    Set_crease_node();

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_sharpness(const nlohmann::json& in, float& io_sharpness) -> std::string;
    [[nodiscard]] auto get_used() const -> float;

    float m_sharpness{1.0f};
};

} // namespace editor
