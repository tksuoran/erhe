// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_physics/jolt/jolt_rigid_body.hpp"
#include "erhe_log/log_glm.hpp"
#include "erhe_physics/jolt/glm_conversions.hpp"
#include "erhe_physics/jolt/jolt_collision_shape.hpp"
#include "erhe_physics/jolt/jolt_world.hpp"
#include "erhe_physics/physics_log.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_physics/transform.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>

namespace erhe::physics {

[[nodiscard]] auto to_jolt(const Motion_mode motion_mode) -> JPH::EMotionType
{
    switch (motion_mode) {
        case Motion_mode::e_static:                 return JPH::EMotionType::Static;
        case Motion_mode::e_kinematic_non_physical: return JPH::EMotionType::Kinematic;
        case Motion_mode::e_kinematic_physical:     return JPH::EMotionType::Kinematic;
        case Motion_mode::e_dynamic:                return JPH::EMotionType::Dynamic;
        default: {
            abort();
        }
    }
}

IRigid_body::~IRigid_body() noexcept
{
}

namespace {

// Jolt derives a convex shape's mass at the shape's own density (1000); the shape mass erhe scales by the material
// density is the shape volume (IRigid_body_create_info), as the Box3D backend derives it.
[[nodiscard]] auto get_unit_density_mass_properties(const JPH::Shape& shape) -> JPH::MassProperties
{
    JPH::MassProperties mass_properties = shape.GetMassProperties();
    const float volume = shape.GetVolume();
    if ((mass_properties.mMass > 0.0f) && (volume > 0.0f)) {
        mass_properties.ScaleToMass(volume);
    }
    return mass_properties;
}

} // anonymous namespace

auto Jolt_rigid_body::get_body_interface() const -> JPH::BodyInterface&
{
    return reinterpret_cast<Jolt_world&>(m_world).get_physics_system().GetBodyInterface();
}

Jolt_rigid_body::Jolt_rigid_body(
    Jolt_world&                    world,
    const IRigid_body_create_info& create_info
)
    : m_world           {world}
    , m_collision_shape {std::static_pointer_cast<Jolt_collision_shape>(create_info.collision_shape)}
    , m_motion_mode     {create_info.motion_mode}
    , m_physics_material{create_info.physics_material}
    , m_collision_filter{create_info.collision_filter}
    , m_character       {create_info.character}
    , m_character_role  {create_info.character_role}
{
    update_material_snapshot();

    if (!m_collision_shape) {
        return;
    }

    const JPH::Shape* jolt_shape = m_collision_shape->get_jolt_shape().GetPtr();

    SPDLOG_LOGGER_TRACE(
        log_physics,
        "rigid body create {} collisions {}",
        m_debug_label,
        (create_info.enable_collisions ? "enabled" : "disabled")
    );

    JPH::BodyCreationSettings creation_settings{
        jolt_shape,
        to_jolt(create_info.position),
        to_jolt(create_info.orientation),
        to_jolt(m_motion_mode),
        !create_info.enable_collisions
            ? Layers::NON_COLLIDING
            : (m_character_role != Character_body_role::none)
                ? Layers::CHARACTER
                : Layers::get_layer(m_motion_mode)
    };

    // KHR_physics_rigid_bodies convention: an explicitly provided mass of 0 means infinite mass.
    const bool infinite_mass = create_info.mass.has_value() && (create_info.mass.value() == 0.0f);

    m_shape_mass_properties = get_unit_density_mass_properties(*jolt_shape);
    if (create_info.inertia_override.has_value()) {
        m_shape_mass_properties.mInertia = to_jolt(create_info.inertia_override.value());
    }
    m_has_explicit_mass = create_info.mass.has_value();
    m_mass_properties   = m_shape_mass_properties;
    if (create_info.mass.has_value()) {
        if (create_info.inertia_override.has_value()) {
            m_mass_properties.mMass = create_info.mass.value();
        } else {
            m_mass_properties.ScaleToMass(create_info.mass.value());
        }
    } else {
        // The material's density scales the shape's own mass properties.
        m_mass_properties.ScaleToMass(m_shape_mass_properties.mMass * m_material_snapshot.density);
    }

    if ((m_mass_properties.mMass == 0.0f) && !infinite_mass) {
        // Fallback for shapes that cannot compute a mass (and no explicit mass was given)
        m_mass_properties.mMass = 1.0f;
    }

    creation_settings.mAllowDynamicOrKinematic = true;
    // The body's own friction / restitution matter only while it has no
    // material (combine_contact_material): the material defaults, so a
    // material-less body behaves like one with a default material.
    creation_settings.mFriction                = c_default_friction;
    creation_settings.mRestitution             = c_default_restitution;
    creation_settings.mOverrideMassProperties  = JPH::EOverrideMassProperties::MassAndInertiaProvided; //EOverrideMassProperties::CalculateMassAndInertia; // JPH::EOverrideMassProperties::MassAndInertiaProvided;
    creation_settings.mMassPropertiesOverride  = m_mass_properties;
    creation_settings.mLinearDamping           = m_material_snapshot.linear_damping;
    creation_settings.mAngularDamping          = m_material_snapshot.angular_damping;
    creation_settings.mLinearVelocity          = to_jolt(create_info.linear_velocity);
    creation_settings.mAngularVelocity         = to_jolt(create_info.angular_velocity);
    creation_settings.mGravityFactor           = create_info.gravity_factor;
    creation_settings.mIsSensor                = create_info.is_sensor;

    if (infinite_mass) {
        // Jolt asserts mass > 0 at body creation; create with placeholder mass
        // properties and zero the inverse mass / inverse inertia after creation below.
        creation_settings.mMassPropertiesOverride.mMass    = 1.0f;
        creation_settings.mMassPropertiesOverride.mInertia = JPH::Mat44::sIdentity();
    }

    static_assert(sizeof(uintptr_t) <= sizeof(JPH::uint64));
    creation_settings.mUserData = static_cast<JPH::uint64>(reinterpret_cast<uintptr_t>(this));

    // Every body gets a CollisionGroup with a unique SubGroupID serial
    // (enables pair exclusion for any body); the world group filter and a
    // compiled GroupID are assigned only when a Collision_filter is present.
    creation_settings.mCollisionGroup = world.make_collision_group(create_info.collision_filter);

    m_body = get_body_interface().CreateBody(creation_settings);
    if (m_body == nullptr) {
        log_physics->warn("CreateBody() returned nullptr");
        m_debug_label = fmt::format("{} (CreateBody() returned nullptr)", create_info.debug_label);
    } else {
        m_debug_label = fmt::format("{} ({})", create_info.debug_label, m_body->GetID().GetIndex());
        if (infinite_mass) {
            // KHR_physics_rigid_bodies infinite-mass convention: the body can still be
            // moved kinematically but does not respond to forces or impulses.
            write_mass_properties_to_body();
        }
    }
}

Jolt_rigid_body::~Jolt_rigid_body() noexcept
{
    if (m_body != nullptr) {
        JPH::BodyInterface& body_interface = get_body_interface();
        body_interface.DestroyBody(m_body->GetID());
    }
}

auto Jolt_rigid_body::get_character() const -> const ICharacter*
{
    return m_character;
}

auto Jolt_rigid_body::get_character_role() const -> Character_body_role
{
    return m_character_role;
}

auto Jolt_rigid_body::get_motion_mode() const -> Motion_mode
{
    return m_motion_mode;
}

auto Jolt_rigid_body::get_collision_shape() const -> std::shared_ptr<ICollision_shape>
{
    return m_collision_shape;
}

auto Jolt_rigid_body::get_friction() const -> float
{
    if (m_body == nullptr) {
        return 0.0f;
    }
    return m_body->GetFriction();
}

void Jolt_rigid_body::set_friction(const float friction)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    SPDLOG_LOGGER_TRACE(
        log_physics,
        "{} set friction {}",
        m_debug_label,
        friction
    );
    m_body->SetFriction(friction);
}

