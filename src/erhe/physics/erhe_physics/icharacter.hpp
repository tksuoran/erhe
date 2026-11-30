#pragma once

#include <glm/glm.hpp>

#include <memory>
#include <optional>

namespace erhe::physics {

class Collision_filter;
class IRigid_body;

// Follows JPH::CharacterBase::EGroundState.
enum class Character_ground_state : unsigned int {
    on_ground       = 0, // supported by ground it can walk on
    on_steep_ground = 1, // supported by ground steeper than the maximum slope
    not_supported   = 2, // touching something that does not support it
    in_air          = 3  // touching nothing
};

static constexpr const char* c_character_ground_state_strings[] = {
    "On Ground",
    "On Steep Ground",
    "Not Supported",
    "In Air"
};

[[nodiscard]] inline auto c_str(const Character_ground_state ground_state) -> const char*
{
    return c_character_ground_state_strings[static_cast<unsigned int>(ground_state)];
}

// An upright (Y up) capsule; doc/erhe/physics.md "Characters".
class Character_create_info
{
public:
    float                             radius          {0.3f};
    float                             height          {1.8f};       // feet to the top of the capsule, at least 2 * radius
    float                             max_slope_angle {0.7853982f}; // radians from up
    float                             max_climb       {0.4f};       // the highest ledge it steps up, and how far it sticks to the floor walking down
    float                             mass            {70.0f};      // kg, pushes down on what it stands on
    float                             max_push_force  {100.0f};     // N, the most it pushes a dynamic body with
    glm::vec3                         position        {0.0f};       // feet, world space
    std::shared_ptr<Collision_filter> collision_filter{};           // none collides like a body without a filter
    std::optional<float>              touch_sensor_margin{};        // with a value, a touch sensor this much larger than the capsule
};

class ICharacter
{
public:
    virtual ~ICharacter() noexcept;

    // World space; the caller composes it, gravity included. get_linear_velocity() returns the velocity set.
    virtual void set_linear_velocity(const glm::vec3& velocity) = 0;
    [[nodiscard]] virtual auto get_linear_velocity() const -> glm::vec3 = 0;

    // The last update()'s displacement over its dt; zero before the first update() and after set_position().
    [[nodiscard]] virtual auto get_achieved_velocity() const -> glm::vec3 = 0;

    // Moves by the velocity for dt; called outside IWorld::update_fixed_step().
    virtual void update(float dt) = 0;

    // Like IRigid_body::set_collision_filter(): assigning recompiles the filter from its current contents.
    virtual void set_collision_filter(const std::shared_ptr<Collision_filter>& filter) = 0;

    // The feet, the bottom point of the capsule, in world space.
    [[nodiscard]] virtual auto get_position() const -> glm::vec3 = 0;
    // Teleport: places the feet without sweeping and refreshes the ground state.
    virtual void set_position(const glm::vec3& position) = 0;

    [[nodiscard]] virtual auto get_ground_state   () const -> Character_ground_state = 0;
    [[nodiscard]] virtual auto is_supported       () const -> bool                   = 0;
    [[nodiscard]] virtual auto get_ground_normal  () const -> glm::vec3              = 0;
    [[nodiscard]] virtual auto get_ground_velocity() const -> glm::vec3              = 0;
    [[nodiscard]] virtual auto get_ground_body    () const -> IRigid_body*           = 0;

    // The walkable floor under the character: on walkable ground the average normal of the walkable contacts (the
    // ground normal also averages steep ones); on steep ground (a nosing, the foot of a slope) the normal of walkable
    // ground within max_climb below the feet, cast from the bottom sphere's center; none otherwise. Called outside
    // IWorld::update_fixed_step().
    [[nodiscard]] virtual auto find_walkable_floor() -> std::optional<glm::vec3> = 0;

    // The character's body in its world, which sensors and scene queries see and nothing collides with; null on the
    // null backend (doc/erhe/physics.md "Characters").
    [[nodiscard]] virtual auto get_body        () const -> IRigid_body* = 0;
    // The sensor of Character_create_info::touch_sensor_margin, or null.
    [[nodiscard]] virtual auto get_touch_sensor() const -> IRigid_body* = 0;
};

} // namespace erhe::physics
