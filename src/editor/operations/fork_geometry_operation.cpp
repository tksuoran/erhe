#include "operations/fork_geometry_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_placement.hpp"
#include "content_library/content_library.hpp"
#include "operations/mesh_primitive_swap.hpp"
#include "operations/set_geometry_attribute_operation.hpp"
#include "scene/scene_root.hpp"
#include "tools/clipboard.hpp"
#include "tools/mesh_component_selection.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <optional>
#include <vector>

namespace editor {

namespace {

[[nodiscard]] auto has_other_mesh(const Scene_root& scene_root, const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) -> bool
{
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : scene_root.get_scene().get_mesh_layers()) {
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

[[nodiscard]] auto has_brush(const Scene_root& scene_root, const erhe::geometry::Geometry& geometry) -> bool
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (!library) {
        return false;
    }
    const std::vector<std::shared_ptr<Brush>>& brushes = library->get_all<Brush>();
    return std::any_of(brushes.begin(), brushes.end(), [&geometry](const std::shared_ptr<Brush>& brush) { return brush->uses_geometry(geometry); });
}

} // anonymous namespace

auto is_geometry_shared(App_context& context, const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) -> bool
{
    // A kit brush is in no library: its pieces name it.
    const std::optional<Brush_placement_data> placement = read_brush_placement(mesh);
    if (placement.has_value() && placement.value().brush && placement.value().brush->uses_geometry(geometry)) {
        return true;
    }
    if ((context.clipboard != nullptr) && context.clipboard->uses_geometry(geometry)) {
        return true;
    }
    const std::vector<std::shared_ptr<Scene_root>>& scene_roots = context.app_scenes->get_scene_roots();
    return std::any_of(scene_roots.begin(), scene_roots.end(), [&mesh, &geometry](const std::shared_ptr<Scene_root>& scene_root) {
        return has_other_mesh(*scene_root, mesh, geometry) || has_brush(*scene_root, geometry);
    });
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

    carry_component_selection(context, mesh, primitive_index, shared_geometry, fork.geometry);
    return fork;
}

void carry_component_selection(
    App_context&                                     context,
    const std::shared_ptr<erhe::scene::Mesh>&        mesh,
    const std::size_t                                primitive_index,
    const std::shared_ptr<erhe::geometry::Geometry>& from,
    const std::shared_ptr<erhe::geometry::Geometry>& to
)
{
    Mesh_component_selection* const selection = context.mesh_component_selection;
    if ((selection == nullptr) || (from == to)) {
        return;
    }
    // Created first: it may move the entries.
    Mesh_component_entry&             to_entry   = selection->find_or_create_entry(mesh, primitive_index, to);
    const Mesh_component_entry* const from_entry = selection->find_entry(mesh, primitive_index, from);
    if (from_entry != nullptr) {
        to_entry.copy_components(*from_entry);
    } else {
        to_entry.clear();
    }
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
    if (m_parameters.content == Fork_content::same_elements) {
        carry_component_selection(
            context, m_parameters.mesh, m_parameters.primitive_index,
            new_primitives[m_parameters.primitive_index].primitive->render_shape->get_geometry_const(),
            mesh_primitive.primitive->render_shape->get_geometry_const()
        );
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
