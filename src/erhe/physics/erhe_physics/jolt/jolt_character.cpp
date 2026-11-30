#include "erhe_physics/jolt/jolt_character.hpp"
#include "erhe_physics/jolt/glm_conversions.hpp"
#include "erhe_physics/jolt/jolt_rigid_body.hpp"
#include "erhe_physics/jolt/jolt_world.hpp"
#include "erhe_physics/character_push.hpp"
#include "erhe_verify/verify.hpp"

#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>

namespace erhe::physics {

namespace {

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
    , m_mass            {create_info.mass}
    , m_max_push_force  {create_info.max_push_force}
{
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
    settings->mEnhancedInternalEdgeRemoval = true;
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
}

void Jolt_character::update(const float dt)
{
    const glm::vec3 position_before = get_position();

    JPH::PhysicsSystem& physics_system = m_world.get_physics_system();
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = physics_system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = physics_system.GetDefaultLayerFilter(Layers::MOVING);
    const Jolt_query_body_filter            body_filter{JPH::BodyID{}, m_collision_group};
    const JPH::ShapeFilter                  shape_filter{};
    m_character->ExtendedUpdate(
        dt,
        physics_system.GetGravity(),
        m_update_settings,
        broad_phase_filter,
        object_layer_filter,
        body_filter,
        shape_filter,
        m_world.get_temp_allocator()
    );
    push_bodies(dt);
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
}

void Jolt_character::refresh_contacts()
{
    JPH::PhysicsSystem& physics_system = m_world.get_physics_system();
    const JPH::DefaultBroadPhaseLayerFilter broad_phase_filter  = physics_system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    const JPH::DefaultObjectLayerFilter     object_layer_filter = physics_system.GetDefaultLayerFilter(Layers::MOVING);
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

} // namespace erhe::physics
