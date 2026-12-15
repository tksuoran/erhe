#include "erhe_physics/box3d/box3d_overlap_query.hpp"

#include <box3d/collision.h>

#include <algorithm>
#include <cfloat>
#include <span>
#include <vector>

namespace erhe::physics {

namespace {

// An edge of a core. A hull edge is the support of the hull exactly for the directions between its two face normals.
class Core_edge
{
public:
    b3Vec3 point;
    b3Vec3 direction;
    b3Vec3 normal_1{};
    b3Vec3 normal_2{};
    bool   is_hull_edge{false};
};

// The convex set a shape is after its radius is taken off: a point, a segment, a triangle or a hull.
class Convex_core
{
public:
    void clear()
    {
        points.clear();
        planes.clear();
        edges.clear();
        radius = 0.0f;
    }

    std::vector<b3Vec3>    points;
    std::vector<b3Plane>   planes;
    std::vector<Core_edge> edges;
    float                  radius{0.0f};
};

void set_triangle_core(Convex_core& core, const b3Vec3& a, const b3Vec3& b, const b3Vec3& c)
{
    core.clear();
    core.points.insert(core.points.end(), {a, b, c});
    const b3Vec3 normal = b3Normalize(b3Cross(b3Sub(b, a), b3Sub(c, a)));
    const float  offset = b3Dot(normal, a);
    core.planes.push_back(b3Plane{.normal = normal,        .offset =  offset});
    core.planes.push_back(b3Plane{.normal = b3Neg(normal), .offset = -offset});
    core.edges.push_back(Core_edge{.point = a, .direction = b3Normalize(b3Sub(b, a))});
    core.edges.push_back(Core_edge{.point = b, .direction = b3Normalize(b3Sub(c, b))});
    core.edges.push_back(Core_edge{.point = c, .direction = b3Normalize(b3Sub(a, c))});
}

// The core of a sphere, capsule or hull, placed by the transform; empty for any other kind.
void set_convex_core(Convex_core& core, const Body_shape_geometry& geometry, const b3Transform& transform)
{
    core.clear();
    switch (geometry.kind) {
        case Body_shape_geometry::Kind::sphere: {
            core.points.push_back(b3TransformPoint(transform, geometry.sphere.center));
            core.radius = geometry.sphere.radius;
            break;
        }
        case Body_shape_geometry::Kind::capsule: {
            const b3Vec3 a = b3TransformPoint(transform, geometry.capsule.center1);
            const b3Vec3 b = b3TransformPoint(transform, geometry.capsule.center2);
            core.points.push_back(a);
            core.points.push_back(b);
            core.edges.push_back(Core_edge{.point = a, .direction = b3Normalize(b3Sub(b, a))});
            core.radius = geometry.capsule.radius;
            break;
        }
        case Body_shape_geometry::Kind::hull: {
            const b3HullData&      hull       = *geometry.hull;
            const b3Vec3*          points     = b3GetHullPoints(&hull);
            const b3Plane*         planes     = b3GetHullPlanes(&hull);
            const b3HullHalfEdge*  half_edges = b3GetHullEdges(&hull);
            for (int i = 0; i < hull.vertexCount; ++i) {
                core.points.push_back(b3TransformPoint(transform, points[i]));
            }
            for (int i = 0; i < hull.faceCount; ++i) {
                const b3Vec3 normal = b3RotateVector(transform.q, planes[i].normal);
                core.planes.push_back(b3Plane{.normal = normal, .offset = planes[i].offset + b3Dot(normal, transform.p)});
            }
            // The two half edges of an edge are adjacent.
            for (int i = 0; (i + 1) < hull.edgeCount; i += 2) {
                const b3HullHalfEdge& edge = half_edges[i];
                const b3HullHalfEdge& twin = half_edges[i + 1];
                const b3Vec3&         a    = core.points[edge.origin];
                const b3Vec3&         b    = core.points[twin.origin];
                core.edges.push_back(
                    Core_edge{
                        .point        = a,
                        .direction    = b3Normalize(b3Sub(b, a)),
                        .normal_1     = core.planes[edge.face].normal,
                        .normal_2     = core.planes[twin.face].normal,
                        .is_hull_edge = true
                    }
                );
            }
            break;
        }
        default: {
            break;
        }
    }
}

[[nodiscard]] auto get_min_projection(const std::span<const b3Vec3> points, const b3Vec3& axis) -> float
{
    float result = FLT_MAX;
    for (const b3Vec3& point : points) {
        result = std::min(result, b3Dot(axis, point));
    }
    return result;
}

[[nodiscard]] auto get_max_plane_separation(const Convex_core& planes_of, const Convex_core& points_of) -> float
{
    float result = -FLT_MAX;
    for (const b3Plane& plane : planes_of.planes) {
        result = std::max(result, get_min_projection(points_of.points, plane.normal) - plane.offset);
    }
    return result;
}

// Whether the edge is the support of its core in the direction of the axis, which is perpendicular to the edge.
[[nodiscard]] auto is_support(const Core_edge& edge, const b3Vec3& axis) -> bool
{
    // Between the normals: the axis is on the second normal's side of the first one, and the other way round.
    const b3Vec3 side_1 = b3Cross(edge.normal_1, edge.direction);
    const b3Vec3 side_2 = b3Cross(edge.normal_2, edge.direction);
    const float  span_1 = b3Dot(side_1, edge.normal_2);
    const float  span_2 = b3Dot(side_2, edge.normal_1);
    return ((b3Dot(side_1, axis) * span_1) >= 0.0f) && ((b3Dot(side_2, axis) * span_2) >= 0.0f);
}

// Separation along one axis that points from A to B, or -FLT_MAX when a hull edge is not the support along it.
[[nodiscard]] auto get_edge_separation(
    const Convex_core& a, const Core_edge& edge_a,
    const Convex_core& b, const Core_edge& edge_b,
    const b3Vec3&      axis
) -> float
{
    const b3Vec3 opposite = b3Neg(axis);
    if ((edge_a.is_hull_edge && !is_support(edge_a, axis)) || (edge_b.is_hull_edge && !is_support(edge_b, opposite))) {
        return -FLT_MAX;
    }
    const float max_a = edge_a.is_hull_edge ? b3Dot(axis, edge_a.point) : -get_min_projection(a.points, opposite);
    const float min_b = edge_b.is_hull_edge ? b3Dot(axis, edge_b.point) :  get_min_projection(b.points, axis);
    return min_b - max_a;
}

// Separating axis theorem on the cores without their radii: the negated penetration depth when they overlap.
[[nodiscard]] auto get_core_axis_separation(const Convex_core& a, const Convex_core& b) -> float
{
    constexpr float parallel_edges = 1.0e-3f; // sine of the angle below which two edges give no axis of their own

    float result = std::max(get_max_plane_separation(a, b), get_max_plane_separation(b, a));
    if (result > 0.0f) {
        return result;
    }
    for (const Core_edge& edge_a : a.edges) {
        for (const Core_edge& edge_b : b.edges) {
            const b3Vec3 cross  = b3Cross(edge_a.direction, edge_b.direction);
            const float  length = b3Length(cross);
            if (length < parallel_edges) {
                continue;
            }
            const b3Vec3 axis = b3MulSV(1.0f / length, cross);
            result = std::max(result, get_edge_separation(a, edge_a, b, edge_b, axis));
            result = std::max(result, get_edge_separation(a, edge_a, b, edge_b, b3Neg(axis)));
        }
    }
    return (result == -FLT_MAX) ? 0.0f : result; // no axis: two points or parallel segments that meet
}

[[nodiscard]] auto get_core_separation(const Convex_core& a, const Convex_core& b) -> float
{
    if (a.points.empty() || b.points.empty()) {
        return FLT_MAX;
    }
    const float radius = a.radius + b.radius;
    if (radius > 0.0f) {
        // Cores that are apart are separated by their distance, which no face or edge axis need have.
        const b3DistanceInput input{
            .proxyA    = b3ShapeProxy{.points = a.points.data(), .count = static_cast<int>(a.points.size()), .radius = 0.0f},
            .proxyB    = b3ShapeProxy{.points = b.points.data(), .count = static_cast<int>(b.points.size()), .radius = 0.0f},
            .transform = b3Transform_identity,
            .useRadii  = false
        };
        b3SimplexCache cache    = {};
        const float    distance = b3ShapeDistance(&input, &cache, nullptr, 0).distance;
        if (distance > 1.0e-5f) {
            return distance - radius;
        }
    }
    return get_core_axis_separation(a, b) - radius;
}

class Mesh_query_context
{
public:
    const Convex_core& convex;
    Convex_core&       triangle;
    float              min_separation{FLT_MAX};
};

auto mesh_triangle_callback(const b3Vec3 a, const b3Vec3 b, const b3Vec3 c, const int triangle_index, void* context) -> bool
{
    static_cast<void>(triangle_index);
    Mesh_query_context& query = *static_cast<Mesh_query_context*>(context);
    set_triangle_core(query.triangle, a, b, c);
    query.min_separation = std::min(query.min_separation, get_core_separation(query.triangle, query.convex));
    return true;
}

static thread_local Convex_core t_core_a;
static thread_local Convex_core t_core_b;

[[nodiscard]] auto get_mesh_separation(
    const Body_shape_geometry& mesh_geometry,
    const Body_shape_geometry& convex_geometry,
    const b3Transform&         convex_to_mesh
) -> float
{
    set_convex_core(t_core_b, convex_geometry, convex_to_mesh);
    Mesh_query_context context{.convex = t_core_b, .triangle = t_core_a};
    const b3AABB bounds = b3AABB_Transform(convex_to_mesh, get_local_aabb(convex_geometry));
    b3QueryMesh(&mesh_geometry.mesh, bounds, mesh_triangle_callback, &context);
    return context.min_separation;
}

} // anonymous namespace

auto get_body_shape_geometry(const b3ShapeId shape_id) -> Body_shape_geometry
{
    Body_shape_geometry geometry;
    switch (b3Shape_GetType(shape_id)) {
        case b3_sphereShape: {
            geometry.kind   = Body_shape_geometry::Kind::sphere;
            geometry.sphere = b3Shape_GetSphere(shape_id);
            break;
        }
        case b3_capsuleShape: {
            geometry.kind    = Body_shape_geometry::Kind::capsule;
            geometry.capsule = b3Shape_GetCapsule(shape_id);
            break;
        }
        case b3_hullShape: {
            geometry.kind = Body_shape_geometry::Kind::hull;
            geometry.hull = b3Shape_GetHull(shape_id);
            break;
        }
        case b3_meshShape: {
            geometry.kind = Body_shape_geometry::Kind::mesh;
            geometry.mesh = b3Shape_GetMesh(shape_id);
            break;
        }
        default: {
            break;
        }
    }
    return geometry;
}

auto get_local_aabb(const Body_shape_geometry& geometry) -> b3AABB
{
    switch (geometry.kind) {
        case Body_shape_geometry::Kind::sphere: {
            const b3Vec3 radius{geometry.sphere.radius, geometry.sphere.radius, geometry.sphere.radius};
            return b3AABB{b3Sub(geometry.sphere.center, radius), b3Add(geometry.sphere.center, radius)};
        }
        case Body_shape_geometry::Kind::capsule: {
            const b3Vec3 radius{geometry.capsule.radius, geometry.capsule.radius, geometry.capsule.radius};
            const b3Vec3 lower = b3Min(geometry.capsule.center1, geometry.capsule.center2);
            const b3Vec3 upper = b3Max(geometry.capsule.center1, geometry.capsule.center2);
            return b3AABB{b3Sub(lower, radius), b3Add(upper, radius)};
        }
        case Body_shape_geometry::Kind::hull: {
            return geometry.hull->aabb;
        }
        case Body_shape_geometry::Kind::mesh: {
            // The mesh AABB is stored unscaled; the shape's scale may mirror, so
            // take the componentwise min / max after scaling rather than
            // assuming the bounds stay ordered.
            const b3AABB aabb         = geometry.mesh.data->bounds;
            const b3Vec3 scaled_lower = b3Mul(geometry.mesh.scale, aabb.lowerBound);
            const b3Vec3 scaled_upper = b3Mul(geometry.mesh.scale, aabb.upperBound);
            return b3AABB{b3Min(scaled_lower, scaled_upper), b3Max(scaled_lower, scaled_upper)};
        }
        default: {
            return b3AABB{b3Vec3_zero, b3Vec3_zero};
        }
    }
}

auto get_separation(
    const Body_shape_geometry& geometry_a,
    const Body_shape_geometry& geometry_b,
    const b3Transform&         b_to_a
) -> float
{
    const bool a_is_mesh = (geometry_a.kind == Body_shape_geometry::Kind::mesh);
    const bool b_is_mesh = (geometry_b.kind == Body_shape_geometry::Kind::mesh);
    if (a_is_mesh && b_is_mesh) {
        return FLT_MAX; // Box3D never collides two meshes either (both are static geometry)
    }
    if (a_is_mesh) {
        return get_mesh_separation(geometry_a, geometry_b, b_to_a);
    }
    if (b_is_mesh) {
        return get_mesh_separation(geometry_b, geometry_a, b3InvertTransform(b_to_a));
    }
    set_convex_core(t_core_a, geometry_a, b3Transform_identity);
    set_convex_core(t_core_b, geometry_b, b_to_a);
    return get_core_separation(t_core_a, t_core_b);
}

} // namespace erhe::physics
