#include "erhe_physics/box3d/box3d_character.hpp"
#include "erhe_physics/box3d/box3d_rigid_body.hpp"
#include "erhe_physics/box3d/box3d_world.hpp"
#include "erhe_physics/box3d/glm_conversions.hpp"
#include "erhe_physics/character_push.hpp"
#include "erhe_physics/physics_log.hpp"
#include "erhe_verify/verify.hpp"

#include <box3d/constants.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace erhe::physics {

namespace {

// Shapes within this distance of the capsule are contacts: they support it and the plane solver keeps out of them.
constexpr float c_contact_margin         = 0.02f;
constexpr int   c_max_slide_iterations   = 5;
// A solved move shorter than this is not made, so a character at rest stays bit-equal.
constexpr float c_min_move               = 1.0e-5f;
constexpr float c_min_step_forward       = 0.02f;
constexpr float c_step_forward_test      = 0.15f;
constexpr float c_min_step_height        = 0.01f;
// Contacts with a normal at most 85 degrees from up contribute to the ground normal and velocity.
constexpr float c_min_ground_normal_y    = 0.08f;
// A contact normal within 0.8 degrees of its face's normal is a face contact; nearer an edge or vertex otherwise.
constexpr float c_face_cos               = 0.9999f;
// Distance within which a contact point lies on a plane, an edge or a vertex: well above the float rounding of the
// closest points (1e-5 m at tens of meters), far below any real step.
constexpr float c_feature_tolerance      = 1.0e-3f;
// The most corners of a hull face judged by lies_on_face(); erhe's hulls have far fewer.
constexpr int   c_max_face_corners       = 32;
// The set velocity's part along the ground normal up to which the character keeps to the floor: above the rounding
// of a velocity composed along the ground (1e-6 of its length), far below any jump.
constexpr float c_stick_normal_speed     = 1.0e-3f;
// A stair walk's climb may exceed max_climb by the precision of a contact point (float rounding at tens of meters).
constexpr float c_climb_tolerance        = 1.0e-3f;
// The probe of the steep-contacts support test, as JPH::CharacterVirtual's: a unit move down for a unit time, held
// to less than 0.6 of a step's worth.
constexpr float c_support_probe          = 100.0f;

[[nodiscard]] auto horizontal(const glm::vec3& v) -> glm::vec3
{
    return glm::vec3{v.x, 0.0f, v.z};
}

} // anonymous namespace

Box3d_character::Box3d_character(Box3d_world& world, const Character_create_info& create_info)
    : m_world           {world}
    , m_collision_filter{create_info.collision_filter}
    , m_filter_index    {world.get_filter_table().recompile(create_info.collision_filter)}
    , m_radius          {create_info.radius}
    , m_cos_max_slope   {std::cos(create_info.max_slope_angle)}
    , m_max_climb       {create_info.max_climb}
    , m_mass            {create_info.mass}
    , m_max_push_force  {create_info.max_push_force}
    , m_capsule         {
        b3Vec3{0.0f, create_info.radius, 0.0f},
        b3Vec3{0.0f, create_info.height - create_info.radius, 0.0f},
        create_info.radius
    }
    , m_probe_capsule   {m_capsule.center1, m_capsule.center2, create_info.radius + c_contact_margin}
{
    ERHE_VERIFY(create_info.radius > 0.0f);
    ERHE_VERIFY(create_info.height > 2.0f * create_info.radius);
    m_floor_query_filter.collision_filter = create_info.collision_filter;
    m_floor_query_filter.characters       = Query_characters::ignore;
    m_bodies = std::make_unique<Character_bodies>(world, *this, create_info);
    set_position(create_info.position);
}

Box3d_character::~Box3d_character() noexcept = default;

void Box3d_character::set_linear_velocity(const glm::vec3& velocity)
{
    m_velocity = velocity;
}

auto Box3d_character::get_linear_velocity() const -> glm::vec3
{
    return m_velocity;
}

auto Box3d_character::get_achieved_velocity() const -> glm::vec3
{
    return m_achieved_velocity;
}

