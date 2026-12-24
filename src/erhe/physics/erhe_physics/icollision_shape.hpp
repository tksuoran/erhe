#pragma once

#include "erhe_physics/transform.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace erhe::physics {

enum class Axis : int {
    X,
    Y,
    Z
};

enum class Collision_shape_type : int {
    e_empty,
    e_box,
    e_sphere,
    e_capsule,
    e_tapered_capsule,
    e_cylinder,
    e_convex_hull,
    e_compound,
    e_uniform_scaling,
    e_tapered_cylinder,
    e_mesh,
    e_scaled,
    e_offset_center_of_mass,
};

class ICollision_shape;

class Compound_child
{
public:
    std::shared_ptr<ICollision_shape> shape;
    Transform                         transform;
};

class Compound_shape_create_info
{
public:
    std::vector<Compound_child> children;
};

class Mass_properties
{
public:
    float     mass          {0.0f};
    glm::mat4 inertia_tensor{0.0f};
};

class ICollision_shape
{
public:
    virtual ~ICollision_shape() noexcept {};

    [[nodiscard]] static auto create_empty_shape                 () -> ICollision_shape*;
    [[nodiscard]] static auto create_empty_shape_shared          () -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_box_shape                   (const glm::vec3 half_extents) -> ICollision_shape*;
    [[nodiscard]] static auto create_box_shape_shared            (const glm::vec3 half_extents) -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_capsule_shape               (Axis axis, float radius, float length) -> ICollision_shape*;
    [[nodiscard]] static auto create_capsule_shape_shared        (Axis axis, float radius, float length) -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_compound_shape              (const Compound_shape_create_info& create_info) -> ICollision_shape*;
    [[nodiscard]] static auto create_compound_shape_shared       (const Compound_shape_create_info& create_info) -> std::shared_ptr<ICollision_shape>;

#if 0
    [[nodiscard]] static auto create_cone_shape                  (Axis axis, float base_radius, float height) -> ICollision_shape*;
    [[nodiscard]] static auto create_cone_shape_shared           (Axis axis, float base_radius, float height) -> std::shared_ptr<ICollision_shape>;
#endif

    // Null when the backend refuses the points (Jolt: a hull thinner than its tolerance), logged.
    [[nodiscard]] static auto create_convex_hull_shape           (const float* points, int point_count, int stride) -> ICollision_shape*;
    [[nodiscard]] static auto create_convex_hull_shape_shared    (const float* points, int point_count, int stride) -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_cylinder_shape              (Axis axis, const glm::vec3 half_extents) -> ICollision_shape*;
    [[nodiscard]] static auto create_cylinder_shape_shared       (Axis axis, const glm::vec3 half_extents) -> std::shared_ptr<ICollision_shape>;

    // Triangle mesh shape; usable with static / kinematic bodies only (Jolt restriction; callers enforce).
    // indices contains 3 * triangle_count vertex indices (counter clockwise winding).
    [[nodiscard]] static auto create_mesh_shape                  (const float* points, int point_count, int point_stride_bytes, const uint32_t* indices, int triangle_count) -> ICollision_shape*;
    [[nodiscard]] static auto create_mesh_shape_shared           (const float* points, int point_count, int point_stride_bytes, const uint32_t* indices, int triangle_count) -> std::shared_ptr<ICollision_shape>;

    // Wrapper that shifts the center of mass of the wrapped shape by offset
    [[nodiscard]] static auto create_offset_center_of_mass_shape       (const std::shared_ptr<ICollision_shape>& shape, glm::vec3 offset) -> ICollision_shape*;
    [[nodiscard]] static auto create_offset_center_of_mass_shape_shared(const std::shared_ptr<ICollision_shape>& shape, glm::vec3 offset) -> std::shared_ptr<ICollision_shape>;

    // Wrapper that applies non-uniform scale to the wrapped shape
    [[nodiscard]] static auto create_scaled_shape                (const std::shared_ptr<ICollision_shape>& shape, glm::vec3 scale) -> ICollision_shape*;
    [[nodiscard]] static auto create_scaled_shape_shared         (const std::shared_ptr<ICollision_shape>& shape, glm::vec3 scale) -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_sphere_shape                (float radius) -> ICollision_shape*;
    [[nodiscard]] static auto create_sphere_shape_shared         (float radius) -> std::shared_ptr<ICollision_shape>;

