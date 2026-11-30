#include "erhe_physics/jolt/jolt_character.hpp"
#include "erhe_physics/jolt/glm_conversions.hpp"
#include "erhe_physics/jolt/jolt_rigid_body.hpp"
#include "erhe_physics/jolt/jolt_world.hpp"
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
    settings->mMass                        = create_info.mass;
    settings->mMaxStrength                 = create_info.max_push_force;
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
    m_achieved_velocity = (get_position() - position_before) / dt;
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
