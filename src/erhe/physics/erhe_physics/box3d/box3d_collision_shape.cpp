#include "erhe_physics/box3d/box3d_collision_shape.hpp"
#include "erhe_physics/box3d/box3d_overlap_query.hpp"
#include "erhe_physics/box3d/glm_conversions.hpp"
#include "erhe_physics/physics_log.hpp"

#include <fmt/format.h>

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::physics {

auto is_uniform_scale(const glm::vec3& scale) -> bool
{
    const float tolerance = 1e-4f;
    return (std::abs(scale.x - scale.y) <= tolerance) && (std::abs(scale.x - scale.z) <= tolerance);
}

auto uniform_scale_factor(const glm::vec3& scale) -> float
{
    return (scale.x + scale.y + scale.z) / 3.0f;
}

auto axis_rotation(const Axis axis) -> b3Quat
{
    // Generated hulls and capsules are built with +Y as the axis of revolution,
    // so the erhe Axis becomes a rotation of the shape's placement.
    switch (axis) {
        case Axis::X: return to_box3d(glm::angleAxis(-glm::half_pi<float>(), glm::vec3{0.0f, 0.0f, 1.0f}));
        case Axis::Z: return to_box3d(glm::angleAxis( glm::half_pi<float>(), glm::vec3{1.0f, 0.0f, 0.0f}));
        default:      return b3Quat_identity;
    }
}

auto compose_placement(
    const b3Transform& parent_transform,
    const glm::vec3&   parent_scale,
    const b3Transform& child_transform,
    const glm::vec3&   child_scale
) -> Composed_placement
{
    Composed_placement result{};
    const glm::vec3 scaled_child_origin = parent_scale * from_box3d(child_transform.p);
    result.transform.p = to_box3d(from_box3d(parent_transform.p) + (from_box3d(parent_transform.q) * scaled_child_origin));
    result.transform.q = b3MulQuat(parent_transform.q, child_transform.q);
    // Each child axis is stretched by the parent scale along its direction in the parent frame.
    const glm::quat child_rotation = from_box3d(child_transform.q);
    bool maps_axes_onto_axes = true;
    for (int axis = 0; axis < 3; ++axis) {
        glm::vec3 unit{0.0f};
        unit[axis] = 1.0f;
        const glm::vec3 rotated = child_rotation * unit;
        result.scale[axis] = glm::length(parent_scale * rotated) * child_scale[axis];
        const glm::vec3 abs_rotated = glm::abs(rotated);
        maps_axes_onto_axes = maps_axes_onto_axes && (std::max(abs_rotated.x, std::max(abs_rotated.y, abs_rotated.z)) >= (1.0f - 1e-5f));
    }
    result.is_exact = is_uniform_scale(parent_scale) || maps_axes_onto_axes;
    return result;
}

// -----------------------------------------------------------------------------
// Box3d_collision_shape
// -----------------------------------------------------------------------------

auto Box3d_collision_shape::compute_mass_data(float) const -> b3MassData
{
    b3MassData mass_data{};
    mass_data.mass    = 0.0f;
    mass_data.center  = b3Vec3_zero;
    mass_data.inertia = b3Matrix3{b3Vec3_zero, b3Vec3_zero, b3Vec3_zero};
    return mass_data;
}

auto Box3d_collision_shape::contains_mesh() const -> bool
{
    return false;
}

void Box3d_collision_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>&, const b3Transform&, const glm::vec3&) const
{
}

void Box3d_collision_shape::append_meshes(std::vector<b3Mesh>&, const glm::vec3&) const
{
}

void Box3d_collision_shape::calculate_local_inertia(const float mass, glm::mat4& inertia) const
{
    const b3MassData mass_data = compute_mass_data(1.0f);
    if (mass_data.mass <= 0.0f) {
        inertia = glm::mat4{0.0f};
        return;
    }
    // The inertia tensor is linear in density, so scaling it to the requested
    // mass is a single factor.
    inertia = inertia_from_box3d(mass_data.inertia) * (mass / mass_data.mass);
}

