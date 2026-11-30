#pragma once

#include "erhe_physics/iworld.hpp"

#include <memory>
#include <vector>

namespace erhe::physics {

class ICollision_shape;

class Null_world : public IWorld
{
public:
    ~Null_world() noexcept override;

    // Implements IWorld
    auto create_rigid_body       (const IRigid_body_create_info& create_info) -> IRigid_body*                 override;
    auto create_rigid_body_shared(const IRigid_body_create_info& create_info) -> std::shared_ptr<IRigid_body> override;

    auto get_gravity         () const -> glm::vec3                override;
    auto get_rigid_body_count() const -> std::size_t              override;
    auto get_constraint_count() const -> std::size_t              override;
    auto describe            () const -> std::vector<std::string> override;
    void update_fixed_step   (double dt)                          override;
    void set_gravity         (const glm::vec3& gravity)           override;
    void add_rigid_body      (IRigid_body* rigid_body)            override;
    void remove_rigid_body   (IRigid_body* rigid_body)            override;
    void add_constraint      (IConstraint* constraint)            override;
    void remove_constraint   (IConstraint* constraint)            override;
    void debug_draw          (IDebug_draw& debug_draw, glm::vec3 camera_position) override;
    void sanity_check        ()                                   override;

    void set_on_body_activated  (std::function<void(IRigid_body*)> callback) override;
    void set_on_body_deactivated(std::function<void(IRigid_body*)> callback) override;
    void for_each_active_body   (std::function<void(IRigid_body*)> callback) override;
    void activate_bodies_in_box (const erhe::math::Aabb& world_box) override;

    void set_on_trigger_enter   (std::function<void(const Trigger_event&)> callback) override;
    void set_on_trigger_exit    (std::function<void(const Trigger_event&)> callback) override;
    void set_collision_enabled  (IRigid_body* rigid_body_a, IRigid_body* rigid_body_b, bool enabled) override;

    auto save_state      () -> std::unique_ptr<State> override;
    void restore_state   (State& state)               override;
    auto would_bodies_intersect    (const IRigid_body& body_a, const Transform& transform_a, const IRigid_body& body_b, const Transform& transform_b, float penetration_tolerance) const -> bool override;
    auto would_body_intersect_world(const IRigid_body& body, const Transform& transform, float penetration_tolerance) const -> bool override;
    auto cast_ray        (const glm::vec3& origin, const glm::vec3& translation, const Scene_query_filter& filter, Scene_query_hit& hit) -> bool override;
    auto cast_shape      (const ICollision_shape& shape, const Transform& start, const glm::vec3& translation, const Scene_query_filter& filter, Scene_query_hit& hit) -> bool override;
    auto create_character(const Character_create_info& create_info) -> std::unique_ptr<ICharacter> override;

private:
    glm::vec3                 m_gravity        {0.0f, -9.81f, 0.0f}; // the simulating backends' default

    std::vector<IRigid_body*> m_rigid_bodies;
    std::vector<IConstraint*> m_constraints;

    std::vector<std::shared_ptr<ICollision_shape>> m_collision_shapes;

    std::function<void(const Trigger_event&)> m_on_trigger_enter_callback;
    std::function<void(const Trigger_event&)> m_on_trigger_exit_callback;
};

} // namespace erhe::physics
