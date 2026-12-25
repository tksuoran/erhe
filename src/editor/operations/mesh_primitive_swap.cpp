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

#include <algorithm>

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

// The brushes that hold the geometry. A kit brush is in no library: its pieces, the meshes, name it.
[[nodiscard]] auto collect_brushes(
    App_context&                                           context,
    const std::vector<std::shared_ptr<erhe::scene::Mesh>>& meshes,
    const erhe::geometry::Geometry&                        geometry
) -> std::vector<std::shared_ptr<Brush>>
{
    std::vector<std::shared_ptr<Brush>> brushes;
    const auto add = [&brushes, &geometry](const std::shared_ptr<Brush>& brush) {
        if (brush && brush->uses_geometry(geometry) && (std::find(brushes.begin(), brushes.end(), brush) == brushes.end())) {
            brushes.push_back(brush);
        }
    };
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : meshes) {
        const std::optional<Brush_placement_data> placement = read_brush_placement(*mesh);
        if (placement.has_value()) {
            add(placement.value().brush);
        }
    }
    for (const std::shared_ptr<Scene_root>& scene_root : context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (library) {
            for (const std::shared_ptr<Brush>& brush : library->get_all<Brush>()) {
                add(brush);
            }
        }
    }
    return brushes;
}

} // anonymous namespace

void Retained_primitives::clear()
{
    meshes.clear();
    brushes.clear();
}

auto build_edit_primitive(
    erhe::primitive::Primitive&         primitive,
    const erhe::primitive::Build_info&  build_info,
    const erhe::primitive::Normal_style normal_style
) -> bool
{
    return primitive.make_renderable_mesh(build_info, normal_style) && primitive.make_raytrace();
}

void share_rebuilt_primitive(
    App_context&                                       context,
    const std::shared_ptr<erhe::scene::Mesh>&          mesh,
    const erhe::geometry::Geometry*                    geometry,
    const std::shared_ptr<erhe::primitive::Primitive>& new_primitive,
    const std::function<void(erhe::scene::Mesh&)>&     after_swap,
    Retained_primitives* const                         out_retained,
    const std::function<std::shared_ptr<erhe::physics::ICollision_shape>()>& get_moved_collision_shape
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
        out_retained->meshes.reserve(referers.size());
    }
    for (const std::shared_ptr<Brush>& brush : collect_brushes(context, referers, *geometry)) {
        if (out_retained != nullptr) {
            out_retained->brushes.push_back(Retained_brush_shape{.brush = brush, .shape = brush->capture_shape()});
        }
        brush->replace_primitive(new_primitive, get_moved_collision_shape);
    }
    for (const std::shared_ptr<erhe::scene::Mesh>& referer : referers) {
        if (out_retained != nullptr) {
            out_retained->meshes.push_back(Retained_mesh_primitives{.mesh = referer, .primitives = referer->get_primitives()});
        }
        std::vector<erhe::scene::Mesh_primitive> new_primitives = referer->get_primitives();
        for (erhe::scene::Mesh_primitive& mesh_primitive : new_primitives) {
            if (references_geometry(mesh_primitive, geometry)) {
                mesh_primitive.primitive = new_primitive;
            }
        }
        swap_mesh_primitives(referer, new_primitives);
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
    const Retained_primitives&                                   retained,
    const std::function<void(erhe::scene::Mesh&, std::size_t)>& after_swap
)
{
    for (const Retained_brush_shape& entry : retained.brushes) {
        entry.brush->restore_shape(*entry.shape);
    }
    for (std::size_t i = 0, end = retained.meshes.size(); i < end; ++i) {
        const Retained_mesh_primitives& entry = retained.meshes[i];
        swap_mesh_primitives(entry.mesh, entry.primitives);
        if (after_swap) {
            after_swap(*entry.mesh, i);
        }
        context.app_message_bus->mesh_geometry_changed.send_message(
            Mesh_geometry_changed_message{.mesh = entry.mesh}
        );
    }
}

auto get_geometry_primitive(
    const erhe::scene::Mesh&        mesh,
    const erhe::geometry::Geometry* geometry
) -> std::shared_ptr<erhe::primitive::Primitive>
{
    for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh.get_primitives()) {
        if (references_geometry(mesh_primitive, geometry)) {
            return mesh_primitive.primitive;
        }
    }
    return {};
}

auto get_geometry_lod_settings(
    const erhe::scene::Mesh&        mesh,
    const erhe::geometry::Geometry* geometry
) -> std::optional<erhe::primitive::Lod_settings>
{
    const std::shared_ptr<erhe::primitive::Primitive> primitive = get_geometry_primitive(mesh, geometry);
    return primitive ? primitive->lod_settings : std::nullopt;
}

} // namespace editor
