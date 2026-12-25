#pragma once

#include "operations/operation.hpp"

#include "erhe_scene/mesh.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

namespace erhe::geometry { class Geometry; }

namespace editor {

// A deep copy of one mesh primitive's Geometry, for that mesh alone.
class Geometry_fork
{
public:
    std::shared_ptr<erhe::geometry::Geometry> geometry;
    erhe::scene::Mesh_primitive               before; // with the shared Geometry
    erhe::scene::Mesh_primitive               after;
};

// Whether another user than `mesh` has `geometry`: another mesh or a brush of an open scene, or the brush the mesh is an
// instance of (doc/editor/operations.md "Shared geometry"). Builds nothing. Main thread.
[[nodiscard]] auto is_geometry_shared(App_context& context, const erhe::scene::Mesh& mesh, const erhe::geometry::Geometry& geometry) -> bool;

// Builds the fork without giving it to the mesh; the component selection on the shared Geometry is copied to it.
// Empty when the fork's primitive cannot be built (c_primitive_build_refusal).
[[nodiscard]] auto make_geometry_fork(
    App_context&                              context,
    const std::shared_ptr<erhe::scene::Mesh>& mesh,
    std::size_t                               primitive_index
) -> std::optional<Geometry_fork>;

// Gives the entry of `to` the component selection on `from`, a Geometry with the same elements.
void carry_component_selection(
    App_context&                                     context,
    const std::shared_ptr<erhe::scene::Mesh>&        mesh,
    std::size_t                                      primitive_index,
    const std::shared_ptr<erhe::geometry::Geometry>& from,
    const std::shared_ptr<erhe::geometry::Geometry>& to
);

// What the two primitives of a Fork_geometry_operation have in common.
enum class Fork_content : unsigned int
{
    other_elements = 0, // each Geometry keeps a component selection of its own
    same_elements  = 1  // a fork: the component selection stays through undo and redo
};

// Swaps a single mesh's primitive at one index between a "before" and "after"
// Mesh_primitive. Used by fork-on-edit: 'before' is the shared primitive, 'after'
// is the freshly forked primitive (a deep-copied Geometry referenced only by this
// mesh). The fork is a position-identical copy, so physics (the convex hull) is
// unchanged - the primitive is swapped without rebuilding Node_physics. Queued
// before the Move_mesh_vertices_operation inside the transform's Compound, so undo
// reverts the move first and then un-forks (re-shares) the geometry.
class Fork_geometry_operation : public Operation
{
public:
    class Parameters
    {
    public:
        std::shared_ptr<erhe::scene::Mesh> mesh{};
        std::size_t                        primitive_index{0};
        erhe::scene::Mesh_primitive        before{}; // shared primitive
        erhe::scene::Mesh_primitive        after{};  // forked primitive
        // Undo-history label. Empty keeps the default "Fork geometry"; the extrude
        // commit passes "Extrude" since this op is a generic primitive swap.
        std::string                        description{};
        Fork_content                       content{Fork_content::other_elements};
    };

    explicit Fork_geometry_operation(Parameters&& parameters);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void apply(App_context& context, const erhe::scene::Mesh_primitive& mesh_primitive);

    Parameters m_parameters;
};

}
