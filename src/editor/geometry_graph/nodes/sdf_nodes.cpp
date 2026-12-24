#include "geometry_graph/nodes/sdf_nodes.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_voxel/voxel.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace editor {

namespace {

void show_sdf_stats(const Geometry_payload& output)
{
    const std::shared_ptr<erhe::voxel::Grid> sdf = output.get_sdf();
    if (sdf) {
        graph_text_line();
        ImGui::Text("Voxels: %lld", static_cast<long long>(sdf->get_active_voxel_count()));
    }
}

} // anonymous namespace

auto Sdf_create_parameters::imgui() -> bool
{
    graph_parameter_row("Voxel size");
    return ImGui::DragFloat("##voxel_size", &voxel_size, 0.001f, sdf_min_voxel_size, sdf_max_voxel_size, "%.3f");
}

void Sdf_create_parameters::write(nlohmann::json& out) const
{
    out["voxel_size"] = voxel_size;
}

void Sdf_create_parameters::read(const nlohmann::json& in)
{
    voxel_size = read_json_number(in, "voxel_size", voxel_size);
}

auto Sdf_create_parameters::get_create_info() const -> erhe::voxel::Grid_create_info
{
    return erhe::voxel::Grid_create_info{
        .voxel_size        = std::clamp(voxel_size, sdf_min_voxel_size, sdf_max_voxel_size),
        .narrow_band_width = sdf_narrow_band_width
    };
}

auto sdf_voxel_size_ui() -> erhe::property::Property_ui
{
    return erhe::property::Property_ui{.min = sdf_min_voxel_size, .max = sdf_max_voxel_size, .step = 0.001f, .group = "Parameters", .label = "Voxel size"};
}

// Sdf_sphere_node

namespace {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

} // anonymous namespace

auto Sdf_sphere_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_sphere_node");
    return s_id;
}

auto Sdf_sphere_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_sphere_node::voxel_size_property = Property<float>::register_property(
    "voxel_size", Sdf_sphere_node::property_owner_type(),
    Property_metadata{
        .default_value = 0.05f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = sdf_voxel_size_ui(),
        .bridge        = make_sdf_voxel_size_bridge<Sdf_sphere_node>(&Sdf_sphere_node::m_create_parameters)
    }
);

const Property<float> Sdf_sphere_node::radius_property = Property<float>::register_member(
    "radius", Sdf_sphere_node::property_owner_type(), &Sdf_sphere_node::m_radius,
    Property_metadata{
        .default_value = 1.0f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.001f, .max = 1000.0f, .step = 0.01f, .group = "Parameters", .label = "Radius"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_sphere_node::center_property = Property<glm::vec3>::register_member(
    "center", Sdf_sphere_node::property_owner_type(), &Sdf_sphere_node::m_center,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Center"}
    },
    mark_node_dirty
);

Sdf_sphere_node::Sdf_sphere_node()
    : Geometry_graph_node{"Grid SDF Sphere"}
{
    make_input_pin(Geometry_pin_key::float_value, "radius");
    make_input_pin(Geometry_pin_key::vec3_value,  "center");
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_sphere_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const float     radius = get_radius();
    const glm::vec3 center = get_input(1).get_vec3(m_center);

    std::shared_ptr<erhe::voxel::Grid> sdf = std::make_shared<erhe::voxel::Grid>(
        erhe::voxel::Grid::make_sphere(m_create_parameters.get_create_info(), center, radius)
    );
    set_output(0, Geometry_payload{.value = sdf});
}

auto Sdf_sphere_node::get_radius() const -> float
{
    return std::max(0.001f, get_input(0).get_float(m_radius));
}

auto Sdf_sphere_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {radius_property, 0, get_radius()},
        {center_property, 1, get_input(1).get_vec3(m_center)}
    });
}

void Sdf_sphere_node::imgui()
{
    if (m_create_parameters.imgui()) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[0], "Radius", m_radius, get_radius(), Graph_drag{.speed = 0.01f, .min_value = 0.001f, .max_value = 1000.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[1], "Center", m_center, get_input(1).get_vec3(m_center))) { mark_dirty(); }
    show_sdf_stats(get_output(0));
}

void Sdf_sphere_node::write_parameters(nlohmann::json& out) const
{
    m_create_parameters.write(out);
    out["radius"] = m_radius;
    write_vec3(out, "center", m_center);
}