void Box3d_character::set_collision_filter(const std::shared_ptr<Collision_filter>& filter)
{
    m_collision_filter = filter;
    m_filter_index     = m_world.get_filter_table().recompile(filter);
    m_floor_query_filter.collision_filter = filter;
}

auto Box3d_character::get_position() const -> glm::vec3
{
    return m_position;
}

void Box3d_character::set_position(const glm::vec3& position)
{
    m_position          = position;
    m_achieved_velocity = glm::vec3{0.0f};
    refresh(Velocity_check::skip);
    m_bodies->place(m_position);
}

auto Box3d_character::get_ground_state() const -> Character_ground_state
{
    return m_ground_state;
}

auto Box3d_character::is_supported() const -> bool
{
    return (m_ground_state == Character_ground_state::on_ground) || (m_ground_state == Character_ground_state::on_steep_ground);
}

auto Box3d_character::get_ground_normal() const -> glm::vec3
{
    return m_ground_normal;
}

auto Box3d_character::get_ground_velocity() const -> glm::vec3
{
    return m_ground_velocity;
}

auto Box3d_character::get_ground_body() const -> IRigid_body*
{
    // The ground body may have left the world (disabled) or been destroyed since the last update.
    if (!b3Body_IsValid(m_ground_body_id) || !b3Body_IsEnabled(m_ground_body_id)) {
        return nullptr;
    }
    return static_cast<Box3d_rigid_body*>(b3Body_GetUserData(m_ground_body_id));
}

auto Box3d_character::plane_result_callback(const b3ShapeId shape_id, const b3PlaneResult* planes, const int plane_count, void* context) -> bool
{
    Box3d_character* const character = static_cast<Box3d_character*>(context);
    if (character->m_world.get_query_body(shape_id, character->m_filter_index, nullptr, Query_characters::ignore) == nullptr) {
        return true; // skip this shape, keep gathering
    }
    for (int i = 0; i < plane_count; ++i) {
        const b3PlaneResult& plane = planes[i];
        Contact contact;
        contact.normal     = from_box3d(plane.plane.normal);
        contact.point      = from_box3d(plane.point);
        // The probe capsule's plane offset is its penetration; the margin converts it to the capsule's separation.
        contact.separation = c_contact_margin - plane.plane.offset;
        contact.shape_id   = shape_id;
        character->describe_contact(contact, plane);
        if (character->m_contact_count < c_max_contacts) {
            character->m_contacts[static_cast<std::size_t>(character->m_contact_count++)] = contact;
            continue;
        }
        if (!character->m_contact_overflow_logged) {
            log_physics->warn("box3d character: more than {} contacts; the shallowest ones are ignored", c_max_contacts);
            character->m_contact_overflow_logged = true;
        }
        // Full: a deeper contact replaces the shallowest one, since the mover cast does not see touching shapes.
        int shallowest_index = 0;
        for (int j = 1; j < c_max_contacts; ++j) {
            if (character->m_contacts[static_cast<std::size_t>(j)].separation > character->m_contacts[static_cast<std::size_t>(shallowest_index)].separation) {
                shallowest_index = j;
            }
        }
        if (contact.separation < character->m_contacts[static_cast<std::size_t>(shallowest_index)].separation) {
            character->m_contacts[static_cast<std::size_t>(shallowest_index)] = contact;
        }
    }
    return true;
}

auto Box3d_character::mover_filter_callback(const b3ShapeId shape_id, void* context) -> bool
{
    const Box3d_character* const character = static_cast<const Box3d_character*>(context);
    return character->m_world.get_query_body(shape_id, character->m_filter_index, nullptr, Query_characters::ignore) != nullptr;
}

