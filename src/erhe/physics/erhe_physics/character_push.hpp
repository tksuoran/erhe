#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>

namespace erhe::physics {

// A dynamic body touched by a character at one contact; doc/erhe/physics.md "Characters" (pushing).
class Character_push_contact
{
public:
    glm::vec3 character_velocity {0.0f};
    glm::vec3 body_point_velocity{0.0f}; // of the body at the contact point
    glm::vec3 into_body          {0.0f}; // unit contact normal, from the character into the body
    glm::vec3 arm                {0.0f}; // contact point minus the body's center of mass
    float     inverse_mass       {0.0f};
    glm::mat3 inverse_inertia    {0.0f}; // world space
};

// The impulse along into_body that brings the body's velocity at the contact up to the character's, at most budget.
[[nodiscard]] auto get_character_push_impulse(const Character_push_contact& contact, float budget) -> float;

// The ground body carries the weight and nothing more along gravity: the push on it loses its part along gravity.
[[nodiscard]] auto remove_push_along_gravity(const glm::vec3& impulse, const glm::vec3& gravity) -> glm::vec3;

// The push bound, max_push_force * dt per body and update(), over all the body's contacts.
class Character_push_budget
{
public:
    static constexpr int capacity = 64;

    explicit Character_push_budget(float max_impulse);

    // A body past the capacity gets no budget, so the bound always holds.
    [[nodiscard]] auto get_remaining(uint64_t body_key) const -> float;
    void               spend        (uint64_t body_key, float impulse);

private:
    float                            m_max_impulse;
    std::array<uint64_t, capacity>   m_keys {};
    std::array<float,    capacity>   m_spent{};
    int                              m_count{0};
};

} // namespace erhe::physics
