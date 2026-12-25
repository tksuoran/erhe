#include "erhe_scene/transform.hpp"
#include "erhe_math/math_util.hpp"

namespace erhe::scene {

using glm::vec3;
using glm::mat4;

Transform::Transform(const Transform& t) = default;

auto Transform::operator=(const Transform& t) -> Transform& = default;

Transform::Transform(const mat4 m)
    : m_matrix{m}
{
    m_inverse_valid = false;
}

Transform::Transform(const mat4 matrix, const mat4 inverse_matrix)
    : m_matrix        {matrix}
    , m_inverse_matrix{inverse_matrix}
{
}

auto Transform::inverse(const Transform& transform) -> Transform
{
    return Transform{
        transform.get_inverse_matrix(),
        transform.get_matrix()
    };
}

Transform operator*(const Transform& lhs, const Transform& rhs)
{
    return Transform{lhs.get_matrix() * rhs.get_matrix()};
}

} // namespace erhe::scene
