#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "app_scenes.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "graph_editor/graph_node_property_bridge.hpp"
#include "graph_editor/json_number.hpp"
#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_sdf/sdf_function.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace editor {

namespace {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

const ImVec4 c_warning_color{1.0f, 0.5f, 0.2f, 1.0f};

constexpr const char* c_wrong_dimension_text = "Input function needs a 3D function";
constexpr const char* c_unbounded_text       = "Unbounded function, using the box";
constexpr const char* c_too_small_text       = "Box smaller than the narrow band";
constexpr std::size_t c_first_material_slot  = 1; // input slot of `material 0`, after the function pin

} // anonymous namespace

auto make_sdf_box_plan(const Sdf_box_settings& settings, const erhe::sdf::Sdf_function* function) -> Sdf_box_plan
{
    Sdf_box_plan plan{};
    if (function == nullptr) {
        return plan;
    }
    plan.has_function = true;
    if (function->get_dimension() != 3) {
        plan.wrong_dimension = true;
        return plan;
    }
    const float            voxel_size = std::clamp(settings.voxel_size, sdf_min_voxel_size, sdf_max_voxel_size);
    const glm::vec3        half_size  = 0.5f * glm::max(settings.size, glm::vec3{sdf_min_box_size});
    const erhe::math::Aabb explicit_box{.min = settings.center - half_size, .max = settings.center + half_size};
    plan.band = voxel_size * static_cast<float>(sdf_narrow_band_width);
    if (settings.auto_box) {
        const erhe::math::Aabb bounds = function->get_bounds();
        plan.unbounded = erhe::sdf::is_unbounded(bounds);
        plan.box       = plan.unbounded ? explicit_box : erhe::sdf::bounds_grown(bounds, plan.band + voxel_size);
    } else {
        plan.box = explicit_box;
    }
    const glm::vec3 diagonal = plan.box.diagonal();
    plan.min_box_size = 2.0f * plan.band;
    plan.too_small    = !(glm::min(diagonal.x, glm::min(diagonal.y, diagonal.z)) > plan.min_box_size);
    const glm::vec3 extent = diagonal / voxel_size;
    plan.voxel_count =
        (std::ceil(static_cast<double>(extent.x)) + 1.0) *
        (std::ceil(static_cast<double>(extent.y)) + 1.0) *
        (std::ceil(static_cast<double>(extent.z)) + 1.0);
    // The negated comparison also refuses a NaN count.
    plan.too_many_voxels = !(plan.voxel_count <= sdf_max_box_voxel_count);
    return plan;
}

auto Sdf_raymarch_node::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(Graph_editor_node::property_owner_type(), "Sdf_raymarch_node");
    return s_id;
}

auto Sdf_raymarch_node::get_property_owner_type() const -> erhe::property::Owner_type
{
    return property_owner_type();
}

const Property<float> Sdf_raymarch_node::voxel_size_property = Property<float>::register_member(
    "voxel_size", Sdf_raymarch_node::property_owner_type(), &Sdf_raymarch_node::m_voxel_size,
    Property_metadata{
        .default_value = 0.05f,
        .flags         = erhe::property::Property_flags::none, // the graph JSON is the serializer
        .ui            = Property_ui{.min = sdf_min_voxel_size, .max = sdf_max_voxel_size, .step = 0.001f, .group = "Parameters", .label = "Voxel size"}
    },
    mark_node_dirty
);

