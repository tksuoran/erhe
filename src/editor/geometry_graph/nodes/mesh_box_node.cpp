#include "geometry_graph/nodes/mesh_box_node.hpp"
#include "geometry_graph/nodes/mesh_count.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Mesh_box_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Mesh_box_node");
    return s_id;
}

auto Mesh_box_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<glm::vec3> Mesh_box_node::size_property = Property<glm::vec3>::register_member(
    "size", Mesh_box_node::property_owner_type(), &Mesh_box_node::m_size,
    Property_metadata{
        .default_value = glm::vec3{1.0f, 1.0f, 1.0f},
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.min = 0.01f, .max = 100.0f, .step = 0.01f, .group = "Parameters", .label = "Size"}
    },
    mark_node_dirty
);

const Property<glm::ivec3> Mesh_box_node::subdivisions_property = Property<glm::ivec3>::register_member(
    "subdivisions", Mesh_box_node::property_owner_type(), &Mesh_box_node::m_subdivisions,
    Property_metadata{
        .default_value = glm::ivec3{1, 1, 1},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{
            .min     = 0.0f,
            .max     = 16.0f,
            .group   = "Parameters",
            .tooltip = "Interior subdivision planes per axis; 0 = vertices only at the min/max corners of that axis",
            .label   = "Subdivisions"
        }
    },
    mark_node_dirty
);

const Property<float> Mesh_box_node::power_property = Property<float>::register_member(
    "power", Mesh_box_node::property_owner_type(), &Mesh_box_node::m_power,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.1f, .max = 10.0f, .step = 0.01f, .group = "Parameters", .label = "Power"}
    },
    mark_node_dirty
);

Mesh_box_node::Mesh_box_node()
    : Geometry_graph_node{"Mesh Box"}
{
    make_input_pin(Geometry_pin_key::float_value, "x size");
    make_input_pin(Geometry_pin_key::float_value, "y size");
    make_input_pin(Geometry_pin_key::float_value, "z size");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Mesh_box_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::vec3 size = get_size();

    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("box");
    erhe::geometry::shapes::make_box(
        geometry->get_mesh(),
        GEO::vec3f{size.x, size.y, size.z},
        GEO::vec3i{
            get_mesh_count(m_subdivisions.x, 0, mesh_box_max_subdivisions),
            get_mesh_count(m_subdivisions.y, 0, mesh_box_max_subdivisions),
            get_mesh_count(m_subdivisions.z, 0, mesh_box_max_subdivisions)
        },
        m_power
    );
    erhe::geometry::shapes::tag_box_sides(*geometry);
    process_for_graph(*geometry.get());
    set_output(0, Geometry_payload{.value = geometry});
}

auto Mesh_box_node::get_size() const -> glm::vec3
{
    return glm::vec3{get_input(0).get_float(m_size.x), get_input(1).get_float(m_size.y), get_input(2).get_float(m_size.z)};
}

auto Mesh_box_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {size_property, 0, get_size(), Property_pins::per_component}
    });
}

void Mesh_box_node::imgui()
{
    constexpr const char* c_labels[] = {"X size", "Y size", "Z size"};
    const glm::vec3       size       = get_size();
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        const erhe::graph::Pin& pin = get_input_pins()[static_cast<std::size_t>(axis)];
        if (graph_input_row(pin, c_labels[axis], m_size[axis], size[axis], Graph_drag{.speed = 0.01f, .min_value = 0.01f, .max_value = 100.0f})) { mark_dirty(); }
    }
    graph_parameter_row("Subdivisions");
    if (ImGui::DragInt3("##subdivisions", &m_subdivisions.x, 0.1f, 0, 16)) { mark_dirty(); }
    graph_parameter_row("Power");
    if (ImGui::DragFloat("##power", &m_power, 0.01f, 0.1f, 10.0f)) { mark_dirty(); }

    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

void Mesh_box_node::write_parameters(nlohmann::json& out) const
{
    write_vec3 (out, "size",         m_size);
    write_ivec3(out, "subdivisions", m_subdivisions);
    out["power"] = m_power;
}

void Mesh_box_node::read_parameters(const nlohmann::json& in)
{
    m_size         = read_vec3 (in, "size",         m_size);
    m_subdivisions = read_ivec3(in, "subdivisions", m_subdivisions);
    m_power        = read_json_number(in, "power", m_power);
    for (glm::length_t axis = 0; axis < 3; ++axis) {
        report_mesh_count("Mesh Box", "subdivisions", m_subdivisions[axis], mesh_box_max_subdivisions);
    }
    mark_dirty();
}

}