auto Box3d_collision_shape::is_convex() const -> bool
{
    return true;
}

auto Box3d_collision_shape::get_center_of_mass() const -> glm::vec3
{
    return from_box3d(compute_mass_data(1.0f).center);
}

auto Box3d_collision_shape::get_mass_properties() const -> Mass_properties
{
    const b3MassData mass_data = compute_mass_data(1.0f);
    return Mass_properties{
        .mass           = mass_data.mass,
        .inertia_tensor = inertia_from_box3d(mass_data.inertia)
    };
}

auto Box3d_collision_shape::describe() const -> std::string
{
    return "Box3d_collision_shape";
}

auto Box3d_collision_shape::get_shape_type() const -> Collision_shape_type
{
    return Collision_shape_type::e_empty;
}

// -----------------------------------------------------------------------------
// Shared hull attach
// -----------------------------------------------------------------------------

void attach_hull_to_body(
    Shape_attach_context& context,
    const b3HullData*     hull,
    const b3Transform&    local_transform,
    const glm::vec3&      scale,
    const char*           shape_description
)
{
    if (hull == nullptr) {
        log_physics->error(
            "box3d body '{}': {} shape has no valid hull and was not attached",
            context.debug_label, shape_description
        );
        return;
    }
    const b3ShapeId shape_id = b3CreateTransformedHullShape(
        context.body,
        context.shape_def,
        hull,
        local_transform,
        to_box3d(scale)
    );
    context.shape_ids->push_back(shape_id);
}

void append_hull_cast_proxy(
    std::vector<Box3d_cast_proxy>& proxies,
    const b3HullData*              hull,
    const b3Transform&             transform,
    const glm::vec3&               scale
)
{
    if (hull == nullptr) {
        return;
    }
    Box3d_cast_proxy& proxy = proxies.emplace_back();
    const b3Vec3* points = b3GetHullPoints(hull);
    proxy.count  = std::min(hull->vertexCount, static_cast<int>(proxy.points.size()));
    proxy.radius = 0.0f;
    proxy.hull           = hull;
    proxy.hull_transform = transform;
    proxy.hull_scale     = to_box3d(scale);
    for (int i = 0; i < proxy.count; ++i) {
        // Scale before rotation, as b3CreateTransformedHullShape() applies it.
        const b3Vec3 scaled = to_box3d(scale * from_box3d(points[i]));
        proxy.points[static_cast<std::size_t>(i)] = b3TransformPoint(transform, scaled);
    }
}

// -----------------------------------------------------------------------------
// Box3d_empty_shape
// -----------------------------------------------------------------------------

void Box3d_empty_shape::attach_to_body(Shape_attach_context&, const b3Transform&, const glm::vec3&) const
{
    // An empty shape contributes no geometry. Bodies created from it exist in
    // the world (so joints and transforms still work) but collide with nothing.
}

auto Box3d_empty_shape::describe() const -> std::string
{
    return "Box3d_empty_shape";
}

// -----------------------------------------------------------------------------
// Box3d_box_shape
// -----------------------------------------------------------------------------

Box3d_box_shape::Box3d_box_shape(const glm::vec3 half_extents)
    : m_half_extents{half_extents}
    , m_hull        {create_box_hull(half_extents)}
{
}

void Box3d_box_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    attach_hull_to_body(context, m_hull.get(), local_transform, scale, "box");
}

void Box3d_box_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    append_hull_cast_proxy(proxies, m_hull.get(), transform, scale);
}

auto Box3d_box_shape::compute_mass_data(const float density) const -> b3MassData
{
    if (!m_hull.is_valid()) {
        return Box3d_collision_shape::compute_mass_data(density);
    }
    return b3ComputeHullMass(m_hull.get(), density);
}

