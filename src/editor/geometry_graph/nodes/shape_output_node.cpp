#include "geometry_graph/nodes/shape_output_node.hpp"

#include "editor_log.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_part_list.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>
#include <string>

namespace editor {

namespace {

constexpr int c_collision_count = static_cast<int>(Kit_collision::box) + 1;

template <typename T>
[[nodiscard]] auto enum_row(const char* const label, T& value, const std::span<const char* const> names, const float scale) -> bool
{
    int index = static_cast<int>(value);
    graph_parameter_row(label);
    if (!imgui_enum_combo(label, index, names.data(), static_cast<int>(names.size()), scale)) {
        return false;
    }
    value = static_cast<T>(index);
    return true;
}

[[nodiscard]] auto text_row(const char* const label, const char* const id, std::string& value) -> bool
{
    graph_parameter_row(label);
    return ImGui::InputText(id, &value);
}

// The names as one text with commas.
[[nodiscard]] auto names_row(const char* const label, const char* const id, std::vector<std::string>& names) -> bool
{
    std::string text;
    for (const std::string& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    if (!text_row(label, id, text)) {
        return false;
    }
    names.clear();
    for (std::size_t begin = 0; begin <= text.size(); ) {
        const std::size_t end   = std::min(text.find(',', begin), text.size());
        const std::size_t first = text.find_first_not_of(' ', begin);
        if (first < end) {
            names.push_back(text.substr(first, text.find_last_not_of(' ', end - 1) + 1 - first));
        }
        begin = end + 1;
    }
    return true;
}

} // anonymous namespace

Shape_output_node::Shape_output_node()
    : Geometry_graph_node{"Shape Output"}
{
    make_input_pin(Geometry_pin_key::part,        "mesh", true);
    make_input_pin(Geometry_pin_key::int_value,   "collision");
    make_input_pin(Geometry_pin_key::float_value, "ceiling scale");
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        make_input_pin(Geometry_pin_key::bool_value, fmt::format("seam {}", c_str(static_cast<Kit_side>(i))));
    }
}

void Shape_output_node::evaluate(Geometry_graph&)
{
    pull_inputs();
}

auto Shape_output_node::get_fields() const -> const Kit_shape_fields&
{
    return m_fields;
}

auto Shape_output_node::get_products() const -> Kit_shape_products
{
    Kit_shape_products products{
        .error         = {},
        .mesh          = get_input(c_mesh_slot).get_part(),
        .ceiling_scale = get_input(c_ceiling_scale_slot).get_float(m_fields.ceiling_scale),
        .seam_sides    = {}
    };
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        if (get_input(c_first_side_slot + i).get_bool(m_fields.seam_sides[i])) {
            products.seam_sides.push_back(static_cast<Kit_side>(i));
        }
    }
    const int collision = get_input(c_collision_slot).get_int(static_cast<int>(m_fields.collision));
    if ((collision < 0) || (collision >= c_collision_count)) {
        products.error = fmt::format("the collision {} is not one of 0 to {}", collision, c_collision_count - 1);
    } else {
        products.collision = static_cast<Kit_collision>(collision);
    }
    if (!products.mesh) {
        products.error = "no part reaches the mesh";
    } else if (const std::string* const refusal = products.mesh->get_refusal(); refusal != nullptr) {
        products.error = *refusal;
    } else if (products.mesh->get_part_count() > c_max_kit_part_count) {
        products.error = fmt::format("{} parts; a mesh takes at most {}", products.mesh->get_part_count(), c_max_kit_part_count);
    } else if (products.mesh->get_slot_count() > m_fields.material_slots.size()) {
        products.error = fmt::format("a part has slot {} of {}", products.mesh->get_slot_count() - 1, m_fields.material_slots.size());
    } else if (!std::isfinite(products.ceiling_scale)) {
        products.error = "the ceiling scale is not finite";
    }
    return products;
}

void Shape_output_node::imgui()
{
    graph_text_line();
    ImGui::Text("Shape: %s", m_fields.id.empty() ? "(no id)" : m_fields.id.c_str());
    const std::shared_ptr<const Kit_part_list> part = get_input(c_mesh_slot).get_part();
    graph_text_line();
    ImGui::Text("Parts: %zu", part ? part->get_part_count() : std::size_t{0});
    graph_show_warnings(*this);
}