void Sdf_sphere_node::read_parameters(const nlohmann::json& in)
{
    m_create_parameters.read(in);
    m_radius = read_json_number(in, "radius", m_radius);
    m_center = read_vec3(in, "center", m_center);
    mark_dirty();
}

// Sdf_capsule_node

auto Sdf_capsule_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_capsule_node");
    return s_id;
}

auto Sdf_capsule_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_capsule_node::voxel_size_property = Property<float>::register_property(
    "voxel_size", Sdf_capsule_node::property_owner_type(),
    Property_metadata{
        .default_value = 0.05f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = sdf_voxel_size_ui(),
        .bridge        = make_sdf_voxel_size_bridge<Sdf_capsule_node>(&Sdf_capsule_node::m_create_parameters)
    }
);

const Property<glm::vec3> Sdf_capsule_node::p0_property = Property<glm::vec3>::register_member(
    "p0", Sdf_capsule_node::property_owner_type(), &Sdf_capsule_node::m_p0,
    Property_metadata{
        .default_value = glm::vec3{0.0f, -1.0f, 0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "P0"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_capsule_node::p1_property = Property<glm::vec3>::register_member(
    "p1", Sdf_capsule_node::property_owner_type(), &Sdf_capsule_node::m_p1,
    Property_metadata{
        .default_value = glm::vec3{0.0f, 1.0f, 0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "P1"}
    },
    mark_node_dirty
);

const Property<float> Sdf_capsule_node::radius0_property = Property<float>::register_member(
    "radius0", Sdf_capsule_node::property_owner_type(), &Sdf_capsule_node::m_radius0,
    Property_metadata{
        .default_value = 0.5f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.001f, .max = 1000.0f, .step = 0.01f, .group = "Parameters", .label = "Radius 0"}
    },
    mark_node_dirty
);

const Property<float> Sdf_capsule_node::radius1_property = Property<float>::register_member(
    "radius1", Sdf_capsule_node::property_owner_type(), &Sdf_capsule_node::m_radius1,
    Property_metadata{
        .default_value = 0.5f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.001f, .max = 1000.0f, .step = 0.01f, .group = "Parameters", .label = "Radius 1"}
    },
    mark_node_dirty
);

Sdf_capsule_node::Sdf_capsule_node()
    : Geometry_graph_node{"Grid SDF Capsule"}
{
    make_input_pin(Geometry_pin_key::vec3_value,  "p0");
    make_input_pin(Geometry_pin_key::vec3_value,  "p1");
    make_input_pin(Geometry_pin_key::float_value, "radius 0");
    make_input_pin(Geometry_pin_key::float_value, "radius 1");
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_capsule_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const glm::vec3 p0      = get_input(0).get_vec3(m_p0);
    const glm::vec3 p1      = get_input(1).get_vec3(m_p1);
    const float     radius0 = get_radius0();
    const float     radius1 = get_radius1();

    std::shared_ptr<erhe::voxel::Grid> sdf = std::make_shared<erhe::voxel::Grid>(
        erhe::voxel::Grid::make_capsule(m_create_parameters.get_create_info(), p0, p1, radius0, radius1)
    );
    set_output(0, Geometry_payload{.value = sdf});
}

auto Sdf_capsule_node::get_radius0() const -> float
{
    return std::max(0.001f, get_input(2).get_float(m_radius0));
}

auto Sdf_capsule_node::get_radius1() const -> float
{
    return std::max(0.001f, get_input(3).get_float(m_radius1));
}

auto Sdf_capsule_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {p0_property, 0, get_input(0).get_vec3(m_p0)},
        {p1_property, 1, get_input(1).get_vec3(m_p1)},
        {radius0_property, 2, get_radius0()},
        {radius1_property, 3, get_radius1()}
    });
}

void Sdf_capsule_node::imgui()
{
    if (m_create_parameters.imgui()) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[0], "P0", m_p0, get_input(0).get_vec3(m_p0))) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[1], "P1", m_p1, get_input(1).get_vec3(m_p1))) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[2], "Radius 0", m_radius0, get_radius0(), Graph_drag{.speed = 0.01f, .min_value = 0.001f, .max_value = 1000.0f})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[3], "Radius 1", m_radius1, get_radius1(), Graph_drag{.speed = 0.01f, .min_value = 0.001f, .max_value = 1000.0f})) { mark_dirty(); }
    show_sdf_stats(get_output(0));
}