const Property<bool> Sdf_raymarch_node::auto_box_property = Property<bool>::register_member(
    "auto_box", Sdf_raymarch_node::property_owner_type(), &Sdf_raymarch_node::m_auto_box,
    Property_metadata{
        .default_value = true,
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.group = "Parameters", .label = "Auto box"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_raymarch_node::center_property = Property<glm::vec3>::register_member(
    "center", Sdf_raymarch_node::property_owner_type(), &Sdf_raymarch_node::m_center,
    Property_metadata{
        .default_value = glm::vec3{0.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.step = 0.01f, .group = "Parameters", .label = "Box center"}
    },
    mark_node_dirty
);

const Property<glm::vec3> Sdf_raymarch_node::size_property = Property<glm::vec3>::register_member(
    "size", Sdf_raymarch_node::property_owner_type(), &Sdf_raymarch_node::m_size,
    Property_metadata{
        .default_value = glm::vec3{2.0f},
        .flags         = erhe::property::Property_flags::none,
        .ui            = Property_ui{.min = sdf_min_box_size, .max = 1000.0f, .step = 0.01f, .group = "Parameters", .label = "Box size"}
    },
    mark_node_dirty
);

Sdf_raymarch_node::Sdf_raymarch_node()
    : Geometry_graph_node{"SDF Raymarch"}
{
    make_input_pin(Geometry_pin_key::sdf_function, "function");
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        make_input_pin(Geometry_pin_key::material, fmt::format("material {}", i));
    }
}

auto Sdf_raymarch_node::make_input_plan() const -> Sdf_box_plan
{
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(0).get_sdf_function();
    return make_sdf_box_plan(
        Sdf_box_settings{.voxel_size = m_voxel_size, .auto_box = m_auto_box, .center = m_center, .size = m_size},
        function.get()
    );
}

void Sdf_raymarch_node::evaluate(Geometry_graph& graph)
{
    pull_inputs();
    const std::shared_ptr<const erhe::sdf::Sdf_function> function = get_input(0).get_sdf_function();
    m_plan = make_input_plan();
    const Sdf_box_plan& plan = m_plan;
    m_evaluated = true;
    // An unlinked pin takes the material of pin 0; a null one left is the scene's default at apply time.
    std::array<std::shared_ptr<erhe::primitive::Material>, sdf_raymarch_material_count> materials;
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        materials[i] = get_input(c_first_material_slot + i).get_material();
        if (!materials[i]) {
            materials[i] = materials[0];
        }
    }
    if (!plan.has_function || plan.wrong_dimension || plan.too_small) {
        m_published = Sdf_raymarch_source{.materials = materials};
        return;
    }
    m_published = Sdf_raymarch_source{.input = make_sdf_raymarch_input(function, plan.box, plan.band), .materials = materials};
    Sdf_raymarch_renderer* const renderer = graph.get_sdf_raymarch_renderer();
    if (renderer != nullptr) {
        m_lit_failed = !renderer->compile_viewport(*m_published.input, m_drawn_source_hash);
    }
}

void Sdf_raymarch_node::capture_evaluation_state(const Geometry_graph_node& live)
{
    const Sdf_raymarch_node* const live_node = dynamic_cast<const Sdf_raymarch_node*>(&live);
    ERHE_VERIFY(live_node != nullptr);
    m_drawn_source_hash = live_node->m_published.input ? live_node->m_published.input->program.source_hash : 0u;
}

void Sdf_raymarch_node::take_evaluated(Sdf_raymarch_node& from, Sdf_raymarch_renderer* renderer)
{
    if (!from.m_evaluated) {
        return; // the shadow did not evaluate - the published input stands
    }
    from.m_evaluated = false;
    m_plan      = from.m_plan;
    m_published = std::move(from.m_published);
    m_status    = Sdf_raymarch_status::pending;
    if (m_published.input && (renderer != nullptr)) {
        m_status = renderer->prepare_viewport(m_published);
        if ((m_status == Sdf_raymarch_status::ready) && from.m_lit_failed) {
            m_status = Sdf_raymarch_status::compile_failed;
        }
    }
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        m_effective_materials[i] = get_effective_material(i);
    }
    m_warning_serials.fill(std::numeric_limits<std::uint64_t>::max()); // the next update remakes the warnings
    publish();
}

void Sdf_raymarch_node::on_draw_failed(const std::uint64_t source_hash)
{
    if (m_published.input && (m_published.input->program.source_hash == source_hash) && (m_status == Sdf_raymarch_status::ready)) {
        m_status = Sdf_raymarch_status::compile_failed;
    }
}

