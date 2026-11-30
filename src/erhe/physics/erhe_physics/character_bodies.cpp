#include "erhe_physics/character_bodies.hpp"
#include "erhe_physics/icharacter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/iworld.hpp"
#include "erhe_physics/transform.hpp"

namespace erhe::physics {

namespace {

// The body of one side against the other side of the pair.
[[nodiscard]] auto body_interacts(const Character_pair_side& body, const Character_pair_side& other) -> bool
{
    if (other.role == Character_body_role::none) {
        return other.is_sensor;
    }
    return (other.role == Character_body_role::touch_sensor) && (other.character != body.character);
}

} // anonymous namespace

auto do_character_bodies_interact(const Character_pair_side& a, const Character_pair_side& b) -> bool
{
    if (a.role == Character_body_role::body) {
        return body_interacts(a, b);
    }
    if (b.role == Character_body_role::body) {
        return body_interacts(b, a);
    }
    // A touch sensor meets no body of a character here: only the body case above lets it interact.
    return (a.role == Character_body_role::none) && (b.role == Character_body_role::none);
}

Character_bodies::Character_bodies(IWorld& world, const ICharacter& character, const Character_create_info& create_info)
    : m_world        {world}
    , m_center_height{0.5f * create_info.height}
{
    const float     cylinder_length = create_info.height - (2.0f * create_info.radius);
    const glm::vec3 center          = create_info.position + glm::vec3{0.0f, m_center_height, 0.0f};

    IRigid_body_create_info body_create_info;
    body_create_info.collision_shape = ICollision_shape::create_capsule_shape_shared(Axis::Y, create_info.radius, cylinder_length);
    body_create_info.motion_mode     = Motion_mode::e_kinematic_non_physical;
    body_create_info.position        = center;
    body_create_info.debug_label     = "character body";
    body_create_info.character       = &character;
    body_create_info.character_role  = Character_body_role::body;
    m_body = world.create_rigid_body_shared(body_create_info);
    world.add_rigid_body(m_body.get());
    // Awake for good: a body at rest is still where the sensors look for it.
    m_body->begin_move();

    if (create_info.touch_sensor_margin.has_value()) {
        const float margin = create_info.touch_sensor_margin.value();
        IRigid_body_create_info sensor_create_info = body_create_info;
        sensor_create_info.collision_shape = ICollision_shape::create_capsule_shape_shared(Axis::Y, create_info.radius + margin, cylinder_length);
        sensor_create_info.is_sensor       = true;
        sensor_create_info.debug_label     = "character touch sensor";
        sensor_create_info.character_role  = Character_body_role::touch_sensor;
        m_touch_sensor = world.create_rigid_body_shared(sensor_create_info);
        world.add_rigid_body(m_touch_sensor.get());
        m_touch_sensor->begin_move();
    }
}

Character_bodies::~Character_bodies() noexcept
{
    if (m_touch_sensor) {
        m_world.remove_rigid_body(m_touch_sensor.get());
    }
    m_world.remove_rigid_body(m_body.get());
}

void Character_bodies::place(const glm::vec3& feet)
{
    const Transform transform{glm::mat3{1.0f}, feet + glm::vec3{0.0f, m_center_height, 0.0f}};
    m_body->teleport(transform);
    if (m_touch_sensor) {
        m_touch_sensor->teleport(transform);
    }
}

auto Character_bodies::get_body() const -> IRigid_body*
{
    return m_body.get();
}

auto Character_bodies::get_touch_sensor() const -> IRigid_body*
{
    return m_touch_sensor.get();
}

} // namespace erhe::physics