void Sdf_capsule_node::write_parameters(nlohmann::json& out) const
{
    m_create_parameters.write(out);
    write_vec3(out, "p0", m_p0);
    write_vec3(out, "p1", m_p1);
    out["radius0"] = m_radius0;
    out["radius1"] = m_radius1;
}

void Sdf_capsule_node::read_parameters(const nlohmann::json& in)
{
    m_create_parameters.read(in);
    m_p0      = read_vec3(in, "p0", m_p0);
    m_p1      = read_vec3(in, "p1", m_p1);
    m_radius0 = read_json_number(in, "radius0", m_radius0);
    m_radius1 = read_json_number(in, "radius1", m_radius1);
    mark_dirty();
}

// Sdf_from_geometry_node

auto Sdf_from_geometry_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_from_geometry_node");
    return s_id;
}

auto Sdf_from_geometry_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_from_geometry_node::voxel_size_property = Property<float>::register_property(
    "voxel_size", Sdf_from_geometry_node::property_owner_type(),
    Property_metadata{
        .default_value = 0.05f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = sdf_voxel_size_ui(),
        .bridge        = make_sdf_voxel_size_bridge<Sdf_from_geometry_node>(&Sdf_from_geometry_node::m_create_parameters)
    }
);

Sdf_from_geometry_node::Sdf_from_geometry_node()
    : Geometry_graph_node{"Mesh to SDF Grid"}
{
    make_input_pin(Geometry_pin_key::geometry, "geometry");
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_from_geometry_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(0).get_geometry();
    if (!geometry) {
        set_output(0, Geometry_payload{});
        return;
    }
    std::shared_ptr<erhe::voxel::Grid> sdf = std::make_shared<erhe::voxel::Grid>(
        erhe::voxel::Grid::from_geometry(m_create_parameters.get_create_info(), *geometry.get())
    );
    set_output(0, Geometry_payload{.value = sdf});
}

void Sdf_from_geometry_node::imgui()
{
    if (m_create_parameters.imgui()) { mark_dirty(); }
    show_sdf_stats(get_output(0));
}

void Sdf_from_geometry_node::write_parameters(nlohmann::json& out) const
{
    m_create_parameters.write(out);
}

void Sdf_from_geometry_node::read_parameters(const nlohmann::json& in)
{
    m_create_parameters.read(in);
    mark_dirty();
}

// Sdf_to_geometry_node

auto Sdf_to_geometry_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_to_geometry_node");
    return s_id;
}

auto Sdf_to_geometry_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_to_geometry_node::adaptivity_property = Property<float>::register_member(
    "adaptivity", Sdf_to_geometry_node::property_owner_type(), &Sdf_to_geometry_node::m_adaptivity,
    Property_metadata{
        .flags  = erhe::property::Property_flags::none,
        .ui     = Property_ui{.min = 0.0f, .max = 1.0f, .step = 0.01f, .group = "Parameters", .label = "Adaptivity"}
    },
    mark_node_dirty
);

Sdf_to_geometry_node::Sdf_to_geometry_node()
    : Geometry_graph_node{"SDF Grid to Mesh"}
{
    make_input_pin(Geometry_pin_key::sdf, "sdf");
    make_input_pin(Geometry_pin_key::float_value, "adaptivity");
    make_output_pin(Geometry_pin_key::geometry, "geometry");
}

void Sdf_to_geometry_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::voxel::Grid> sdf = get_input(0).get_sdf();
    if (!sdf || sdf->is_empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const float adaptivity = get_adaptivity();

    std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("sdf mesh");
    sdf->to_geometry(*geometry.get(), adaptivity);
    process_for_graph(*geometry.get());
    set_output(0, Geometry_payload{.value = geometry});
}

auto Sdf_to_geometry_node::get_adaptivity() const -> float
{
    return std::clamp(get_input(1).get_float(m_adaptivity), 0.0f, 1.0f);
}

auto Sdf_to_geometry_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {adaptivity_property, 1, get_adaptivity()}
    });
}

