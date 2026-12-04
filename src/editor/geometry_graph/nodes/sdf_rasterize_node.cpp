#include "geometry_graph/nodes/sdf_rasterize_node.hpp"

#include "graph_editor/graph_node_property_bridge.hpp"

#include "erhe_sdf/sdf_function.hpp"
#include "erhe_voxel/voxel.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

// 512^3: a box past this is refused (no output, a warning), since a function
// with an infinite Lipschitz bound is sampled at every voxel of the box.
constexpr double c_max_box_voxel_count = 512.0 * 512.0 * 512.0;
constexpr float  c_min_box_size        = 0.001f;

const ImVec4 c_warning_color{1.0f, 0.5f, 0.2f, 1.0f};

constexpr const char* c_wrong_dimension_text = "Input function needs a 3D function";
constexpr const char* c_unbounded_text       = "Unbounded function, using the box";
constexpr const char* c_clipped_text         = "Shape clipped by the box";

[[nodiscard]] auto too_small_text(const float min_box_size) -> std::string
{
    return fmt::format("Box smaller than the narrow band (needs > {:.3f} m per axis)", min_box_size);
}

[[nodiscard]] auto too_many_voxels_text(const double voxel_count) -> std::string
{
    return fmt::format("Box too large for the voxel size: {:.0f} voxels (limit {:.0f})", voxel_count, c_max_box_voxel_count);
}

} // anonymous namespace

auto Sdf_rasterize_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_rasterize_node");
    return s_id;
}

auto Sdf_rasterize_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_rasterize_node::voxel_size_property = Property<float>::register_property(
    "voxel_size", Sdf_rasterize_node::property_owner_type(),
    Property_metadata{
        .default_value = 0.05f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = sdf_voxel_size_ui(),
        .bridge        = make_sdf_voxel_size_bridge<Sdf_rasterize_node>(&Sdf_rasterize_node::m_create_parameters)
    }
);

