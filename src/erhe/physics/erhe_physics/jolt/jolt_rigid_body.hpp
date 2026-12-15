#pragma once

#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_material.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/Body.h>

namespace JPH {
    class Body;
    class BodyInterface;
}

namespace erhe::physics {

class Jolt_collision_shape;
class Jolt_world;

// POD copy of the assigned Physics_material, read without locks by the
// world's contact listener (Jolt worker threads) during update_fixed_step().
// Updated only at body creation and from set_physics_material(), which must
// be called outside update_fixed_step(). The defaults are the material
// defaults, so a body without a material reads the same values.
class Physics_material_snapshot
{
public:
    float        static_friction    {c_default_friction};
    float        dynamic_friction   {c_default_friction};
    float        restitution        {c_default_restitution};
    Combine_mode friction_combine   {Combine_mode::e_average};
    Combine_mode restitution_combine{Combine_mode::e_average};
    float        linear_damping     {c_default_linear_damping};
    float        angular_damping    {c_default_angular_damping};
    float        density            {c_default_density};
    bool         has_material       {false};
};

class Jolt_rigid_body : public IRigid_body
{
public:
    Jolt_rigid_body(
        Jolt_world&                    world,
        const IRigid_body_create_info& create_info
    );
    ~Jolt_rigid_body() noexcept override;

    // Implements IRigid_body
    auto get_angular_damping         () const -> float                             override;
    auto get_angular_velocity        () const -> glm::vec3                         override;
    auto get_center_of_mass          () const -> glm::vec3                         override;
    auto get_center_of_mass_transform() const -> Transform                         override;
    auto get_collision_shape         () const -> std::shared_ptr<ICollision_shape> override;
    auto get_debug_label             () const -> const char*                       override;
    auto get_friction                () const -> float                             override;
    auto get_gravity_factor          () const -> float                             override;
    auto get_linear_damping          () const -> float                             override;
    auto get_linear_velocity         () const -> glm::vec3                         override;
    auto get_local_inertia           () const -> glm::mat4                         override;
    auto get_mass                    () const -> float                             override;
    auto get_motion_mode             () const -> Motion_mode                       override;
    auto get_restitution             () const -> float                             override;
    auto get_world_transform         () const -> glm::mat4                         override;
    auto get_world_bounds            () const -> erhe::math::Aabb                  override;
    auto is_active                   () const -> bool                              override;
    auto get_allow_sleeping          () const -> bool                              override;
    auto get_physics_material        () const -> std::shared_ptr<Physics_material> override;
    auto get_collision_filter        () const -> std::shared_ptr<Collision_filter> override;

    void begin_move                  ()                                            override; // Disables deactivation
    void end_move                    ()                                            override; // Sets active, clears disable deactivation
    void apply_force                 (const glm::vec3& force)                           override;
    void apply_force_at              (const glm::vec3& force, const glm::vec3& point)   override;
    void apply_torque                (const glm::vec3& torque)                          override;
    void clear_forces                ()                                                 override;
    void apply_impulse               (const glm::vec3& impulse)                         override;
    void apply_impulse_at            (const glm::vec3& impulse, const glm::vec3& point) override;
    void set_angular_velocity        (const glm::vec3& velocity)                   override;
    void set_damping                 (float linear_damping, float angular_damping) override;
    void set_friction                (float friction)                              override;
    void set_gravity_factor          (float gravity_factor)                        override;
    void set_linear_velocity         (const glm::vec3& velocity)                   override;
    void set_mass_properties         (float mass, const glm::mat4& local_inertia)  override;
    void set_collision_shape         (const std::shared_ptr<ICollision_shape>& collision_shape) override;
    void set_motion_mode             (Motion_mode motion_mode)                     override;
    void set_restitution             (float restitution)                           override;
    void set_world_transform         (const Transform& transform)                  override;
    void teleport                    (const Transform& transform)                  override;
    void set_allow_sleeping          (bool value)                                  override;
    void set_owner                   (void* owner)                                 override;
    auto get_owner                   () const -> void*                             override;
    void set_physics_material        (const std::shared_ptr<Physics_material>& material) override;
    void set_collision_filter        (const std::shared_ptr<Collision_filter>& filter)   override;

    // Public API
    auto get_jolt_body() const -> JPH::Body*;
    [[nodiscard]] auto get_character     () const -> const ICharacter*;
    [[nodiscard]] auto get_character_role() const -> Character_body_role;

    // Read by the world's contact listener on Jolt worker threads; see
    // Physics_material_snapshot.
    [[nodiscard]] auto get_material_snapshot() const -> const Physics_material_snapshot&;

private:
    [[nodiscard]] auto get_body_interface() const -> JPH::BodyInterface&;
    void update_material_snapshot();
    // Pushes the snapshot's damping to the body and, while the body has no
    // explicit mass, re-derives the mass from the snapshot's density.
    void apply_material_to_body();
    // m_mass_properties into the body's motion properties, whatever its motion type; an explicit 0 is infinite mass.
    void write_mass_properties_to_body();

    JPH::Body*                            m_body            {nullptr};
    void*                                 m_owner           {nullptr};
    Jolt_world&                           m_world;
    JPH::MassProperties                   m_mass_properties;
    // The shape's own mass properties (inertia override applied): what the
    // mass is derived from while no explicit mass is set.
    JPH::MassProperties                   m_shape_mass_properties;
    bool                                  m_has_explicit_mass{false};
    std::shared_ptr<Jolt_collision_shape> m_collision_shape;
    Motion_mode                           m_motion_mode     {Motion_mode::e_kinematic_non_physical};
    std::string                           m_debug_label;
    std::shared_ptr<Physics_material>     m_physics_material;
    std::shared_ptr<Collision_filter>     m_collision_filter;
    Physics_material_snapshot             m_material_snapshot;
    const ICharacter*                     m_character       {nullptr};
    Character_body_role                   m_character_role  {Character_body_role::none};
};

} // namespace erhe::physics