void Shape_output_node::properties_widgets()
{
    constexpr const char* c_normal_styles[] = {"Faceted", "Smooth", "Smooth, hard edges"};
    constexpr const char* c_shadings     [] = {"Faceted", "Smooth"};
    constexpr const char* c_mesh_kinds   [] = {"Solid", "Surface"};
    constexpr const char* c_origin_rules [] = {"Base center", "Base contains origin", "Bounds contain origin"};
    const float scale      = content_scale();
    bool        is_changed = false;
    is_changed = text_row ("Id",             "##id",           m_fields.id)             || is_changed;
    is_changed = text_row ("Kit",            "##kit",          m_fields.kit)            || is_changed;
    is_changed = text_row ("Name",           "##display_name", m_fields.display_name)   || is_changed;
    is_changed = text_row ("Description",    "##description",  m_fields.description)    || is_changed;
    is_changed = names_row("Tags",           "##tags",         m_fields.tags)           || is_changed;
    is_changed = names_row("Material slots", "##slots",        m_fields.material_slots) || is_changed;
    is_changed = enum_row("Normals",         m_fields.normal_style,    c_normal_styles, scale) || is_changed;
    is_changed = enum_row("Default shading", m_fields.default_shading, c_shadings,      scale) || is_changed;
    graph_parameter_row("Hard edge (deg)");
    is_changed = ImGui::DragFloat("##hard_edge_angle", &m_fields.hard_edge_angle_degrees, 0.5f, 0.0f, 180.0f) || is_changed;
    is_changed = enum_row("Mesh",            m_fields.mesh_kind,       c_mesh_kinds,    scale) || is_changed;
    is_changed = enum_row("Origin",          m_fields.origin_rule,     c_origin_rules,  scale) || is_changed;
    for (const Kit_mirror_plane plane : {Kit_mirror_plane::x, Kit_mirror_plane::z}) {
        const std::vector<Kit_mirror_plane>::iterator i = std::ranges::find(m_fields.mirror_planes, plane);
        bool is_mirrored = (i != m_fields.mirror_planes.end());
        graph_parameter_row((plane == Kit_mirror_plane::x) ? "Mirrors in x" : "Mirrors in z");
        if (ImGui::Checkbox((plane == Kit_mirror_plane::x) ? "##mirror_x" : "##mirror_z", &is_mirrored)) {
            if (is_mirrored) {
                m_fields.mirror_planes.push_back(plane);
            } else {
                m_fields.mirror_planes.erase(i);
            }
            is_changed = true;
        }
    }
    if (is_changed) {
        mark_dirty();
    }
    constants_imgui();
    graph_show_warnings(*this);
}

// What the inputs have when nothing is linked.
void Shape_output_node::constants_imgui()
{
    constexpr const char* c_collisions[] = {"Convex hull", "Triangle mesh", "None", "Box"};
    static_assert(std::size(c_collisions) == c_collision_count);
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    bool       is_changed = false;
    ImGui::BeginDisabled(is_linked(c_collision_slot));
    is_changed = enum_row("Collision", m_fields.collision, c_collisions, content_scale()) || is_changed;
    ImGui::EndDisabled();
    ImGui::BeginDisabled(is_linked(c_ceiling_scale_slot));
    graph_parameter_row("Ceiling scale");
    is_changed = ImGui::DragFloat("##ceiling_scale", &m_fields.ceiling_scale, 0.01f, 1.0f, 100.0f) || is_changed;
    ImGui::EndDisabled();
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        ImGui::BeginDisabled(is_linked(c_first_side_slot + i));
        ImGui::PushID(static_cast<int>(i));
        graph_parameter_row(std::string{get_input_pins()[c_first_side_slot + i].get_name()}.c_str());
        is_changed = ImGui::Checkbox("##seam", &m_fields.seam_sides[i]) || is_changed;
        ImGui::PopID();
        ImGui::EndDisabled();
    }
    if (is_changed) {
        mark_dirty();
    }
}

auto Shape_output_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings = Geometry_graph_node::get_warnings();
    for (std::string warning : {check_kit_shape_fields(m_fields), get_products().error}) {
        if (!warning.empty()) {
            warnings.push_back(std::move(warning));
        }
    }
    return warnings;
}

auto Shape_output_node::refuse_parameters(const nlohmann::json& in) const -> std::string
{
    Kit_shape_fields fields = m_fields;
    return read_kit_shape_fields(in, fields);
}

void Shape_output_node::write_parameters(nlohmann::json& out) const
{
    write_kit_shape_fields(m_fields, out);
}

void Shape_output_node::read_parameters(const nlohmann::json& in)
{
    if (const std::string refusal = read_kit_shape_fields(in, m_fields); !refusal.empty()) {
        log_graph_editor->warn("{} node: {}; its fields stay as they were", get_name(), refusal);
        return;
    }
    mark_dirty();
}

}