void Sdf_to_geometry_node::imgui()
{
    if (graph_input_row(get_input_pins()[1], "Adaptivity", m_adaptivity, get_adaptivity(), Graph_drag{.speed = 0.01f, .min_value = 0.0f, .max_value = 1.0f})) { mark_dirty(); }
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

void Sdf_to_geometry_node::write_parameters(nlohmann::json& out) const
{
    out["adaptivity"] = m_adaptivity;
}

void Sdf_to_geometry_node::read_parameters(const nlohmann::json& in)
{
    m_adaptivity = read_json_number(in, "adaptivity", m_adaptivity);
    mark_dirty();
}

// Sdf_boolean_node

namespace {
constexpr erhe::property::Enum_entry c_sdf_boolean_operation_entries[] = {
    {"Union",        static_cast<int32_t>(Sdf_boolean_node::Boolean_operation::union_operation)},
    {"Intersection", static_cast<int32_t>(Sdf_boolean_node::Boolean_operation::intersection)},
    {"Difference",   static_cast<int32_t>(Sdf_boolean_node::Boolean_operation::difference)},
};
const erhe::property::Enum_info c_sdf_boolean_operation_enum_info{"Sdf_boolean_operation", c_sdf_boolean_operation_entries};
} // anonymous namespace

auto Sdf_boolean_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_boolean_node");
    return s_id;
}

auto Sdf_boolean_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<Sdf_boolean_node::Boolean_operation> Sdf_boolean_node::operation_property =
    Property<Sdf_boolean_node::Boolean_operation>::register_member(
        "operation", Sdf_boolean_node::property_owner_type(),
        c_sdf_boolean_operation_enum_info, &Sdf_boolean_node::m_operation,
        Property_metadata{
            .flags  = erhe::property::Property_flags::none,
            .ui     = Property_ui{.group = "Parameters", .label = "Operation"}
        },
        mark_node_dirty
    );

Sdf_boolean_node::Sdf_boolean_node()
    : Geometry_graph_node{"Grid SDF Boolean"}
{
    make_input_pin(Geometry_pin_key::sdf, "a");
    // b is a multi-input socket: multiple links union together (see
    // Geometry_payload::operator+=) before the operation is applied.
    make_input_pin(Geometry_pin_key::sdf, "b", true);
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_boolean_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::voxel::Grid> a = get_input(0).get_sdf();
    const std::shared_ptr<erhe::voxel::Grid> b = get_input(1).get_sdf();
    if (!a || !b) {
        // Pass through whichever side is connected so partial graphs stay
        // visible (union with empty is the other operand; the mesh
        // Boolean_node behaves the same way).
        const std::shared_ptr<erhe::voxel::Grid> connected = a ? a : b;
        set_output(0, connected ? Geometry_payload{.value = connected} : Geometry_payload{});
        return;
    }
    if (a->get_voxel_size() != b->get_voxel_size()) {
        // Grids with mismatched voxel sizes cannot be combined; pass a
        // through. imgui() derives the warning from the input payloads
        // (evaluate() only ever runs on the worker's shadow clone, so a
        // member written here would never be visible on the live node).
        set_output(0, Geometry_payload{.value = a});
        return;
    }

    std::shared_ptr<erhe::voxel::Grid> result = std::make_shared<erhe::voxel::Grid>(*a.get());
    switch (m_operation) {
        case Boolean_operation::union_operation: result->union_with(*b.get()); break;
        case Boolean_operation::intersection:    result->intersect (*b.get()); break;
        case Boolean_operation::difference:      result->subtract  (*b.get()); break;
    }
    set_output(0, Geometry_payload{.value = result});
}

void Sdf_boolean_node::imgui()
{
    const char* operation_names[] = { "Union", "Intersection", "Difference" };
    int operation = static_cast<int>(m_operation);
    graph_parameter_row("Operation");
    if (imgui_enum_combo("operation", operation, operation_names, IM_ARRAYSIZE(operation_names), content_scale())) {
        m_operation = static_cast<Boolean_operation>(operation);
        mark_dirty();
    }
    // Derived from the input payloads copied back after evaluation, not
    // from state written in evaluate() (which runs on the shadow clone).
    const std::shared_ptr<erhe::voxel::Grid> a = get_input(0).get_sdf();
    const std::shared_ptr<erhe::voxel::Grid> b = get_input(1).get_sdf();
    if (a && b && (a->get_voxel_size() != b->get_voxel_size())) {
        graph_text_line();
        ImGui::TextColored(ImVec4{1.0f, 0.5f, 0.2f, 1.0f}, "Voxel size mismatch");
    }
    show_sdf_stats(get_output(0));
}

void Sdf_boolean_node::write_parameters(nlohmann::json& out) const
{
    out["operation"] = static_cast<int>(m_operation);
}

void Sdf_boolean_node::read_parameters(const nlohmann::json& in)
{
    m_operation = static_cast<Boolean_operation>(read_json_number(in, "operation", static_cast<int>(m_operation)));
    mark_dirty();
}

// Sdf_offset_node

