#include "geometry_graph/nodes/geometry_part_nodes.hpp"

#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "level/kit_field_reader.hpp"
#include "level/kit_part_blocks.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_shape_checks.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/divide_concave_facets.hpp"

#include <geogram/mesh/mesh.h>

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <utility>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

namespace {

constexpr std::size_t c_geometry_slot = 0;
constexpr std::size_t c_frame_slot    = 1;

// A shape at the highest detail has the ceiling's share more.
constexpr unsigned int c_most_triangles = static_cast<unsigned int>(static_cast<float>(c_kit_triangle_ceiling) / c_kit_detail_default);

constexpr erhe::property::Enum_entry c_edges_entries[] = {
    {"By angle", static_cast<int32_t>(Kit_mesh_edges::by_angle)},
    {"Hard",     static_cast<int32_t>(Kit_mesh_edges::hard)},
    {"As given", static_cast<int32_t>(Kit_mesh_edges::as_given)},
};
const erhe::property::Enum_info c_edges_enum_info{"Kit_mesh_edges", c_edges_entries};

constexpr erhe::property::Enum_entry c_slots_entries[] = {
    {"Of part",   static_cast<int32_t>(Kit_mesh_slots::of_part)},
    {"Of facets", static_cast<int32_t>(Kit_mesh_slots::of_facets)},
};
const erhe::property::Enum_info c_slots_enum_info{"Kit_mesh_slots", c_slots_entries};

constexpr erhe::property::Enum_entry c_mesh_kind_entries[] = {
    {"Solid",   static_cast<int32_t>(Kit_mesh_kind::solid)},
    {"Surface", static_cast<int32_t>(Kit_mesh_kind::surface)},
};
const erhe::property::Enum_info c_mesh_kind_enum_info{"Kit_mesh_kind", c_mesh_kind_entries};

constexpr erhe::property::Enum_entry c_map_entries[] = {
    {"Planar",    static_cast<int32_t>(Kit_geometry_map::planar)},
    {"Projected", static_cast<int32_t>(Kit_geometry_map::projected)},
};
const erhe::property::Enum_info c_map_enum_info{"Kit_geometry_map", c_map_entries};

[[nodiscard]] auto make_metadata(const char* const label, const char* const tooltip) -> Property_metadata
{
    return Property_metadata{
        .flags = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui    = Property_ui{.group = "Parameters", .tooltip = tooltip, .label = label}
    };
}

template <typename T, std::size_t N>
[[nodiscard]] auto enum_row(const char* const label, T& value, const char* const (&names)[N], const float scale) -> bool
{
    int index = static_cast<int>(value);
    graph_parameter_row(label);
    if (!imgui_enum_combo(label, index, names, static_cast<int>(N), scale)) {
        return false;
    }
    value = static_cast<T>(index);
    return true;
}

} // anonymous namespace

auto c_str(const Kit_geometry_map map) -> const char*
{
    switch (map) {
        case Kit_geometry_map::planar:    return "planar";
        case Kit_geometry_map::projected: return "projected";
        default:                          return "?";
    }
}

// Geometry_part_node

auto Geometry_part_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Geometry_part_node");
    return s_id;
}

auto Geometry_part_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<Kit_mesh_edges> Geometry_part_node::edges_property = Property<Kit_mesh_edges>::register_member(
    "edges", Geometry_part_node::property_owner_type(), c_edges_enum_info, &Geometry_part_node::m_edges,
    make_metadata("Edges", "By angle: sharp beyond the shape's hard edge angle. Hard: every edge between two flat faces. As given: the geometry's normals"), mark_node_dirty
);

const Property<Kit_mesh_slots> Geometry_part_node::slots_property = Property<Kit_mesh_slots>::register_member(
    "slots", Geometry_part_node::property_owner_type(), c_slots_enum_info, &Geometry_part_node::m_slots,
    make_metadata("Slots", "Of part: all faces have the slot below. Of facets: each face has the slot it was made with, where the geometry comes from parts"), mark_node_dirty
);

