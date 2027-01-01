#include "geometry_graph/nodes/tag_faces_node.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_field_reader.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <cfloat>
#include <memory>
#include <span>

namespace editor {

Tag_faces_node::Tag_faces_node()
    : Mesh_value_node{"Tag Faces"}
{
    make_input_pin (Geometry_pin_key::geometry, "geometry");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Tag_faces_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_warnings.clear();
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(0).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    GEO::mat4f identity;
    identity.load_identity();
    const std::shared_ptr<erhe::geometry::Geometry> tagged = std::make_shared<erhe::geometry::Geometry>("tag_faces");
    tagged->copy_with_transform(*source, identity);
    static_cast<void>(tagged->add_facet_tag({.end = tagged->get_mesh().facets.nb()}, m_tag)); // one without room is told by get_warnings()
    process_for_graph(*tagged);
    set_output(0, Geometry_payload{.value = tagged, .normal_style = get_input(0).normal_style});
}

void Tag_faces_node::imgui()
{
    graph_input_row(get_input_pins()[0], "geometry");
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
    show_warnings();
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
