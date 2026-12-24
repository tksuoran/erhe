#include "operations/fork_geometry_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "scene/scene_root.hpp"
#include "tools/mesh_component_selection.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <vector>

namespace editor {

auto is_geometry_shared(const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) -> bool
{
    erhe::Item_host* const item_host = mesh.get_item_host();
    if (item_host == nullptr) {
        return false;
    }
    const erhe::scene::Scene& scene = static_cast<Scene_root*>(item_host)->get_scene();
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : scene.get_mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& other : layer->meshes) {
            if (!other || (other.get() == &mesh)) {
                continue;
            }
            for (const erhe::scene::Mesh_primitive& mesh_primitive : other->get_primitives()) {
                const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh_primitive.primitive;
                // get_geometry_const() reads the pointer only; get_geometry() would build every shape not built yet.
                if (primitive && primitive->render_shape && (primitive->render_shape->get_geometry_const().get() == &geometry)) {
                    return true;
                }
            }
        }
    }
    return false;
}

auto make_geometry_fork(
    App_context&                              context,
    const std::shared_ptr<erhe::scene::Mesh>& mesh,
    const std::size_t                         primitive_index
) -> Geometry_fork
{
    Geometry_fork fork;
    fork.before = mesh->get_primitives().at(primitive_index);
    const std::shared_ptr<erhe::geometry::Geometry> shared_geometry = fork.before.primitive->render_shape->get_geometry_const();

    fork.geometry = std::make_shared<erhe::geometry::Geometry>(shared_geometry->get_name() + " (fork)");
    fork.geometry->copy_with_transform(*shared_geometry, GEO::create_scaling_matrix(1.0f));

    std::shared_ptr<erhe::primitive::Primitive> primitive = std::make_shared<erhe::primitive::Primitive>(fork.geometry);
    primitive->lod_settings = fork.before.primitive->lod_settings; // the fork keeps the LOD request
    const bool renderable_ok = primitive->make_renderable_mesh(make_geometry_edit_build_info(context, *mesh), fork.before.primitive->render_shape->get_normal_style());
    const bool raytrace_ok   = primitive->make_raytrace();
    ERHE_VERIFY(renderable_ok && raytrace_ok);
    fork.after.primitive = primitive;
    fork.after.material  = fork.before.material;

    // Both entries stay; is_live() shows the one that matches the mesh, through the fork and its undo.
    Mesh_component_selection* const selection = context.mesh_component_selection;
    if (selection != nullptr) {
        Mesh_component_entry&             fork_entry = selection->find_or_create_entry(mesh, primitive_index, fork.geometry);
        const Mesh_component_entry* const entry      = selection->find_entry(mesh, primitive_index, shared_geometry);
        if (entry != nullptr) {
            fork_entry.copy_components(*entry);
        }
    }
    return fork;
}

Fork_geometry_operation::Fork_geometry_operation(Parameters&& parameters)
    : m_parameters{std::move(parameters)}
{
    set_description(m_parameters.description.empty() ? "Fork geometry" : m_parameters.description);
}

void Fork_geometry_operation::execute(App_context& context)
{
    apply(context, m_parameters.after);
}

void Fork_geometry_operation::undo(App_context& context)
{
    apply(context, m_parameters.before);
}

void Fork_geometry_operation::apply(App_context& context, const erhe::scene::Mesh_primitive& mesh_primitive)
{
    if (!m_parameters.mesh) {
        set_error("Fork_geometry_operation: mesh is null");
        return;
    }
    erhe::scene::Node* node = m_parameters.mesh.get();
    if (node == nullptr) {
        set_error("Fork_geometry_operation: mesh node is null");
        return;
    }
    erhe::Item_host* item_host = node->get_item_host();
    if (item_host == nullptr) {
        set_error("Fork_geometry_operation: item host is null");
        return;
    }
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{item_host->item_host_mutex};

    std::vector<erhe::scene::Mesh_primitive> new_primitives = m_parameters.mesh->get_primitives();
    if (m_parameters.primitive_index >= new_primitives.size()) {
        set_error("Fork_geometry_operation: primitive index out of range");
        return;
    }
    new_primitives[m_parameters.primitive_index] = mesh_primitive;

    // No physics rebuild: forking is a position-identical copy, so the convex
    // hull is unchanged and the existing Node_physics stays valid.
    swap_mesh_primitives(m_parameters.mesh, new_primitives);

    // Announce the geometry change (eager prune for the component-selection store;
    // its entries for both the shared and forked Geometry are re-evaluated lazily
    // by is_live()).
    context.app_message_bus->mesh_geometry_changed.send_message(
        Mesh_geometry_changed_message{.mesh = m_parameters.mesh}
    );
}

}
