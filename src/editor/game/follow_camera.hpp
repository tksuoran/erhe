#pragma once

#include "erhe_physics/iworld.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <memory>

namespace erhe::physics {
    class ICollision_shape;
    class IRigid_body;
}

namespace editor {

// Meters and radians (doc/editor/game.md "Follow camera").
class Follow_camera_settings
{
public:
    float boom_length           {4.0f};
    float probe_radius          {0.2f};   // the sphere cast along the boom keeps the camera this far from geometry
    float pivot_height_fraction {0.9f};   // of the character's height, above its feet
    float initial_pitch         {-0.35f}; // below the horizon is negative
    float min_pitch             {-1.4f};
    float max_pitch             {1.0f};
    float look_radians_per_pixel{0.005f};
};

// The camera's pose for one character pose.
class Follow_camera_pose
{
public:
    glm::vec3 pivot      {0.0f}; // the point the camera looks at
    glm::vec3 position   {0.0f};
    glm::quat rotation   {1.0f, 0.0f, 0.0f, 0.0f}; // the camera looks along its -Z
    float     boom_length{0.0f}; // pivot to position
    bool      shortened  {false};
};

// A third person orbit camera: yaw and pitch about a pivot above the character's feet, on a boom that a sphere
// cast shortens so level geometry does not come between the camera and the character.
class Follow_camera
{
public:
    explicit Follow_camera(const Follow_camera_settings& settings = Follow_camera_settings{});

    // Behind a character facing `yaw`, at the initial pitch.
    void reset(float yaw);
    // Mouse motion in pixels: right turns right, down looks down.
    void look(float dx, float dy);

    [[nodiscard]] auto get_yaw     () const -> float;
    [[nodiscard]] auto get_pitch   () const -> float;
    [[nodiscard]] auto get_settings() const -> const Follow_camera_settings&;

    // Outside IWorld::update_fixed_step(); ignored_body is the character's own body, when it has one.
    void compute_pose(
        erhe::physics::IWorld&             world,
        const glm::vec3&                   feet,
        float                              character_height,
        const erhe::physics::IRigid_body*  ignored_body,
        Follow_camera_pose&                out_pose
    );

private:
    Follow_camera_settings                           m_settings;
    float                                            m_yaw  {0.0f};
    float                                            m_pitch{0.0f};
    std::shared_ptr<erhe::physics::ICollision_shape> m_probe_shape;
    erhe::physics::Scene_query_filter                m_filter;
    erhe::physics::Scene_query_hit                   m_hit;
};

} // namespace editor
