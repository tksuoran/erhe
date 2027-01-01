#pragma once

#include "geometry_graph/nodes/selection_consumer_node.hpp"

#include <string>

namespace editor {

// Gives the facets that its selection takes a tag (doc/editor/geometry_nodes.md "Facet tags").
class Tag_faces_node : public Selection_consumer_node
{
public:
    Tag_faces_node();

    void write_parameters (nlohmann::json& out) const override;
    void read_parameters  (const nlohmann::json& in) override;
    [[nodiscard]] auto refuse_parameters(const nlohmann::json& in) const -> std::string override;

private:
    [[nodiscard]] auto make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made override;
    void parameters_imgui() override;
    [[nodiscard]] static auto read_tag(const nlohmann::json& in, std::string& io_tag) -> std::string;

    std::string m_tag {"tag"};
    std::string m_edit{"tag"}; // the text being typed; a name that cannot be used is not taken
};

}