auto Box3d_box_shape::describe() const -> std::string
{
    return fmt::format("Box3d_box_shape(half_extents = {}, {}, {})", m_half_extents.x, m_half_extents.y, m_half_extents.z);
}

// -----------------------------------------------------------------------------
// Box3d_sphere_shape
// -----------------------------------------------------------------------------

Box3d_sphere_shape::Box3d_sphere_shape(const float radius)
    : m_radius{radius}
    , m_hull  {create_sphere_hull(radius)}
{
}

void Box3d_sphere_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    if (is_uniform_scale(scale)) {
        b3Sphere sphere{};
        sphere.center = local_transform.p;
        sphere.radius = m_radius * uniform_scale_factor(scale);

        const b3ShapeId shape_id = b3CreateSphereShape(context.body, context.shape_def, &sphere);
        context.shape_ids->push_back(shape_id);
        return;
    }

    // A non-uniformly scaled sphere is an ellipsoid, which Box3D cannot
    // represent, so it is promoted to the descriptor's tessellated hull.
    log_physics->debug(
        "box3d body '{}': sphere under non-uniform scale ({}, {}, {}) promoted to a convex hull",
        context.debug_label, scale.x, scale.y, scale.z
    );
    attach_hull_to_body(context, m_hull.get(), local_transform, scale, "scaled sphere");
}

void Box3d_sphere_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    if (!is_uniform_scale(scale)) {
        append_hull_cast_proxy(proxies, m_hull.get(), transform, scale);
        return;
    }
    Box3d_cast_proxy& proxy = proxies.emplace_back();
    proxy.points[0] = transform.p;
    proxy.count     = 1;
    proxy.radius    = m_radius * uniform_scale_factor(scale);
}

auto Box3d_sphere_shape::compute_mass_data(const float density) const -> b3MassData
{
    b3Sphere sphere{};
    sphere.center = b3Vec3_zero;
    sphere.radius = m_radius;
    return b3ComputeSphereMass(&sphere, density);
}

auto Box3d_sphere_shape::describe() const -> std::string
{
    return fmt::format("Box3d_sphere_shape(radius = {})", m_radius);
}

// -----------------------------------------------------------------------------
// Box3d_capsule_shape
// -----------------------------------------------------------------------------

Box3d_capsule_shape::Box3d_capsule_shape(const Axis axis, const float radius, const float length)
    : m_axis  {axis}
    , m_radius{radius}
    , m_length{length}
    , m_hull  {create_capsule_hull(radius, 0.5f * length)}
{
}

void Box3d_capsule_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    // The capsule is canonically built along +Y; the erhe Axis becomes part of
    // its placement.
    const b3Transform axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(local_transform, scale, axis_transform, glm::vec3{1.0f});

    if (is_uniform_scale(scale)) {
        const float      factor      = uniform_scale_factor(scale);
        const float      half_length = 0.5f * m_length * factor;
        // A capsule bakes its transform into the two cap centers, so any rigid
        // placement is represented exactly.
        const glm::quat  rotation    = from_box3d(placement.transform.q);
        const glm::vec3  origin      = from_box3d(placement.transform.p);
        const glm::vec3  axis_vector = rotation * glm::vec3{0.0f, half_length, 0.0f};

        b3Capsule capsule{};
        capsule.center1 = to_box3d(origin - axis_vector);
        capsule.center2 = to_box3d(origin + axis_vector);
        capsule.radius  = m_radius * factor;

        const b3ShapeId shape_id = b3CreateCapsuleShape(context.body, context.shape_def, &capsule);
        context.shape_ids->push_back(shape_id);
        return;
    }

    log_physics->debug(
        "box3d body '{}': capsule under non-uniform scale ({}, {}, {}) promoted to a convex hull",
        context.debug_label, scale.x, scale.y, scale.z
    );
    attach_hull_to_body(context, m_hull.get(), placement.transform, placement.scale, "scaled capsule");
}

