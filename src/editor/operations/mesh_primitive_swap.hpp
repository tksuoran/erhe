#pragma once

#include "erhe_primitive/enums.hpp"
#include "erhe_primitive/lod.hpp"
#include "erhe_scene/mesh.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace erhe::geometry  { class Geometry; }
namespace erhe::physics   { class ICollision_shape; }
namespace erhe::primitive { class Build_info; class Primitive; }

namespace editor {

class App_context;
class Brush;
class Brush_shape;

// Replaces a hosted mesh's primitives in place. The node keeps its parent and
// its position among its siblings: the raytrace instances follow the new
// primitives through the Scene_root rt-update brackets instead of a
// detach / re-attach of the node. Physics is the caller's (see
// Mesh_operation::restore_physics). The caller holds the item host mutex.
void swap_mesh_primitives(
    const std::shared_ptr<erhe::scene::Mesh>&       mesh,
    const std::vector<erhe::scene::Mesh_primitive>& primitives
);

// The primitives one mesh held before an in-place edit swapped them.
class Retained_mesh_primitives
{
public:
    std::shared_ptr<erhe::scene::Mesh>       mesh;
    std::vector<erhe::scene::Mesh_primitive> primitives;
};

class Retained_brush_shape
{
public:
    std::shared_ptr<Brush>             brush;
    std::shared_ptr<const Brush_shape> shape;
};

// What share_rebuilt_primitive() replaced.
class Retained_primitives
{
public:
    void clear();

    std::vector<Retained_mesh_primitives> meshes; // in swap order
    std::vector<Retained_brush_shape>     brushes;
};

// Builds what an edit's new primitive is drawn and picked with. False when it cannot be built, for example because the mesh
// memory is full: the caller drops the primitive and refuses with c_primitive_build_refusal.
[[nodiscard]] auto build_edit_primitive(
    erhe::primitive::Primitive&        primitive,
    const erhe::primitive::Build_info& build_info,
    erhe::primitive::Normal_style      normal_style
) -> bool;

inline constexpr const char* c_primitive_build_refusal = "the triangles of the result cannot be built (is the mesh memory full?)";

// Shares one rebuilt Primitive of an (unchanged) Geometry across every mesh of
// the mesh's scene that references the Geometry, preserving each mesh's own
// material, so shared-geometry instances change and revert together. For each
// referencing mesh: swap_mesh_primitives(), then after_swap (when set), then
// Mesh_geometry_changed_message. The brushes that hold the Geometry take the
// Primitive too (Brush::replace_primitive(), which get_moved_collision_shape is
// for). out_retained (when set) receives what was replaced, for
// restore_mesh_primitives(). The caller holds the item host mutex.
void share_rebuilt_primitive(
    App_context&                                       context,
    const std::shared_ptr<erhe::scene::Mesh>&          mesh,
    const erhe::geometry::Geometry*                    geometry,
    const std::shared_ptr<erhe::primitive::Primitive>& new_primitive,
    const std::function<void(erhe::scene::Mesh&)>&     after_swap   = {},
    Retained_primitives*                               out_retained = nullptr,
    const std::function<std::shared_ptr<erhe::physics::ICollision_shape>()>& get_moved_collision_shape = {}
);

// True when a retained primitive misses what the background finalize builds: a live edit dropped its optimized variant, or
// the edit that replaced it came before its finalize. The caller then calls kickoff_deferred_finalize().
[[nodiscard]] auto needs_finalize(
    const App_context&                           context,
    const std::vector<Retained_mesh_primitives>& retained,
    const erhe::primitive::Build_info&           build_info
) -> bool;

// The undo of share_rebuilt_primitive(): swaps every retained mesh back to the
// primitives it held, then after_swap (when set, with the index into
// `retained.meshes`), then Mesh_geometry_changed_message - the notifications of the
// edit. The caller holds the item host mutex.
void restore_mesh_primitives(
    App_context&                                                 context,
    const Retained_primitives&                                   retained,
    const std::function<void(erhe::scene::Mesh&, std::size_t)>& after_swap = {}
);

// The mesh's primitive built from `geometry`, null when it has none. An in-place edit takes it at undo, so that its redo
// swaps it back without a build. The caller holds the item host mutex.
[[nodiscard]] auto get_geometry_primitive(
    const erhe::scene::Mesh&        mesh,
    const erhe::geometry::Geometry* geometry
) -> std::shared_ptr<erhe::primitive::Primitive>;

// The LOD request (Primitive::lod_settings) of the mesh's primitive built from
// `geometry`, for an edit that rebuilds that primitive as a new Primitive: the
// new one takes the request over before it is built, so its build (or the
// re-optimization after the edit) regenerates the chain
// (doc/erhe/meshoptimizer_integration.md "Level of detail"). nullopt when no
// primitive of the mesh is built from the geometry or it has no request. The
// caller holds the item host mutex.
[[nodiscard]] auto get_geometry_lod_settings(
    const erhe::scene::Mesh&        mesh,
    const erhe::geometry::Geometry* geometry
) -> std::optional<erhe::primitive::Lod_settings>;

} // namespace editor
