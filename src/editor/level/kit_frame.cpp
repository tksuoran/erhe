#include "level/kit_frame.hpp"

#include <cmath>

namespace editor {

auto make_kit_frame(const glm::mat4& matrix) -> Kit_frame
{
    return Kit_frame{.origin = glm::vec3{matrix[3]}, .x = glm::vec3{matrix[0]}, .y = glm::vec3{matrix[1]}, .z = glm::vec3{matrix[2]}};
}

auto take_kit_frame_scale(const Kit_frame& frame, float& out_scale) -> Kit_frame
{
    out_scale = glm::length(frame.x);
    return Kit_frame{.origin = frame.origin, .x = frame.x / out_scale, .y = frame.y / out_scale, .z = frame.z / out_scale};
}

auto make_kit_frame_turned(const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame
{
    return Kit_frame{.origin = origin, .x = direction, .y = kit_y_axis, .z = glm::cross(direction, kit_y_axis)};
}

auto make_kit_frame_leaning(const glm::vec3& origin, const glm::vec2& lean) -> Kit_frame
{
    return Kit_frame{.origin = origin, .x = kit_x_axis, .y = glm::vec3{lean.x, 1.0f, lean.y}, .z = kit_z_axis};
}

auto make_kit_frame_sloping(const glm::vec3& origin, const float slope) -> Kit_frame
{
    return Kit_frame{.origin = origin, .x = kit_x_axis, .y = kit_y_axis, .z = glm::vec3{0.0f, slope, 1.0f}};
}

auto make_kit_frame_rising(const glm::vec3& origin, const float rise) -> Kit_frame
{
    return Kit_frame{.origin = origin, .x = glm::vec3{1.0f, rise, 0.0f}, .y = kit_y_axis, .z = kit_z_axis};
}

auto make_kit_frame_along(const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame
{
    glm::vec3 x = -kit_y_axis;
    if (direction.y != 0.0f) {
        x = -kit_y_axis + (direction * direction.y);
        if (glm::length(x) < 1.0e-4f) {
            x = -kit_z_axis + (direction * direction.z); // standing: a ring side toward the back
        }
        x = glm::normalize(x);
    }
    return Kit_frame{.origin = origin, .x = x, .y = direction, .z = glm::cross(x, direction)};
}

auto make_kit_frame_beam(const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame
{
    const glm::vec3 reference = (std::abs(direction.y) > 0.99f) ? -kit_z_axis : kit_y_axis;
    const glm::vec3 side      = glm::normalize(glm::cross(direction, reference));
    return Kit_frame{.origin = origin, .x = direction, .y = glm::normalize(glm::cross(side, direction)), .z = side};
}

} // namespace editor
