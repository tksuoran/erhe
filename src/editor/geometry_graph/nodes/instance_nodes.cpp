#include "geometry_graph/nodes/instance_nodes.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <random>

namespace editor {

// Distribute_points_node

auto Distribute_points_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Distribute_points_node");
    return s_id;
}

auto Distribute_points_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<int> Distribute_points_node::count_property =
    erhe::property::Property<int>::register_member(
        "count", Distribute_points_node::property_owner_type(), &Distribute_points_node::m_count,
        erhe::property::Property_metadata{
            .default_value = 100,
            .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui            = erhe::property::Property_ui{.min = 0.0f, .max = 100000.0f, .step = 1.0f, .group = "Parameters", .label = "Count"}
        },
        mark_node_dirty
    );

const erhe::property::Property<int> Distribute_points_node::seed_property =
    erhe::property::Property<int>::register_member(
        "seed", Distribute_points_node::property_owner_type(), &Distribute_points_node::m_seed,
        erhe::property::Property_metadata{
            .flags  = erhe::property::Property_flags::none,
            .ui     = erhe::property::Property_ui{.group = "Parameters", .label = "Seed"}
        },
        mark_node_dirty
    );

Distribute_points_node::Distribute_points_node()
    : Geometry_graph_node{"Distribute Points"}
{
    make_input_pin(Geometry_pin_key::geometry,  "in");
    make_input_pin(Geometry_pin_key::int_value, "count");
    make_input_pin(Geometry_pin_key::int_value, "seed");
    make_output_pin(Geometry_pin_key::points, "points");
}

void Distribute_points_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(0).get_geometry();
    if (!source) {
        set_output(0, Geometry_payload{});
        return;
    }

    const int count = get_point_count();
    const int seed  = get_input(2).get_int(m_seed);

    // Fan triangulate every facet and build a cumulative area table so
    // triangles can be picked with probability proportional to area.
    const GEO::Mesh& mesh = source->get_mesh();
    std::vector<glm::vec3> triangle_vertices;  // 3 per triangle
    std::vector<glm::vec3> triangle_normals;   // 1 per triangle
    std::vector<float>     cumulative_areas;   // 1 per triangle, running sum
    float total_area = 0.0f;
    for (GEO::index_t facet : mesh.facets) {
        const GEO::index_t corner_count = mesh.facets.nb_corners(facet);
        if (corner_count < 3) {
            continue;
        }
        const GEO::vec3f p0 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, 0));
        const glm::vec3 a{p0.x, p0.y, p0.z};
        for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
            const GEO::vec3f p1 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i));
            const GEO::vec3f p2 = erhe::geometry::get_pointf(mesh.vertices, mesh.facets.vertex(facet, i + 1));
            const glm::vec3 b{p1.x, p1.y, p1.z};
            const glm::vec3 c{p2.x, p2.y, p2.z};
            const glm::vec3 cross_product = glm::cross(b - a, c - a);
            const float double_area = glm::length(cross_product);
            if (!(double_area > 0.0f)) {
                continue;
            }
            triangle_vertices.push_back(a);
            triangle_vertices.push_back(b);
            triangle_vertices.push_back(c);
            triangle_normals.push_back(cross_product / double_area);
            total_area += 0.5f * double_area;
            cumulative_areas.push_back(total_area);
        }
    }

    std::shared_ptr<Point_cloud> points = std::make_shared<Point_cloud>();
    if ((total_area > 0.0f) && (count > 0)) {
        points->positions.reserve(static_cast<std::size_t>(count));
        points->normals.reserve(static_cast<std::size_t>(count));
        std::mt19937 rng{static_cast<std::mt19937::result_type>(seed)};
        std::uniform_real_distribution<float> uniform_01{0.0f, 1.0f};
        for (int i = 0; i < count; ++i) {
            const float pick = uniform_01(rng) * total_area;
            const auto  it   = std::lower_bound(cumulative_areas.begin(), cumulative_areas.end(), pick);
            const std::size_t triangle =
                (it != cumulative_areas.end())
                    ? static_cast<std::size_t>(std::distance(cumulative_areas.begin(), it))
                    : (cumulative_areas.size() - 1);
            const glm::vec3& a = triangle_vertices[(3 * triangle) + 0];
            const glm::vec3& b = triangle_vertices[(3 * triangle) + 1];
            const glm::vec3& c = triangle_vertices[(3 * triangle) + 2];
            float u = uniform_01(rng);
            float v = uniform_01(rng);
            if ((u + v) > 1.0f) { // reflect into the triangle
                u = 1.0f - u;
                v = 1.0f - v;
            }
            points->positions.push_back(a + (u * (b - a)) + (v * (c - a)));
            points->normals.push_back(triangle_normals[triangle]);
        }
    }
    set_output(0, Geometry_payload{.value = points});
}