auto Jolt_rigid_body::get_gravity_factor() const -> float
{
    if (m_body == nullptr) {
        return 0.0f;
    }
    return get_body_interface().GetGravityFactor(m_body->GetID());
}

void Jolt_rigid_body::set_gravity_factor(const float gravity_factor)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    SPDLOG_LOGGER_TRACE(
        log_physics,
        "{} set gravity factor {}",
        m_debug_label,
        gravity_factor
    );

    if ((m_motion_mode == Motion_mode::e_static) || m_body->IsStatic()) {
        log_physics->error("set_gravity_factor() for static rigid body ignored");
        return;
    }

    get_body_interface().SetGravityFactor(m_body->GetID(), gravity_factor);
}

auto Jolt_rigid_body::get_restitution() const -> float
{
    if (m_body == nullptr) {
        return 0.0f;
    }

    return m_body->GetRestitution();
}

void Jolt_rigid_body::set_restitution(float restitution)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    m_body->SetRestitution(restitution);
}

void Jolt_rigid_body::begin_move()
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    SPDLOG_LOGGER_TRACE(log_physics, "{} begin move", m_debug_label);
    set_allow_sleeping(false);
    get_body_interface().ActivateBody(m_body->GetID());
}

void Jolt_rigid_body::end_move()
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    SPDLOG_LOGGER_TRACE(log_physics, "{} end move", m_debug_label);
    set_allow_sleeping(true);
    //m_body_interface.ActivateBody(m_body->GetID());
}

