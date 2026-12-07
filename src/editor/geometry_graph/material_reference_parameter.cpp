#include "geometry_graph/material_reference_parameter.hpp"

#include "graph_editor/graph_editor_widgets.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "scene/scene_root.hpp"

#include "erhe_primitive/material.hpp"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

namespace editor {

Material_reference_parameter::Material_reference_parameter(App_context& context, std::string_view user_label)
    : m_context{context}
{
    m_reference.set_user_label(user_label);
}

void Material_reference_parameter::resolve()
{
    if (m_reference.get() || m_reference.get_key().name.empty()) {
        return;
    }
    m_reference.resolve(*m_context.asset_manager);
}

auto Material_reference_parameter::get_material() const -> std::shared_ptr<erhe::primitive::Material>
{
    return m_reference.get_as<erhe::primitive::Material>();
}

void Material_reference_parameter::imgui(Geometry_graph_node& node)
{
    // Per-frame retry of a deferred / broken reference while the node is
    // visible (the R2 slot-resolve cadence; scene_local misses do not latch).
    const bool was_unresolved = (m_reference.get() == nullptr) && !m_reference.get_key().name.empty();
    resolve();
    const std::shared_ptr<erhe::primitive::Material> current_material = get_material();
    if (was_unresolved && current_material) {
        node.mark_dirty(); // re-publish a bake made while the reference was unresolved
    }

    // Material selection, from the owning asset's scene content library (the
    // asset's Item_host is its owning scene; falls back to the single scene
    // root when the asset cannot say).
    std::shared_ptr<Scene_root> scene_root = get_hosting_scene_root(node.get_owning_graph_mesh().get());
    if (!scene_root) {
        scene_root = m_context.app_scenes->get_single_scene_root();
    }
    if (!scene_root) {
        return;
    }
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    if (!library) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::primitive::Material>>& materials = library->get_all<erhe::primitive::Material>();
    if (materials.empty()) {
        return;
    }
    int material_index = 0;
    for (std::size_t i = 0, end = materials.size(); i < end; ++i) {
        if (materials[i] == current_material) {
            material_index = static_cast<int>(i);
            break;
        }
    }
    graph_parameter_row("Material");
    if (imgui_index_stepper("material", material_index, static_cast<int>(materials.size()))) {
        m_reference.adopt(*m_context.asset_manager, materials.at(static_cast<std::size_t>(material_index)));
        node.mark_dirty();
    }
    ImGui::SameLine();
    if (current_material) {
        ImGui::TextUnformatted(current_material->get_name().c_str());
    } else if (!m_reference.get_key().name.empty()) {
        ImGui::Text("(unresolved: %s)", m_reference.get_key().name.c_str());
    } else {
        ImGui::TextUnformatted("(no material)");
    }
}

void Material_reference_parameter::write(nlohmann::json& out) const
{
    // The key is written even while unresolved (R4: no silent loss).
    const std::string& material_name = m_reference.get_key().name;
    if (!material_name.empty()) {
        out["material"] = material_name;
    }
}

void Material_reference_parameter::read(const nlohmann::json& in)
{
    if (!in.contains("material")) {
        return;
    }
    // Store the key only; resolution is deferred to the main thread.
    Asset_key key;
    key.scope = Asset_scope::scene_local;
    key.type  = Asset_type::material;
    key.name  = in.value("material", std::string{});
    m_reference.set_key(key);
}

}