auto Distribute_points_node::get_point_count() const -> int
{
    return std::clamp(get_input(1).get_int(m_count), 0, c_max_point_count);
}

auto Distribute_points_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {count_property, 1, get_point_count()},
        {seed_property, 2, get_input(2).get_int(m_seed)}
    });
}

void Distribute_points_node::imgui()
{
    if (graph_input_row(get_input_pins()[1], "Count", m_count, get_point_count(), Graph_drag{.speed = 1.0f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_point_count)})) { mark_dirty(); }
    if (graph_input_row(get_input_pins()[2], "Seed", m_seed, get_input(2).get_int(m_seed), Graph_drag{.speed = 0.1f})) { mark_dirty(); }

    const std::shared_ptr<Point_cloud> points = get_output(0).get_points();
    if (points) {
        graph_text_line();
        ImGui::Text("Points: %zu", points->positions.size());
    }
}

void Distribute_points_node::write_parameters(nlohmann::json& out) const
{
    out["count"] = m_count;
    out["seed"]  = m_seed;
}

void Distribute_points_node::read_parameters(const nlohmann::json& in)
{
    m_count = read_json_number(in, "count", m_count);
    m_seed  = read_json_number(in, "seed",  m_seed);
    mark_dirty();
}

// Instance_on_points_node

auto Instance_on_points_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Instance_on_points_node");
    return s_id;
}

auto Instance_on_points_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<float> Instance_on_points_node::scale_property =
    erhe::property::Property<float>::register_member(
        "scale", Instance_on_points_node::property_owner_type(), &Instance_on_points_node::m_scale,
        erhe::property::Property_metadata{
            .default_value = 1.0f,
            .flags         = erhe::property::Property_flags::none,
            .ui            = erhe::property::Property_ui{.min = 0.0f, .max = 100.0f, .step = 0.01f, .group = "Parameters", .label = "Scale"}
        },
        mark_node_dirty
    );

const erhe::property::Property<bool> Instance_on_points_node::align_to_normal_property =
    erhe::property::Property<bool>::register_member(
        "align", Instance_on_points_node::property_owner_type(), &Instance_on_points_node::m_align_to_normal,
        erhe::property::Property_metadata{
            .default_value = true,
            .flags         = erhe::property::Property_flags::none,
            .ui            = erhe::property::Property_ui{.group = "Parameters", .label = "Align to normal"}
        },
        mark_node_dirty
    );

Instance_on_points_node::Instance_on_points_node()
    : Geometry_graph_node{"Instance on Points"}
{
    // Multi-input socket: connected point clouds concatenate.
    make_input_pin(Geometry_pin_key::points,      "points", true);
    make_input_pin(Geometry_pin_key::geometry,    "instance");
    make_input_pin(Geometry_pin_key::float_value, "scale");
    make_output_pin(Geometry_pin_key::instances, "instances");
}