void Box3d_character::describe_contact(Contact& contact, const b3PlaneResult& plane) const
{
    // Box3D gives one plane per touched triangle or shape, with the normal of its closest feature (b3ShapeDistance()).
    contact.surface_normal = contact.normal;
    contact.feature        = Contact_feature::face;
    contact.triangle_index = plane.triangleIndex;
    contact.face_index     = -1;
    const b3ShapeType type = b3Shape_GetType(contact.shape_id);
    if ((type == b3_meshShape) || (type == b3_hullShape)) {
        const b3WorldTransform transform   = b3Body_GetTransform(b3Shape_GetBody(contact.shape_id));
        const glm::quat        rotation    = from_box3d(transform.q);
        const glm::vec3        local_point = glm::inverse(rotation) * ((m_position + contact.point) - from_box3d(transform.p));
        if (type == b3_meshShape) {
            const b3Mesh         mesh     = b3Shape_GetMesh(contact.shape_id);
            const b3MeshTriangle triangle = b3GetMeshTriangles(mesh.data)[plane.triangleIndex];
            const b3Vec3*        vertices = b3GetMeshVertices(mesh.data);
            const glm::vec3      scale    = from_box3d(mesh.scale);
            const bool           mirrored = ((scale.x * scale.y * scale.z) < 0.0f);
            const glm::vec3      v1       = scale * from_box3d(vertices[triangle.index1]);
            const glm::vec3      v2       = scale * from_box3d(vertices[mirrored ? triangle.index3 : triangle.index2]);
            const glm::vec3      v3       = scale * from_box3d(vertices[mirrored ? triangle.index2 : triangle.index3]);
            contact.surface_normal = rotation * glm::normalize(glm::cross(v2 - v1, v3 - v1));
            if (glm::dot(contact.normal, contact.surface_normal) < c_face_cos) {
                contact.feature = Contact_feature::edge;
            }
        } else {
            const b3HullData* hull       = b3Shape_GetHull(contact.shape_id);
            const b3Plane*    hull_planes = b3GetHullPlanes(hull);
            float             best_dot   = -2.0f;
            for (int face = 0; face < hull->faceCount; ++face) {
                const b3Plane& hull_plane = hull_planes[face];
                if (std::abs(glm::dot(from_box3d(hull_plane.normal), local_point) - hull_plane.offset) > c_feature_tolerance) {
                    continue;
                }
                const glm::vec3 face_normal = rotation * from_box3d(hull_plane.normal);
                const float     dot         = glm::dot(face_normal, contact.normal);
                if (dot > best_dot) {
                    best_dot               = dot;
                    contact.surface_normal = face_normal;
                    contact.face_index     = face;
                }
            }
            if (best_dot < c_face_cos) {
                // At an edge or a vertex of the hull: a real convex feature, whose normal is the contact's own.
                contact.feature        = Contact_feature::edge;
                contact.surface_normal = contact.normal;
                contact.face_index     = -1;
            }
        }
    }
    // As JPH::CharacterVirtual: a convex edge's contact normal judges the slope when it points more up than the face's.
    contact.ground_normal = (contact.normal.y > contact.surface_normal.y) ? contact.normal : contact.surface_normal;
}

