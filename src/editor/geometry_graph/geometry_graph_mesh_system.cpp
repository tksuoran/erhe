#include "geometry_graph/geometry_graph_mesh_system.hpp"
#include "app_message_bus.hpp"
#include "editor_item_bits.hpp"

#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_physics/icollision_shape.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/material_set.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_verify/verify.hpp"

#include <cmath>
#include <mutex>

namespace editor {

namespace {

void make_material_key(const Sdf_raymarch_source& source, Sdf_raymarch_material_key& out)
{
    std::array<const erhe::primitive::Material*, sdf_raymarch_material_count> materials{};
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        materials[i]   = source.materials[i].get();
        out.serials[i] = (materials[i] != nullptr) ? materials[i]->get_change_serial() : 0u;
    }
    out.key = erhe::scene_renderer::make_sdf_raymarch_key(
        erhe::scene_renderer::Shader_key{},
        std::span<const erhe::primitive::Material* const>{materials}
    );
}

[[nodiscard]] auto is_material_key_current(const Sdf_raymarch_source& source, const Sdf_raymarch_material_key& material_key) -> bool
{
    for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
        const erhe::primitive::Material* const material = source.materials[i].get();
        if (((material != nullptr) ? material->get_change_serial() : 0u) != material_key.serials[i]) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

Geometry_graph_mesh_system::Geometry_graph_mesh_system(
    App_message_bus* const              app_message_bus,
    erhe::scene_renderer::Material_set& material_set
)
    : m_app_message_bus{app_message_bus}
    , m_material_set   {material_set}
{
}

Geometry_graph_mesh_system::~Geometry_graph_mesh_system() noexcept
{
    // Scene_root::sever_host() unregisters every node before this runs, so
    // there is normally nothing left; a record that survived is released
    // through the node it names, which is still alive while the scene is.
    for (std::pair<erhe::scene::Node* const, Geometry_graph_mesh_entry>& entry : m_entries) {
        release_rigid_body(entry.first, entry.second);
        release(entry.second);
    }
}

void Geometry_graph_mesh_system::on_node_registered(erhe::scene::Node& node)
{
    const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(node);
    if (!data.has_value()) {
        return;
    }
    m_entries.emplace(&node, Geometry_graph_mesh_entry{});
    report_binding_changed();
    // Applying inline would deadlock - the caller may hold item_host_mutex -
    // so a node entering a scene with a bake waiting asks the evaluation
    // engine for a push instead. A never-baked graph needs no request: it is
    // born dirty and its first evaluation pushes.
    if (
        data.value().graph_mesh &&
        ((data.value().graph_mesh->get_baked_revision() != 0) || (data.value().graph_mesh->get_sdf_raymarch_revision() != 0))
    ) {
        data.value().graph_mesh->request_node_push();
    }
}

void Geometry_graph_mesh_system::on_node_unregistered(erhe::scene::Node& node)
{
    const std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry>::iterator i = m_entries.find(&node);
    if (i == m_entries.end()) {
        return;
    }
    release_rigid_body(&node, i->second);
    release(i->second);
    m_entries.erase(i);
    report_binding_changed();
}

void Geometry_graph_mesh_system::on_values_changed(
    erhe::scene::Node&                         node,
    const erhe::property::Dependency_property& property
)
{
    if (&property != Geometry_graph_mesh::graph_mesh_property.get_ptr()) {
        return;
    }
    // Any write of the binding releases what the previous graph controlled at
    // once: a rebind target may never publish a bake, and a stale mesh must
    // not linger.
    const std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry>::iterator i = m_entries.find(&node);
    const std::optional<Geometry_graph_mesh_data> binding = read_geometry_graph_mesh(node);
    if ((i != m_entries.end()) || binding.has_value()) {
        report_binding_changed();
    }
    if (i != m_entries.end()) {
        release_rigid_body(&node, i->second);
        release(i->second);
        if (!binding.has_value()) {
            m_entries.erase(i);
        }
    }
    if (!binding.has_value()) {
        return;
    }
    Geometry_graph_mesh_entry& entry = (i == m_entries.end()) ? m_entries.try_emplace(&node).first->second : i->second;
    apply(node, entry);
    if (binding->graph_mesh && (binding->graph_mesh->get_baked_revision() > 0)) {
        binding->graph_mesh->request_node_push(); // refreshes scene-mesh consumers of the newly bound mesh
    }
}

void Geometry_graph_mesh_system::on_node_active_changed(erhe::scene::Node& node)
{
    // The controlled products are ordinary prims below the node, so the
    // derived active bit reaches them the way it reaches any other child.
    // The SDF casters are drawn at the node itself.
    const std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry>::const_iterator i = m_entries.find(&node);
    if ((i != m_entries.end()) && !i->second.sdf_raymarch_sources.empty()) {
        bump_sdf_shadow_serial();
    }
}

void Geometry_graph_mesh_system::report_binding_changed()
{
    if (m_app_message_bus != nullptr) {
        m_app_message_bus->graph_mesh_binding_changed.queue_message(Graph_mesh_binding_changed_message{});
    }
}

auto Geometry_graph_mesh_system::find_entry(erhe::scene::Node& node) const -> const Geometry_graph_mesh_entry*
{
    const std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry>::const_iterator i = m_entries.find(&node);
    return (i == m_entries.end()) ? nullptr : &i->second;
}

void Geometry_graph_mesh_system::apply_for_graph(const std::shared_ptr<Graph_mesh>& graph_mesh)
{
    if (!graph_mesh) {
        return;
    }
    for (std::pair<erhe::scene::Node* const, Geometry_graph_mesh_entry>& entry : m_entries) {
        if (entry.first == nullptr) {
            continue;
        }
        const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(*entry.first);
        if (data.has_value() && (data.value().graph_mesh == graph_mesh)) {
            apply(*entry.first, entry.second);
        }
    }
}

void Geometry_graph_mesh_system::release_rigid_body(erhe::scene::Node* const node, Geometry_graph_mesh_entry& entry)
{
    if (!entry.owns_rigid_body || (node == nullptr)) {
        return;
    }
    // The bake gave the node the body; taking the binding away takes it back.
    clear_node_physics(*node);
    Node_physics_system* const system = find_node_physics_system(*node);
    if (system != nullptr) {
        system->set_collision_shape(*node, {});
    }
    entry.owns_rigid_body = false;
}

void Geometry_graph_mesh_system::release(Geometry_graph_mesh_entry& entry)
{
    // A Mesh the system created is a child prim
    // (doc/erhe/usd_compatibility_design.md C5), so it is released from
    // whatever parent holds it - a mesh left behind here comes back as a
    // second, name-suffixed sibling on the next bake. An adopted mesh is not
    // the system's to remove: the node itself is a Mesh prim whenever a shape
    // or a brush made it, and unparenting it would take the bound node out of
    // the scene under its own on_node_unregistered - freeing this very entry.
    if (entry.mesh && entry.owns_mesh) {
        erhe::scene::set_mesh_parent(entry.mesh, {});
    }
    entry.owns_mesh = false;
    if (entry.ghost_mesh) {
        erhe::scene::set_mesh_parent(entry.ghost_mesh, {});
    }
    entry.mesh.reset();
    entry.ghost_mesh.reset();
    entry.applied_revision = 0;
    if (!entry.sdf_raymarch_sources.empty()) {
        entry.sdf_raymarch_sources.clear();
        entry.sdf_raymarch_material_slots.clear();
        entry.sdf_raymarch_material_keys.clear();
        m_material_set.release_object_materials(static_cast<uint64_t>(entry.material_object_key.get_id()));
        --m_sdf_raymarch_entry_count;
        release_sdf_shadow_observers(entry);
        bump_sdf_shadow_serial();
    }
    entry.applied_sdf_raymarch_revision = 0;
}

void Geometry_graph_mesh_system::bump_sdf_shadow_serial()
{
    const std::lock_guard<std::mutex> lock{m_sdf_shadow_serial_mutex};
    ++m_sdf_shadow_serial;
}

auto Geometry_graph_mesh_system::get_sdf_shadow_serial() const -> std::uint64_t
{
    const std::lock_guard<std::mutex> lock{m_sdf_shadow_serial_mutex};
    return m_sdf_shadow_serial;
}

void Geometry_graph_mesh_system::observe_sdf_shadow(erhe::scene::Node& node, Geometry_graph_mesh_entry& entry)
{
    if (!entry.sdf_transform_observer.is_active()) {
        entry.sdf_transform_observer = node.add_transform_observer(
            [this](erhe::scene::Xformable&) { bump_sdf_shadow_serial(); }
        );
    }
    if (!entry.sdf_visible_observer.is_active()) {
        entry.sdf_visible_observer = node.add_observer(
            erhe::Item_base::visible_property.get(),
            [this](erhe::property::Dependency_object&, const erhe::property::Property_changed_args&) { bump_sdf_shadow_serial(); }
        );
    }
    erhe::scene::Mesh* const mesh = dynamic_cast<erhe::scene::Mesh*>(&node);
    if ((mesh != nullptr) && !entry.sdf_shadow_cast_observer.is_active()) {
        entry.sdf_shadow_cast_observer = mesh->add_observer(
            erhe::scene::Mesh::shadow_cast_property.get(),
            [this](erhe::property::Dependency_object&, const erhe::property::Property_changed_args&) { bump_sdf_shadow_serial(); }
        );
    }
}

void Geometry_graph_mesh_system::release_sdf_shadow_observers(Geometry_graph_mesh_entry& entry)
{
    entry.sdf_transform_observer.release();
    entry.sdf_visible_observer.release();
    entry.sdf_shadow_cast_observer.release();
}

void Geometry_graph_mesh_system::apply_sdf_raymarch(
    const Scene_root&          scene_root,
    const Graph_mesh&          graph_mesh,
    erhe::scene::Node&         node,
    Geometry_graph_mesh_entry& entry
)
{
    const std::uint64_t revision = graph_mesh.get_sdf_raymarch_revision();
    if (revision == entry.applied_sdf_raymarch_revision) {
        return;
    }
    bump_sdf_shadow_serial();
    const bool had_inputs = !entry.sdf_raymarch_sources.empty();
    const std::vector<Sdf_raymarch_source>& published = graph_mesh.get_sdf_raymarch_sources();
    entry.applied_sdf_raymarch_revision = revision;
    const bool has_inputs = !published.empty();
    if (has_inputs && !had_inputs) {
        ++m_sdf_raymarch_entry_count;
    } else if (had_inputs && !has_inputs) {
        --m_sdf_raymarch_entry_count;
    }

    const uint64_t object_key = static_cast<uint64_t>(entry.material_object_key.get_id());
    entry.sdf_raymarch_sources.clear();
    entry.sdf_raymarch_material_slots.clear();
    entry.sdf_raymarch_material_keys.clear();
    if (!has_inputs) {
        m_material_set.release_object_materials(object_key);
        release_sdf_shadow_observers(entry);
        return;
    }
    observe_sdf_shadow(node, entry);
    // As the output node's material falls back: a null material is the default of this node's scene.
    const std::shared_ptr<Content_library>           library          = scene_root.get_content_library();
    const std::shared_ptr<erhe::primitive::Material> default_material = library ? library->get_default_material() : std::shared_ptr<erhe::primitive::Material>{};
    m_material_scratch.clear();
    for (const Sdf_raymarch_source& published_source : published) {
        std::shared_ptr<Sdf_raymarch_source> source = std::make_shared<Sdf_raymarch_source>(published_source);
        for (std::shared_ptr<erhe::primitive::Material>& material : source->materials) {
            if (!material) {
                material = default_material;
            }
            if (material) {
                m_material_scratch.push_back(material);
            }
        }
        entry.sdf_raymarch_sources.push_back(std::move(source));
    }
    // The records of new members are written by the next Material_set::update(); collect_sdf_raymarch_draws()
    // draws an entry only once they are.
    m_material_set.sync_object_materials(object_key, m_material_scratch);
    for (const std::shared_ptr<const Sdf_raymarch_source>& source : entry.sdf_raymarch_sources) {
        std::array<std::uint32_t, sdf_raymarch_material_count>& slots = entry.sdf_raymarch_material_slots.emplace_back();
        for (std::size_t i = 0; i < sdf_raymarch_material_count; ++i) {
            if (!source->materials[i]) {
                // No library: the reserved slot of a primitive with no material of its own.
                slots[i] = erhe::scene_renderer::Material_set::default_material_slot_index;
                continue;
            }
            const std::optional<uint32_t> slot = m_material_set.get_slot(source->materials[i].get());
            ERHE_VERIFY(slot.has_value()); // a member since the sync above
            slots[i] = slot.value();
        }
        make_material_key(*source, entry.sdf_raymarch_material_keys.emplace_back());
    }
    m_material_scratch.clear();
}

auto Geometry_graph_mesh_system::are_records_written(const std::array<std::uint32_t, sdf_raymarch_material_count>& slots) const -> bool
{
    const std::span<const erhe::scene_renderer::Material_slot> materials = m_material_set.get_materials();
    for (const std::uint32_t slot : slots) {
        if (slot < erhe::scene_renderer::Material_set::first_material_slot_index) {
            continue; // reserved, written by every update()
        }
        if ((slot >= materials.size()) || !materials[slot].alive || !materials[slot].recorded_serial.has_value()) {
            return false;
        }
    }
    return true;
}

void Geometry_graph_mesh_system::collect_sdf_raymarch_draws(const Sdf_raymarch_renderer& renderer, std::vector<Sdf_raymarch_draw>& out)
{
    out.clear();
    if (m_sdf_raymarch_entry_count == 0) {
        return;
    }
    for (std::pair<erhe::scene::Node* const, Geometry_graph_mesh_entry>& entry : m_entries) {
        if ((entry.first == nullptr) || entry.second.sdf_raymarch_sources.empty() || !entry.first->is_visible()) {
            continue;
        }
        const glm::mat4 world_from_local = entry.first->world_from_node();
        const std::vector<std::shared_ptr<const Sdf_raymarch_source>>& sources = entry.second.sdf_raymarch_sources;
        for (std::size_t source_index = 0, end = sources.size(); source_index < end; ++source_index) {
            const std::shared_ptr<const Sdf_raymarch_source>&             source = sources[source_index];
            const std::array<std::uint32_t, sdf_raymarch_material_count>& slots  = entry.second.sdf_raymarch_material_slots[source_index];
            // are_records_written() reads one slot entry per material, no scan.
            if (!renderer.is_viewport_drawable(*source) || !are_records_written(slots)) {
                continue;
            }
            // A texture rebake and Material assignment move the change serial with no observer call, so the
            // serials are compared here (8 integer compares); the key is made again only when one moved.
            Sdf_raymarch_material_key& material_key = entry.second.sdf_raymarch_material_keys[source_index];
            if (!is_material_key_current(*source, material_key)) {
                make_material_key(*source, material_key);
            }
            out.push_back(
                Sdf_raymarch_draw{
                    .world_from_local = world_from_local,
                    .source           = source,
                    .material_slots   = slots,
                    .material_key     = material_key.key,
                    .node             = entry.first->weak_from_this()
                }
            );
        }
    }
}

void Geometry_graph_mesh_system::collect_sdf_id_draws(const Sdf_raymarch_renderer& renderer, std::vector<Sdf_raymarch_draw>& out) const
{
    out.clear();
    if (m_sdf_raymarch_entry_count == 0) {
        return;
    }
    for (const std::pair<erhe::scene::Node* const, Geometry_graph_mesh_entry>& entry : m_entries) {
        erhe::scene::Node* const node = entry.first;
        // As the id pass's meshes: visible and active.
        if ((node == nullptr) || entry.second.sdf_raymarch_sources.empty() || !node->is_visible() || !node->is_active()) {
            continue;
        }
        const glm::mat4 world_from_local = node->world_from_node();
        for (const std::shared_ptr<const Sdf_raymarch_source>& source : entry.second.sdf_raymarch_sources) {
            if (!renderer.is_viewport_drawable(*source)) {
                continue;
            }
            out.push_back(
                Sdf_raymarch_draw{
                    .world_from_local = world_from_local,
                    .source           = source,
                    .material_slots   = {},
                    .material_key     = {},
                    .node             = node->weak_from_this()
                }
            );
        }
    }
}

auto Geometry_graph_mesh_system::get_sdf_hit_normal(erhe::scene::Node& node, const glm::vec3& world_position) -> std::optional<glm::vec3>
{
    const std::unordered_map<erhe::scene::Node*, Geometry_graph_mesh_entry>::const_iterator it = m_entries.find(&node);
    if (it == m_entries.end()) {
        return {};
    }
    const glm::mat4 world_from_local = node.world_from_node();
    const glm::vec3 local_position   = glm::vec3{glm::inverse(world_from_local) * glm::vec4{world_position, 1.0f}};
    std::optional<Sdf_raymarch_sample> nearest{};
    for (const std::shared_ptr<const Sdf_raymarch_source>& source : it->second.sdf_raymarch_sources) {
        if (!source->input || !source->input->function) {
            continue;
        }
        const Sdf_raymarch_sample sample = sample_sdf_raymarch_input(*source->input, local_position, m_sdf_hit_scratch);
        if (!nearest.has_value() || (std::abs(sample.value) < std::abs(nearest->value))) {
            nearest = sample;
        }
    }
    if (!nearest.has_value()) {
        return {};
    }
    // As the shaders' normal_from_local: the inverse transpose of the linear part.
    const glm::mat3 normal_from_local = glm::transpose(glm::inverse(glm::mat3{world_from_local}));
    const glm::vec3 world_gradient    = normal_from_local * nearest->gradient;
    const float     length            = glm::length(world_gradient);
    if (!(length > 0.0f) || !std::isfinite(length)) {
        return {};
    }
    return world_gradient / length;
}

void Geometry_graph_mesh_system::collect_sdf_shadow_casters(const Sdf_raymarch_renderer& renderer, Sdf_shadow_caster_snapshot& out) const
{
    out.casters.clear();
    out.bounds.clear();
    out.serial = get_sdf_shadow_serial();
    if (m_sdf_raymarch_entry_count == 0) {
        return;
    }
    for (const std::pair<erhe::scene::Node* const, Geometry_graph_mesh_entry>& entry : m_entries) {
        erhe::scene::Node* const node = entry.first;
        // As a mesh caster (Shadow_renderer::fit()): visible and active.
        if ((node == nullptr) || entry.second.sdf_raymarch_sources.empty() || !node->is_visible() || !node->is_active()) {
            continue;
        }
        // A Mesh node casts by its shadow_cast; any other node has no such switch and casts.
        if ((dynamic_cast<const erhe::scene::Mesh*>(node) != nullptr) && !erhe::utility::test_bit_set(node->get_flag_bits(), erhe::Item_flags::shadow_cast)) {
            continue;
        }
        const glm::mat4 world_from_local = node->world_from_node();
        for (const std::shared_ptr<const Sdf_raymarch_source>& source : entry.second.sdf_raymarch_sources) {
            if (!renderer.is_viewport_drawable(*source)) {
                continue;
            }
            const erhe::math::Aabb& box = source->input->box;
            erhe::math::Aabb bounds{};
            for (int corner = 0; corner < 8; ++corner) {
                const glm::vec3 local{
                    ((corner & 1) != 0) ? box.max.x : box.min.x,
                    ((corner & 2) != 0) ? box.max.y : box.min.y,
                    ((corner & 4) != 0) ? box.max.z : box.min.z
                };
                bounds.include(glm::vec3{world_from_local * glm::vec4{local, 1.0f}});
            }
            out.casters.push_back(Sdf_shadow_caster{.world_from_local = world_from_local, .source = source});
            out.bounds.push_back(bounds);
        }
    }
}

void Geometry_graph_mesh_system::apply(erhe::scene::Node& node, Geometry_graph_mesh_entry& entry)
{
    const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(node);
    if (!data.has_value() || !data.value().graph_mesh) {
        return;
    }
    const std::shared_ptr<Graph_mesh>& graph_mesh = data.value().graph_mesh;
    erhe::Item_host* item_host = node.get_item_host();
    if (item_host == nullptr) {
        return; // not in a scene; applied on the next push once it is
    }
    Scene_root* scene_root = static_cast<Scene_root*>(item_host);
    apply_sdf_raymarch(*scene_root, *graph_mesh, node, entry);
    const std::uint64_t revision = graph_mesh->get_baked_revision();
    if ((revision == 0) || (revision == entry.applied_revision)) {
        return; // never baked, or latest bake already applied
    }
    apply_products(*scene_root, node, entry, *graph_mesh);
    if (entry.mesh && (m_app_message_bus != nullptr)) {
        m_app_message_bus->mesh_geometry_changed.send_message(Mesh_geometry_changed_message{.mesh = entry.mesh});
    }
}

void Geometry_graph_mesh_system::apply_products(Scene_root& scene_root, erhe::scene::Node& node, Geometry_graph_mesh_entry& entry, const Graph_mesh& graph_mesh)
{
    const std::uint64_t              revision = graph_mesh.get_baked_revision();
    const Graph_mesh_baked_products& products = graph_mesh.get_baked_products();

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root.item_host_mutex};

    // The node may already carry a Mesh child or a rigid body
    // (e.g. the graph was dropped onto an existing mesh node): adopt them as
    // the controlled products - the bake replaces the mesh's primitives and
    // dictates the physics state from here on - instead of adding duplicates.
    if (!entry.mesh) {
        entry.mesh = erhe::scene::get_mesh(&node);
    }
    if (!entry.owns_rigid_body) {
        entry.owns_rigid_body = carries_node_physics(node);
    }

    // The graph's output node may not have selected a material (it needs no
    // scene of its own); fall back to the default material of THIS node's scene.
    std::shared_ptr<erhe::primitive::Material> material = products.material;
    if (!material) {
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        if (library) {
            material = library->get_default_material();
        }
    }

    // Ghost-node companion mesh (edge lines only). Applied in both the empty
    // and the regular path: the display node baking empty does not clear a
    // designated ghost, and vice versa.
    if (products.ghost_primitive) {
        if (!entry.ghost_mesh) {
            entry.ghost_mesh = std::make_shared<erhe::scene::Mesh>(node.get_name() + " Ghost Mesh");
            entry.ghost_mesh->layer_id = scene_root.layers().content()->id;
            // visible + render_wireframe only: no `content` (skipped by all
            // fill / point passes), no shadow_cast, no id (not pickable); the
            // primitive has no raytrace shape, so hover misses it too.
            entry.ghost_mesh->enable_flag_bits(editor::Editor_item_flags::render_wireframe);
            erhe::scene::set_mesh_parent(entry.ghost_mesh, node.shared_node_from_this());
        }
        entry.ghost_mesh->clear_primitives();
        entry.ghost_mesh->add_primitive(products.ghost_primitive, material);
    } else if (entry.ghost_mesh) {
        erhe::scene::set_mesh_parent(entry.ghost_mesh, {});
        entry.ghost_mesh.reset();
    }

    if (!products.primitive) {
        // The graph evaluated to empty / disconnected: keep the node but show
        // nothing (mirrors the output node's empty handling).
        if (entry.mesh) {
            scene_root.begin_mesh_rt_update(entry.mesh);
            entry.mesh->clear_primitives();
            scene_root.end_mesh_rt_update(entry.mesh);
        }
        release_rigid_body(&node, entry);
        entry.applied_revision = revision;
        return;
    }

    if (!entry.mesh) {
        entry.mesh = std::make_shared<erhe::scene::Mesh>(node.get_name() + " Mesh");
        entry.mesh->layer_id = scene_root.layers().content()->id;
        entry.mesh->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::id);
        entry.mesh->set_value(erhe::scene::Mesh::shadow_cast_property, true);
        erhe::scene::set_mesh_parent(entry.mesh, node.shared_node_from_this());
        entry.owns_mesh = true;
    }
    // The mesh is registered in the scene at this point, so its raytrace
    // instances are already attached to the scene's raytrace world. Swapping
    // the primitives rebuilds the instances; without the rt-update bracket the
    // new instances would never be attached (or masked) and hover / ray
    // picking would pass straight through the mesh.
    scene_root.begin_mesh_rt_update(entry.mesh);
    entry.mesh->clear_primitives();
    entry.mesh->add_primitive(products.primitive, material);
    scene_root.end_mesh_rt_update(entry.mesh);

    if (products.physics_enabled && products.collision_shape) {
        scene_root.get_node_physics_system().set_collision_shape(node, products.collision_shape);
        node.set_value(Node_physics::motion_mode_property, products.physics_motion_mode);
        entry.owns_rigid_body = true;
    } else {
        release_rigid_body(&node, entry);
    }

    entry.applied_revision = revision;
}

auto find_geometry_graph_mesh_system(erhe::scene::Node& node) -> Geometry_graph_mesh_system*
{
    erhe::Item_host* const item_host = node.get_item_host();
    if (item_host == nullptr) {
        return nullptr;
    }
    return &static_cast<Scene_root*>(item_host)->get_geometry_graph_mesh_system();
}

} // namespace editor
