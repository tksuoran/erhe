#pragma once

#include <box3d/box3d.h>

namespace erhe::physics {

// Narrow-phase overlap testing for the trial-placement queries
// (IWorld::would_bodies_intersect / would_body_intersect_world), which ask
// whether a body WOULD penetrate something at a hypothetical transform without
// moving anything.
//
// Box3D offers no query that answers this (doc/erhe/box3d_physics.md "Overlap queries"),
// so get_separation() measures the pair itself. ICollision_shape::get_penetration_depth()
// reads the same separation.
//
// Everything here is in BODY-ORIGIN LOCAL space. Box3D bakes a shape's creation
// transform and scale into the shape at create time, so what b3Shape_Get*()
// hands back is already placed in its body's frame, and one transform between the two bodies covers every shape
// pair.

class Body_shape_geometry
{
public:
    enum class Kind : int {
        sphere,
        capsule,
        hull,
        mesh,
        unsupported // height fields and Box3D's baked compound shape; erhe creates neither
    };

    Kind              kind   {Kind::unsupported};
    b3Sphere          sphere {};
    b3Capsule         capsule{};
    const b3HullData* hull   {nullptr};
    b3Mesh            mesh   {};
};

[[nodiscard]] auto get_body_shape_geometry(b3ShapeId shape_id) -> Body_shape_geometry;

// Axis aligned bounds of the shape in its body's frame.
[[nodiscard]] auto get_local_aabb(const Body_shape_geometry& geometry) -> b3AABB;

// The signed separation of the two shapes: the negated penetration depth when they overlap, positive
// when they are apart, FLT_MAX for two meshes. b_to_a maps body B's frame into body A's frame. Against
// a mesh it is the deepest penetration through one of its triangles, from either side.
[[nodiscard]] auto get_separation(
    const Body_shape_geometry& geometry_a,
    const Body_shape_geometry& geometry_b,
    const b3Transform&         b_to_a
) -> float;

} // namespace erhe::physics