void Instance_on_points_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<Point_cloud>              points   = get_input(0).get_points();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(1).get_geometry();
    if (!points || points->positions.empty() || !geometry) {
        set_output(0, Geometry_payload{});
        return;
    }

    const float scale = get_input(2).get_float(m_scale);
    const bool  align = m_align_to_normal && (points->normals.size() == points->positions.size());

    std::shared_ptr<Geometry_instances> instances = std::make_shared<Geometry_instances>();
    Geometry_instances::Entry& entry = instances->entries.emplace_back();
    entry.geometry     = geometry;
    entry.normal_style = get_input(1).normal_style;
    entry.transforms.reserve(points->positions.size());
    for (std::size_t i = 0, end = points->positions.size(); i < end; ++i) {
        glm::vec3 axis_x{1.0f, 0.0f, 0.0f};
        glm::vec3 axis_y{0.0f, 1.0f, 0.0f};
        glm::vec3 axis_z{0.0f, 0.0f, 1.0f};
        if (align) {
            // Right handed orthonormal basis with +Y along the normal;
            // the rotation around the normal is arbitrary.
            axis_y = points->normals[i];
            const glm::vec3 reference = (std::abs(axis_y.y) < 0.99f) ? glm::vec3{0.0f, 1.0f, 0.0f} : glm::vec3{1.0f, 0.0f, 0.0f};
            axis_x = glm::normalize(glm::cross(axis_y, reference));
            axis_z = glm::cross(axis_x, axis_y);
        }
        entry.transforms.push_back(
            glm::mat4{
                glm::vec4{axis_x * scale, 0.0f},
                glm::vec4{axis_y * scale, 0.0f},
                glm::vec4{axis_z * scale, 0.0f},
                glm::vec4{points->positions[i], 1.0f}
            }
        );
    }
    set_output(0, Geometry_payload{.value = instances});
}

auto Instance_on_points_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {scale_property, 2, get_input(2).get_float(m_scale)}
    });
}

void Instance_on_points_node::imgui()
{
    if (graph_input_row(get_input_pins()[2], "Scale", m_scale, get_input(2).get_float(m_scale), Graph_drag{.speed = 0.01f, .min_value = 0.0f, .max_value = 100.0f})) { mark_dirty(); }
    graph_parameter_row("Align to normal");
    if (ImGui::Checkbox("##align_to_normal", &m_align_to_normal)) { mark_dirty(); }

    const std::shared_ptr<Geometry_instances> instances = get_output(0).get_instances();
    if (instances) {
        graph_text_line();
        ImGui::Text("Instances: %zu", instances->instance_count());
    }
}

void Instance_on_points_node::write_parameters(nlohmann::json& out) const
{
    out["scale"] = m_scale;
    out["align"] = m_align_to_normal;
}

void Instance_on_points_node::read_parameters(const nlohmann::json& in)
{
    m_scale           = read_json_number(in, "scale", m_scale);
    m_align_to_normal = in.value("align", m_align_to_normal);
    mark_dirty();
}

// Realize_instances_node

Realize_instances_node::Realize_instances_node()
    : Geometry_graph_node{"Realize Instances"}
{
    // Multi-input socket: connected instance sets concatenate.
    make_input_pin(Geometry_pin_key::instances, "instances", true);
    make_output_pin(Geometry_pin_key::geometry, "out");
}

void Realize_instances_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<Geometry_instances> instances = get_input(0).get_instances();
    if (!instances || (instances->instance_count() == 0)) {
        set_output(0, Geometry_payload{});
        return;
    }

    std::shared_ptr<erhe::geometry::Geometry> realized = std::make_shared<erhe::geometry::Geometry>("realized");
    bool has_corner_normals = true;
    for (const Geometry_instances::Entry& entry : instances->entries) {
        if (!entry.geometry) {
            continue;
        }
        has_corner_normals = has_corner_normals && (entry.normal_style == erhe::primitive::Normal_style::corner_normals);
        for (const glm::mat4& transform : entry.transforms) {
            realized->merge_with_transform(*entry.geometry.get(), erhe::geometry::to_geo_mat4f(transform));
        }
    }
    process_for_graph(*realized.get());
    set_output(0, Geometry_payload{.value = realized, .normal_style = has_corner_normals ? erhe::primitive::Normal_style::corner_normals : erhe::primitive::Normal_style::point_normals});
}

void Realize_instances_node::imgui()
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_output(0).get_geometry();
    if (geometry) {
        const GEO::Mesh& mesh = geometry->get_mesh();
        graph_text_line();
        ImGui::Text("Vertices: %u Facets: %u", mesh.vertices.nb(), mesh.facets.nb());
    }
}

// Repeat_node

auto Repeat_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Repeat_node");
    return s_id;
}

auto Repeat_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const erhe::property::Property<int> Repeat_node::count_property =
    erhe::property::Property<int>::register_member(
        "count", Repeat_node::property_owner_type(), &Repeat_node::m_count,
        erhe::property::Property_metadata{
            .default_value = 1,
            .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
            .ui            = erhe::property::Property_ui{
                .min   = 0.0f,
                .max   = static_cast<float>(Repeat_node::c_max_count),
                .step  = 1.0f,
                .group = "Parameters",
                .label = "Count"
            }
        },
        mark_node_dirty
    );