void Jolt_rigid_body::apply_force(const glm::vec3& force)
{
    if ((m_body == nullptr) || (m_motion_mode != Motion_mode::e_dynamic)) {
        return;
    }
    get_body_interface().AddForce(m_body->GetID(), to_jolt(force));
}

void Jolt_rigid_body::apply_force_at(const glm::vec3& force, const glm::vec3& point)
{
    if ((m_body == nullptr) || (m_motion_mode != Motion_mode::e_dynamic)) {
        return;
    }
    get_body_interface().AddForce(m_body->GetID(), to_jolt(force), to_jolt(point));
}

void Jolt_rigid_body::apply_torque(const glm::vec3& torque)
{
    if ((m_body == nullptr) || (m_motion_mode != Motion_mode::e_dynamic)) {
        return;
    }
    get_body_interface().AddTorque(m_body->GetID(), to_jolt(torque));
}

void Jolt_rigid_body::clear_forces()
{
    JPH::MotionProperties* const motion_properties = (m_body != nullptr) ? m_body->GetMotionPropertiesUnchecked() : nullptr;
    if (motion_properties == nullptr) {
        return;
    }
    motion_properties->ResetForce();
    motion_properties->ResetTorque();
}

void Jolt_rigid_body::apply_impulse(const glm::vec3& impulse)
{
    if ((m_body == nullptr) || (m_motion_mode != Motion_mode::e_dynamic)) {
        return;
    }
    get_body_interface().AddImpulse(m_body->GetID(), to_jolt(impulse));
}

void Jolt_rigid_body::apply_impulse_at(const glm::vec3& impulse, const glm::vec3& point)
{
    if ((m_body == nullptr) || (m_motion_mode != Motion_mode::e_dynamic)) {
        return;
    }
    get_body_interface().AddImpulse(m_body->GetID(), to_jolt(impulse), to_jolt(point));
}

void Jolt_rigid_body::set_motion_mode(const Motion_mode motion_mode)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }
    if (m_motion_mode == motion_mode) {
        return;
    }
    SPDLOG_LOGGER_TRACE(log_physics, "{} set motion mode = {}", m_debug_label, c_str(motion_mode));
    auto& body_interface = get_body_interface();
    if (m_body->IsActive() && (motion_mode == Motion_mode::e_static)) {
        body_interface.DeactivateBody(m_body->GetID());
    }

    m_motion_mode = motion_mode;
    m_body->SetMotionType(to_jolt(motion_mode));
    // The object layer goes with the motion type: a static body made dynamic in the static layer would pass through
    // every static body. A body created without collisions stays out of them, and a character's body in its own layer.
    if ((m_body->GetObjectLayer() != Layers::NON_COLLIDING) && (m_body->GetObjectLayer() != Layers::CHARACTER)) {
        body_interface.SetObjectLayer(m_body->GetID(), Layers::get_layer(motion_mode));
    }

    if (motion_mode == Motion_mode::e_dynamic) {
        // If body does not in world, this check will return false
        if (m_body->IsInBroadPhase()) {
            // This would asset if body was not in physics world
            body_interface.ActivateBody(m_body->GetID());
        }
    }
}

auto Jolt_rigid_body::get_center_of_mass() const -> glm::vec3
{
    return from_jolt(m_body->GetCenterOfMassPosition());
}

auto Jolt_rigid_body::get_center_of_mass_transform() const -> Transform
{
    const auto rotation = from_jolt(m_body->GetRotation());
    const auto position = from_jolt(m_body->GetCenterOfMassPosition());
    return Transform{
        glm::mat3{rotation},
        position
    };
}

