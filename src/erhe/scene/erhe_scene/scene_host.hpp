#pragma once

#include "erhe_item/item_host.hpp"

#include <memory>
#include <string>
#include <string_view>

namespace erhe::scene {

class Camera;
class Curve;
enum class Curve_change : unsigned int;
class Light;
class Lod_data;
class Mesh;
class Mesh_raytrace;
class Xformable; using Node = Xformable;
class Scene;
class Skin;

class Scene_host : public erhe::Item_host
{
public:
    ~Scene_host() noexcept override;

    // Implements erhe::Item_host: the hosted scene's root node and nodes by
    // name (expression references, D22).
    [[nodiscard]] auto find_hosted_item(std::string_view name_or_path) -> erhe::Item_base* override;

    [[nodiscard]] virtual auto get_hosted_scene() -> Scene* = 0;
    virtual void register_node    (const std::shared_ptr<Node>&   node)   = 0;
    virtual void unregister_node  (const std::shared_ptr<Node>&   node)   = 0;
    virtual void register_camera  (const std::shared_ptr<Camera>& camera) = 0;
    virtual void unregister_camera(const std::shared_ptr<Camera>& camera) = 0;
    virtual void register_mesh    (const std::shared_ptr<Mesh>&   mesh)   = 0;
    virtual void unregister_mesh  (const std::shared_ptr<Mesh>&   mesh)   = 0;
    virtual void register_skin    (const std::shared_ptr<Skin>&   skin)   = 0;
    virtual void unregister_skin  (const std::shared_ptr<Skin>&   skin)   = 0;
    virtual void register_light   (const std::shared_ptr<Light>&  light)  = 0;
    virtual void unregister_light (const std::shared_ptr<Light>&  light)  = 0;
    // Mesh change notifications (doc/erhe/draw_list_renderer.md R0a,
    // R12, R12a). May be called from worker threads (mesh building is
    // parallelised on tf::Executor workers), so implementations must only
    // enqueue and apply the change later on the main thread.
    //
    // on_mesh_primitives_changed: the primitive list changed, or a live
    // primitive's renderable Buffer_mesh was replaced in place
    // (Mesh::update_rt_primitives / Mesh::clear_primitives).
    // on_mesh_material_changed: a primitive's material was reassigned
    // (Mesh::set_primitive_material).
    // on_mesh_flags_changed: the mesh Item_flags word changed.
    // on_mesh_transform_changed: the mesh prim got a new
    // world transform (Mesh::handle_transform_update; fires for every
    // mesh under a moving subtree, possibly several times per frame).
    // on_mesh_primitive_data_changed: a per-primitive upload value that does
    // not affect draw list identity changed
    // (Mesh::set_primitive_lightmap_uv_scale_offset).
    // on_mesh_bounds_changed: a primitive of the mesh grew its bounds in
    // place (Mesh::notify_primitive_bounds_changed, raised by the live
    // mesh-component drag once per edited mesh per frame); the primitive may
    // be shared, so the implementation refreshes the bounds of every mesh
    // naming it. Nothing else about the mesh changed: no material, no
    // upload value.
    virtual void on_mesh_primitives_changed     (const std::shared_ptr<Mesh>& mesh) = 0;
    virtual void on_mesh_material_changed       (const std::shared_ptr<Mesh>& mesh) = 0;
    virtual void on_mesh_flags_changed          (const std::shared_ptr<Mesh>& mesh, uint64_t old_flag_bits, uint64_t new_flag_bits) = 0;
    virtual void on_mesh_transform_changed      (const std::shared_ptr<Mesh>& mesh) = 0;
    virtual void on_mesh_primitive_data_changed (const std::shared_ptr<Mesh>& mesh) = 0;
    virtual void on_mesh_bounds_changed         (const std::shared_ptr<Mesh>& mesh) = 0;
    // on_mesh_display_color_changed: Gprim.display_color changed. The color is
    // the mesh's own vertex color, so the implementation rebuilds the mesh's
    // primitives with it - it needs the buffer sinks, which is why the mesh
    // cannot do it itself.
    virtual void on_mesh_display_color_changed  (const std::shared_ptr<Mesh>& mesh) = 0;
    // on_mesh_lod_changed: the effective `Lod` record of the mesh changed
    // (Lod_system, doc/erhe/scene.md "Level of detail control"); `lod` is the
    // new record, the default record when no node at or above the mesh
    // carries the group. Raised from the Lod_system change sites - a property
    // edit, or the mesh entering the scene, which may be a worker thread's
    // attach - so implementations only enqueue. The record is kept until the
    // mesh leaves the host (unregister_mesh); a re-entry raises it again.
    virtual void on_mesh_lod_changed            (const std::shared_ptr<Mesh>& mesh, const Lod_data& lod) = 0;

    // Light change notification (Light::notify_changed()): a property that
    // decides how the light is shaded / shadow-mapped changed (type,
    // cast_shadow, range - anything Light_set::resolve() reads). Any thread;
    // implementations only mark state stale (Light_set::invalidate()).
    virtual void on_light_changed          (const std::shared_ptr<Light>& light) = 0;

    // Curve change notification (Curve::set_path, Curve::handle_transform_update;
    // doc/editor/curves.md "Change notification"). May arrive several times in
    // one frame for one curve; a host without curve users ignores it.
    virtual void on_curve_changed(const std::shared_ptr<Curve>& curve, Curve_change change);

    // Why a property write may not change the curve's path; empty when it may.
    [[nodiscard]] virtual auto get_curve_write_refusal(const Curve& curve) const -> std::string;
};

} // namespace erhe::scene