void report_sdf_raymarch_draw_failure(App_scenes& app_scenes, const std::uint64_t source_hash)
{
    for (const std::shared_ptr<Scene_root>& scene_root : app_scenes.get_scene_roots()) {
        const std::shared_ptr<Content_library> content_library = scene_root->get_content_library();
        if (!content_library) {
            continue;
        }
        for (const std::shared_ptr<Graph_mesh>& graph_mesh : content_library->get_all<Graph_mesh>()) {
            for (const std::shared_ptr<Geometry_graph_node>& node : graph_mesh->nodes()) {
                Sdf_raymarch_node* const raymarch_node = dynamic_cast<Sdf_raymarch_node*>(node.get());
                if (raymarch_node != nullptr) {
                    raymarch_node->on_draw_failed(source_hash);
                }
            }
        }
    }
}

void Sdf_raymarch_node::publish()
{
    const std::shared_ptr<Graph_mesh> owning_graph_mesh = get_owning_graph_mesh();
    if (owning_graph_mesh) {
        owning_graph_mesh->set_sdf_raymarch_source(get_id(), m_published);
    }
}

auto Sdf_raymarch_node::get_effective_material(const std::size_t index) const -> std::shared_ptr<erhe::primitive::Material>
{
    const std::shared_ptr<erhe::primitive::Material>& material = m_published.materials.at(index);
    if (material) {
        return material;
    }
    const std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(get_owning_graph_mesh().get());
    const std::shared_ptr<Content_library> library = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    return library ? library->get_default_material() : std::shared_ptr<erhe::primitive::Material>{};
}

void Sdf_raymarch_node::update_material_warnings() const
{
    // A texture rebake and Material assignment move the change serial with no observer call, so the
    // serials are compared here (8 integer compares); the warnings are made again only when one moved.
    bool current = true;
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        const std::uint64_t serial = m_effective_materials[i] ? m_effective_materials[i]->get_change_serial() : 0u;
        if (serial != m_warning_serials[i]) {
            m_warning_serials[i] = serial;
            current = false;
        }
    }
    if (current) {
        return;
    }
    m_mixed_bxdf_warning   = make_mixed_bxdf_warning();
    m_mixed_normal_warning = make_mixed_normal_encoding_warning();
}

auto Sdf_raymarch_node::make_mixed_bxdf_warning() const -> std::optional<std::string>
{
    const erhe::primitive::Material* const reference = m_effective_materials[0].get();
    if (reference == nullptr) {
        return {};
    }
    const erhe::primitive::Bxdf_model reference_model = reference->get_bxdf_model();
    for (std::size_t i = 1; i < sdf_raymarch_material_count; ++i) {
        const erhe::primitive::Material* const material = m_effective_materials[i] ? m_effective_materials[i].get() : reference;
        if (material->get_bxdf_model() != reference_model) {
            return fmt::format(
                "Material {} '{}' ({}) shades with the BxDF model of material 0 '{}' ({})",
                i, material->get_name(), erhe::primitive::c_str(material->get_bxdf_model()),
                reference->get_name(), erhe::primitive::c_str(reference_model)
            );
        }
    }
    return {};
}

auto Sdf_raymarch_node::make_mixed_normal_encoding_warning() const -> std::optional<std::string>
{
    std::optional<std::size_t> first_index{};
    uint32_t                   first_encoding{0};
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        const erhe::primitive::Material* material = m_published.materials[i].get();
        if ((material == nullptr) || !material->get_data().texture_samplers.normal.texture_reference) {
            continue;
        }
        // The encoding make_sdf_raymarch_key() takes for this material alone.
        const erhe::primitive::Material* const single[] = { material };
        const uint32_t encoding = erhe::scene_renderer::make_sdf_raymarch_key(erhe::scene_renderer::Shader_key{}, single)
            .get(erhe::scene_renderer::Shader_int::NORMAL_TEXTURE_ENCODING);
        if (!first_index.has_value()) {
            first_index    = i;
            first_encoding = encoding;
            continue;
        }
        if (encoding != first_encoding) {
            const erhe::primitive::Material& first = *m_published.materials[first_index.value()];
            return fmt::format(
                "Material {} '{}' normal texture decodes with the layout of material {} '{}'",
                i, material->get_name(), first_index.value(), first.get_name()
            );
        }
    }
    return {};
}

