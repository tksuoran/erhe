#pragma once

#include <glm/glm.hpp>

namespace erhe::scene {

class Clip_range
{
public:
    float z_near;
    float z_far;
};

class Transform
{
public:
    Transform() = default;
    explicit Transform(glm::mat4 m);
    Transform(glm::mat4 matrix, glm::mat4 inverse_matrix);
    Transform(const Transform& t);
    auto operator=(const Transform& t) -> Transform&;

    [[nodiscard]] auto get_matrix        () const -> const glm::mat4& { return m_matrix; }
    [[nodiscard]] auto get_inverse_matrix() const -> const glm::mat4&
    {
        if (!m_inverse_valid) {
            m_inverse_matrix = glm::inverse(m_matrix);
            m_inverse_valid  = true;
        }
        return m_inverse_matrix;
    }

    [[nodiscard]] static auto inverse(const Transform& transform) -> Transform;

protected:
    glm::mat4         m_matrix        {1.0f};
    // Deferred inverse: the hot writer (Node::update_transform world
    // propagation over subtrees whose inverse is rarely read - foliage,
    // merged parts) sets only the forward matrix and clears m_inverse_valid;
    // the inverse is computed on first read. The lazy compute is not
    // thread-safe against concurrent first reads: hosted item access already
    // happens on the main thread or under the Item_host mutex.
    mutable glm::mat4 m_inverse_matrix{1.0f};
    mutable bool      m_inverse_valid {true};
};

Transform operator*(const Transform& lhs, const Transform& rhs);

} // namespace erhe::scene