void Box3d_capsule_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    const b3Transform        axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(transform, scale, axis_transform, glm::vec3{1.0f});
    if (!is_uniform_scale(scale)) {
        append_hull_cast_proxy(proxies, m_hull.get(), placement.transform, placement.scale);
        return;
    }
    const float     factor      = uniform_scale_factor(scale);
    const glm::vec3 axis_vector = from_box3d(placement.transform.q) * glm::vec3{0.0f, 0.5f * m_length * factor, 0.0f};
    const glm::vec3 origin      = from_box3d(placement.transform.p);
    Box3d_cast_proxy& proxy = proxies.emplace_back();
    proxy.points[0] = to_box3d(origin - axis_vector);
    proxy.points[1] = to_box3d(origin + axis_vector);
    proxy.count     = 2;
    proxy.radius    = m_radius * factor;
}

auto Box3d_capsule_shape::compute_mass_data(const float density) const -> b3MassData
{
    b3Capsule capsule{};
    capsule.center1 = b3Vec3{0.0f, -0.5f * m_length, 0.0f};
    capsule.center2 = b3Vec3{0.0f,  0.5f * m_length, 0.0f};
    capsule.radius  = m_radius;
    return b3ComputeCapsuleMass(&capsule, density);
}

auto Box3d_capsule_shape::describe() const -> std::string
{
    return fmt::format("Box3d_capsule_shape(radius = {}, length = {})", m_radius, m_length);
}

// -----------------------------------------------------------------------------
// Box3d_tapered_capsule_shape
// -----------------------------------------------------------------------------

Box3d_tapered_capsule_shape::Box3d_tapered_capsule_shape(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
)
    : m_axis         {axis}
    , m_bottom_radius{bottom_radius}
    , m_top_radius   {top_radius}
    , m_length       {length}
    , m_hull         {create_tapered_capsule_hull(bottom_radius, top_radius, 0.5f * length)}
{
}

void Box3d_tapered_capsule_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    const b3Transform axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(local_transform, scale, axis_transform, glm::vec3{1.0f});
    attach_hull_to_body(context, m_hull.get(), placement.transform, placement.scale, "tapered capsule");
}

void Box3d_tapered_capsule_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    const b3Transform        axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(transform, scale, axis_transform, glm::vec3{1.0f});
    append_hull_cast_proxy(proxies, m_hull.get(), placement.transform, placement.scale);
}

auto Box3d_tapered_capsule_shape::compute_mass_data(const float density) const -> b3MassData
{
    if (!m_hull.is_valid()) {
        return Box3d_collision_shape::compute_mass_data(density);
    }
    return b3ComputeHullMass(m_hull.get(), density);
}

auto Box3d_tapered_capsule_shape::describe() const -> std::string
{
    return fmt::format(
        "Box3d_tapered_capsule_shape(bottom_radius = {}, top_radius = {}, length = {})",
        m_bottom_radius, m_top_radius, m_length
    );
}

// -----------------------------------------------------------------------------
// Box3d_cylinder_shape
// -----------------------------------------------------------------------------

Box3d_cylinder_shape::Box3d_cylinder_shape(const Axis axis, const glm::vec3 half_extents)
    : m_axis        {axis}
    , m_half_extents{half_extents}
    , m_hull        {create_cylinder_hull(half_extents.y, half_extents.x)}
{
}

void Box3d_cylinder_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    const b3Transform axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(local_transform, scale, axis_transform, glm::vec3{1.0f});
    attach_hull_to_body(context, m_hull.get(), placement.transform, placement.scale, "cylinder");
}

void Box3d_cylinder_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    const b3Transform        axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(transform, scale, axis_transform, glm::vec3{1.0f});
    append_hull_cast_proxy(proxies, m_hull.get(), placement.transform, placement.scale);
}