const Property<bool> Sdf_rasterize_node::auto_box_property = Property<bool>::register_member(
    "auto_box", Sdf_rasterize_node::property_owner_type(), &Sdf_rasterize_node::m_auto_box,
    Property_metadata{
        .default_value = true,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.group = "Parameters", .label = "Auto box"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_rasterize_node::center_property = Property<glm::vec3>::register_member(
    "center", Sdf_rasterize_node::property_owner_type(), &Sdf_rasterize_node::m_center,
    Property_metadata{
        .default_value = glm::vec3{0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Box center"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_rasterize_node::size_property = Property<glm::vec3>::register_member(
    "size", Sdf_rasterize_node::property_owner_type(), &Sdf_rasterize_node::m_size,
    Property_metadata{
        .default_value = glm::vec3{2.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = c_min_box_size, .max = 1000.0f, .step = 0.01f, .group = "Parameters", .label = "Box size"}
    },
    mark_node_dirty
);

Sdf_rasterize_node::Sdf_rasterize_node()
    : Geometry_graph_node{"SDF Rasterize"}
{
    make_input_pin (Geometry_pin_key::sdf_function, "function");
    make_output_pin(Geometry_pin_key::sdf,          "sdf");
    make_output_pin(Geometry_pin_key::bool_value,   "clipped");
}

auto Sdf_rasterize_node::make_plan(const erhe::sdf::Sdf_function* function) const -> Plan
{
    Plan plan{};
    if (function == nullptr) {
        return plan;
    }
    plan.has_function = true;
    if (function->get_dimension() != 3) {
        plan.wrong_dimension = true;
        return plan;
    }
    const erhe::voxel::Grid_create_info create_info = m_create_parameters.get_create_info();
    const glm::vec3                     half_size   = 0.5f * glm::max(m_size, glm::vec3{c_min_box_size});
    const erhe::math::Aabb              explicit_box{.min = m_center - half_size, .max = m_center + half_size};
    if (m_auto_box) {
        plan.unbounded = erhe::sdf::is_unbounded(function->get_bounds());
        plan.box       = erhe::voxel::get_function_auto_box(create_info, *function, explicit_box);
    } else {
        plan.box = explicit_box;
    }
    const glm::vec3 diagonal = plan.box.diagonal();
    plan.min_box_size = 2.0f * create_info.voxel_size * static_cast<float>(create_info.narrow_band_width);
    plan.too_small    = !(glm::min(diagonal.x, glm::min(diagonal.y, diagonal.z)) > plan.min_box_size);
    const glm::vec3 extent = diagonal / create_info.voxel_size;
    plan.voxel_count =
        (std::ceil(static_cast<double>(extent.x)) + 1.0) *
        (std::ceil(static_cast<double>(extent.y)) + 1.0) *
        (std::ceil(static_cast<double>(extent.z)) + 1.0);
    // The negated comparison also refuses a NaN count.
    plan.too_many_voxels = !(plan.voxel_count <= c_max_box_voxel_count);
    return plan;
}

auto Sdf_rasterize_node::make_input_plan() const -> Plan
{
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(0).get_sdf_function();
    return make_plan(function.get());
}

void Sdf_rasterize_node::evaluate(Geometry_graph&)
{
    pull_inputs();
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(0).get_sdf_function();
    const Plan plan = make_plan(function.get());
    if (!plan.has_function || plan.wrong_dimension || plan.too_small || plan.too_many_voxels) {
        set_output(0, Geometry_payload{});
        set_output(1, Geometry_payload{});
        return;
    }
    erhe::voxel::Function_rasterize_result result = erhe::voxel::Grid::from_function(m_create_parameters.get_create_info(), *function.get(), plan.box);
    const bool clipped = result.clipped;
    set_output(0, Geometry_payload{.value = std::make_shared<erhe::voxel::Grid>(std::move(result.grid))});
    set_output(1, Geometry_payload{.value = clipped});
}

void Sdf_rasterize_node::imgui()
{
    if (m_create_parameters.imgui(content_scale())) { mark_dirty(); }
    if (ImGui::Checkbox("Auto box", &m_auto_box)) { mark_dirty(); }
    ImGui::TextUnformatted("Box center");
    ImGui::SetNextItemWidth(220.0f * content_scale());
    if (ImGui::DragFloat3("##center", &m_center.x, 0.01f)) { mark_dirty(); }
    ImGui::TextUnformatted("Box size");
    ImGui::SetNextItemWidth(220.0f * content_scale());
    if (ImGui::DragFloat3("##size", &m_size.x, 0.01f, c_min_box_size, 1000.0f)) { mark_dirty(); }

    // Derived from the input and output payloads copied back after evaluation (evaluate() runs on the shadow clone).
    const Plan plan = make_input_plan();
    if (plan.wrong_dimension) {
        ImGui::TextColored(c_warning_color, "%s", c_wrong_dimension_text);
    }
    if (plan.unbounded) {
        ImGui::TextColored(c_warning_color, "%s", c_unbounded_text);
    }
    if (plan.too_small) {
        ImGui::TextColored(c_warning_color, "Box smaller than the narrow band (needs > %.3f m per axis)", plan.min_box_size);
    }
    if (plan.too_many_voxels) {
        ImGui::TextColored(c_warning_color, "Box too large for the voxel size: %.0f voxels (limit %.0f)", plan.voxel_count, c_max_box_voxel_count);
    }
    if (get_output(1).get_bool(false)) {
        ImGui::TextColored(c_warning_color, "%s", c_clipped_text);
    }
    const std::shared_ptr<erhe::voxel::Grid> sdf = get_output(0).get_sdf();
    if (sdf) {
        ImGui::Text("Voxels: %lld", static_cast<long long>(sdf->get_active_voxel_count()));
    }
}

auto Sdf_rasterize_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings;
    const Plan plan = make_input_plan();
    if (plan.wrong_dimension) {
        warnings.emplace_back(c_wrong_dimension_text);
    }
    if (plan.unbounded) {
        warnings.emplace_back(c_unbounded_text);
    }
    if (plan.too_small) {
        warnings.push_back(too_small_text(plan.min_box_size));
    }
    if (plan.too_many_voxels) {
        warnings.push_back(too_many_voxels_text(plan.voxel_count));
    }
    if (get_output(1).get_bool(false)) {
        warnings.emplace_back(c_clipped_text);
    }
    return warnings;
}

void Sdf_rasterize_node::write_parameters(nlohmann::json& out) const
{
    m_create_parameters.write(out);
    out["auto_box"] = m_auto_box;
    write_vec3(out, "center", m_center);
    write_vec3(out, "size",   m_size);
}

void Sdf_rasterize_node::read_parameters(const nlohmann::json& in)
{
    m_create_parameters.read(in);
    m_auto_box = in.value("auto_box", m_auto_box);
    m_center   = read_vec3(in, "center", m_center);
    m_size     = read_vec3(in, "size",   m_size);
    mark_dirty();
}

}
