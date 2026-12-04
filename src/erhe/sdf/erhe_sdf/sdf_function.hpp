#pragma once

#include "erhe_math/aabb.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <limits>
#include <span>
#include <type_traits>
#include <vector>

namespace erhe::sdf {

class Sdf_glsl_emitter;

// Stack of reusable buffers of one element type; capacity is kept between batches.
template <typename T>
class Sdf_buffer_stack
{
public:
    [[nodiscard]] auto acquire(const std::size_t count) -> std::span<T>
    {
        if (m_depth == m_buffers.size()) {
            m_buffers.emplace_back();
        }
        // Inner vectors keep their heap storage when the outer vector reallocates.
        std::vector<T>& buffer = m_buffers[m_depth];
        ++m_depth;
        if (buffer.size() < count) { // grow only: alternating sizes at one depth do not refill
            buffer.resize(count);
        }
        return std::span<T>{buffer}.first(count);
    }
    void release_to(const std::size_t depth)
    {
        m_depth = depth;
    }
    [[nodiscard]] auto get_depth() const -> std::size_t
    {
        return m_depth;
    }

private:
    std::vector<std::vector<T>> m_buffers;
    std::size_t                 m_depth{0};
};

// Per-thread scratch of an evaluation; each evaluating thread owns one.
class Sdf_scratch
{
public:
    // Scoped buffer of `count` elements, released when it goes out of scope (LIFO).
    template <typename T>
    class Buffer
    {
    public:
        Buffer(Sdf_scratch& scratch, const std::size_t count)
            : m_stack{scratch.get_stack<T>()}
            , m_depth{m_stack.get_depth()}
            , m_span {m_stack.acquire(count)}
        {
        }
        ~Buffer() noexcept
        {
            m_stack.release_to(m_depth);
        }
        Buffer(const Buffer&)            = delete;
        Buffer(Buffer&&)                 = delete;
        Buffer& operator=(const Buffer&) = delete;
        Buffer& operator=(Buffer&&)      = delete;

        [[nodiscard]] auto get() const -> std::span<T>
        {
            return m_span;
        }

    private:
        Sdf_buffer_stack<T>& m_stack;
        std::size_t          m_depth;
        std::span<T>         m_span;
    };

    using Vec3_buffer  = Buffer<glm::vec3>;
    using Float_buffer = Buffer<float>;

    template <typename T>
    [[nodiscard]] auto get_stack() -> Sdf_buffer_stack<T>&
    {
        if constexpr (std::is_same_v<T, glm::vec3>) {
            return m_vec3_stack;
        } else {
            static_assert(std::is_same_v<T, float>);
            return m_float_stack;
        }
    }

private:
    Sdf_buffer_stack<glm::vec3> m_vec3_stack;
    Sdf_buffer_stack<float>     m_float_stack;
};

constexpr float sdf_infinity = std::numeric_limits<float>::infinity();

// A signed distance function tree node; immutable once built, shared between trees.
// Design: doc/erhe/sdf.md
class Sdf_function
{
public:
    virtual ~Sdf_function() noexcept;

    // ids is empty when the caller needs distances only.
    virtual void evaluate(
        std::span<const glm::vec3> positions,
        std::span<float>           distances,
        std::span<float>           ids,
        Sdf_scratch&               scratch
    ) const = 0;

    // Bound on the gradient length over each sphere (centers[i], radii[i]);
    // sdf_infinity where the function is discontinuous inside the sphere.
    virtual void get_lipschitz(
        std::span<const glm::vec3> centers,
        std::span<const float>     radii,
        std::span<float>           bounds,
        Sdf_scratch&               scratch
    ) const = 0;

    // Conservative box of the negative region; an invalid (default) Aabb means unbounded.
    [[nodiscard]] virtual auto get_bounds   () const -> erhe::math::Aabb = 0;
    [[nodiscard]] virtual auto is_exact     () const -> bool = 0;
    [[nodiscard]] virtual auto get_dimension() const -> int;
    // Trusted band T: abs(value) < T is the value without the clamp of a grid leaf, abs(value) >= T keeps its
    // sign and at least T there; sdf_infinity without a clamped leaf, <= 0 when the band is used up (doc/erhe/sdf.md).
    [[nodiscard]] virtual auto get_clamp_distance() const -> float;
    virtual void emit_glsl(Sdf_glsl_emitter& emitter) const = 0;

    // Single point convenience for cold callers and tests.
    [[nodiscard]] auto evaluate_point(glm::vec3 position, Sdf_scratch& scratch) const -> glm::vec2;
};

[[nodiscard]] auto is_unbounded       (const erhe::math::Aabb& bounds) -> bool;
[[nodiscard]] auto bounds_union       (const erhe::math::Aabb& a, const erhe::math::Aabb& b) -> erhe::math::Aabb;
[[nodiscard]] auto bounds_intersection(const erhe::math::Aabb& a, const erhe::math::Aabb& b) -> erhe::math::Aabb;
[[nodiscard]] auto bounds_grown       (const erhe::math::Aabb& bounds, float amount) -> erhe::math::Aabb;
[[nodiscard]] auto bounds_transformed (const erhe::math::Aabb& bounds, const glm::mat4& transform) -> erhe::math::Aabb;

// The smaller trusted band of two children (get_clamp_distance()).
[[nodiscard]] auto clamp_distance_min(const Sdf_function& a, const Sdf_function& b) -> float;
// A trusted band reduced by a value shift of at most `shift`; sdf_infinity stays sdf_infinity.
[[nodiscard]] auto clamp_distance_shrunk(float clamp_distance, float shift) -> float;

} // namespace erhe::sdf
