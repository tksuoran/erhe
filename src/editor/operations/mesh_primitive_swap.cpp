#include "operations/mesh_primitive_swap.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_placement.hpp"
#include "content_library/content_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_verify/verify.hpp"

namespace editor {

namespace {

[[nodiscard]] auto references_geometry(const erhe::scene::Mesh_primitive& mesh_primitive, const erhe::geometry::Geometry* geometry) -> bool
{
    const std::shared_ptr<erhe::primitive::Primitive>& primitive = mesh_primitive.primitive;
    return primitive && primitive->render_shape && (primitive->render_shape->get_geometry_const().get() == geometry);
}

} // anonymous namespace

void swap_mesh_primitives(
    const std::shared_ptr<erhe::scene::Mesh>&       mesh,
    const std::vector<erhe::scene::Mesh_primitive>& primitives
)
{
    // Every item host a mesh can be in is a Scene_root.
    Scene_root* const scene_root = static_cast<Scene_root*>(mesh->get_item_host());
    ERHE_VERIFY(scene_root != nullptr);
    scene_root->begin_mesh_rt_update(mesh);
    mesh->set_primitives(primitives);
    scene_root->end_mesh_rt_update(mesh);
}

namespace {

// The brushes that hold the primitive's geometry give their next instances the primitive.
void replace_brush_primitive(App_context& context, const erhe::scene::Mesh& mesh, const std::shared_ptr<erhe::primitive::Primitive>& primitive)
{
    // A kit brush is in no library: its pieces name it.
    const std::optional<Brush_placement_data> placement = read_brush_placement(mesh);
    if (placement.has_value() && placement.value().brush) {
        placement.value().brush->replace_primitive(primitive);
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (!library) {
            continue;
        }
        for (const std::shared_ptr<Brush>& brush : library->get_all<Brush>()) {
            brush->replace_primitive(primitive);
        }
    }
}

} // anonymous namespace

void share_rebuilt_primitive(
    App_context&                                       context,
    const std::shared_ptr<erhe::scene::Mesh>&          mesh,
    const erhe::geometry::Geometry*                    geometry,
    const std::shared_ptr<erhe::primitive::Primitive>& new_primitive,
    const std::function<void(erhe::scene::Mesh&)>&     after_swap,
    std::vector<Retained_mesh_primitives>* const       out_retained
)
{
    Scene_root* const scene_root = static_cast<Scene_root*>(mesh->get_item_host());
    ERHE_VERIFY(scene_root != nullptr);

    // Collect first: set_primitives() notifies the scene host, which must not
    // happen while the mesh-layer vectors are being iterated.
    std::vector<std::shared_ptr<erhe::scene::Mesh>> referers;
    for (const std::shared_ptr<erhe::scene::Mesh_layer>& layer : scene_root->get_scene().get_mesh_layers()) {
        for (const std::shared_ptr<erhe::scene::Mesh>& layer_mesh : layer->meshes) {
            if (!layer_mesh) {
                continue;
            }
            for (const erhe::scene::Mesh_primitive& mesh_primitive : layer_mesh->get_primitives()) {
                if (references_geometry(mesh_primitive, geometry)) {
                    referers.push_back(layer_mesh);
                    break;
                }
            }
        }
    }

    if (out_retained != nullptr) {
        out_retained->clear();
        out_retained->reserve(referers.size());
    }
    for (const std::shared_ptr<erhe::scene::Mesh>& referer : referers) {
        if (out_retained != nullptr) {
            out_retained->push_back(Retained_mesh_primitives{.mesh = referer, .primitives = referer->get_primitives()});
        }
        std::vector<erhe::scene::Mesh_primitive> new_primitives = referer->get_primitives();
        for (erhe::scene::Mesh_primitive& mesh_primitive : new_primitives) {
            if (references_geometry(mesh_primitive, geometry)) {
                mesh_primitive.primitive = new_primitive;
            }
        }
        swap_mesh_primitives(referer, new_primitives);
        replace_brush_primitive(context, *referer, new_primitive);
        if (after_swap) {
            after_swap(*referer);
        }
        context.app_message_bus->mesh_geometry_changed.send_message(
            Mesh_geometry_changed_message{.mesh = referer}
        );
    }
}

auto needs_finalize(
    const App_context&                           context,
    const std::vector<Retained_mesh_primitives>& retained,
    const erhe::primitive::Build_info&           build_info
) -> bool
{
    if ((context.graphics_device == nullptr) || !context.graphics_device->supports_worker_contexts()) {
        return false;
    }
    for (const Retained_mesh_primitives& entry : retained) {
        for (const erhe::scene::Mesh_primitive& mesh_primitive : entry.primitives) {
            const erhe::primitive::Primitive* const primitive = mesh_primitive.primitive.get();
            if ((primitive == nullptr) || !primitive->render_shape) {
                continue;
            }
            if (
                !primitive->has_real_raytrace() ||
                (build_info.buffer_info.optimize_meshes && !primitive->optimized_render_shape) ||
                (!primitive->has_on_demand_full_build() && !primitive->render_shape->has_edge_lines())
            ) {
                return true;
            }
        }
    }
    return false;
}

void restore_mesh_primitives(
    App_context&                                                 context,
    const std::vector<Retained_mesh_primitives>&                 retained,
    const std::function<void(erhe::scene::Mesh&, std::size_t)>& after_swap
)
{
    for (std::size_t i = 0, end = retained.size(); i < end; ++i) {
        const Retained_mesh_primitives& entry = retained[i];
        swap_mesh_primitives(entry.mesh, entry.primitives);
        for (const erhe::scene::Mesh_primitive& mesh_primitive : entry.primitives) {
            if (mesh_primitive.primitive && mesh_primitive.primitive->render_shape && mesh_primitive.primitive->render_shape->get_geometry_const()) {
                replace_brush_primitive(context, *entry.mesh, mesh_primitive.primitive);
            }
        }
        if (after_swap) {
            after_swap(*entry.mesh, i);
        }
        context.app_message_bus->mesh_geometry_changed.send_message(
            Mesh_geometry_changed_message{.mesh = entry.mesh}
        );
    }
}

auto get_geometry_lod_settings(
    const erhe::scene::Mesh&        mesh,
    const erhe::geometry::Geometry* geometry
) -> std::optional<erhe::primitive::Lod_settings>
{
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        if (references_geometry(mesh_primitive, geometry)) {
            return mesh_primitive.primitive->lod_settings;
        }
    }
    return std::nullopt;
}

} // namespace editor
