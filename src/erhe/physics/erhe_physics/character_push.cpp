#include "erhe_physics/character_push.hpp"

#include <algorithm>

namespace erhe::physics {

auto get_character_push_impulse(const Character_push_contact& contact, const float budget) -> float
{
    if (budget <= 0.0f) {
        return 0.0f;
    }
    const float approach_speed = glm::dot(contact.character_velocity - contact.body_point_velocity, contact.into_body);
    if (approach_speed <= 0.0f) {
        return 0.0f;
    }
    const glm::vec3 arm_cross_n          = glm::cross(contact.arm, contact.into_body);
    const float     inverse_normal_mass  = contact.inverse_mass + glm::dot(arm_cross_n, contact.inverse_inertia * arm_cross_n);
    if (inverse_normal_mass <= 0.0f) {
        return 0.0f;
    }
    return std::min(approach_speed / inverse_normal_mass, budget);
}

auto remove_push_along_gravity(const glm::vec3& impulse, const glm::vec3& gravity) -> glm::vec3
{
    const float gravity_length = glm::length(gravity);
    if (gravity_length <= 0.0f) {
        return impulse;
    }
    const glm::vec3 down  = gravity / gravity_length;
    const float     along = glm::dot(impulse, down);
    return (along > 0.0f) ? (impulse - (along * down)) : impulse;
}

Character_push_budget::Character_push_budget(const float max_impulse)
    : m_max_impulse{max_impulse}
{
}

auto Character_push_budget::get_remaining(const uint64_t body_key) const -> float
{
    for (int i = 0; i < m_count; ++i) {
        if (m_keys[static_cast<std::size_t>(i)] == body_key) {
            return m_max_impulse - m_spent[static_cast<std::size_t>(i)];
        }
    }
    return (m_count < capacity) ? m_max_impulse : 0.0f;
}

void Character_push_budget::spend(const uint64_t body_key, const float impulse)
{
    for (int i = 0; i < m_count; ++i) {
        if (m_keys[static_cast<std::size_t>(i)] == body_key) {
            m_spent[static_cast<std::size_t>(i)] += impulse;
            return;
        }
    }
    if (m_count < capacity) {
        m_keys [static_cast<std::size_t>(m_count)] = body_key;
        m_spent[static_cast<std::size_t>(m_count)] = impulse;
        ++m_count;
    }
}

} // namespace erhe::physics
