#pragma once

#include "geometry_graph/nodes/mesh_measure_nodes.hpp"
#include "geometry_graph/selection_input.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace editor {

// What a selection input without a link stands for.
enum class Unlinked_selection : unsigned int {
    all = 0,
    refused
};

// Where the faces that a node took are in its result, for the highlight of the preview.
enum class Taken_faces : unsigned int {
    keep_index = 0, // the facets of the source are the first of the result, in their order
    removed
};

// A node that changes the faces or edges a selection takes of its mesh (doc/editor/geometry_nodes.md "A node with a selection input").
class Selection_consumer_node : public Mesh_value_node
{
public:
    Selection_consumer_node(const char* label, erhe::geometry::Selection_form form);

    void evaluate             (Geometry_graph& graph) final;
    void imgui                () final;
    void take_evaluation_state(const Geometry_graph_node& from) override;

protected:
    static constexpr std::size_t c_geometry_input  = 0;
    static constexpr std::size_t c_selection_input = 1;
    static constexpr std::size_t c_first_own_input = 2; // of the pins a derived class adds

    class Made
    {
    public:
        std::shared_ptr<erhe::geometry::Geometry> geometry; // processed for the graph; null without a refusal: the input mesh goes on
        erhe::primitive::Normal_style             normal_style{erhe::primitive::Normal_style::point_normals};
        std::string                               refusal;  // why there is no mesh
        std::vector<std::string>                  warnings; // of a mesh that is there
    };

    [[nodiscard]] virtual auto get_unlinked_selection() const -> Unlinked_selection { return Unlinked_selection::all; }
    [[nodiscard]] virtual auto get_taken_faces() const -> Taken_faces { return Taken_faces::keep_index; }
    // Why the node's own values are refused, else empty; also with a selection that takes nothing.
    [[nodiscard]] virtual auto check_values() const -> std::string { return {}; }
    // A new mesh; taken is not empty. On the evaluation worker.
    [[nodiscard]] virtual auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made = 0;
    // The rows of the parameters.
    virtual void parameters_imgui() = 0;

private:
    [[nodiscard]] auto make_preview_payload() -> Geometry_payload override;
    [[nodiscard]] auto make_preview_highlight() const -> Preview_highlight override;
    [[nodiscard]] auto check_selection() const -> std::string;
    void refuse(std::string&& reason);

    erhe::geometry::Selection_form m_form;
    std::size_t                    m_taken_count{0}; // of the last evaluation
    std::size_t                    m_total_count{0};
};

} // namespace editor
