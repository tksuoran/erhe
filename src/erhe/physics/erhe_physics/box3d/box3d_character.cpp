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
    if (character->m_world.get_query_body(shape_id, character->m_filter_index, nullptr) == nullptr) {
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
    return character->m_world.get_query_body(shape_id, character->m_filter_index, nullptr) != nullptr;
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

    // b3SolvePlanes() allows B3_LINEAR_SLOP of penetration; adding it to the offset keeps the capsule out of the shape.
    const float slop = B3_LINEAR_SLOP;
    m_plane_count = 0;
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        m_planes[static_cast<std::size_t>(m_plane_count++)] = b3CollisionPlane{
            .plane        = b3Plane{to_box3d(contact.normal), slop - contact.separation},
            .pushLimit    = FLT_MAX,
            .push         = 0.0f,
            .clipVelocity = true
        };
        // Ground too steep to walk on also gets a vertical plane, so walking into it does not climb it.
        const float horizontal_length = glm::length(horizontal(contact.normal));
        if ((contact.normal.y > 0.0f) && (contact.normal.y < m_cos_max_slope) && (horizontal_length > 0.0f)) {
            const glm::vec3 wall_normal = horizontal(contact.normal) / horizontal_length;
            const float     approach    = (contact.separation > 0.0f) ? (contact.separation / horizontal_length) : 0.0f;
            m_planes[static_cast<std::size_t>(m_plane_count++)] = b3CollisionPlane{
                .plane        = b3Plane{to_box3d(wall_normal), slop - approach},
                .pushLimit    = FLT_MAX,
                .push         = 0.0f,
                .clipVelocity = true
            };
        }
    }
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
        if ((best_index < 0) || (contact.normal.y > m_contacts[static_cast<std::size_t>(best_index)].normal.y)) {
            best_index = i;
        }
        if (contact.normal.y >= m_cos_max_slope) {
            ++supported_count;
        } else {
            ++sliding_count;
        }
        if (contact.normal.y >= c_min_ground_normal_y) {
            normal_sum   += contact.normal;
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
        m_ground_normal   = contact.normal;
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

    if (supported_count > 0) {
        m_ground_state = Character_ground_state::on_ground;
    } else if (sliding_count > 0) {
        m_ground_state = Character_ground_state::on_steep_ground;
    } else if (m_contact_count > 0) {
        m_ground_state = Character_ground_state::not_supported;
    } else {
        m_ground_state = Character_ground_state::in_air;
    }
}

void Box3d_character::refresh(const Velocity_check velocity_check)
{
    collect_contacts();
    classify(velocity_check);
}

void Box3d_character::stick_to_floor()
{
    const glm::vec3 down{0.0f, -m_max_climb, 0.0f};
    const float     fraction = cast(down);
    if (fraction >= 1.0f) {
        return;
    }
    m_position += fraction * down;
    // The cast ends B3_LINEAR_SLOP into the floor; a zero move resolves that.
    slide(glm::vec3{0.0f});
    classify(Velocity_check::skip);
}

auto Box3d_character::can_walk_stairs() const -> bool
{
    if (!is_supported()) {
        return false;
    }
    for (int i = 0; i < m_contact_count; ++i) {
        const Contact& contact = m_contacts[static_cast<std::size_t>(i)];
        if ((contact.normal.y < m_cos_max_slope) && (glm::dot(contact.normal, m_velocity) < 0.0f)) {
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

auto Box3d_character::walk_stairs(const glm::vec3& step_forward) -> bool
{
    // After JPH::CharacterVirtual::WalkStairs(): up by max_climb, forward, down onto walkable ground.
    const glm::vec3 start_position = m_position;
    const glm::vec3 up{0.0f, m_max_climb, 0.0f};
    const float     up_distance = cast(up) * m_max_climb;
    if (up_distance > c_min_step_height) {
        const glm::vec3 up_position = start_position + glm::vec3{0.0f, up_distance, 0.0f};
        if (step_down_at(up_position, step_forward, up_distance) && ((m_position.y - start_position.y) >= c_min_step_height)) {
            if (m_ground_state == Character_ground_state::on_ground) {
                return true;
            }
            // Landed on the nosing: accept when walkable ground lies a little further ahead.
            const glm::vec3 landing_position = m_position;
            const glm::vec3 forward_test     = step_forward + (glm::normalize(step_forward) * c_step_forward_test);
            if (step_down_at(up_position, forward_test, up_distance) && (m_ground_state == Character_ground_state::on_ground)) {
                m_position = landing_position;
                refresh(Velocity_check::skip);
                return true;
            }
        }
    }
    m_position = start_position;
    refresh(Velocity_check::apply);
    return false;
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
    const glm::vec3 start_position = m_position;
    const bool      was_supported  = is_supported();

    slide(m_velocity * dt);
    classify(Velocity_check::apply);

    // The set velocity, not the displacement, says whether it moves up: leaving an overlap may lift it.
    if (was_supported && !is_supported() && (m_velocity.y <= 0.0f)) {
        stick_to_floor();
    }

    const glm::vec3 wanted_step   = horizontal(m_velocity * dt);
    const float     wanted_length = glm::length(wanted_step);
    if (wanted_length > 0.0f) {
        const glm::vec3 direction       = wanted_step / wanted_length;
        const float     achieved_length = std::max(glm::dot(horizontal(m_position - start_position), direction), 0.0f);
        if (((achieved_length + 1.0e-4f) < wanted_length) && can_walk_stairs()) {
            const glm::vec3 step_forward = direction * std::max(c_min_step_forward, wanted_length - achieved_length);
            static_cast<void>(walk_stairs(step_forward));
        }
    }

    push_bodies(dt);
    m_achieved_velocity = (dt > 0.0f) ? ((m_position - start_position) / dt) : glm::vec3{0.0f};
}

} // namespace erhe::physics
