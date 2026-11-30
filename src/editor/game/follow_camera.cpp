#include "game/follow_camera.hpp"

#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/transform.hpp"

#include <algorithm>

namespace editor {

Follow_camera::Follow_camera(const Follow_camera_settings& settings)
    : m_settings   {settings}
    , m_pitch      {settings.initial_pitch}
    , m_probe_shape{erhe::physics::ICollision_shape::create_sphere_shape_shared(settings.probe_radius)}
{
    // Level geometry only (D5 of doc/plans/simple_game.md): the player's own body and the other characters' pass.
    m_filter.characters = erhe::physics::Query_characters::ignore;
}

void Follow_camera::reset(const float yaw)
{
    m_yaw   = yaw;
    m_pitch = m_settings.initial_pitch;
}

void Follow_camera::look(const float dx, const float dy)
{
    m_yaw   = m_yaw - (dx * m_settings.look_radians_per_pixel);
    m_pitch = std::clamp(m_pitch - (dy * m_settings.look_radians_per_pixel), m_settings.min_pitch, m_settings.max_pitch);
}

auto Follow_camera::get_yaw() const -> float
{
    return m_yaw;
}

auto Follow_camera::get_pitch() const -> float
{
    return m_pitch;
}

auto Follow_camera::get_settings() const -> const Follow_camera_settings&
{
    return m_settings;
}

void Follow_camera::compute_pose(
    erhe::physics::IWorld&            world,
    const glm::vec3&                  feet,
    const float                       character_height,
    Follow_camera_pose&               out_pose
)
{
    const glm::quat rotation =
        glm::angleAxis(m_yaw,   glm::vec3{0.0f, 1.0f, 0.0f}) *
        glm::angleAxis(m_pitch, glm::vec3{1.0f, 0.0f, 0.0f});
    const glm::vec3 back  = rotation * glm::vec3{0.0f, 0.0f, 1.0f};
    const glm::vec3 pivot = feet + glm::vec3{0.0f, m_settings.pivot_height_fraction * character_height, 0.0f};

    const bool hit = world.cast_shape(
        *m_probe_shape.get(),
        erhe::physics::Transform{glm::mat3{1.0f}, pivot},
        back * m_settings.boom_length,
        m_filter,
        m_hit
    );
    const float boom_length = hit ? m_hit.distance : m_settings.boom_length;

    out_pose.pivot       = pivot;
    out_pose.position    = pivot + (back * boom_length);
    out_pose.rotation    = rotation;
    out_pose.boom_length = boom_length;
    out_pose.shortened   = hit;
}

} // namespace editor