auto Box3d_character::lies_on_face(const Contact& face, const glm::vec3& point) const -> bool
{
    // On the face's plane and within its polygon, its boundary included (within c_feature_tolerance).
    const b3ShapeType type = b3Shape_GetType(face.shape_id);
    if ((type != b3_meshShape) && (type != b3_hullShape)) {
        return false;
    }
    const b3WorldTransform transform   = b3Body_GetTransform(b3Shape_GetBody(face.shape_id));
    const glm::vec3        local_point = glm::inverse(from_box3d(transform.q)) * ((m_position + point) - from_box3d(transform.p));
    // The polygon's corners counterclockwise about its outward normal.
    std::array<glm::vec3, c_max_face_corners> corners{};
    int corner_count = 0;
    if (type == b3_meshShape) {
        const b3Mesh         mesh     = b3Shape_GetMesh(face.shape_id);
        const b3MeshTriangle triangle = b3GetMeshTriangles(mesh.data)[face.triangle_index];
        const b3Vec3*        vertices = b3GetMeshVertices(mesh.data);
        const glm::vec3      scale    = from_box3d(mesh.scale);
        const bool           mirrored = ((scale.x * scale.y * scale.z) < 0.0f);
        corners[0]   = scale * from_box3d(vertices[triangle.index1]);
        corners[1]   = scale * from_box3d(vertices[mirrored ? triangle.index3 : triangle.index2]);
        corners[2]   = scale * from_box3d(vertices[mirrored ? triangle.index2 : triangle.index3]);
        corner_count = 3;
    } else {
        if (face.face_index < 0) {
            return false;
        }
        const b3HullData*     hull   = b3Shape_GetHull(face.shape_id);
        const b3HullHalfEdge* edges  = b3GetHullEdges(hull);
        const b3Vec3*         points = b3GetHullPoints(hull);
        const int             first  = b3GetHullFaces(hull)[face.face_index].edge;
        int                   edge   = first;
        do {
            if (corner_count == c_max_face_corners) {
                return false; // a face with more corners than any erhe hull makes: not judged, the contact stays
            }
            corners[static_cast<std::size_t>(corner_count++)] = from_box3d(points[edges[edge].origin]);
            edge = edges[edge].next;
        } while (edge != first);
    }
    const glm::vec3 normal = glm::normalize(glm::cross(corners[1] - corners[0], corners[2] - corners[0]));
    if (std::abs(glm::dot(local_point - corners[0], normal)) > c_feature_tolerance) {
        return false;
    }
    for (int k = 0; k < corner_count; ++k) {
        const glm::vec3 a      = corners[static_cast<std::size_t>(k)];
        const glm::vec3 b      = corners[static_cast<std::size_t>((k + 1) % corner_count)];
        const glm::vec3 inward = glm::normalize(glm::cross(normal, b - a));
        if (glm::dot(local_point - a, inward) < -c_feature_tolerance) {
            return false;
        }
    }
    return true;
}

void Box3d_character::drop_internal_edges()
{
    // An edge or vertex contact on a face contact's face, its boundary included - the shared edge of two triangles of
    // a mesh, the seam of two pieces whose faces meet, a piece's edge on another's coplanar face - is no feature of
    // the surface. Dropping it leaves the faces, as JPH::CharacterVirtual's enhanced internal edge removal does.
    std::array<bool, c_max_contacts> dropped{};
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if (contact.feature != Contact_feature::edge) {
            continue;
        }
        bool drop = false;
        for (int j = 0; (j < m_contact_count) && !drop; ++j) {
            const Contact& face = m_contacts[static_cast<std::size_t>(j)];
            if ((j != i) && (face.feature == Contact_feature::face) && lies_on_face(face, contact.point)) {
                drop = true;
            }
        }
        dropped[static_cast<std::size_t>(i)] = drop;
    }
    int kept_count = 0;
    for (int i = 0; i < m_contact_count; ++i) {
        if (!dropped[static_cast<std::size_t>(i)]) {
            m_contacts[static_cast<std::size_t>(kept_count++)] = m_contacts[static_cast<std::size_t>(i)];
        }
    }
    m_contact_count = kept_count;
}

void Box3d_character::collect_contacts()
{
    m_contact_count = 0;
    b3World_CollideMover(
        m_world.get_box3d_world(),
        to_box3d(m_position),
        &m_probe_capsule,
        Box3d_world::get_query_filter(),
        &Box3d_character::plane_result_callback,
        this
    );
    drop_internal_edges();

    // b3SolvePlanes() allows B3_LINEAR_SLOP of penetration; adding it to the offset keeps the capsule out of the shape.
    const float slop = B3_LINEAR_SLOP;
    m_plane_count = 0;
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        // Ground too steep to walk on also gets a vertical plane, so walking into it does not climb it. It comes
        // first: the solver then takes the move toward the slope before the slope's own plane can turn it upward
        // (JPH::CharacterVirtual::SolveConstraints() cancels it first too).
        const float horizontal_length = glm::length(horizontal(contact.normal));
        if ((contact.ground_normal.y > 0.0f) && (contact.ground_normal.y < m_cos_max_slope) && (horizontal_length > 0.0f)) {
            const glm::vec3 wall_normal = horizontal(contact.normal) / horizontal_length;
            const float     approach    = (contact.separation > 0.0f) ? (contact.separation / horizontal_length) : 0.0f;
            m_planes[static_cast<std::size_t>(m_plane_count++)] = b3CollisionPlane{
                .plane        = b3Plane{to_box3d(wall_normal), slop - approach},
                .pushLimit    = FLT_MAX,
                .push         = 0.0f,
                .clipVelocity = true
            };
        }
        m_planes[static_cast<std::size_t>(m_plane_count++)] = b3CollisionPlane{
            .plane        = b3Plane{to_box3d(contact.normal), slop - contact.separation},
            .pushLimit    = FLT_MAX,
            .push         = 0.0f,
            .clipVelocity = true
        };
    }
}

