#pragma once

#include "erhe_physics/icharacter.hpp"

namespace erhe::physics {

// The character of the backends without a character mover (null, Box3D): it moves by its velocity and touches nothing.
class Non_colliding_character : public ICharacter
{
public:
    explicit Non_colliding_character(const Character_create_info& create_info);
    ~Non_colliding_character() noexcept override;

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
    auto find_walkable_floor() -> std::optional<glm::vec3> override;
    auto get_body           () const -> IRigid_body*    override;
    auto get_touch_sensor   () const -> IRigid_body*    override;

private:
    glm::vec3 m_position       {0.0f};
    glm::vec3 m_linear_velocity{0.0f};
    glm::vec3 m_achieved_velocity{0.0f};
};

} // namespace erhe::physics
