#include "terrain/terrain.hpp"
#include "terrain/terrain_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <string>

namespace editor {

Terrain::Terrain(const std::string_view name, const float sample_spacing, const int region_size)
    : Item{name}
    , m_data{std::make_unique<erhe::terrain::Terrain_data>(sample_spacing, region_size)}
{
}

Terrain::~Terrain() noexcept = default;

auto Terrain::get_data() -> erhe::terrain::Terrain_data&
{
    return *m_data;
}

auto Terrain::get_data() const -> const erhe::terrain::Terrain_data&
{
    return *m_data;
}

auto Terrain::get_snow_height() const -> float
{
    return m_snow_height;
}

auto Terrain::get_material() const -> const std::shared_ptr<erhe::primitive::Material>&
{
    return m_material;
}

auto Terrain::get_chunks() const -> const Terrain_chunk_map&
{
    return m_chunks;
}

auto Terrain::get_chunk_root() const -> const std::shared_ptr<erhe::scene::Node>&
{
    return m_chunk_root;
}

void Terrain::update_chunks(App_context& context, const std::span<const erhe::terrain::Sample_rectangle> changed_samples)
{
    Terrain_system* const system = find_terrain_system(*this);
    ERHE_VERIFY(system != nullptr);
    system->update_chunks(context, *this, changed_samples);
}

void Terrain::update_all_chunks(App_context& context)
{
    const erhe::terrain::Sample_rectangle bounds = m_data->get_allocated_bounds();
    if (bounds.is_empty()) {
        return;
    }
    update_chunks(context, std::span<const erhe::terrain::Sample_rectangle>{&bounds, 1});
}

auto Terrain::get_local_position(const glm::vec3 world_position) const -> glm::vec2
{
    const glm::vec3 local = transform_point_from_world_to_local(world_position);
    return glm::vec2{local.x, local.z};
}

auto Terrain::get_world_height(const glm::vec3 world_position) const -> std::optional<float>
{
    const glm::vec2            local  = get_local_position(world_position);
    const std::optional<float> height = m_data->get_height(local);
    if (!height.has_value()) {
        return {};
    }
    return transform_point_from_local_to_world(glm::vec3{local.x, height.value(), local.y}).y;
}

auto Terrain::get_world_normal(const glm::vec3 world_position) const -> std::optional<glm::vec3>
{
    const std::optional<glm::vec3> normal = m_data->get_normal(get_local_position(world_position));
    if (!normal.has_value()) {
        return {};
    }
    return glm::normalize(transform_direction_from_local_to_world(normal.value()));
}

auto make_terrain(const std::string_view name, const float sample_spacing, const int region_size) -> std::shared_ptr<Terrain>
{
    std::shared_ptr<Terrain> terrain = std::make_shared<Terrain>(name, sample_spacing, region_size);
    // World axes and unit scale (D6, Q4): only the translation is edited.
    terrain->enable_flag_bits(
        erhe::Item_flags::content          |
        erhe::Item_flags::show_in_ui       |
        erhe::Item_flags::session_only     |
        erhe::Item_flags::lock_rotation_mask |
        erhe::Item_flags::lock_scale_mask
    );
    std::shared_ptr<erhe::primitive::Material> material = std::make_shared<erhe::primitive::Material>(
        erhe::primitive::Material_create_info{
            .name   = "Terrain material",
            .values = {
                .base_color = glm::vec3{1.0f, 1.0f, 1.0f},
                .roughness  = glm::vec2{0.9f, 0.9f},
                .metallic   = 0.0f
            }
        }
    );
    material->enable_flag_bits(erhe::Item_flags::session_only);
    material->disable_flag_bits(erhe::Item_flags::show_in_ui);
    // The material sits under the terrain, its home without a content library entry.
    material->set_parent(terrain);
    seal_terrain_part(*material);
    terrain->m_material = material;
    // Node to mesh resolution (erhe::scene::get_mesh()) looks at direct children: the terrain has no mesh child.
    std::shared_ptr<erhe::scene::Node> chunk_root = std::make_shared<erhe::scene::Xform>("chunks");
    chunk_root->enable_flag_bits(erhe::Item_flags::session_only);
    chunk_root->disable_flag_bits(erhe::Item_flags::show_in_ui);
    chunk_root->set_parent(terrain);
    seal_terrain_part(*chunk_root);
    terrain->m_chunk_root = chunk_root;
    return terrain;
}

void seal_terrain_part(erhe::Item_base& part)
{
    part.enable_flag_bits(erhe::Item_flags::lock_channel_mask);
    part.set_lock_edit(true); // last: it seals the part's values
}

auto find_part_terrain(const erhe::Item_base& item) -> Terrain*
{
    const erhe::Hierarchy* const hierarchy = dynamic_cast<const erhe::Hierarchy*>(&item);
    if (hierarchy == nullptr) {
        return nullptr;
    }
    for (std::shared_ptr<erhe::Hierarchy> ancestor = hierarchy->get_parent().lock(); ancestor; ancestor = ancestor->get_parent().lock()) {
        Terrain* const terrain = dynamic_cast<Terrain*>(ancestor.get());
        if (terrain != nullptr) {
            return terrain;
        }
    }
    return nullptr;
}

auto terrain_part_refusal(const erhe::Item_base& item) -> std::optional<std::string>
{
    const Terrain* const terrain = find_part_terrain(item);
    if (terrain == nullptr) {
        return {};
    }
    return fmt::format("'{}' is part of the terrain '{}'; edit, move or delete the terrain itself", item.get_name(), terrain->get_name());
}

auto refuses_terrain_child(const erhe::Hierarchy& parent) -> bool
{
    return (dynamic_cast<const Terrain*>(&parent) != nullptr) || (find_part_terrain(parent) != nullptr);
}

auto terrain_child_refusal(const erhe::Hierarchy& parent) -> std::optional<std::string>
{
    if (!refuses_terrain_child(parent)) {
        return {};
    }
    return fmt::format("'{}' is a terrain or part of one; nothing is added under it", parent.get_name());
}

auto find_terrain_system(const Terrain& terrain) -> Terrain_system*
{
    Scene_root* const scene_root = dynamic_cast<Scene_root*>(terrain.get_item_host());
    return (scene_root != nullptr) ? &scene_root->get_terrain_system() : nullptr;
}

} // namespace editor
