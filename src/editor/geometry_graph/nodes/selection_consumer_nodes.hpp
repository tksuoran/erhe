#pragma once

#include "geometry_graph/nodes/selection_consumer_node.hpp"

#include "erhe_geometry/operation/bevel_edges.hpp"

// The mesh operations that work on a selection (doc/editor/geometry_nodes.md "Bevel, inset and delete").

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
        bool                                         loop_slide {true};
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
        bool  edge_rail      {false};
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
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override {}
};

} // namespace editor