auto Box3d_cylinder_shape::compute_mass_data(const float density) const -> b3MassData
{
    if (!m_hull.is_valid()) {
        return Box3d_collision_shape::compute_mass_data(density);
    }
    return b3ComputeHullMass(m_hull.get(), density);
}

auto Box3d_cylinder_shape::describe() const -> std::string
{
    return fmt::format("Box3d_cylinder_shape(half_height = {}, radius = {})", m_half_extents.x, m_half_extents.y);
}

// -----------------------------------------------------------------------------
// Box3d_tapered_cylinder_shape
// -----------------------------------------------------------------------------

Box3d_tapered_cylinder_shape::Box3d_tapered_cylinder_shape(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
)
    : m_axis         {axis}
    , m_bottom_radius{bottom_radius}
    , m_top_radius   {top_radius}
    , m_length       {length}
    , m_hull         {create_tapered_cylinder_hull(bottom_radius, top_radius, 0.5f * length)}
{
}

void Box3d_tapered_cylinder_shape::attach_to_body(
    Shape_attach_context& context,
    const b3Transform&    local_transform,
    const glm::vec3&      scale
) const
{
    const b3Transform axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(local_transform, scale, axis_transform, glm::vec3{1.0f});
    attach_hull_to_body(context, m_hull.get(), placement.transform, placement.scale, "tapered cylinder");
}

void Box3d_tapered_cylinder_shape::append_cast_proxies(std::vector<Box3d_cast_proxy>& proxies, const b3Transform& transform, const glm::vec3& scale) const
{
    const b3Transform        axis_transform{b3Vec3_zero, axis_rotation(m_axis)};
    const Composed_placement placement = compose_placement(transform, scale, axis_transform, glm::vec3{1.0f});
    append_hull_cast_proxy(proxies, m_hull.get(), placement.transform, placement.scale);
}

auto Box3d_tapered_cylinder_shape::compute_mass_data(const float density) const -> b3MassData
{
    if (!m_hull.is_valid()) {
        return Box3d_collision_shape::compute_mass_data(density);
    }
    return b3ComputeHullMass(m_hull.get(), density);
}

auto Box3d_tapered_cylinder_shape::describe() const -> std::string
{
    return fmt::format(
        "Box3d_tapered_cylinder_shape(bottom_radius = {}, top_radius = {}, length = {})",
        m_bottom_radius, m_top_radius, m_length
    );
}

// -----------------------------------------------------------------------------
// ICollision_shape factories for the primitive shapes
// -----------------------------------------------------------------------------

auto ICollision_shape::create_empty_shape() -> ICollision_shape*
{
    return new Box3d_empty_shape();
}

auto ICollision_shape::create_empty_shape_shared() -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_empty_shape>();
}

auto ICollision_shape::create_box_shape(const glm::vec3 half_extents) -> ICollision_shape*
{
    return new Box3d_box_shape(half_extents);
}

auto ICollision_shape::create_box_shape_shared(const glm::vec3 half_extents) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_box_shape>(half_extents);
}

auto ICollision_shape::create_capsule_shape(const Axis axis, const float radius, const float length) -> ICollision_shape*
{
    return new Box3d_capsule_shape(axis, radius, length);
}

auto ICollision_shape::create_capsule_shape_shared(
    const Axis  axis,
    const float radius,
    const float length
) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_capsule_shape>(axis, radius, length);
}

auto ICollision_shape::create_cylinder_shape(const Axis axis, const glm::vec3 half_extents) -> ICollision_shape*
{
    return new Box3d_cylinder_shape(axis, half_extents);
}

auto ICollision_shape::create_cylinder_shape_shared(
    const Axis      axis,
    const glm::vec3 half_extents
) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_cylinder_shape>(axis, half_extents);
}

auto ICollision_shape::create_sphere_shape(const float radius) -> ICollision_shape*
{
    return new Box3d_sphere_shape(radius);
}

auto ICollision_shape::create_sphere_shape_shared(const float radius) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_sphere_shape>(radius);
}