auto Sdf_raymarch_node::get_material_names() const -> std::vector<std::string>
{
    std::vector<std::string> names;
    names.reserve(sdf_raymarch_material_count);
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        const std::shared_ptr<erhe::primitive::Material> material = get_effective_material(i);
        names.push_back(material ? material->get_name() : std::string{});
    }
    return names;
}

void Sdf_raymarch_node::on_removed_from_graph()
{
    Geometry_graph_node::on_removed_from_graph();
    // Re-insertion (undo) marks the node dirty, which publishes again.
    m_published = Sdf_raymarch_source{};
    m_effective_materials = {};
    m_warning_serials.fill(std::numeric_limits<std::uint64_t>::max());
    publish();
    const std::shared_ptr<Graph_mesh> owning_graph_mesh = get_owning_graph_mesh();
    if (owning_graph_mesh) {
        owning_graph_mesh->request_node_push();
    }
}

void Sdf_raymarch_node::imgui()
{
    graph_parameter_row("Voxel size");
    if (ImGui::DragFloat("##voxel_size", &m_voxel_size, 0.001f, sdf_min_voxel_size, sdf_max_voxel_size, "%.3f")) { mark_dirty(); }
    graph_parameter_row("Auto box");
    if (ImGui::Checkbox("##auto_box", &m_auto_box)) { mark_dirty(); }
    graph_parameter_row("Box center");
    if (ImGui::DragFloat3("##center", &m_center.x, 0.01f)) { mark_dirty(); }
    graph_parameter_row("Box size");
    if (ImGui::DragFloat3("##size", &m_size.x, 0.01f, sdf_min_box_size, 1000.0f)) { mark_dirty(); }

    const Sdf_box_plan& plan = m_plan;
    if (plan.wrong_dimension) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", c_wrong_dimension_text);
    }
    if (plan.unbounded) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", c_unbounded_text);
    }
    if (plan.too_small) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", c_too_small_text);
    }
    if (m_published.input && (m_status != Sdf_raymarch_status::ready) && (m_status != Sdf_raymarch_status::pending)) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", get_sdf_raymarch_status_text(m_status, *m_published.input));
    }
    update_material_warnings();
    if (m_mixed_bxdf_warning.has_value()) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", m_mixed_bxdf_warning.value().c_str());
    }
    if (m_mixed_normal_warning.has_value()) {
        graph_text_line();
        ImGui::TextColored(c_warning_color, "%s", m_mixed_normal_warning.value().c_str());
    }
}

auto Sdf_raymarch_node::get_warnings() const -> std::vector<std::string>
{
    std::vector<std::string> warnings;
    const Sdf_box_plan& plan = m_plan;
    if (plan.wrong_dimension) {
        warnings.emplace_back(c_wrong_dimension_text);
    }
    if (plan.unbounded) {
        warnings.emplace_back(c_unbounded_text);
    }
    if (plan.too_small) {
        warnings.emplace_back(c_too_small_text);
    }
    if (m_published.input && (m_status != Sdf_raymarch_status::ready) && (m_status != Sdf_raymarch_status::pending)) {
        warnings.emplace_back(get_sdf_raymarch_status_text(m_status, *m_published.input));
    }
    update_material_warnings();
    if (m_mixed_bxdf_warning.has_value()) {
        warnings.push_back(m_mixed_bxdf_warning.value());
    }
    if (m_mixed_normal_warning.has_value()) {
        warnings.push_back(m_mixed_normal_warning.value());
    }
    return warnings;
}

void Sdf_raymarch_node::write_parameters(nlohmann::json& out) const
{
    out["voxel_size"] = m_voxel_size;
    out["auto_box"]   = m_auto_box;
    write_vec3(out, "center", m_center);
    write_vec3(out, "size",   m_size);
}

void Sdf_raymarch_node::read_parameters(const nlohmann::json& in)
{
    m_voxel_size = read_json_number(in, "voxel_size", m_voxel_size);
    m_auto_box   = in.value("auto_box",   m_auto_box);
    m_center     = read_vec3(in, "center", m_center);
    m_size       = read_vec3(in, "size",   m_size);
    mark_dirty();
}

}
