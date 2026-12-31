#include "geometry_graph/nodes/shape_output_node.hpp"

#include "geometry_graph/mesh_reports.hpp"
#include "geometry_graph/nodes/shape_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "level/kit_geometry.hpp"
#include "level/kit_part_list.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <string>

namespace editor {

namespace {

constexpr int c_collision_count = static_cast<int>(Kit_collision::box) + 1;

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
    make_input_pin(Geometry_pin_key::kit_connector,    "connectors",    true);
    make_input_pin(Geometry_pin_key::kit_handle,       "handles",       true);
    make_input_pin(Geometry_pin_key::kit_supply,       "supplies",      true);
    make_input_pin(Geometry_pin_key::kit_property,     "properties",    true);
    make_input_pin(Geometry_pin_key::kit_detail_count, "detail counts", true);
    make_input_pin(Geometry_pin_key::kit_check,        "checks",        true);
    make_input_pin(Geometry_pin_key::kit_light_frame,  "light frames",  true);
}

void Shape_output_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    check_closed();
}

auto Shape_output_node::get_fields() const -> const Kit_shape_fields&
{
    return m_fields;
}

auto Shape_output_node::get_products() const -> Kit_shape_products
{
    Kit_shape_products products = make_unchecked_products();
    if (products.error.empty()) {
        products.error = get_closed_problem();
    }
    return products;
}

auto Shape_output_node::get_closed_problem() const -> std::string
{
    const bool is_of_input = m_fields.require_closed && (m_checked_part.lock() == get_input(c_mesh_slot).get_part());
    return is_of_input ? m_closed_problem : std::string{};
}

void Shape_output_node::check_closed()
{
    const std::shared_ptr<const Kit_part_list> part = get_input(c_mesh_slot).get_part();
    if (!m_fields.require_closed || !part || (m_checked_part.lock() == part) || !make_unchecked_products().error.empty()) {
        return;
    }
    const std::shared_ptr<erhe::geometry::Geometry> mesh = make_mesh();
    erhe::geometry::Mesh_report report;
    if (mesh) {
        erhe::geometry::Mesh_report_scratch scratch;
        erhe::geometry::compute_mesh_report(*mesh, scratch, report);
    }
    m_closed_problem = make_require_closed_problem(report);
    m_checked_part   = part;
}

auto Shape_output_node::make_unchecked_products() const -> Kit_shape_products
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
    } else if (products.mesh->has_wind_branch() && !(m_fields.wind.has_value() && (m_fields.wind->data == Kit_wind_data::branches))) {
        products.error = "a part is on a wind branch, and the wind of the shape has no branches";
    } else if (!std::isfinite(products.ceiling_scale)) {
        products.error = "the ceiling scale is not finite";
    }
    return products;
}

auto Shape_output_node::get_crease_degrees() const -> float
{
    return (m_fields.normal_style == Kit_normal_style::smooth) ? c_kit_smooth_crease_angle_degrees : m_fields.hard_edge_angle_degrees;
}

auto Shape_output_node::make_mesh() -> std::shared_ptr<erhe::geometry::Geometry>
{
    const std::shared_ptr<const Kit_part_list> part           = get_input(c_mesh_slot).get_part();
    const float                                crease_degrees = get_crease_degrees();
    if (!m_mesh || (m_mesh_part != part) || (m_mesh_crease_degrees != crease_degrees)) {
        m_mesh                = part ? make_part_geometry(*part, crease_degrees) : nullptr;
        m_mesh_part           = part;
        m_mesh_crease_degrees = crease_degrees;
    }
    return m_mesh;
}

auto Shape_output_node::get_mesh_output() -> Geometry_payload
{
    if (!get_closed_problem().empty()) {
        return {};
    }
    const std::shared_ptr<erhe::geometry::Geometry> mesh = make_mesh();
    return mesh ? Geometry_payload{.value = mesh, .normal_style = erhe::primitive::Normal_style::corner_normals} : Geometry_payload{};
}

