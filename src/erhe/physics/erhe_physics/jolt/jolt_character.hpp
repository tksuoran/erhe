#pragma once

#include "erhe_physics/character_bodies.hpp"
#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/iworld.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Reference.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>

#include <memory>
#include <optional>

namespace erhe::physics {

class Jolt_world;

class Jolt_character : public ICharacter
{
public:
    Jolt_character(Jolt_world& world, const Character_create_info& create_info);
    ~Jolt_character() noexcept override;

    // Implements ICharacter
    void set_linear_velocity(const glm::vec3& velocity) override;
    auto get_linear_velocity() const -> glm::vec3       override;
    auto get_achieved_velocity() const -> glm::vec3     override;
    void update             (float dt)                  override;
    void set_collision_filter(const std::shared_ptr<Collision_filter>& filter) override;
    auto get_position       () const -> glm::vec3       override;
    void set_position       (const glm::vec3& position) override;
    auto get_ground_state   () const -> Character_ground_state override;
    auto is_supported       () const -> bool            override;
    auto get_ground_normal  () const -> glm::vec3       override;
    auto get_ground_velocity() const -> glm::vec3       override;
    auto get_ground_body    () const -> IRigid_body*    override;
    auto find_walkable_floor  () -> std::optional<glm::vec3> override;
    auto get_body           () const -> IRigid_body*    override;
    auto get_touch_sensor   () const -> IRigid_body*    override;

private:
    void refresh_contacts();
    void push_bodies(float dt);
    [[nodiscard]] auto is_steep_without_floor() -> bool;

    Jolt_world&                                   m_world;
    std::shared_ptr<Collision_filter>             m_collision_filter;
    JPH::CollisionGroup                           m_collision_group;
    Scene_query_filter                            m_floor_query_filter;
    float                                         m_radius;
    float                                         m_max_climb;
    JPH::CharacterVirtual::ExtendedUpdateSettings m_update_settings;
    JPH::Ref<JPH::CharacterVirtual>               m_character;
    glm::vec3                                     m_achieved_velocity{0.0f};
    float                                         m_mass;
    float                                         m_max_push_force;
    std::unique_ptr<Character_bodies>             m_bodies;
};

} // namespace erhe::physics