auto Box3d_character::cancel_velocity_towards_steep_slopes(const glm::vec3& velocity) const -> glm::vec3
{
    // JPH::CharacterVirtual::CancelVelocityTowardsSteepSlopes(): off walkable ground and not in the air, the part of
    // the velocity that walks into ground too steep to walk on is removed.
    if ((m_ground_state == Character_ground_state::on_ground) || (m_ground_state == Character_ground_state::in_air)) {
        return velocity;
    }
    glm::vec3 result = velocity;
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if (contact.ground_normal.y >= m_cos_max_slope) {
            continue;
        }
        const glm::vec3 normal         = horizontal(contact.normal);
        const float     length_squared = glm::dot(normal, normal);
        const float     dot            = glm::dot(normal, result);
        if ((length_squared > 1.0e-12f) && (dot < 0.0f)) {
            result -= (dot / length_squared) * normal;
        }
    }
    return result;
}

auto Box3d_character::solve(const glm::vec3& target_delta) -> glm::vec3
{
    const b3PlaneSolverResult result = b3SolvePlanes(to_box3d(target_delta), m_planes.data(), m_plane_count);
    return from_box3d(result.delta);
}

auto Box3d_character::cast(const glm::vec3& translation) -> float
{
    return b3World_CastMover(
        m_world.get_box3d_world(),
        to_box3d(m_position),
        &m_capsule,
        to_box3d(translation),
        Box3d_world::get_query_filter(),
        &Box3d_character::mover_filter_callback,
        this
    );
}

void Box3d_character::slide(const glm::vec3& displacement)
{
    // Box3D's mover loop: gather planes, solve the remaining move against them, cast the solved move, repeat.
    const glm::vec3 target = m_position + displacement;
    for (int iteration = 0; iteration < c_max_slide_iterations; ++iteration) {
        collect_contacts();
        const glm::vec3 delta = solve(target - m_position);
        if (glm::dot(delta, delta) < (c_min_move * c_min_move)) {
            return;
        }
        m_position += cast(delta) * delta;
    }
    collect_contacts();
}