auto Shape_output_node::is_mesh_made() const -> bool
{
    return static_cast<bool>(m_mesh);
}

auto Shape_output_node::make_preview_payload() -> Geometry_payload
{
    return get_mesh_output();
}

void Shape_output_node::take_evaluation_state(const Geometry_graph_node& from)
{
    const Shape_output_node& other = static_cast<const Shape_output_node&>(from);
    m_mesh                = other.m_mesh;
    m_mesh_part           = other.m_mesh_part;
    m_mesh_crease_degrees = other.m_mesh_crease_degrees;
    m_checked_part        = other.m_checked_part;
    m_closed_problem      = other.m_closed_problem;
}

void Shape_output_node::release_intermediates()
{
    Geometry_graph_node::release_intermediates();
    m_mesh     .reset();
    m_mesh_part.reset();
}

void Shape_output_node::imgui()
{
    graph_text_line();
    ImGui::Text("Shape: %s", m_fields.id.empty() ? "(no id)" : m_fields.id.c_str());
    const std::shared_ptr<const Kit_part_list> part = get_input(c_mesh_slot).get_part();
    std::array<char, 32> parts{};
    fmt::format_to_n(parts.data(), parts.size() - 1, "{} parts", part ? part->get_part_count() : std::size_t{0});
    graph_input_row(get_input_pins()[c_mesh_slot], parts.data());
    constants_imgui();
    members_imgui();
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
    is_changed = graph_text_row ("Id",             "##id",           m_fields.id)             || is_changed;
    is_changed = graph_text_row ("Kit",            "##kit",          m_fields.kit)            || is_changed;
    is_changed = graph_text_row ("Name",           "##display_name", m_fields.display_name)   || is_changed;
    is_changed = graph_text_row ("Description",    "##description",  m_fields.description)    || is_changed;
    is_changed = graph_names_row("Tags",           "##tags",         m_fields.tags)           || is_changed;
    is_changed = graph_names_row("Material slots", "##slots",        m_fields.material_slots) || is_changed;
    is_changed = graph_enum_row("Normals",         m_fields.normal_style,    c_normal_styles, scale) || is_changed;
    is_changed = graph_enum_row("Default shading", m_fields.default_shading, c_shadings,      scale) || is_changed;
    graph_parameter_row("Hard edge (deg)");
    is_changed = ImGui::DragFloat("##hard_edge_angle", &m_fields.hard_edge_angle_degrees, 0.5f, 0.0f, 180.0f) || is_changed;
    is_changed = graph_enum_row("Mesh",            m_fields.mesh_kind,       c_mesh_kinds,    scale) || is_changed;
    is_changed = graph_enum_row("Origin",          m_fields.origin_rule,     c_origin_rules,  scale) || is_changed;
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
    graph_parameter_row("Require closed");
    is_changed = ImGui::Checkbox("##require_closed", &m_fields.require_closed) || is_changed;
    ImGui::SetItemTooltip("%s", "An open or non-manifold mesh is refused");
    is_changed = wind_rows() || is_changed;
    if (is_changed) {
        mark_dirty();
    }
    constants_imgui();
    graph_show_warnings(*this);
}

