#include "erhe_physics/jolt/jolt_character.hpp"
#include "erhe_physics/jolt/glm_conversions.hpp"
#include "erhe_physics/jolt/jolt_rigid_body.hpp"
#include "erhe_physics/jolt/jolt_world.hpp"
#include "erhe_physics/character_push.hpp"
#include "erhe_verify/verify.hpp"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

#include <algorithm>
#include <cmath>

namespace erhe::physics {

namespace {

// The set velocity's part along the ground normal up to which the character keeps to the floor: above the rounding
// of a velocity composed along the ground (1e-6 of its length), far below any jump.
constexpr float c_stick_normal_speed = 1.0e-3f;
// A stair walk's climb may exceed max_climb by the precision of a contact point (float rounding at tens of meters).
constexpr float c_climb_tolerance    = 1.0e-3f;

[[nodiscard]] auto to_ground_state(const JPH::CharacterBase::EGroundState ground_state) -> Character_ground_state
{
    switch (ground_state) {
        case JPH::CharacterBase::EGroundState::OnGround:      return Character_ground_state::on_ground;
        case JPH::CharacterBase::EGroundState::OnSteepGround: return Character_ground_state::on_steep_ground;
        case JPH::CharacterBase::EGroundState::NotSupported:  return Character_ground_state::not_supported;
        case JPH::CharacterBase::EGroundState::InAir:         return Character_ground_state::in_air;
        default:                                              return Character_ground_state::in_air;
    }
}

} // anonymous namespace

Jolt_character::Jolt_character(Jolt_world& world, const Character_create_info& create_info)
    : m_world           {world}
    , m_collision_filter{create_info.collision_filter}
    , m_collision_group {world.make_query_collision_group(create_info.collision_filter)}
    , m_radius          {create_info.radius}
    , m_max_climb       {create_info.max_climb}
    , m_mass            {create_info.mass}
    , m_max_push_force  {create_info.max_push_force}
{
    m_floor_query_filter.collision_filter = create_info.collision_filter;
    m_floor_query_filter.characters       = Query_characters::ignore;
    ERHE_VERIFY(create_info.radius > 0.0f);
    ERHE_VERIFY(create_info.height > 2.0f * create_info.radius);

    // The capsule's bottom is at the character's origin, so the Jolt position is the feet.
    const float half_cylinder_height = (0.5f * create_info.height) - create_info.radius;
    const JPH::RefConst<JPH::Shape> shape = new JPH::RotatedTranslatedShape(
        JPH::Vec3{0.0f, 0.5f * create_info.height, 0.0f},
        JPH::Quat::sIdentity(),
        new JPH::CapsuleShape(half_cylinder_height, create_info.radius)
    );

    const JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
    settings->mShape                       = shape;
    settings->mMaxSlopeAngle               = create_info.max_slope_angle;
    // CharacterVirtual pushes once per contact in each of its moves, so the push and the weight are erhe's (push_bodies()).
    settings->mMass                        = 0.0f;
    settings->mMaxStrength                 = 0.0f;
    // No mEnhancedInternalEdgeRemoval: at a convex edge between two steep triangles a face hit drops the neighbour's
    // edge contact, leaving only the face plane, and the move's validating sweep then meets that edge and cuts every slide to zero.
    settings->mEnhancedInternalEdgeRemoval = false;
    // Only contacts on the bottom sphere support the character.
    settings->mSupportingVolume            = JPH::Plane{JPH::Vec3::sAxisY(), -create_info.radius};

    m_update_settings.mWalkStairsStepUp     = JPH::Vec3{0.0f,  create_info.max_climb, 0.0f};
    m_update_settings.mStickToFloorStepDown = JPH::Vec3{0.0f, -create_info.max_climb, 0.0f};

    m_character = new JPH::CharacterVirtual(
        settings.GetPtr(),
        to_jolt(create_info.position),
        JPH::Quat::sIdentity(),
        0,
        &m_world.get_physics_system()
    );
    // Not JPH::CharacterVirtualSettings::mInnerBodyShape: the world reads every body's user data as its Jolt_rigid_body.
    m_bodies = std::make_unique<Character_bodies>(world, *this, create_info);
    set_position(create_info.position);
}

Jolt_character::~Jolt_character() noexcept = default;

void Jolt_character::set_linear_velocity(const glm::vec3& velocity)
{
    m_character->SetLinearVelocity(to_jolt(velocity));
}

auto Jolt_character::get_linear_velocity() const -> glm::vec3
{
    return from_jolt(m_character->GetLinearVelocity());
}

auto Jolt_character::get_achieved_velocity() const -> glm::vec3
{
    return m_achieved_velocity;
}

void Jolt_character::set_collision_filter(const std::shared_ptr<Collision_filter>& filter)
{
    m_collision_filter = filter;
    m_collision_group  = m_world.make_query_collision_group(filter);
    m_floor_query_filter.collision_filter = filter;
}

auto Jolt_character::find_walkable_floor() -> std::optional<glm::vec3>
{
    const JPH::CharacterBase::EGroundState ground_state = m_character->GetGroundState();
    if (ground_state == JPH::CharacterBase::EGroundState::OnGround) {
        // The walkable contacts of the bottom sphere; GetGroundNormal() also averages the steep ones.
        JPH::Vec3 sum = JPH::Vec3::sZero();
        for (const JPH::CharacterContact& contact : m_character->GetActiveContacts()) {
            const float above_feet = static_cast<float>(contact.mPosition.GetY() - m_character->GetPosition().GetY());
            if (contact.mHadCollision && !contact.mWasDiscarded && (above_feet <= m_radius) && !m_character->IsSlopeTooSteep(contact.mSurfaceNormal)) {
                sum += contact.mSurfaceNormal;
            }
        }
        // Supported by steep contacts it cannot slide off (a slot), Jolt's ground normal is their average.
        return from_jolt((sum.LengthSq() > 0.0f) ? sum.Normalized() : m_character->GetGroundNormal());
    }
    if (ground_state != JPH::CharacterBase::EGroundState::OnSteepGround) {
        return {};
    }
    // The ray starts at the bottom sphere's center, since the feet may lie on or just inside what they rest on.
    Scene_query_hit hit;
    m_world.cast_ray(get_position() + glm::vec3{0.0f, m_radius, 0.0f}, glm::vec3{0.0f, -(m_radius + m_max_climb), 0.0f}, m_floor_query_filter, hit);
    if (!hit.has_hit || m_character->IsSlopeTooSteep(to_jolt(hit.normal))) {
        return {};
    }
    return hit.normal;
}

auto Jolt_character::is_steep_without_floor() -> bool
{
    return (m_character->GetGroundState() == JPH::CharacterBase::EGroundState::OnSteepGround) && !find_walkable_floor().has_value();
}

void Jolt_character::update(const float dt)
{
    const glm::vec3 position_before = get_position();

    JPH::PhysicsSystem& physics_system = m_world.get_physics_system();
    // The mover's layer sees no character's body, its own included.
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = physics_system.GetDefaultBroadPhaseLayerFilter(Layers::CHARACTER_MOVER);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = physics_system.GetDefaultLayerFilter(Layers::CHARACTER_MOVER);
    const Jolt_query_body_filter            body_filter{JPH::BodyID{}, m_collision_group};
    const JPH::ShapeFilter                  shape_filter{};
    JPH::TempAllocator&                     temp_allocator      = m_world.get_temp_allocator();

    // The steps of JPH::CharacterVirtual::ExtendedUpdate(), but floor sticking follows the set velocity and does not
    // land on steep ground without a floor below.
    m_character->StartTrackingContactChanges();
    const JPH::Vec3  desired_velocity       = m_character->GetLinearVelocity();
    // The normal the owner composes its walk along: the walkable floor's (on a nosing, that of the ground below).
    const JPH::Vec3  ground_normal_before   = to_jolt(find_walkable_floor().value_or(from_jolt(m_character->GetGroundNormal())));
    const JPH::Vec3  ground_velocity_before = m_character->GetGroundVelocity();
    m_character->SetLinearVelocity(m_character->CancelVelocityTowardsSteepSlopes(desired_velocity));
    const JPH::RVec3 old_position  = m_character->GetPosition();
    const bool       was_supported = m_character->IsSupported();
    m_character->Update(dt, physics_system.GetGravity(), broad_phase_filter, object_layer_filter, body_filter, shape_filter, temp_allocator);

    // Sticks unless the set velocity leaves the floor it stood on (a jump): the set velocity, not the displacement,
    // since walking up over a crest moves the character up along the ground.
    const bool keeps_to_ground = ((desired_velocity - ground_velocity_before).Dot(ground_normal_before) <= c_stick_normal_speed);
    if (!m_update_settings.mStickToFloorStepDown.IsNearZero() && was_supported && !m_character->IsSupported() && keeps_to_ground) {
        const JPH::RVec3 unstuck_position = m_character->GetPosition();
        const bool stuck = m_character->StickToFloor(m_update_settings.mStickToFloorStepDown, broad_phase_filter, object_layer_filter, body_filter, shape_filter, temp_allocator);
        if (stuck && is_steep_without_floor()) {
            // Landed on ground too steep to walk with no floor within the climb below (a cliff face): it falls.
            m_character->SetPosition(unstuck_position);
            m_character->RefreshContacts(broad_phase_filter, object_layer_filter, body_filter, shape_filter, temp_allocator);
        }
    }

    const JPH::Vec3 up{0.0f, 1.0f, 0.0f};
    JPH::Vec3       desired_horizontal_step = desired_velocity * dt;
    desired_horizontal_step -= desired_horizontal_step.Dot(up) * up;
    const float desired_horizontal_step_length = desired_horizontal_step.Length();
    if (!m_update_settings.mWalkStairsStepUp.IsNearZero() && (desired_horizontal_step_length > 0.0f)) {
        const JPH::Vec3 step_forward_normalized = desired_horizontal_step / desired_horizontal_step_length;
        JPH::Vec3       achieved_horizontal_step{m_character->GetPosition() - old_position};
        achieved_horizontal_step -= achieved_horizontal_step.Dot(up) * up;
        const float achieved_horizontal_step_length = std::max(0.0f, achieved_horizontal_step.Dot(step_forward_normalized));
        if (((achieved_horizontal_step_length + 1.0e-4f) < desired_horizontal_step_length) && m_character->CanWalkStairs(desired_velocity)) {
            // Toward the contact that most opposes the move, as ExtendedUpdate() does.
            JPH::Vec3 walk_stairs_direction = step_forward_normalized;
            float     max_dot               = m_update_settings.mWalkStairsCosAngleForwardContact;
            for (const JPH::CharacterContact& contact : m_character->GetActiveContacts()) {
                if (contact.mHadCollision && !contact.mWasDiscarded && (contact.mSurfaceNormal.Dot(desired_velocity - contact.mLinearVelocity) < 0.0f) && m_character->IsSlopeTooSteep(contact.mSurfaceNormal)) {
                    JPH::Vec3   test        = (contact.mSurfaceNormal.Dot(up) * up) - contact.mSurfaceNormal;
                    const float test_length = test.Length();
                    if (test_length > 1.0e-6f) {
                        test /= test_length;
                        const float dot = test.Dot(step_forward_normalized);
                        if (dot > max_dot) {
                            walk_stairs_direction = test;
                            max_dot               = dot;
                        }
                    }
                }
            }
            const JPH::Vec3 step_forward      = walk_stairs_direction * std::max(m_update_settings.mWalkStairsMinStepForward, desired_horizontal_step_length - achieved_horizontal_step_length);
            const JPH::Vec3 step_forward_test = walk_stairs_direction * m_update_settings.mWalkStairsStepForwardTest;
            const JPH::RVec3 before_stairs = m_character->GetPosition();
            const bool       walked        = m_character->WalkStairs(dt, m_update_settings.mWalkStairsStepUp, step_forward, step_forward_test, m_update_settings.mWalkStairsStepDownExtra, broad_phase_filter, object_layer_filter, body_filter, shape_filter, temp_allocator);
            // The step climbed is the height of the point it then stands on (the corner the forward test accepts
            // included) above the feet at the step's start: more than max_climb undoes the walk (ruling G9).
            const float climbed = static_cast<float>(m_character->GetGroundPosition().GetY() - old_position.GetY());
            if (walked && (climbed > (m_max_climb + c_climb_tolerance))) {
                m_character->SetPosition(before_stairs);
                m_character->RefreshContacts(broad_phase_filter, object_layer_filter, body_filter, shape_filter, temp_allocator);
            }
        }
    }
    m_character->FinishTrackingContactChanges();
    push_bodies(dt);
    m_bodies->place(get_position());
    m_achieved_velocity = (get_position() - position_before) / dt;
}

void Jolt_character::push_bodies(const float dt)
{
    // The push model is in doc/erhe/physics.md "Characters".
    JPH::PhysicsSystem&        physics_system = m_world.get_physics_system();
    JPH::BodyInterface&        body_interface = physics_system.GetBodyInterface();
    const glm::vec3            velocity       = get_linear_velocity();
    Character_push_budget      budget{m_max_push_force * dt};
    const glm::vec3            gravity        = from_jolt(physics_system.GetGravity());
    const JPH::BodyID          ground_body_id = m_character->GetGroundBodyID();
    const bool                 weight_on_ground = m_character->IsSupported() && !ground_body_id.IsInvalid() && (body_interface.GetMotionType(ground_body_id) == JPH::EMotionType::Dynamic);
    for (const JPH::CharacterContact& contact : m_character->GetActiveContacts()) {
        if (!contact.mHadCollision || contact.mWasDiscarded || contact.mIsSensorB || (contact.mMotionTypeB != JPH::EMotionType::Dynamic) || contact.mBodyB.IsInvalid()) {
            continue;
        }
        const uint64_t body_key  = contact.mBodyB.GetIndexAndSequenceNumber();
        const float    remaining = budget.get_remaining(body_key);
        if (remaining <= 0.0f) {
            continue;
        }
        Character_push_contact push_contact;
        {
            // Read under the lock; BodyInterface::AddImpulse() below locks and wakes the body itself.
            const JPH::BodyLockRead lock{physics_system.GetBodyLockInterface(), contact.mBodyB};
            if (!lock.SucceededAndIsInBroadPhase()) {
                continue;
            }
            const JPH::Body& body = lock.GetBody();
            push_contact.character_velocity  = velocity;
            push_contact.body_point_velocity = from_jolt(body.GetPointVelocity(contact.mPosition));
            push_contact.into_body           = -from_jolt(contact.mContactNormal);
            push_contact.arm                 = from_jolt(JPH::Vec3{contact.mPosition - body.GetCenterOfMassPosition()});
            push_contact.inverse_mass        = body.GetMotionProperties()->GetInverseMass();
            push_contact.inverse_inertia     = glm::mat3{from_jolt(body.GetInverseInertia())};
        }
        const float impulse = get_character_push_impulse(push_contact, remaining);
        if (impulse <= 0.0f) {
            continue;
        }
        budget.spend(body_key, impulse);
        const bool      is_ground_body = weight_on_ground && (contact.mBodyB == ground_body_id);
        const glm::vec3 push           = is_ground_body ? remove_push_along_gravity(impulse * push_contact.into_body, gravity) : (impulse * push_contact.into_body);
        body_interface.AddImpulse(contact.mBodyB, to_jolt(push), contact.mPosition);
    }

    if (weight_on_ground) {
        body_interface.AddImpulse(ground_body_id, physics_system.GetGravity() * (m_mass * dt), m_character->GetGroundPosition());
    }
}

auto Jolt_character::get_position() const -> glm::vec3
{
    return from_jolt(m_character->GetPosition());
}

void Jolt_character::set_position(const glm::vec3& position)
{
    m_character->SetPosition(to_jolt(position));
    m_achieved_velocity = glm::vec3{0.0f};
    refresh_contacts();
    m_bodies->place(position);
}

void Jolt_character::refresh_contacts()
{
    JPH::PhysicsSystem& physics_system = m_world.get_physics_system();
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = physics_system.GetDefaultBroadPhaseLayerFilter(Layers::CHARACTER_MOVER);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = physics_system.GetDefaultLayerFilter(Layers::CHARACTER_MOVER);
    const Jolt_query_body_filter            body_filter{JPH::BodyID{}, m_collision_group};
    const JPH::ShapeFilter                  shape_filter{};
    m_character->RefreshContacts(broad_phase_filter, object_layer_filter, body_filter, shape_filter, m_world.get_temp_allocator());
}

auto Jolt_character::get_ground_state() const -> Character_ground_state
{
    return to_ground_state(m_character->GetGroundState());
}

auto Jolt_character::is_supported() const -> bool
{
    return m_character->IsSupported();
}

auto Jolt_character::get_ground_normal() const -> glm::vec3
{
    return from_jolt(m_character->GetGroundNormal());
}

auto Jolt_character::get_ground_velocity() const -> glm::vec3
{
    return from_jolt(m_character->GetGroundVelocity());
}

auto Jolt_character::get_ground_body() const -> IRigid_body*
{
    const JPH::BodyID body_id = m_character->GetGroundBodyID();
    if (body_id.IsInvalid()) {
        return nullptr;
    }
    // The ground body may have left the world since the last update.
    const JPH::BodyLockRead lock{m_world.get_physics_system().GetBodyLockInterface(), body_id};
    if (!lock.SucceededAndIsInBroadPhase()) {
        return nullptr;
    }
    return reinterpret_cast<Jolt_rigid_body*>(lock.GetBody().GetUserData());
}

auto Jolt_character::get_body() const -> IRigid_body*
{
    return m_bodies->get_body();
}

auto Jolt_character::get_touch_sensor() const -> IRigid_body*
{
    return m_bodies->get_touch_sensor();
}

} // namespace erhe::physics
