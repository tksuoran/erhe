#include "geometry_graph/nodes/tag_faces_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <cfloat>
#include <memory>
#include <span>

namespace editor {

Tag_faces_node::Tag_faces_node()
    : Selection_consumer_node{"Tag Faces", erhe::geometry::Selection_form::facets}
{
}

auto Tag_faces_node::make(const erhe::geometry::Geometry& source, const Taken_elements& taken) const -> Made
{
    GEO::mat4f identity;
    identity.load_identity();
    const std::shared_ptr<erhe::geometry::Geometry> tagged = std::make_shared<erhe::geometry::Geometry>("tag_faces");
    tagged->copy_with_transform(source, identity);
    static_cast<void>(tagged->add_facet_tag(taken.facets, m_tag)); // one without room is told by get_warnings()
    process_for_graph(*tagged);
    return Made{.geometry = tagged, .normal_style = get_input(c_geometry_input).normal_style}; // the surface is the same
}

void Tag_faces_node::parameters_imgui()
{
    graph_parameter_row("Tag");
    ImGui::InputText("##tag", &m_edit);
    const std::string problem = erhe::geometry::check_facet_tag_name(m_edit);
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        if (problem.empty()) {
            m_tag = m_edit;
            mark_dirty();
        } else {
            m_edit = m_tag;
        }
    } else if (!problem.empty()) {
        graph_show_warnings(std::span<const std::string>{&problem, 1});
    }
}

void Tag_faces_node::write_parameters(nlohmann::json& out) const
{
    out["tag"] = m_tag;
}

auto Tag_faces_node::read_tag(const nlohmann::json& in, std::string& io_tag) -> std::string
{
    std::string      tag = io_tag;
    Kit_field_reader reader{in};
    reader.read_text("tag", tag);
    std::string refusal = reader.finish();
    if (refusal.empty()) {
        refusal = erhe::geometry::check_facet_tag_name(tag);
    }
    if (refusal.empty()) {
        io_tag = tag;
    }
    return refusal;
}

auto Tag_faces_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    std::string tag = m_tag;
    return read_tag(in, tag);
}

void Tag_faces_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_tag(in, m_tag); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    m_edit = m_tag;
    mark_dirty();
}

}
