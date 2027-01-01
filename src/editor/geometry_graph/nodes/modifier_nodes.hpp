#pragma once

#include "geometry_graph/nodes/selection_consumer_node.hpp"

#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_geometry/operation/deform_simple.hpp"
#include "erhe_geometry/operation/shell.hpp"

#include <glm/glm.hpp>

// Modifiers of a mesh (doc/editor/geometry_nodes.md "Modifiers").

namespace editor {

// A thickness for a surface; the faces of the selection are left open.
class Shell_node : public Selection_consumer_node
{
public:
    Shell_node();

    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        float                                 thickness  {0.1f};
        erhe::geometry::operation::Shell_side side       {erhe::geometry::operation::Shell_side::inward};
        float                                 miter_limit{4.0f};
    };

    [[nodiscard]] auto get_unlinked_selection() const -> Unlinked_selection override { return Unlinked_selection::none; }
    [[nodiscard]] auto get_taken_faces() const -> Taken_faces override { return Taken_faces::removed; }
    [[nodiscard]] auto get_empty_selection() const -> Empty_selection override { return Empty_selection::makes; }
    [[nodiscard]] auto check_values() const -> std::string override;
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto check_fields(const Fields& fields) -> std::string;
    [[nodiscard]] auto get_used() const -> Fields;

    Fields m_fields;
};

// The mesh reflected over a plane.
class Mirror_node : public Mesh_value_node
{
public:
    Mirror_node();

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        glm::vec3 point        {0.0f, 0.0f, 0.0f};
        glm::vec3 normal       {1.0f, 0.0f, 0.0f};
        bool      keep_original{true};
        float     weld_distance{0.0001f};
    };

    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto check_fields(const Fields& fields) -> std::string;
    [[nodiscard]] auto get_used() const -> Fields;
    void refuse(std::string&& reason);

    Fields m_fields;
};

// A mesh bent, twisted or tapered along an axis; one node type for each.
class Deform_node : public Mesh_value_node
{
public:
    explicit Deform_node(erhe::geometry::operation::Deform_mode mode);

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        erhe::geometry::operation::Mesh_axis axis              {erhe::geometry::operation::Mesh_axis::y};
        erhe::geometry::operation::Mesh_axis toward            {erhe::geometry::operation::Mesh_axis::x};
        glm::vec3                            center            {0.0f, 0.0f, 0.0f};
        bool                                 limits_from_bounds{true};
        float                                low               {0.0f};
        float                                high              {1.0f};
        int                                  cuts              {8};
        float                                angle             {90.0f};
        float                                scale_a           {0.5f};
        float                                scale_b           {0.5f};
    };

    [[nodiscard]] auto read_fields(const nlohmann::json& in, Fields& io_fields) const -> std::string;
    [[nodiscard]] auto check_fields(const Fields& fields) const -> std::string;
    [[nodiscard]] auto get_used() const -> Fields;
    [[nodiscard]] auto make_options(const Fields& fields) const -> erhe::geometry::operation::Deform_options;
    void refuse(std::string&& reason);

    erhe::geometry::operation::Deform_mode m_mode;
    Fields                                 m_fields;
};

// A mesh of fewer triangles.
class Decimate_node : public Mesh_value_node
{
public:
    Decimate_node();

    void evaluate(Geometry_graph& graph) override;
    void imgui   () override;
    void write_parameters(nlohmann::json& out) const override;
    void read_parameters (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    class Fields
    {
    public:
        erhe::geometry::operation::Decimate_target target      {erhe::geometry::operation::Decimate_target::ratio};
        float                                      ratio       {0.5f};
        float                                      error       {0.01f};
        bool                                       lock_borders{false};
    };

    [[nodiscard]] static auto read_fields(const nlohmann::json& in, Fields& io_fields) -> std::string;
    [[nodiscard]] static auto make_options(const Fields& fields) -> erhe::geometry::operation::Decimate_options;
    [[nodiscard]] auto get_used() const -> Fields;
    void refuse(std::string&& reason);

    Fields m_fields;
};

} // namespace editor