void Box3d_character::classify(const Velocity_check velocity_check)
{
    // After JPH::CharacterVirtual: only contacts below the center of the bottom sphere support the character.
    int       supported_count  = 0;
    int       sliding_count    = 0;
    int       average_count    = 0;
    glm::vec3 normal_sum       {0.0f};
    glm::vec3 walkable_sum     {0.0f};
    glm::vec3 velocity_sum     {0.0f};
    int       best_index       = -1;
    int       deepest_index    = -1;
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if ((deepest_index < 0) || (contact.separation < m_contacts[static_cast<std::size_t>(deepest_index)].separation)) {
            deepest_index = i;
        }
        if (contact.point.y > m_radius) {
            continue;
        }
        const glm::vec3 contact_velocity = from_box3d(b3Body_GetWorldPointVelocity(b3Shape_GetBody(contact.shape_id), to_box3d(m_position + contact.point)));
        // As in JPH::CharacterVirtual, a contact the character moves away from does not support it.
        if ((velocity_check == Velocity_check::apply) && (glm::dot(contact.normal, m_velocity - contact_velocity) > 1.0e-4f)) {
            continue;
        }
        if ((best_index < 0) || (contact.ground_normal.y > m_contacts[static_cast<std::size_t>(best_index)].ground_normal.y)) {
            best_index = i;
        }
        if (contact.ground_normal.y >= m_cos_max_slope) {
            ++supported_count;
            walkable_sum += contact.ground_normal;
        } else {
            ++sliding_count;
        }
        if (contact.ground_normal.y >= c_min_ground_normal_y) {
            normal_sum   += contact.ground_normal;
            velocity_sum += contact_velocity;
            ++average_count;
        }
    }

    const int ground_index = (best_index >= 0) ? best_index : deepest_index;
    if (average_count > 0) {
        m_ground_normal   = glm::normalize(normal_sum);
        m_ground_velocity = velocity_sum / static_cast<float>(average_count);
    } else if (ground_index >= 0) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(ground_index)];
        m_ground_normal   = contact.ground_normal;
        m_ground_velocity = from_box3d(b3Body_GetWorldPointVelocity(b3Shape_GetBody(contact.shape_id), to_box3d(m_position + contact.point)));
    } else {
        m_ground_normal   = glm::vec3{0.0f};
        m_ground_velocity = glm::vec3{0.0f};
    }

    if (ground_index >= 0) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(ground_index)];
        m_ground_body_id = b3Shape_GetBody(contact.shape_id);
        m_ground_point   = m_position + contact.point;
    } else {
        m_ground_body_id = b3_nullBodyId;
        m_ground_point   = glm::vec3{0.0f};
    }

    m_walkable_normal = (supported_count > 0) ? glm::normalize(walkable_sum) : m_ground_normal;
    if (supported_count > 0) {
        m_ground_state = Character_ground_state::on_ground;
    } else if (sliding_count > 0) {
        // As JPH::CharacterVirtual: not moving up off them, steep contacts it cannot slide off (a slot narrower than
        // the capsule) support it.
        const Contact&  deepest          = m_contacts[static_cast<std::size_t>(deepest_index)];
        const glm::vec3 deepest_velocity = from_box3d(b3Body_GetWorldPointVelocity(b3Shape_GetBody(deepest.shape_id), to_box3d(m_position + deepest.point)));
        const bool      moving_up        = ((m_velocity - deepest_velocity).y > 1.0e-4f);
        m_ground_state = (!moving_up && cannot_slide_off_steep_contacts()) ? Character_ground_state::on_ground : Character_ground_state::on_steep_ground;
    } else if (m_contact_count > 0) {
        m_ground_state = Character_ground_state::not_supported;
    } else {
        m_ground_state = Character_ground_state::in_air;
    }
}

auto Box3d_character::cannot_slide_off_steep_contacts() -> bool
{
    // The contacts below the bottom sphere's center as touching planes, steep ones with their vertical plane.
    int count = 0;
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if (contact.point.y > m_radius) {
            continue;
        }
        m_support_planes[static_cast<std::size_t>(count++)] = b3CollisionPlane{
            .plane = b3Plane{to_box3d(contact.normal), B3_LINEAR_SLOP}, .pushLimit = FLT_MAX, .push = 0.0f, .clipVelocity = true
        };
        const float horizontal_length = glm::length(horizontal(contact.normal));
        if ((contact.ground_normal.y > 0.0f) && (contact.ground_normal.y < m_cos_max_slope) && (horizontal_length > 0.0f)) {
            m_support_planes[static_cast<std::size_t>(count++)] = b3CollisionPlane{
                .plane = b3Plane{to_box3d(horizontal(contact.normal) / horizontal_length), B3_LINEAR_SLOP}, .pushLimit = FLT_MAX, .push = 0.0f, .clipVelocity = true
            };
        }
    }
    const b3PlaneSolverResult result = b3SolvePlanes(b3Vec3{0.0f, -c_support_probe, 0.0f}, m_support_planes.data(), count);
    return glm::length(from_box3d(result.delta)) < (0.6f * m_last_dt * c_support_probe);
}

void Box3d_character::refresh(const Velocity_check velocity_check)
{
    collect_contacts();
    classify(velocity_check);
}

auto Box3d_character::find_walkable_floor() -> std::optional<glm::vec3>
{
    if (m_ground_state == Character_ground_state::on_ground) {
        return m_walkable_normal;
    }
    if (m_ground_state != Character_ground_state::on_steep_ground) {
        return {};
    }
    // The ray starts at the bottom sphere's center, since the feet may lie on or just inside what they rest on.
    Scene_query_hit hit;
    m_world.cast_ray(m_position + glm::vec3{0.0f, m_radius, 0.0f}, glm::vec3{0.0f, -(m_radius + m_max_climb), 0.0f}, m_floor_query_filter, hit);
    if (!hit.has_hit || (hit.normal.y < m_cos_max_slope)) {
        return {};
    }
    return hit.normal;
}