auto ICollision_shape::create_tapered_capsule_shape(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
) -> ICollision_shape*
{
    return new Box3d_tapered_capsule_shape(axis, bottom_radius, top_radius, length);
}

auto ICollision_shape::create_tapered_capsule_shape_shared(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_tapered_capsule_shape>(axis, bottom_radius, top_radius, length);
}

auto ICollision_shape::create_tapered_cylinder_shape(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
) -> ICollision_shape*
{
    return new Box3d_tapered_cylinder_shape(axis, bottom_radius, top_radius, length);
}

auto ICollision_shape::create_tapered_cylinder_shape_shared(
    const Axis  axis,
    const float bottom_radius,
    const float top_radius,
    const float length
) -> std::shared_ptr<ICollision_shape>
{
    return std::make_shared<Box3d_tapered_cylinder_shape>(axis, bottom_radius, top_radius, length);
}

namespace {

// The geometry of a shape in its node's frame, as a body of that shape would hold it.
class Placed_shape_geometry
{
public:
    explicit Placed_shape_geometry(const Box3d_collision_shape& shape)
    {
        std::vector<Box3d_cast_proxy> proxies;
        std::vector<b3Mesh>           meshes;
        shape.append_cast_proxies(proxies, b3Transform_identity, glm::vec3{1.0f});
        shape.append_meshes(meshes, glm::vec3{1.0f});
        pieces.reserve(proxies.size() + meshes.size());
        for (const Box3d_cast_proxy& proxy : proxies) {
            Body_shape_geometry& piece = pieces.emplace_back();
            if (proxy.hull != nullptr) {
                const Box3d_hull& hull = m_hulls.emplace_back(b3CloneAndTransformHull(proxy.hull, proxy.hull_transform, proxy.hull_scale));
                piece.kind = hull.is_valid() ? Body_shape_geometry::Kind::hull : Body_shape_geometry::Kind::unsupported;
                piece.hull = hull.get();
            } else if (proxy.count == 1) {
                piece.kind   = Body_shape_geometry::Kind::sphere;
                piece.sphere = b3Sphere{.center = proxy.points[0], .radius = proxy.radius};
            } else {
                piece.kind    = Body_shape_geometry::Kind::capsule;
                piece.capsule = b3Capsule{.center1 = proxy.points[0], .center2 = proxy.points[1], .radius = proxy.radius};
            }
        }
        for (const b3Mesh& mesh : meshes) {
            Body_shape_geometry& piece = pieces.emplace_back();
            piece.kind = Body_shape_geometry::Kind::mesh;
            piece.mesh = mesh;
        }
    }

    std::vector<Body_shape_geometry> pieces;

private:
    std::vector<Box3d_hull> m_hulls;
};

} // anonymous namespace

auto ICollision_shape::get_penetration_depth(
    const ICollision_shape& shape_a, const Transform& transform_a,
    const ICollision_shape& shape_b, const Transform& transform_b
) -> std::optional<float>
{
    const Box3d_collision_shape& box3d_a = static_cast<const Box3d_collision_shape&>(shape_a);
    const Box3d_collision_shape& box3d_b = static_cast<const Box3d_collision_shape&>(shape_b);
    if (box3d_a.contains_mesh() && box3d_b.contains_mesh()) {
        return std::nullopt;
    }
    const Placed_shape_geometry geometry_a{box3d_a};
    const Placed_shape_geometry geometry_b{box3d_b};
    const b3Transform           b_to_a = b3InvMulTransforms(to_box3d(transform_a), to_box3d(transform_b));
    float depth = 0.0f;
    for (const Body_shape_geometry& piece_a : geometry_a.pieces) {
        for (const Body_shape_geometry& piece_b : geometry_b.pieces) {
            depth = std::max(depth, -get_separation(piece_a, piece_b, b_to_a));
        }
    }
    return depth;
}

} // namespace erhe::physics