const Property<int> Geometry_part_node::slot_property = Property<int>::register_member(
    "slot", Geometry_part_node::property_owner_type(), &Geometry_part_node::m_slot,
    Property_metadata{
        .default_value = 0,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = 0.0f, .max = static_cast<float>(c_last_kit_part_slot), .step = 1.0f, .group = "Parameters", .tooltip = "The index of the material slot", .label = "Slot"}
    },
    mark_node_dirty
);

const Property<Kit_mesh_kind> Geometry_part_node::mesh_kind_property = Property<Kit_mesh_kind>::register_member(
    "mesh_kind", Geometry_part_node::property_owner_type(), c_mesh_kind_enum_info, &Geometry_part_node::m_mesh_kind,
    make_metadata("Mesh", "Solid: closed all around. Surface: may be open"), mark_node_dirty
);

Geometry_part_node::Geometry_part_node()
    : Geometry_graph_node{"Geometry Part"}
{
    make_input_pin(Geometry_pin_key::geometry,   "geometry");
    make_input_pin(Geometry_pin_key::mat4_value, "frame");
    make_output_pin(Geometry_pin_key::part, "part");
}

auto Geometry_part_node::check_inputs() const -> std::string
{
    const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(c_geometry_slot).get_geometry();
    if (!geometry) {
        return "no geometry reaches it";
    }
    if (!is_kit_part_transform(get_input(c_frame_slot).get_mat4())) {
        return "the frame mirrors or flattens";
    }
    if (const unsigned int triangle_count = count_kit_triangles(geometry->get_mesh()); triangle_count > c_most_triangles) {
        return fmt::format("the geometry has {} triangles; a part takes at most {}", triangle_count, c_most_triangles);
    }
    return {};
}

auto Geometry_part_node::check_mesh(const Kit_mesh_copy& copy) const -> Kit_mesh_report
{
    Kit_mesh_builder builder;
    builder.add_mesh(copy, Kit_frame{});
    GEO::Mesh mesh{3, true};
    builder.write(mesh);
    return check_kit_mesh(mesh, m_mesh_kind);
}

void Geometry_part_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    m_problem       = check_inputs();
    m_has_texcoords = true;
    std::optional<Kit_mesh_copy> copy;
    if (m_problem.empty()) {
        const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(c_geometry_slot).get_geometry();
        copy.emplace(geometry->get_mesh(), m_slots, m_edges);
        copy->take_facet_tags(*geometry);
        m_problem = check_kit_reach(get_kit_reach(copy->positions));
    }
    if (m_problem.empty()) {
        Kit_mesh_report report = check_mesh(copy.value());
        if (report.concave_facets > 0) {
            // doc/editor/geometry_nodes.md "Geometry Part": such faces are divided, and the check is of the result.
            const std::shared_ptr<erhe::geometry::Geometry> geometry = get_input(c_geometry_slot).get_geometry();
            const glm::vec3                                 size     = report.bounds_max - report.bounds_min;
            const float                                     extent   = std::max({1.0f, size.x, size.y, size.z}); // as check_kit_mesh() has it
            erhe::geometry::Geometry                                divided{"geometry_part"};
            erhe::geometry::operation::Divide_concave_facets_result division;
            erhe::geometry::operation::divide_concave_facets(
                *geometry, divided, {.flat_distance = 0.5 * static_cast<double>(c_kit_near_miss_distance * extent)}, &division
            );
            copy_kit_facet_attributes(geometry->get_mesh(), divided.get_mesh(), division.source_facets);
            copy.emplace(divided.get_mesh(), m_slots, m_edges);
            copy->take_facet_tags(divided);
            report = check_mesh(copy.value());
        }
        m_problem = describe_kit_mesh_problem(report);
    }
    if (!m_problem.empty()) {
        set_output(0, Geometry_payload{.value = make_refused_kit_part(std::string{m_problem})});
        return;
    }
    Kit_mesh_copy& mesh = copy.value();
    const uint32_t slot = mesh.facet_slots.empty() ? static_cast<uint32_t>(m_slot) : mesh.get_highest_slot();
    m_has_texcoords = std::ranges::all_of(mesh.corner_texcoords, [](const std::optional<glm::vec2>& texcoord) { return texcoord.has_value(); });
    set_output(
        0,
        Geometry_payload{.value = make_kit_part(std::make_shared<const Kit_mesh_part>(std::move(mesh)), make_kit_frame(get_input(c_frame_slot).get_mat4()), slot)}
    );
}

