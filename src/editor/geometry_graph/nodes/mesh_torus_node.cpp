#include "geometry_graph/nodes/mesh_torus_node.hpp"
#include "geometry_graph/nodes/mesh_count.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>


namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Mesh_torus_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Mesh_torus_node");
    return s_id;
}

auto Mesh_torus_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Mesh_torus_node::major_radius_property = Property<float>::register_member(
    "major_radius", Mesh_torus_node::property_owner_type(), &Mesh_torus_node::m_major_radius,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.min = 0.01f, .max = 100.0f, .step = 0.01f, .group = "Parameters", .label = "Major radius"}
    },
    mark_node_dirty
);

const Property<float> Mesh_torus_node::minor_radius_property = Property<float>::register_member(
    "minor_radius", Mesh_torus_node::property_owner_type(), &Mesh_torus_node::m_minor_radius,
    Property_metadata{
        .default_value = 0.25f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.01f, .max = 100.0f, .step = 0.01f, .group = "Parameters", .label = "Minor radius"}
    },
    mark_node_dirty
);

const Property<int> Mesh_torus_node::major_steps_property = Property<int>::register_member(
    "major_steps", Mesh_torus_node::property_owner_type(), &Mesh_torus_node::m_major_steps,
    Property_metadata{
        .default_value = 32,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 3.0f, .max = 128.0f, .group = "Parameters", .label = "Major steps"}
    },
    mark_node_dirty
);

const Property<int> Mesh_torus_node::minor_steps_property = Property<int>::register_member(
    "minor_steps", Mesh_torus_node::property_owner_type(), &Mesh_torus_node::m_minor_steps,
    Property_metadata{
        .default_value = 16,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 3.0f, .max = 128.0f, .group = "Parameters", .label = "Minor steps"}
    },
    mark_node_dirty
);

Mesh_torus_node::Mesh_torus_node()
    : Geometry_graph_node{"Mesh Torus"}
{
    make_input_pin(Geometry_pin_key::float_value, "major r");
    make_input_pin(Geometry_pin_key::float_value, "minor r");
    make_input_pin(Geometry_pin_key::int_value,   "major steps");
    make_input_pin(Geometry_pin_key::int_value,   "minor steps");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Mesh_torus_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float major_radius = get_input(0).get_float(m_major_radius);
    const float minor_radius = get_input(1).get_float(m_minor_radius);
    const int   major_steps  = get_major_steps();
    const int   minor_steps  = get_minor_steps();

    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("torus");
    erhe::geometry::shapes::make_torus(geometry->get_mesh(), major_radius, minor_radius, major_steps, minor_steps);
    process_for_graph(*geometry.get());
    set_output(0, Geometry_payload{.value = geometry});
}

auto Mesh_torus_node::get_major_steps() const -> int
{
    return get_mesh_count(get_input(2).get_int(m_major_steps), 3);
}

auto Mesh_torus_node::get_minor_steps() const -> int
{
    return get_mesh_count(get_input(3).get_int(m_minor_steps), 3);
}

auto Mesh_torus_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {major_radius_property, 0, get_input(0).get_float(m_major_radius)},
        {minor_radius_property, 1, get_input(1).get_float(m_minor_radius)},
        {major_steps_property, 2, get_major_steps()},
        {minor_steps_property, 3, get_minor_steps()}
    });
}

void Mesh_torus_node::imgui()
{
    if (graph_input_row(get_input_pins()[0], "Major radius", m_major_radius, get_input(0).get_float(m_major_radius), Graph_drag{.speed = 0.01f, .min_value = 0.01f, .max_value = 100.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[1], "Minor radius", m_minor_radius, get_input(1).get_float(m_minor_radius), Graph_drag{.speed = 0.01f, .min_value = 0.01f, .max_value = 100.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[2], "Major steps", m_major_steps, get_major_steps(), Graph_drag{.speed = 0.1f, .min_value = 3.0f, .max_value = 128.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[3], "Minor steps", m_minor_steps, get_minor_steps(), Graph_drag{.speed = 0.1f, .min_value = 3.0f, .max_value = 128.0f})) { mark_dirty(); }

    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

void Mesh_torus_node::write_parameters(nlohmann::json& out) const
{
    out["major_radius"] = m_major_radius;
    out["minor_radius"] = m_minor_radius;
    out["major_steps"]  = m_major_steps;
    out["minor_steps"]  = m_minor_steps;
}

void Mesh_torus_node::read_parameters(const nlohmann::json& in)
{
    m_major_radius = read_json_number(in, "major_radius", m_major_radius);
    m_minor_radius = read_json_number(in, "minor_radius", m_minor_radius);
    m_major_steps  = read_json_number(in, "major_steps",  m_major_steps);
    m_minor_steps  = read_json_number(in, "minor_steps",  m_minor_steps);
    report_mesh_count("Mesh Torus", "major_steps", m_major_steps);
    report_mesh_count("Mesh Torus", "minor_steps", m_minor_steps);
    mark_dirty();
}

}
