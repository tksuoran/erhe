#pragma once

#include <glm/glm.hpp>

namespace editor {

constexpr glm::vec3 kit_x_axis{1.0f, 0.0f, 0.0f};
constexpr glm::vec3 kit_y_axis{0.0f, 1.0f, 0.0f};
constexpr glm::vec3 kit_z_axis{0.0f, 0.0f, 1.0f};

// Where a part stands: a local point p lies at origin + p.x * x + p.y * y + p.z * z; the axes may be sheared and scaled.
class Kit_frame
{
public:
    [[nodiscard]] auto at(const glm::vec3& p) const -> glm::vec3
    {
        return origin + (p.x * x) + (p.y * y) + (p.z * z);
    }

    glm::vec3 origin{0.0f};
    glm::vec3 x     {1.0f, 0.0f, 0.0f};
    glm::vec3 y     {0.0f, 1.0f, 0.0f};
    glm::vec3 z     {0.0f, 0.0f, 1.0f};
};

// The columns of the matrix, to the bit; its last row is not read.
[[nodiscard]] auto make_kit_frame        (const glm::mat4& matrix) -> Kit_frame;
// The frame without its scale, the length of its x, for a block that is made at that size and then placed.
[[nodiscard]] auto take_kit_frame_scale  (const Kit_frame& frame, float& out_scale) -> Kit_frame;
// Turned about the upright through the origin: local +X toward `direction` (unit, level).
[[nodiscard]] auto make_kit_frame_turned (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;
// Upright but leaning: a local point moves by `lean` (x, z) for each metre of its height.
[[nodiscard]] auto make_kit_frame_leaning(const glm::vec3& origin, const glm::vec2& lean) -> Kit_frame;
// Local +Z rising by `slope` for each metre toward +Z.
[[nodiscard]] auto make_kit_frame_sloping(const glm::vec3& origin, float slope) -> Kit_frame;
// Local +X rising by `rise` for each metre toward +X.
[[nodiscard]] auto make_kit_frame_rising (const glm::vec3& origin, float rise) -> Kit_frame;
// Local +Y along `direction` (unit), local +X as near down as it can be: a lying lathe with a ring side facing down.
[[nodiscard]] auto make_kit_frame_along  (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;
// Local +X along `direction` (unit), local +Y as near up as it can be (the back, -Z, for a nearly upright one): that of Kit_mesh_builder::add_beam().
[[nodiscard]] auto make_kit_frame_beam   (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;

} // namespace editor