auto Sdf_offset_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_offset_node");
    return s_id;
}

auto Sdf_offset_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_offset_node::distance_property = Property<float>::register_member(
    "distance", Sdf_offset_node::property_owner_type(), &Sdf_offset_node::m_distance,
    Property_metadata{
        .default_value = 0.1f,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = -1.0f, .max = 1.0f, .step = 0.005f, .group = "Parameters", .label = "Distance"}
    },
    mark_node_dirty
);

Sdf_offset_node::Sdf_offset_node()
    : Geometry_graph_node{"Grid SDF Offset"}
{
    make_input_pin(Geometry_pin_key::sdf, "sdf");
    make_input_pin(Geometry_pin_key::float_value, "distance");
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_offset_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::voxel::Grid> source = get_input(0).get_sdf();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    std::shared_ptr<erhe::voxel::Grid> result = std::make_shared<erhe::voxel::Grid>(*source.get());
    result->offset(get_distance());
    set_output(0, Geometry_payload{.value = result});
}

auto Sdf_offset_node::get_distance() const -> float
{
    const float                              distance = get_input(1).get_float(m_distance);
    const std::shared_ptr<erhe::voxel::Grid> source   = get_input(0).get_sdf();
    if (!source) {
        return distance;
    }
    // LevelSetFilter::offset advances in ~half-voxel CFL steps and the
    // narrow band only represents +/- background of signed distance, so
    // large offsets are both slow (thousands of renormalization passes)
    // and unrepresentable. Clamp to a small multiple of the narrow band.
    const float limit = 2.0f * source->get_background();
    return std::clamp(distance, -limit, limit);
}

auto Sdf_offset_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {distance_property, 1, get_distance()}
    });
}

void Sdf_offset_node::imgui()
{
    // evaluate() clamps to 2x the grid background (unknown here), so keep
    // the widget range conservative for the default 0.05 voxel size.
    if (graph_input_row(get_input_pins()[1], "Distance", m_distance, get_distance(), Graph_drag{.speed = 0.005f, .min_value = -1.0f, .max_value = 1.0f})) { mark_dirty(); }
    show_sdf_stats(get_output(0));
}

void Sdf_offset_node::write_parameters(nlohmann::json& out) const
{
    out["distance"] = m_distance;
}

void Sdf_offset_node::read_parameters(const nlohmann::json& in)
{
    m_distance = read_json_number(in, "distance", m_distance);
    mark_dirty();
}

// Sdf_smooth_node

auto Sdf_smooth_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_smooth_node");
    return s_id;
}

auto Sdf_smooth_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<int> Sdf_smooth_node::iterations_property = Property<int>::register_member(
    "iterations", Sdf_smooth_node::property_owner_type(), &Sdf_smooth_node::m_iterations,
    Property_metadata{
        .default_value = 1,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.0f, .max = 20.0f, .group = "Parameters", .label = "Iterations"}
    },
    mark_node_dirty
);

Sdf_smooth_node::Sdf_smooth_node()
    : Geometry_graph_node{"Grid SDF Smooth"}
{
    make_input_pin(Geometry_pin_key::sdf, "sdf");
    make_input_pin(Geometry_pin_key::int_value, "iterations");
    make_output_pin(Geometry_pin_key::sdf, "sdf");
}

void Sdf_smooth_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::voxel::Grid> source = get_input(0).get_sdf();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }
    const int iterations = get_iterations();

    std::shared_ptr<erhe::voxel::Grid> result = std::make_shared<erhe::voxel::Grid>(*source.get());
    result->smooth(iterations);
    set_output(0, Geometry_payload{.value = result});
}

auto Sdf_smooth_node::get_iterations() const -> int
{
    return std::clamp(get_input(1).get_int(m_iterations), 0, c_max_iterations);
}

auto Sdf_smooth_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {iterations_property, 1, get_iterations()}
    });
}

void Sdf_smooth_node::imgui()
{
    if (graph_input_row(get_input_pins()[1], "Iterations", m_iterations, get_iterations(), Graph_drag{.speed = 0.1f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_iterations)})) { mark_dirty(); }
    show_sdf_stats(get_output(0));
}

void Sdf_smooth_node::write_parameters(nlohmann::json& out) const
{
    out["iterations"] = m_iterations;
}

void Sdf_smooth_node::read_parameters(const nlohmann::json& in)
{
    m_iterations = read_json_number(in, "iterations", m_iterations);
    mark_dirty();
}

}