auto Jolt_rigid_body::get_world_bounds() const -> erhe::math::Aabb
{
    if (m_body == nullptr) {
        return erhe::math::Aabb{};
    }
    const JPH::AABox bounds = m_body->GetWorldSpaceBounds();
    return erhe::math::Aabb{.min = from_jolt(bounds.mMin), .max = from_jolt(bounds.mMax)};
}

auto Jolt_rigid_body::get_world_transform() const -> glm::mat4
{
    if (m_body == nullptr) {
        return glm::mat4{1.0f};
    }

    // TODO Figure out difference of m_body->GetWorldTransform()
    //      vs m_body_interface.GetPositionAndRotation()
    const JPH::Mat44 jolt_transform = m_body->GetWorldTransform();
    const glm::mat4  transform      = from_jolt(jolt_transform);
    return transform;
}

void Jolt_rigid_body::set_world_transform(const Transform& transform)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    auto& body_interface = get_body_interface();
    switch (m_motion_mode) {
        case Motion_mode::e_kinematic_non_physical: {
            SPDLOG_LOGGER_TRACE(log_physics_frame, "{} KNP SetPositionAndRotation {}", m_debug_label, transform.origin);
            body_interface.SetPositionAndRotation(
                m_body->GetID(),
                to_jolt(transform.origin),
                to_jolt(glm::quat{transform.basis}),
                JPH::EActivation::DontActivate
                //(m_motion_mode != Motion_mode::e_static)
                //    ? JPH::EActivation::Activate
                //    : JPH::EActivation::DontActivate
            );
            break;
        }

        case Motion_mode::e_kinematic_physical: {
            SPDLOG_LOGGER_TRACE(log_physics_frame, "{} KP MoveKinematic {}", m_debug_label, transform.origin);
            body_interface.MoveKinematic(
                m_body->GetID(),
                to_jolt(transform.origin),
                to_jolt(glm::quat{transform.basis}),
                1.0f / 30.0f  // TODO
            );
            break;
        }

        case Motion_mode::e_static:
        case Motion_mode::e_dynamic: {
            SPDLOG_LOGGER_TRACE(log_physics_frame, "{} S/D SetPositionAndRotation {}", m_debug_label, transform.origin);
            body_interface.SetPositionAndRotation(
                m_body->GetID(),
                to_jolt(transform.origin),
                to_jolt(glm::quat{transform.basis}),
                JPH::EActivation::DontActivate
                //(m_motion_mode != Motion_mode::e_static)
                //    ? JPH::EActivation::Activate
                //    : JPH::EActivation::DontActivate
            );
            break;
        }

        default: {
            log_physics_frame->error("bad motion mode");
            break;
        }
    }
}

void Jolt_rigid_body::teleport(const Transform& transform)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    // Motion-mode-independent instantaneous placement. Always SetPositionAndRotation
    // with DontActivate so no velocity is induced (in particular this bypasses the
    // MoveKinematic path that set_world_transform() takes for e_kinematic_physical).
    SPDLOG_LOGGER_TRACE(log_physics_frame, "{} teleport {}", m_debug_label, transform.origin);
    get_body_interface().SetPositionAndRotation(
        m_body->GetID(),
        to_jolt(transform.origin),
        to_jolt(glm::quat{transform.basis}),
        JPH::EActivation::DontActivate
    );
}

auto Jolt_rigid_body::get_linear_velocity() const -> glm::vec3
{
    if (m_body == nullptr) {
        return {};
    }

    return from_jolt(m_body->GetLinearVelocity());
}

void Jolt_rigid_body::set_linear_velocity(const glm::vec3& velocity)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    SPDLOG_LOGGER_TRACE(log_physics, "{} set linear velocity {}", m_debug_label, velocity);

    auto& body_interface = get_body_interface();
    body_interface.SetLinearVelocity(m_body->GetID(), to_jolt(velocity));
}

auto Jolt_rigid_body::get_angular_velocity() const -> glm::vec3
{
    if (m_body == nullptr) {
        return {};
    }

    return from_jolt(m_body->GetAngularVelocity());
}

void Jolt_rigid_body::set_angular_velocity(const glm::vec3& velocity)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    SPDLOG_LOGGER_TRACE(log_physics, "{} set angular velocity {}", m_debug_label, velocity);

    auto& body_interface = get_body_interface();
    body_interface.SetAngularVelocity(m_body->GetID(), to_jolt(velocity));
}