auto Box3d_character::is_steep_without_floor() -> bool
{
    return (m_ground_state == Character_ground_state::on_steep_ground) && !find_walkable_floor().has_value();
}

void Box3d_character::stick_to_floor()
{
    const glm::vec3 down{0.0f, -m_max_climb, 0.0f};
    const float     fraction = cast(down);
    if (fraction >= 1.0f) {
        return;
    }
    const glm::vec3 unstuck_position = m_position;
    m_position += fraction * down;
    // The cast ends B3_LINEAR_SLOP into the floor; a zero move resolves that.
    slide(glm::vec3{0.0f});
    classify(Velocity_check::skip);
    if (is_steep_without_floor()) {
        // Landed on ground too steep to walk with no floor within the climb below (a cliff face): it falls. The
        // support is read as after a teleport, as on Jolt (RefreshContacts()).
        m_position = unstuck_position;
        refresh(Velocity_check::skip);
    }
}

auto Box3d_character::can_walk_stairs() const -> bool
{
    if (!is_supported()) {
        return false;
    }
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if ((contact.ground_normal.y < m_cos_max_slope) && (glm::dot(contact.ground_normal, m_velocity) < 0.0f)) {
            return true;
        }
    }
    return false;
}

auto Box3d_character::step_down_at(const glm::vec3& up_position, const glm::vec3& step_forward, const float down_distance) -> bool
{
    m_position = up_position;
    slide(step_forward);
    if (glm::dot(horizontal(m_position - up_position), horizontal(m_position - up_position)) < 1.0e-8f) {
        return false;
    }
    const glm::vec3 down{0.0f, -down_distance, 0.0f};
    const float     fraction = cast(down);
    if (fraction >= 1.0f) {
        return false; // no floor within the step
    }
    m_position += fraction * down;
    slide(glm::vec3{0.0f});
    classify(Velocity_check::skip);
    return true;
}

auto Box3d_character::walk_stairs(const glm::vec3& step_forward, const glm::vec3& step_start) -> bool
{
    // After JPH::CharacterVirtual::WalkStairs(): up by max_climb, forward, down onto walkable ground.
    const glm::vec3 start_position = m_position;
    const glm::vec3 up{0.0f, m_max_climb, 0.0f};
    const float     up_distance = cast(up) * m_max_climb;
    if (up_distance > c_min_step_height) {
        const glm::vec3 up_position = start_position + glm::vec3{0.0f, up_distance, 0.0f};
        if (step_down_at(up_position, step_forward, up_distance) && ((m_position.y - start_position.y) >= c_min_step_height)) {
            if (m_ground_state == Character_ground_state::on_ground) {
                if (climbs_at_most_max_climb(step_start)) {
                    return true;
                }
            } else {
                // Landed on the nosing: accept when walkable ground lies a little further ahead.
                const glm::vec3 landing_position = m_position;
                const glm::vec3 forward_test     = step_forward + (glm::normalize(step_forward) * c_step_forward_test);
                if (step_down_at(up_position, forward_test, up_distance) && (m_ground_state == Character_ground_state::on_ground)) {
                    m_position = landing_position;
                    refresh(Velocity_check::skip);
                    if (climbs_at_most_max_climb(step_start)) {
                        return true;
                    }
                }
            }
        }
    }
    m_position = start_position;
    refresh(Velocity_check::apply);
    return false;
}

auto Box3d_character::climbs_at_most_max_climb(const glm::vec3& step_start) const -> bool
{
    // The step climbed is the height of the point it then stands on (the nosing the forward test accepts included)
    // above the feet at the step's start: at most max_climb (ruling G9).
    return (m_ground_point.y - step_start.y) <= (m_max_climb + c_climb_tolerance);
}