void Geometry_part_node::imgui()
{
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    graph_input_row(get_input_pins()[c_geometry_slot], is_linked(c_geometry_slot) ? "linked" : "not set");
    graph_input_row(get_input_pins()[c_frame_slot],    is_linked(c_frame_slot)    ? "linked" : "identity");
    constexpr const char* c_edges_names[] = {"By angle", "Hard", "As given"};
    constexpr const char* c_slots_names[] = {"Of part", "Of facets"};
    constexpr const char* c_kind_names [] = {"Solid", "Surface"};
    if (enum_row("Edges", m_edges, c_edges_names, content_scale())) { mark_dirty(); }
    if (enum_row("Slots", m_slots, c_slots_names, content_scale())) { mark_dirty(); }
    graph_parameter_row("Slot");
    if (ImGui::DragInt("##slot", &m_slot, 0.05f, 0, c_last_kit_part_slot, "%d", ImGuiSliderFlags_AlwaysClamp)) { mark_dirty(); }
    if (enum_row("Mesh", m_mesh_kind, c_kind_names, content_scale())) { mark_dirty(); }
    graph_show_warnings(*this);
}

auto Geometry_part_node::get_evaluation_problem() const -> std::string
{
    return m_problem;
}

void Geometry_part_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Geometry_part_node& node = static_cast<const Geometry_part_node&>(from);
    m_problem       = node.m_problem;
    m_has_texcoords = node.m_has_texcoords;
}

auto Geometry_part_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    add_part_refusal(get_output(0).get_part(), warnings);
    if (m_problem.empty() && !m_has_texcoords) {
        warnings.push_back("Faces without texture coordinates; put a Kit Texture Map node before it");
    }
    return warnings;
}

void Geometry_part_node::write_parameters(nlohmann::json& out) const
{
    out["edges"]     = c_str(m_edges);
    out["slots"]     = c_str(m_slots);
    out["slot"]      = m_slot;
    out["mesh_kind"] = c_str(m_mesh_kind);
}

auto Geometry_part_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Geometry_part_node read;
    return read.read_fields(in);
}

auto Geometry_part_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_mesh_edges   edges     = m_edges;
    Kit_mesh_slots   slots     = m_slots;
    int              slot      = m_slot;
    Kit_mesh_kind    mesh_kind = m_mesh_kind;
    Kit_field_reader reader{in};
    reader.read_name  ("edges",     Kit_mesh_edges::as_given, edges);
    reader.read_name  ("slots",     Kit_mesh_slots::of_facets, slots);
    reader.read_int_in("slot",      0, c_last_kit_part_slot, slot);
    reader.read_name  ("mesh_kind", Kit_mesh_kind::surface, mesh_kind);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_edges     = edges;
    m_slots     = slots;
    m_slot      = slot;
    m_mesh_kind = mesh_kind;
    return {};
}

void Geometry_part_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

// Kit_map_node

auto Kit_map_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Kit_map_node");
    return s_id;
}

auto Kit_map_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<Kit_geometry_map> Kit_map_node::map_property = Property<Kit_geometry_map>::register_member(
    "map", Kit_map_node::property_owner_type(), c_map_enum_info, &Kit_map_node::m_map,
    make_metadata("Texture map", "Planar: each flat face in its own plane. Projected: from the six sides of the frame, for round forms"), mark_node_dirty
);

