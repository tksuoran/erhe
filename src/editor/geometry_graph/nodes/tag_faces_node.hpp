#pragma once

#include "geometry_graph/nodes/mesh_measure_nodes.hpp"

#include <string>

namespace editor {

// Gives every facet of a mesh a tag (doc/editor/geometry_nodes.md "Facet tags").
class Tag_faces_node : public Mesh_value_node
{
public:
    Tag_faces_node();

    void evaluate         (Geometry_graph& graph) override;
    void imgui            () override;
    void write_parameters (nlohmann::json& out) const override;
    void read_parameters  (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] static auto read_tag(const nlohmann::json& in, std::string& io_tag) -> std::string;

    std::string m_tag {"tag"};
    std::string m_edit{"tag"}; // the text being typed; a name that cannot be used is not taken
};

}
