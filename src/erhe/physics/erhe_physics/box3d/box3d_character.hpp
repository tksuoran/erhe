#pragma once

#include "erhe_physics/character_bodies.hpp"
#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/iworld.hpp"

#include <glm/glm.hpp>

#include <box3d/box3d.h>

#include <array>
#include <memory>
#include <optional>

namespace erhe::physics {

class Box3d_world;

// ICharacter on Box3D's mover queries; the model is in doc/erhe/physics.md "Characters".
class Box3d_character : public ICharacter
{
public:
    Box3d_character(Box3d_world& world, const Character_create_info& create_info);
    ~Box3d_character() noexcept override;

    Box3d_character           (const Box3d_character&) = delete;
    Box3d_character& operator=(const Box3d_character&) = delete;

    // Implements ICharacter
    void set_linear_velocity  (const glm::vec3& velocity) override;
    auto get_linear_velocity  () const -> glm::vec3       override;
    auto get_achieved_velocity() const -> glm::vec3       override;
    void update               (float dt)                  override;
    void set_collision_filter (const std::shared_ptr<Collision_filter>& filter) override;
    auto get_position         () const -> glm::vec3       override;
    void set_position         (const glm::vec3& position) override;
    auto get_ground_state     () const -> Character_ground_state override;
    auto is_supported         () const -> bool            override;
    auto get_ground_normal    () const -> glm::vec3       override;
    auto get_ground_velocity  () const -> glm::vec3       override;
    auto get_ground_body      () const -> IRigid_body*    override;
    auto find_walkable_floor  () -> std::optional<glm::vec3> override;
    auto get_body             () const -> IRigid_body*    override;
    auto get_touch_sensor     () const -> IRigid_body*    override;

private:
    static constexpr int c_max_contacts = 64;

    enum class Velocity_check : unsigned int { apply, skip };

    enum class Contact_feature : unsigned int { face, edge };

    // A shape within the contact margin of the capsule.
    class Contact
    {
    public:
        glm::vec3       normal        {0.0f}; // unit, out of the touched shape at its closest feature
        glm::vec3       surface_normal{0.0f}; // unit, of the touched face (the triangle's, the hull face's)
        glm::vec3       ground_normal {0.0f}; // the more upward of the two, what slopes are judged by
        glm::vec3       point         {0.0f}; // closest point on the touched shape, relative to the feet
        float           separation    {0.0f}; // negative when penetrating
        b3ShapeId       shape_id      {};
        Contact_feature feature       {Contact_feature::face};
        int             triangle_index{-1}; // the mesh triangle touched
        int             face_index    {-1}; // the hull face of a face contact
    };

    [[nodiscard]] static auto plane_result_callback(b3ShapeId shape_id, const b3PlaneResult* planes, int plane_count, void* context) -> bool;
    [[nodiscard]] static auto mover_filter_callback(b3ShapeId shape_id, void* context) -> bool;

    void collect_contacts();
    void describe_contact   (Contact& contact, const b3PlaneResult& plane) const;
    void drop_internal_edges();
    [[nodiscard]] auto lies_on_face(const Contact& face, const glm::vec3& point) const -> bool;
    [[nodiscard]] auto cannot_slide_off_steep_contacts() -> bool;
    [[nodiscard]] auto solve        (const glm::vec3& target_delta) -> glm::vec3;
    [[nodiscard]] auto cast         (const glm::vec3& translation) -> float;
    void               slide        (const glm::vec3& displacement);
    [[nodiscard]] auto cancel_velocity_towards_steep_slopes(const glm::vec3& velocity) const -> glm::vec3;
    void               classify     (Velocity_check velocity_check);
    void               refresh      (Velocity_check velocity_check);
    void               stick_to_floor();
    [[nodiscard]] auto is_steep_without_floor() -> bool;
    [[nodiscard]] auto can_walk_stairs() const -> bool;
    [[nodiscard]] auto walk_stairs  (const glm::vec3& step_forward, const glm::vec3& step_start) -> bool;
    [[nodiscard]] auto climbs_at_most_max_climb(const glm::vec3& step_start) const -> bool;
    [[nodiscard]] auto step_down_at (const glm::vec3& up_position, const glm::vec3& step_forward, float down_distance) -> bool;
    void               push_bodies  (float dt);

    Box3d_world&                              m_world;
    std::shared_ptr<Collision_filter>         m_collision_filter;
    Scene_query_filter                        m_floor_query_filter;
    int                                       m_filter_index;
    float                                     m_radius;
    float                                     m_cos_max_slope;
    float                                     m_max_climb;
    float                                     m_mass;
    float                                     m_max_push_force;
    b3Capsule                                 m_capsule;       // relative to the feet
    b3Capsule                                 m_probe_capsule; // m_capsule grown by the contact margin
    glm::vec3                                 m_position         {0.0f};
    glm::vec3                                 m_velocity         {0.0f};
    glm::vec3                                 m_achieved_velocity{0.0f};
    float                                     m_last_dt          {1.0f / 60.0f};

    std::array<Contact, c_max_contacts>              m_contacts{};
    int                                              m_contact_count{0};
    std::array<b3CollisionPlane, 2 * c_max_contacts> m_planes{};
    int                                              m_plane_count{0};
    std::array<b3CollisionPlane, 2 * c_max_contacts> m_support_planes{};

    Character_ground_state m_ground_state   {Character_ground_state::in_air};
    glm::vec3              m_ground_normal  {0.0f};
    glm::vec3              m_walkable_normal{0.0f}; // average of the walkable contacts' normals; the ground normal on steep ground
    glm::vec3              m_ground_velocity{0.0f};
    b3BodyId               m_ground_body_id {};
    glm::vec3              m_ground_point   {0.0f}; // world space
    bool                   m_contact_overflow_logged{false};
    std::unique_ptr<Character_bodies> m_bodies;
};

} // namespace erhe::physics