Kit_map_node::Kit_map_node()
    : Geometry_graph_node{"Kit Texture Map"}
{
    make_input_pin(Geometry_pin_key::geometry,   "in");
    make_input_pin(Geometry_pin_key::mat4_value, "frame");
    make_output_pin(Geometry_pin_key::geometry, "out");
}

auto Kit_map_node::get_refusal() const -> std::string
{
    const glm::mat4 frame = get_input(c_frame_slot).get_mat4();
    return is_kit_part_transform(frame) ? check_kit_texture_frame(frame) : std::string{"The frame mirrors or flattens"};
}

void Kit_map_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<erhe::geometry::Geometry> source = get_input(c_geometry_slot).get_geometry();
    if (!source || !get_refusal().empty()) {
        set_output(0, Geometry_payload{});
        return;
    }
    const Kit_frame         frame = make_kit_frame(get_input(c_frame_slot).get_mat4());
    const Kit_texture_frame texture_frame{.origin = frame.origin, .x_axis = frame.x, .up_axis = frame.y};
    Kit_mesh_builder        builder;
    builder.add_mesh(Kit_mesh_copy{source->get_mesh(), Kit_mesh_slots::of_part, Kit_mesh_edges::by_angle}, Kit_frame{});
    switch (m_map) {
        case Kit_geometry_map::planar:    builder.map_faces          (0, texture_frame); break;
        case Kit_geometry_map::projected: builder.map_projected_sides(0, texture_frame); break;
    }
    GEO::Mesh mapped{3, true};
    builder.write(mapped); // the facets and corners of the source in their order

    GEO::mat4f identity;
    identity.load_identity();
    std::shared_ptr<erhe::geometry::Geometry> destination = std::make_shared<erhe::geometry::Geometry>("kit_map");
    destination->copy_with_transform(*source, identity);
    const erhe::geometry::Mesh_attributes mapped_attributes{mapped};
    erhe::geometry::Mesh_attributes&      attributes = destination->get_attributes();
    for (const GEO::index_t corner : mapped.facet_corners) {
        attributes.corner_texcoord_0.set(corner, mapped_attributes.corner_texcoord_0.get(corner));
    }
    copy_kit_facet_slots        (source->get_mesh(), destination->get_mesh());
    copy_kit_facet_texture_kinds(mapped,             destination->get_mesh());
    set_output(0, Geometry_payload{.value = destination, .normal_style = get_input(c_geometry_slot).normal_style});
}

void Kit_map_node::imgui()
{
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    graph_input_row(get_input_pins()[c_geometry_slot], is_linked(c_geometry_slot) ? "linked" : "not set");
    graph_input_row(get_input_pins()[c_frame_slot],    is_linked(c_frame_slot)    ? "linked" : "identity");
    constexpr const char* c_map_names[] = {"Planar", "Projected"};
    if (enum_row("Texture map", m_map, c_map_names, content_scale())) { mark_dirty(); }
    graph_show_warnings(*this);
}

auto Kit_map_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    if (std::string refusal = get_refusal(); !refusal.empty()) {
        warnings.push_back(std::move(refusal));
    }
    return warnings;
}

void Kit_map_node::write_parameters(nlohmann::json& out) const
{
    out["map"] = c_str(m_map);
}

auto Kit_map_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_map_node read;
    return read.read_fields(in);
}

auto Kit_map_node::read_fields(const nlohmann::json& in) -> std::string
{
    Kit_geometry_map map = m_map;
    Kit_field_reader reader{in};
    reader.read_name("map", Kit_geometry_map::projected, map);
    if (std::string refusal = reader.finish(); !refusal.empty()) {
        return refusal;
    }
    m_map = map;
    return {};
}

void Kit_map_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_fields(in); !refusal.empty()) {
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

}