auto Jolt_rigid_body::get_linear_damping() const -> float
{
    if (m_body == nullptr) {
        return 0.0f;
    }
    if ((m_motion_mode == Motion_mode::e_static) || m_body->IsStatic()) {
        return 0.0f;
    }
    auto* motion_properties = m_body->GetMotionProperties();
    if (motion_properties == nullptr) {
        return 0.0f;
    }
    return motion_properties->GetLinearDamping();
}

void Jolt_rigid_body::set_damping(const float linear_damping, const float angular_damping)
{
    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    log_physics->trace("{} set damping linear = {}, angular = {}", m_debug_label, linear_damping, angular_damping);

    if ((m_motion_mode == Motion_mode::e_static) || m_body->IsStatic()) {
        log_physics->warn("set_damiping{} for static rigid body ignored");
        return;
    }

    auto* motion_properties = m_body->GetMotionProperties();
    if (motion_properties == nullptr) {
        log_physics->warn("{} no motion properties");
        return;
    }
    motion_properties->SetLinearDamping(linear_damping);
    motion_properties->SetAngularDamping(angular_damping);
}

auto Jolt_rigid_body::get_angular_damping() const -> float
{
    if (m_body == nullptr) {
        return 0.0f;
    }

    if ((m_motion_mode == Motion_mode::e_static) || m_body->IsStatic()) {
        return 0.0f;
    }

    auto* motion_properties = m_body->GetMotionProperties();
    if (motion_properties == nullptr) {
        return 0.0f;
    }
    return motion_properties->GetAngularDamping();
}

auto Jolt_rigid_body::get_local_inertia() const -> glm::mat4
{
    return from_jolt(m_mass_properties.mInertia);
}

auto Jolt_rigid_body::get_mass() const -> float
{
    return m_mass_properties.mMass;
}

void Jolt_rigid_body::set_mass_properties(
    const float      mass,
    const glm::mat4& inertia_tensor
)
{
    m_has_explicit_mass        = true;
    m_mass_properties.mMass    = mass;
    m_mass_properties.mInertia = to_jolt(inertia_tensor);

    if (m_body == nullptr) {
        log_physics->error("Fixed world body cannot be modified");
        return;
    }

    SPDLOG_LOGGER_TRACE(log_physics, "{} set mass = {}", m_debug_label, mass);

    write_mass_properties_to_body();
}

void Jolt_rigid_body::write_mass_properties_to_body()
{
    // A static body has motion properties too (mAllowDynamicOrKinematic): written always, a later switch to dynamic
    // simulates the mass get_mass() reports.
    JPH::MotionProperties* const motion_properties = (m_body != nullptr) ? m_body->GetMotionPropertiesUnchecked() : nullptr;
    if (motion_properties == nullptr) {
        return;
    }
    if (m_has_explicit_mass && (m_mass_properties.mMass == 0.0f)) {
        motion_properties->SetInverseMass(0.0f);
        motion_properties->SetInverseInertia(JPH::Vec3::sZero(), JPH::Quat::sIdentity());
        return;
    }
    motion_properties->SetMassProperties(JPH::EAllowedDOFs::All, m_mass_properties);
}

void Jolt_rigid_body::set_collision_shape(const std::shared_ptr<ICollision_shape>& collision_shape)
{
    std::shared_ptr<Jolt_collision_shape> jolt_collision_shape = std::static_pointer_cast<Jolt_collision_shape>(collision_shape);
    if (!jolt_collision_shape || (m_body == nullptr)) {
        log_physics->error("{} set_collision_shape() without a shape or a body", m_debug_label);
        return;
    }
    m_collision_shape = std::move(jolt_collision_shape);
    const JPH::ShapeRefC jolt_shape = m_collision_shape->get_jolt_shape();

    // The inertia follows the new shape; an explicit mass stays, an implicit one is the new shape's.
    const bool infinite_mass = m_has_explicit_mass && (m_mass_properties.mMass == 0.0f);
    m_shape_mass_properties = get_unit_density_mass_properties(*jolt_shape.GetPtr());
    const float mass = m_has_explicit_mass
        ? m_mass_properties.mMass
        : (m_shape_mass_properties.mMass * m_material_snapshot.density);
    m_mass_properties = m_shape_mass_properties;
    m_mass_properties.ScaleToMass(mass);
    if ((m_mass_properties.mMass == 0.0f) && !infinite_mass) {
        m_mass_properties.mMass = 1.0f;
    }

    const JPH::EActivation activation = (m_motion_mode == Motion_mode::e_dynamic)
        ? JPH::EActivation::Activate
        : JPH::EActivation::DontActivate;
    get_body_interface().SetShape(m_body->GetID(), jolt_shape.GetPtr(), false, activation);

    write_mass_properties_to_body();
}

