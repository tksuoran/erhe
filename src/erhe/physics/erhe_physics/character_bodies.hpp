#pragma once

#include "erhe_physics/irigid_body.hpp"

#include <glm/glm.hpp>

#include <memory>

namespace erhe::physics {

class Character_create_info;
class ICharacter;
class IRigid_body;
class IWorld;

// One body of a pair as the character rule sees it.
class Character_pair_side
{
public:
    const ICharacter*   character{nullptr};
    Character_body_role role     {Character_body_role::none};
    bool                is_sensor{false};
};

// For a pair where at least one body is a character's: a character's body interacts only with a sensor that is no
// character's and with another character's touch sensor; a touch sensor only with another character's body. A pair
// that does not interact neither collides nor overlaps (doc/erhe/physics.md "Characters").
[[nodiscard]] auto do_character_bodies_interact(const Character_pair_side& a, const Character_pair_side& b) -> bool;

// The bodies a character owns in its world: its body (a kinematic capsule at the character's capsule) and the
// optional touch sensor. Both backends' characters place them after each move.
class Character_bodies
{
public:
    Character_bodies(IWorld& world, const ICharacter& character, const Character_create_info& create_info);
    ~Character_bodies() noexcept;

    Character_bodies           (const Character_bodies&) = delete;
    Character_bodies& operator=(const Character_bodies&) = delete;

    // Outside IWorld::update_fixed_step(): both bodies to the feet, without velocity.
    void place(const glm::vec3& feet);

    [[nodiscard]] auto get_body        () const -> IRigid_body*;
    [[nodiscard]] auto get_touch_sensor() const -> IRigid_body*;

private:
    IWorld&                      m_world;
    float                        m_center_height{0.0f}; // feet to the capsule's center
    std::shared_ptr<IRigid_body> m_body;
    std::shared_ptr<IRigid_body> m_touch_sensor;
};

} // namespace erhe::physics
