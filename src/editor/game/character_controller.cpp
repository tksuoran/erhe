#include "game/character_controller.hpp"
#include "game/character_input.hpp"

#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/iworld.hpp"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>

namespace editor {

using erhe::physics::Character_ground_state;

namespace {

[[nodiscard]] auto horizontal(const glm::vec3& v) -> glm::vec3
{
    return glm::vec3{v.x, 0.0f, v.z};
}

[[nodiscard]] auto steps_of(const float seconds, const float dt) -> int
{
    return static_cast<int>(std::lround(seconds / dt));
}

// Into [-pi, pi].
[[nodiscard]] auto wrap_angle(const float angle) -> float
{
    return std::remainder(angle, glm::two_pi<float>());
}

[[nodiscard]] auto approach(const glm::vec3& from, const glm::vec3& to, const float max_delta) -> glm::vec3
{
    const glm::vec3 delta  = to - from;
    const float     length = glm::length(delta);
    if (length <= max_delta) {
        return to;
    }
    return from + (delta * (max_delta / length));
}

// In the ground plane with the direction seen from above and the speed of the horizontal velocity.
[[nodiscard]] auto walk_velocity_on_ground(const glm::vec3& horizontal_velocity, const glm::vec3& ground_normal) -> glm::vec3
{
    const float speed = glm::length(horizontal_velocity);
    if ((speed == 0.0f) || (ground_normal.y <= 0.0f)) {
        return horizontal_velocity;
    }
    const float     rise = -((horizontal_velocity.x * ground_normal.x) + (horizontal_velocity.z * ground_normal.z)) / ground_normal.y;
    const glm::vec3 along{horizontal_velocity.x, rise, horizontal_velocity.z};
    return along * (speed / glm::length(along));
}

} // anonymous namespace

Character_controller::Character_controller(
    erhe::physics::IWorld&                                   world,
    const Character_settings&                                settings,
    const glm::vec3&                                         position,
    const float                                              yaw,
    const std::shared_ptr<erhe::physics::Collision_filter>& collision_filter
)
    : m_world        {world}
    , m_settings     {settings}
    , m_cos_max_slope{std::cos(glm::radians(settings.max_slope))}
    , m_yaw          {wrap_angle(yaw)}
{
    m_query_filter.collision_filter = collision_filter;

    erhe::physics::Character_create_info create_info;
    create_info.radius           = settings.radius;
    create_info.height           = settings.height;
    create_info.max_slope_angle  = glm::radians(settings.max_slope);
    create_info.max_climb        = settings.max_climb;
    create_info.mass             = settings.mass;
    create_info.max_push_force   = settings.max_push_force;
    create_info.position         = position;
    create_info.collision_filter = collision_filter;
    m_character = world.create_character(create_info);
    m_state.steps_since_grounded = find_walkable_ground() ? 0 : c_character_never_grounded;
    refresh_state();
}

Character_controller::~Character_controller() noexcept = default;

void Character_controller::update_fixed_step(const Character_input& input, const float dt)
{
    // Gravity along -Y (doc/editor/character_controller.md "Velocity model").
    const float     gravity         = -m_world.get_gravity().y;
    const bool      was_grounded    = m_state.is_grounded();
    const glm::vec3 ground_velocity = m_character->get_ground_velocity();
    const bool      on_steep_ground = (m_character->get_ground_state() == Character_ground_state::on_steep_ground);
    // Grounded over a stair nosing or the foot of a steep slope still slides down onto the walkable ground below.
    const bool      standing        = was_grounded && !on_steep_ground;

    if (input.facing_yaw.has_value()) {
        const float max_turn   = glm::radians(m_settings.turn_rate) * dt;
        const float difference = wrap_angle(input.facing_yaw.value() - m_yaw);
        m_yaw = wrap_angle(m_yaw + std::clamp(difference, -max_turn, max_turn));
    }

    if (input.jump_pressed) {
        m_jump_buffer_steps = steps_of(m_settings.jump_buffer_time, dt) + 1;
    }

    glm::vec3   move        = horizontal(input.move_direction);
    const float move_length = glm::length(move);
    if (move_length > 1.0f) {
        move /= move_length;
    }
    const float     speed_scale = std::clamp(input.speed_scale, 0.0f, m_settings.max_speed_scale);
    const glm::vec3 target      = move * (m_settings.walk_speed * speed_scale);
    const bool      has_target  = (target.x != 0.0f) || (target.z != 0.0f);

    // Walking up steep ground is stopped by ICharacter, and leaving it resets the own velocity to the achieved one.
    if (was_grounded) {
        const float rate = has_target ? m_settings.ground_acceleration : m_settings.ground_braking;
        m_move_velocity = approach(m_move_velocity, target, rate * dt);
    } else if (has_target) {
        m_move_velocity = approach(m_move_velocity, target, m_settings.ground_acceleration * m_settings.air_control * dt);
    }

    const int  coyote_steps = steps_of(m_settings.coyote_time, dt);
    const bool can_jump     = !m_jumped_since_grounded && (m_state.steps_since_grounded <= coyote_steps) && (gravity > 0.0f);
    const bool jump         = (m_jump_buffer_steps > 0) && can_jump;
    if (jump) {
        // Half a step of gravity on the jump step keeps the apex at jump_height for any step length.
        m_vertical_velocity     = std::sqrt(2.0f * gravity * m_settings.jump_height) - (0.5f * gravity * dt);
        m_jumped_since_grounded = true;
        m_jump_buffer_steps     = 0;
    } else if (!standing) {
        m_vertical_velocity = std::max(m_vertical_velocity - (gravity * dt), -m_settings.terminal_fall_speed);
    }

    glm::vec3 velocity{0.0f};
    if (standing && !jump) {
        // One step of gravity presses the character onto the ground, along its normal so it does not creep down a slope.
        velocity = walk_velocity_on_ground(m_move_velocity, m_walk_normal) + ground_velocity - (m_walk_normal * (gravity * dt));
    } else {
        velocity = m_move_velocity + glm::vec3{0.0f, m_vertical_velocity, 0.0f};
        if (was_grounded) {
            velocity += ground_velocity;
        }
    }

    m_character->set_linear_velocity(velocity);
    m_character->update(dt);

    const Character_ground_state ground_state = m_character->get_ground_state();
    const bool grounded = (m_vertical_velocity <= 0.0f) && find_walkable_ground();
    if (grounded) {
        if (!was_grounded) {
            // Landing: the own velocities become relative to the new ground.
            const glm::vec3 new_ground_velocity = m_character->get_ground_velocity();
            m_move_velocity     -= horizontal(new_ground_velocity);
            m_vertical_velocity -= new_ground_velocity.y;
        }
        if (ground_state == Character_ground_state::on_ground) {
            m_vertical_velocity = 0.0f;
        }
        m_jumped_since_grounded      = false;
        m_state.steps_since_grounded = 0;
    } else {
        if (was_grounded) {
            m_move_velocity     += horizontal(ground_velocity);
            m_vertical_velocity += ground_velocity.y;
        }
        if (m_state.steps_since_grounded < c_character_never_grounded) {
            ++m_state.steps_since_grounded;
        }
        if (ground_state != Character_ground_state::on_steep_ground) {
            // In the air, what the move did not achieve was taken by a ceiling, a wall or a floor.
            const glm::vec3 achieved = m_character->get_achieved_velocity();
            if ((m_vertical_velocity > 0.0f) && (achieved.y < m_vertical_velocity)) {
                m_vertical_velocity = std::max(achieved.y, 0.0f);
            } else if ((m_vertical_velocity < 0.0f) && (achieved.y > m_vertical_velocity)) {
                m_vertical_velocity = std::min(achieved.y, 0.0f);
            }
            const glm::vec3 achieved_horizontal = horizontal(achieved);
            if (glm::length(achieved_horizontal) < glm::length(m_move_velocity)) {
                m_move_velocity = achieved_horizontal;
            }
        }
    }

    if (m_jump_buffer_steps > 0) {
        --m_jump_buffer_steps;
    }
    refresh_state();
}

void Character_controller::teleport(const glm::vec3& position, const float yaw)
{
    m_character->set_position(position);
    m_character->set_linear_velocity(glm::vec3{0.0f});
    m_move_velocity         = glm::vec3{0.0f};
    m_vertical_velocity     = 0.0f;
    m_yaw                   = wrap_angle(yaw);
    m_jump_buffer_steps     = 0;
    m_jumped_since_grounded = false;
    m_state.steps_since_grounded = find_walkable_ground() ? 0 : c_character_never_grounded;
    refresh_state();
}

auto Character_controller::find_walkable_ground() -> bool
{
    const Character_ground_state ground_state = m_character->get_ground_state();
    if (ground_state == Character_ground_state::on_ground) {
        m_walk_normal = m_character->get_ground_normal();
        return true;
    }
    if (ground_state != Character_ground_state::on_steep_ground) {
        return false;
    }
    // Rolling over a convex edge (a stair nosing) counts when walkable ground lies within the climb below the feet.
    erhe::physics::Scene_query_hit hit;
    m_world.cast_ray(m_character->get_position(), glm::vec3{0.0f, -m_settings.max_climb, 0.0f}, m_query_filter, hit);
    if (!hit.has_hit || (hit.normal.y < m_cos_max_slope)) {
        return false;
    }
    m_walk_normal = hit.normal;
    return true;
}

void Character_controller::refresh_state()
{
    m_state.position        = m_character->get_position();
    m_state.velocity        = m_character->get_achieved_velocity();
    m_state.yaw             = m_yaw;
    m_state.ground_state    = m_character->get_ground_state();
    m_state.ground_normal   = m_character->get_ground_normal();
    m_state.ground_velocity = m_character->get_ground_velocity();
    m_state.ground_body     = m_character->get_ground_body();
}

auto Character_controller::get_state() const -> const Character_state&
{
    return m_state;
}

auto Character_controller::get_settings() const -> const Character_settings&
{
    return m_settings;
}

auto Character_controller::get_character() -> erhe::physics::ICharacter&
{
    return *m_character;
}

} // namespace editor
