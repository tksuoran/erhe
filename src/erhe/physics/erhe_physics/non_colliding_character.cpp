#include "erhe_physics/non_colliding_character.hpp"

namespace erhe::physics {

Non_colliding_character::Non_colliding_character(const Character_create_info& create_info)
    : m_position{create_info.position}
{
}

Non_colliding_character::~Non_colliding_character() noexcept = default;

void Non_colliding_character::set_linear_velocity(const glm::vec3& velocity)
{
    m_linear_velocity = velocity;
}

auto Non_colliding_character::get_linear_velocity() const -> glm::vec3
{
    return m_linear_velocity;
}

auto Non_colliding_character::get_achieved_velocity() const -> glm::vec3
{
    return m_achieved_velocity;
}

void Non_colliding_character::update(const float dt)
{
    m_position          += m_linear_velocity * dt;
    m_achieved_velocity  = m_linear_velocity;
}

void Non_colliding_character::set_collision_filter(const std::shared_ptr<Collision_filter>& filter)
{
    static_cast<void>(filter);
}

auto Non_colliding_character::get_position() const -> glm::vec3
{
    return m_position;
}

void Non_colliding_character::set_position(const glm::vec3& position)
{
    m_position          = position;
    m_achieved_velocity = glm::vec3{0.0f};
}

auto Non_colliding_character::get_ground_state() const -> Character_ground_state
{
    return Character_ground_state::in_air;
}

auto Non_colliding_character::is_supported() const -> bool
{
    return false;
}

auto Non_colliding_character::get_ground_normal() const -> glm::vec3
{
    return glm::vec3{0.0f};
}

auto Non_colliding_character::get_ground_velocity() const -> glm::vec3
{
    return glm::vec3{0.0f};
}

auto Non_colliding_character::get_ground_body() const -> IRigid_body*
{
    return nullptr;
}

auto Non_colliding_character::find_walkable_floor() -> std::optional<glm::vec3>
{
    return {};
}

auto Non_colliding_character::get_body() const -> IRigid_body*
{
    return nullptr;
}

auto Non_colliding_character::get_touch_sensor() const -> IRigid_body*
{
    return nullptr;
}

} // namespace erhe::physics