    // length is the axial distance between the two cap sphere centers
    // (same convention as erhe::geometry::shapes::make_capsule())
    [[nodiscard]] static auto create_tapered_capsule_shape       (Axis axis, float bottom_radius, float top_radius, float length) -> ICollision_shape*;
    [[nodiscard]] static auto create_tapered_capsule_shape_shared(Axis axis, float bottom_radius, float top_radius, float length) -> std::shared_ptr<ICollision_shape>;

    // length is the full axial height; a cone is a tapered cylinder with one radius ~0
    [[nodiscard]] static auto create_tapered_cylinder_shape       (Axis axis, float bottom_radius, float top_radius, float length) -> ICollision_shape*;
    [[nodiscard]] static auto create_tapered_cylinder_shape_shared(Axis axis, float bottom_radius, float top_radius, float length) -> std::shared_ptr<ICollision_shape>;

    [[nodiscard]] static auto create_uniform_scaling_shape       (const std::shared_ptr<ICollision_shape>& shape, float scale) -> ICollision_shape*;
    [[nodiscard]] static auto create_uniform_scaling_shape_shared(const std::shared_ptr<ICollision_shape>& shape, float scale) -> std::shared_ptr<ICollision_shape>;

    // The greatest penetration depth of the two shapes at their node-space (rotation + translation)
    // transforms, 0 when apart or touching; nothing when the backend cannot collide the pair.
    [[nodiscard]] static auto get_penetration_depth(
        const ICollision_shape& shape_a, const Transform& transform_a,
        const ICollision_shape& shape_b, const Transform& transform_b
    ) -> std::optional<float>;

                  virtual void calculate_local_inertia           (float mass, glm::mat4& inertia) const = 0;
    [[nodiscard]] virtual auto is_convex                         () const -> bool                       = 0;
    [[nodiscard]] virtual auto get_center_of_mass                () const -> glm::vec3                  = 0;
    [[nodiscard]] virtual auto get_mass_properties               () const -> Mass_properties            = 0;
    [[nodiscard]] virtual auto describe                          () const -> std::string                = 0;

    // Shape introspection for serialization
    [[nodiscard]] virtual auto get_shape_type  () const -> Collision_shape_type                        = 0;
    [[nodiscard]] virtual auto get_half_extents() const -> std::optional<glm::vec3>                    { return std::nullopt; }
    [[nodiscard]] virtual auto get_radius      () const -> std::optional<float>                        { return std::nullopt; }
    [[nodiscard]] virtual auto get_bottom_radius() const -> std::optional<float>                       { return std::nullopt; }
    [[nodiscard]] virtual auto get_top_radius  () const -> std::optional<float>                        { return std::nullopt; }
    [[nodiscard]] virtual auto get_axis        () const -> std::optional<Axis>                         { return std::nullopt; }
    [[nodiscard]] virtual auto get_length      () const -> std::optional<float>                        { return std::nullopt; }
    [[nodiscard]] virtual auto get_scale       () const -> std::optional<glm::vec3>                    { return std::nullopt; }
    [[nodiscard]] virtual auto get_offset      () const -> std::optional<glm::vec3>                    { return std::nullopt; }
    [[nodiscard]] virtual auto get_inner_shape () const -> std::shared_ptr<ICollision_shape>           { return {}; }
    // How far a convex hull reaches along a direction from its origin: the greatest dot product with a point of it. Nothing for
    // another shape, and where the backend keeps no hull.
    [[nodiscard]] virtual auto get_hull_reach  (glm::vec3 direction) const -> std::optional<float>       { static_cast<void>(direction); return std::nullopt; }
    // How many points that hull has, not those it was made of; nothing where get_hull_reach() has nothing.
    [[nodiscard]] virtual auto get_hull_point_count() const -> std::optional<int>                          { return std::nullopt; }
    [[nodiscard]] virtual auto get_children    () const -> const std::vector<Compound_child>&          { static const std::vector<Compound_child> empty; return empty; }

    // Whether the backend represents the shape under `scale` exactly (Jolt: a sphere takes only a uniform scale, a
    // compound no non-uniform scale of a rotated child, no shape a zero component); true where the backend takes any.
    [[nodiscard]] virtual auto is_valid_scale  (glm::vec3 scale) const -> bool                           { static_cast<void>(scale); return true; }
    // The nearest scale is_valid_scale() accepts.
    [[nodiscard]] virtual auto make_scale_valid(glm::vec3 scale) const -> glm::vec3                      { return scale; }

    //virtual void calculate_principal_axis_transform(
    //    const std::vector<float>& child_masses,
    //    Transform&                principal_transform,
    //    glm::mat4&                inertia
    //) = 0;
};

} // namespace erhe::physics
