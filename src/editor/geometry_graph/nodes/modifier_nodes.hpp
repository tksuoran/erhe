#pragma once

#include "geometry_graph/nodes/selection_consumer_node.hpp"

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

} // namespace editor