void Box3d_character::push_bodies(const float dt)
{
    // The push model is in doc/erhe/physics.md "Characters".
    Character_push_budget budget{m_max_push_force * dt};
    const glm::vec3 gravity             = from_box3d(b3World_GetGravity(m_world.get_box3d_world()));
    const bool      weight_on_ground    = is_supported() && b3Body_IsValid(m_ground_body_id) && (b3Body_GetType(m_ground_body_id) == b3_dynamicBody);
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        const b3BodyId body_id = b3Shape_GetBody(contact.shape_id);
        if (b3Body_GetType(body_id) != b3_dynamicBody) {
            continue;
        }
        const uint64_t  body_key = b3StoreBodyId(body_id);
        const glm::vec3 point    = m_position + contact.point;
        const Character_push_contact push_contact{
            .character_velocity  = m_velocity,
            .body_point_velocity = from_box3d(b3Body_GetWorldPointVelocity(body_id, to_box3d(point))),
            .into_body           = -contact.normal,
            .arm                 = point - from_box3d(b3Body_GetWorldCenter(body_id)),
            .inverse_mass        = b3Body_GetInverseMass(body_id),
            .inverse_inertia     = from_box3d(b3Body_GetWorldInverseRotationalInertia(body_id))
        };
        const float impulse = get_character_push_impulse(push_contact, budget.get_remaining(body_key));
        if (impulse <= 0.0f) {
            continue;
        }
        budget.spend(body_key, impulse);
        const bool      is_ground_body = weight_on_ground && B3_ID_EQUALS(body_id, m_ground_body_id);
        const glm::vec3 push           = is_ground_body ? remove_push_along_gravity(impulse * push_contact.into_body, gravity) : (impulse * push_contact.into_body);
        b3Body_ApplyLinearImpulse(body_id, to_box3d(push), to_box3d(point), true);
    }

    if (weight_on_ground) {
        b3Body_ApplyLinearImpulse(m_ground_body_id, to_box3d(m_mass * dt * gravity), to_box3d(m_ground_point), true);
    }
}

void Box3d_character::update(const float dt)
{
    m_last_dt = dt;
    const glm::vec3 start_position         = m_position;
    const bool      was_supported          = is_supported();
    // The normal the owner composes its walk along: the walkable floor's (on a nosing, that of the ground below).
    const glm::vec3 ground_normal_before   = find_walkable_floor().value_or(m_ground_normal);
    const glm::vec3 ground_velocity_before = m_ground_velocity;

    slide(cancel_velocity_towards_steep_slopes(m_velocity) * dt);
    classify(Velocity_check::apply);

    // Sticks unless the set velocity leaves the floor it stood on (a jump): the set velocity, not the displacement,
    // since leaving an overlap may lift the character, and walking up over a crest moves it up along the ground.
    const bool keeps_to_ground = (glm::dot(m_velocity - ground_velocity_before, ground_normal_before) <= c_stick_normal_speed);
    if ((m_max_climb > 0.0f) && was_supported && !is_supported() && keeps_to_ground) {
        stick_to_floor();
    }

    const glm::vec3 wanted_step   = horizontal(m_velocity * dt);
    const float     wanted_length = glm::length(wanted_step);
    if ((m_max_climb > 0.0f) && (wanted_length > 0.0f)) {
        const glm::vec3 direction       = wanted_step / wanted_length;
        const float     achieved_length = std::max(glm::dot(horizontal(m_position - start_position), direction), 0.0f);
        if (((achieved_length + 1.0e-4f) < wanted_length) && can_walk_stairs()) {
            const glm::vec3 step_forward = direction * std::max(c_min_step_forward, wanted_length - achieved_length);
            static_cast<void>(walk_stairs(step_forward, start_position));
        }
    }

    push_bodies(dt);
    m_bodies->place(m_position);
    m_achieved_velocity = (dt > 0.0f) ? ((m_position - start_position) / dt) : glm::vec3{0.0f};
}

auto Box3d_character::get_body() const -> IRigid_body*
{
    return m_bodies->get_body();
}

auto Box3d_character::get_touch_sensor() const -> IRigid_body*
{
    return m_bodies->get_touch_sensor();
}

} // namespace erhe::physics