Repeat_node::Repeat_node(const std::size_t pin_key)
    : Geometry_graph_node{(pin_key == Geometry_pin_key::part) ? "Repeat Part" : "Repeat"}
    , m_pin_key          {pin_key}
{
    make_input_pin(m_pin_key,                    "in", m_pin_key == Geometry_pin_key::part);
    make_input_pin(Geometry_pin_key::int_value,  "count");
    make_input_pin(Geometry_pin_key::mat4_value, "step");
    if (m_pin_key == Geometry_pin_key::part) {
        make_output_pin(Geometry_pin_key::part, "out");
    } else {
        make_output_pin(Geometry_pin_key::instances, "instances");
    }
}

void Repeat_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const int count = get_count();
    if ((!get_input(0).get_geometry() && !get_input(0).get_part()) || (count < 1)) {
        set_output(0, Geometry_payload{});
        return;
    }

    if (m_pin_key == Geometry_pin_key::part) {
        const glm::mat4 step = get_input(2).get_mat4();
        set_output(
            0,
            Geometry_payload{
                .value = is_kit_part_transform(step)
                    ? repeat_kit_parts(get_input(0).get_part(), step, count)
                    : make_refused_kit_part(c_kit_part_transform_refusal)
            }
        );
        return;
    }

    std::shared_ptr<Geometry_instances> instances = std::make_shared<Geometry_instances>();
    Geometry_instances::Entry& entry = instances->entries.emplace_back();
    entry.geometry     = get_input(0).get_geometry();
    entry.normal_style = get_input(0).normal_style;
    entry.transforms.reserve(static_cast<std::size_t>(count));
    // In double precision, so the rounding of the steps does not add up.
    const glm::dmat4 step{get_input(2).get_mat4()};
    glm::dmat4       transform{1.0};
    for (int i = 0; i < count; ++i) {
        entry.transforms.push_back(glm::mat4{transform});
        transform = step * transform;
    }
    set_output(0, Geometry_payload{.value = instances});
}

auto Repeat_node::get_count() const -> int
{
    return std::clamp(get_input(1).get_int(m_count), 0, c_max_count);
}

auto Repeat_node::get_linked_property_value(const erhe::property::Dependency_property& property) const -> std::optional<Linked_property_value>
{
    return find_linked_property_value(property, {
        {count_property, 1, get_count()}
    });
}

void Repeat_node::imgui()
{
    if (graph_input_row(get_input_pins()[1], "Count", m_count, get_count(), Graph_drag{.speed = 0.1f, .min_value = 0.0f, .max_value = static_cast<float>(c_max_count)})) { mark_dirty(); }

    const std::shared_ptr<Geometry_instances>  instances = get_output(0).get_instances();
    const std::shared_ptr<const Kit_part_list> part      = get_output(0).get_part();
    graph_text_line();
    if (m_pin_key == Geometry_pin_key::part) {
        ImGui::Text("Parts: %zu", part ? part->get_part_count() : std::size_t{0});
    } else {
        ImGui::Text("Instances: %zu", instances ? instances->instance_count() : std::size_t{0});
    }
    graph_show_warnings(*this);
}

auto Repeat_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    const int count = get_input(1).get_int(m_count);
    if (count > c_max_count) {
        warnings.push_back(fmt::format("Count {} limited to {}", count, c_max_count));
    }
    const std::shared_ptr<const Kit_part_list> part = get_output(0).get_part();
    if (part && (part->get_refusal() != nullptr)) {
        warnings.push_back(*part->get_refusal());
    } else if ((m_pin_key == Geometry_pin_key::part) && !is_kit_part_transform(get_input(2).get_mat4())) {
        warnings.emplace_back(c_kit_part_transform_refusal);
    }
    return warnings;
}

void Repeat_node::write_parameters(nlohmann::json& out) const
{
    out["count"] = m_count;
}

void Repeat_node::read_parameters(const nlohmann::json& in)
{
    m_count = read_json_number(in, "count", m_count);
    mark_dirty();
}

}