auto Jolt_rigid_body::get_debug_label() const -> const char*
{
    return m_debug_label.c_str();
}

auto Jolt_rigid_body::is_active() const -> bool
{
    if (m_body == nullptr) {
        return false;
    }

    // TODO Check if this would be needed or useful.
    // if (m_motion_mode != Motion_mode::e_dynamic) {
    //     return false;
    // }

    return m_body->IsActive();
}

auto Jolt_rigid_body::get_allow_sleeping() const -> bool
{
    if (m_body == nullptr) {
        return false;
    }
    return m_body->GetAllowSleeping();
}

void Jolt_rigid_body::set_allow_sleeping(const bool value)
{
    if (m_body == nullptr) {
        log_physics->error("set_allow_sleeping called for fixed body");
        return;
    }
    log_physics->trace("{} set_allow_sleeping = {}", m_debug_label, value);
    m_body->SetAllowSleeping(value);
}

auto Jolt_rigid_body::get_jolt_body() const -> JPH::Body*
{
    return (m_body != nullptr)
        ? m_body
        : &JPH::Body::sFixedToWorld;
}

void Jolt_rigid_body::set_owner(void* owner)
{
    m_owner = owner;
}

auto Jolt_rigid_body::get_owner() const -> void*
{
    return m_owner;
}

auto Jolt_rigid_body::get_physics_material() const -> std::shared_ptr<Physics_material>
{
    return m_physics_material;
}

void Jolt_rigid_body::set_physics_material(const std::shared_ptr<Physics_material>& material)
{
    m_physics_material = material;
    update_material_snapshot();
    apply_material_to_body();
}

void Jolt_rigid_body::apply_material_to_body()
{
    // A static body keeps motion properties too, so a later switch to dynamic has the material's values.
    JPH::MotionProperties* motion_properties = (m_body != nullptr) ? m_body->GetMotionPropertiesUnchecked() : nullptr;
    if (motion_properties == nullptr) {
        return;
    }
    motion_properties->SetLinearDamping (m_material_snapshot.linear_damping);
    motion_properties->SetAngularDamping(m_material_snapshot.angular_damping);
    if (!m_has_explicit_mass && (m_shape_mass_properties.mMass > 0.0f)) {
        m_mass_properties = m_shape_mass_properties;
        m_mass_properties.ScaleToMass(m_shape_mass_properties.mMass * m_material_snapshot.density);
        write_mass_properties_to_body();
    }
}

auto Jolt_rigid_body::get_collision_filter() const -> std::shared_ptr<Collision_filter>
{
    return m_collision_filter;
}

void Jolt_rigid_body::set_collision_filter(const std::shared_ptr<Collision_filter>& filter)
{
    m_collision_filter = filter;
    if (m_body == nullptr) {
        return;
    }
    m_world.update_collision_group(*m_body, filter);
}

auto Jolt_rigid_body::get_material_snapshot() const -> const Physics_material_snapshot&
{
    return m_material_snapshot;
}

void Jolt_rigid_body::update_material_snapshot()
{
    if (m_physics_material) {
        m_material_snapshot.static_friction     = m_physics_material->get_static_friction();
        m_material_snapshot.dynamic_friction    = m_physics_material->get_dynamic_friction();
        m_material_snapshot.restitution         = m_physics_material->get_restitution();
        m_material_snapshot.friction_combine    = m_physics_material->get_friction_combine();
        m_material_snapshot.restitution_combine = m_physics_material->get_restitution_combine();
        m_material_snapshot.linear_damping      = m_physics_material->get_linear_damping();
        m_material_snapshot.angular_damping     = m_physics_material->get_angular_damping();
        m_material_snapshot.density             = m_physics_material->get_density();
        m_material_snapshot.has_material        = true;
    } else {
        m_material_snapshot = Physics_material_snapshot{};
    }
}

} // namespace erhe::physics