auto Shape_output_node::wind_rows() -> bool
{
    bool is_changed = false;
    bool is_foliage = m_fields.foliage_radius.has_value();
    graph_parameter_row("Foliage");
    if (ImGui::Checkbox("##foliage", &is_foliage)) {
        m_fields.foliage_radius = is_foliage ? std::optional<float>{1.0f} : std::nullopt;
        is_changed              = true;
    }
    ImGui::SetItemTooltip("%s", "The shape can be painted as foliage");
    if (m_fields.foliage_radius.has_value()) {
        graph_parameter_row("Foliage radius");
        is_changed = ImGui::DragFloat("##foliage_radius", &m_fields.foliage_radius.value(), 0.01f, 0.01f, 100.0f, "%.3f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::SetItemTooltip("%s", "The distance painted pieces keep by default, in meters");
    }
    bool has_wind = m_fields.wind.has_value();
    graph_parameter_row("Wind");
    if (ImGui::Checkbox("##wind", &has_wind)) {
        m_fields.wind = has_wind ? std::optional<Kit_wind>{Kit_wind{}} : std::nullopt;
        is_changed    = true;
    }
    ImGui::SetItemTooltip("%s", "The pieces sway in the wind");
    if (!m_fields.wind.has_value()) {
        return is_changed;
    }
    class Row
    {
    public:
        const char* label;
        float*      value;
        float       most;
        const char* tooltip;
    };
    Kit_wind& wind = m_fields.wind.value();
    for (const Row& row : {
        Row{"Flexibility",        &wind.flexibility,        10.0f, "How far the whole piece bends"},
        Row{"Taper",              &wind.c4_share,           1.0f,  "The form of the bend by how much the trunk narrows: 0.55 to a tenth of its width at the top, 0.26 to a fifth"},
        Row{"Branch flexibility", &wind.level1_flexibility, 10.0f, "How far the branches of the Wind Branch nodes bend"},
        Row{"Branch taper",       &wind.level1_c4_share,    1.0f,  "The same for the branches"},
        Row{"Leaf flutter",       &wind.leaf_amplitude,     10.0f, "How much the points with a leaf coordinate flutter"}
    }) {
        graph_parameter_row(row.label);
        ImGui::PushID(row.label);
        is_changed = ImGui::DragFloat("##wind_value", row.value, 0.005f, 0.0f, row.most, "%.3f", ImGuiSliderFlags_AlwaysClamp) || is_changed;
        ImGui::PopID();
        ImGui::SetItemTooltip("%s", row.tooltip);
    }
    constexpr const char* c_wind_data[] = {"Whole piece", "Branches"};
    is_changed = graph_enum_row("Wind data", wind.data, c_wind_data, content_scale()) || is_changed;
    ImGui::SetItemTooltip("%s", "Branches: the mesh has the wind branches and the leaf coordinates of its parts");
    return is_changed;
}

void Shape_output_node::members_imgui()
{
    for (std::size_t slot = c_connectors_slot; slot <= c_light_frames_slot; ++slot) {
        const erhe::graph::Pin& pin = get_input_pins()[slot];
        std::array<char, 16> count{};
        fmt::format_to_n(count.data(), count.size() - 1, "{}", pin.get_links().size());
        graph_input_row(pin, count.data());
    }
}

// A row for each input of a value: its constant, or the value a link gives.
void Shape_output_node::constants_imgui()
{
    constexpr const char* c_collisions[] = {"Convex hull", "Triangle mesh", "None", "Box"};
    static_assert(std::size(c_collisions) == c_collision_count);
    const auto is_linked = [this](const std::size_t slot) { return !get_input_pins()[slot].get_links().empty(); };
    bool       is_changed = false;
    int collision = static_cast<int>(m_fields.collision);
    if (graph_input_combo_row(get_input_pins()[c_collision_slot], "collision", collision, get_input(c_collision_slot).get_int(collision), c_collisions, content_scale())) {
        m_fields.collision = static_cast<Kit_collision>(collision);
        is_changed         = true;
    }
    const float ceiling_scale = get_input(c_ceiling_scale_slot).get_float(m_fields.ceiling_scale);
    is_changed = graph_input_row(get_input_pins()[c_ceiling_scale_slot], &m_fields.ceiling_scale, is_linked(c_ceiling_scale_slot) ? &ceiling_scale : nullptr, 1) || is_changed;
    for (std::size_t i = 0; i < c_kit_side_count; ++i) {
        const std::size_t       slot    = c_first_side_slot + i;
        const erhe::graph::Pin& pin     = get_input_pins()[slot];
        bool                    is_seam = m_fields.seam_sides[i];
        if (graph_input_row(pin, pin.get_name().data(), is_seam, get_input(slot).get_bool(is_seam))) {
            m_fields.seam_sides[i] = is_seam;
            is_changed             = true;
        }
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
        note_refused_parameters(refusal);
        return;
    }
    mark_dirty();
}

}
