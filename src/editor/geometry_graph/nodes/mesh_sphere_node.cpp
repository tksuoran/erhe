#include "geometry_graph/nodes/mesh_sphere_node.hpp"
#include "geometry_graph/nodes/mesh_count.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>


namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Mesh_sphere_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Mesh_sphere_node");
    return s_id;
}

auto Mesh_sphere_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Mesh_sphere_node::radius_property = Property<float>::register_member(
    "radius", Mesh_sphere_node::property_owner_type(), &Mesh_sphere_node::m_radius,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.min = 0.01f, .max = 100.0f, .step = 0.01f, .group = "Parameters", .label = "Radius"}
    },
    mark_node_dirty
);

const Property<int> Mesh_sphere_node::slices_property = Property<int>::register_member(
    "slices", Mesh_sphere_node::property_owner_type(), &Mesh_sphere_node::m_slice_count,
    Property_metadata{
        .default_value = 32,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 3.0f, .max = 128.0f, .group = "Parameters", .label = "Slices"}
    },
    mark_node_dirty
);

const Property<int> Mesh_sphere_node::stacks_property = Property<int>::register_member(
    "stacks", Mesh_sphere_node::property_owner_type(), &Mesh_sphere_node::m_stack_division,
    Property_metadata{
        .default_value = 16,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 2.0f, .max = 128.0f, .group = "Parameters", .label = "Stacks"}
    },
    mark_node_dirty
);

const Property<float> Mesh_sphere_node::uv_scale_u_property = Property<float>::register_member(
    "uv_scale_u", Mesh_sphere_node::property_owner_type(), &Mesh_sphere_node::m_uv_scale_u,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.0f, .max = 64.0f, .step = 0.05f, .group = "Parameters", .label = "UV Scale U"}
    },
    mark_node_dirty
);

const Property<float> Mesh_sphere_node::uv_scale_v_property = Property<float>::register_member(
    "uv_scale_v", Mesh_sphere_node::property_owner_type(), &Mesh_sphere_node::m_uv_scale_v,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.0f, .max = 64.0f, .step = 0.05f, .group = "Parameters", .label = "UV Scale V"}
    },
    mark_node_dirty
);

Mesh_sphere_node::Mesh_sphere_node()
    : Geometry_graph_node{"Mesh Sphere"}
{
    make_input_pin(Geometry_pin_key::float_value, "radius");
    make_input_pin(Geometry_pin_key::int_value,   "slices");
    make_input_pin(Geometry_pin_key::int_value,   "stacks");
    make_input_pin(Geometry_pin_key::float_value, "uv_scale_u");
    make_input_pin(Geometry_pin_key::float_value, "uv_scale_v");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Mesh_sphere_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float radius         = get_input(0).get_float(m_radius);
    const int   slice_count    = get_slice_count();
    const int   stack_division = get_stack_division();
    const float uv_scale_u     = get_input(3).get_float(m_uv_scale_u);
    const float uv_scale_v     = get_input(4).get_float(m_uv_scale_v);

    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("sphere");
    erhe::geometry::shapes::make_sphere(
        geometry->get_mesh(),
        radius,
        static_cast<unsigned int>(slice_count),
        static_cast<unsigned int>(stack_division)
    );
    if ((uv_scale_u != 1.0f) || (uv_scale_v != 1.0f)) {
        erhe::geometry::Mesh_attributes attributes{geometry->get_mesh()};
        erhe::geometry::scale_mesh_texture_coordinates(geometry->get_mesh(), attributes, 0, glm::vec2{uv_scale_u, uv_scale_v});
    }
    process_for_graph(*geometry.get());
    set_output(0, Geometry_payload{.value = geometry});
}

auto Mesh_sphere_node::get_slice_count() const -> int
{
    return get_mesh_count(get_input(1).get_int(m_slice_count), erhe::geometry::shapes::sphere_min_slice_count);
}

auto Mesh_sphere_node::get_stack_division() const -> int
{
    return get_mesh_count(get_input(2).get_int(m_stack_division), erhe::geometry::shapes::sphere_min_stack_count);
}

auto Mesh_sphere_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {radius_property, 0, get_input(0).get_float(m_radius)},
        {slices_property, 1, get_slice_count()},
        {stacks_property, 2, get_stack_division()},
        {uv_scale_u_property, 3, get_input(3).get_float(m_uv_scale_u)},
        {uv_scale_v_property, 4, get_input(4).get_float(m_uv_scale_v)}
    });
}

void Mesh_sphere_node::imgui()
{
    if (graph_input_row(get_input_pins()[0], "Radius", m_radius, get_input(0).get_float(m_radius), Graph_drag{.speed = 0.01f, .min_value = 0.01f, .max_value = 100.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[1], "Slices", m_slice_count, get_slice_count(), Graph_drag{.speed = 0.1f, .min_value = static_cast<float>(erhe::geometry::shapes::sphere_min_slice_count), .max_value = 128.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[2], "Stacks", m_stack_division, get_stack_division(), Graph_drag{.speed = 0.1f, .min_value = static_cast<float>(erhe::geometry::shapes::sphere_min_stack_count), .max_value = 128.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[3], "UV Scale U", m_uv_scale_u, get_input(3).get_float(m_uv_scale_u), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = 64.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[4], "UV Scale V", m_uv_scale_v, get_input(4).get_float(m_uv_scale_v), Graph_drag{.speed = 0.05f, .min_value = 0.0f, .max_value = 64.0f})) { mark_dirty(); }

    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

void Mesh_sphere_node::write_parameters(nlohmann::json& out) const
{
    out["radius"] = m_radius;
    out["slices"] = m_slice_count;
    out["stacks"] = m_stack_division;
    out["uv_scale_u"] = m_uv_scale_u;
    out["uv_scale_v"] = m_uv_scale_v;
}

void Mesh_sphere_node::read_parameters(const nlohmann::json& in)
{
    m_radius         = read_json_number(in, "radius", m_radius);
    m_slice_count    = read_json_number(in, "slices", m_slice_count);
    m_stack_division = read_json_number(in, "stacks", m_stack_division);
    m_uv_scale_u     = read_json_number(in, "uv_scale_u", m_uv_scale_u);
    m_uv_scale_v     = read_json_number(in, "uv_scale_v", m_uv_scale_v);
    report_mesh_count("Mesh Sphere", "slices", m_slice_count);
    report_mesh_count("Mesh Sphere", "stacks", m_stack_division);
    mark_dirty();
}

}
