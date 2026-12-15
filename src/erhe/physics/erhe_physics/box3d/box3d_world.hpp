#pragma once

#include "erhe_physics/box3d/box3d_collision_filter_table.hpp"
#include "erhe_physics/box3d/box3d_collision_shape.hpp"
#include "erhe_physics/iworld.hpp"

#include <box3d/box3d.h>

#include <unordered_map>
#include <utility>
#include <vector>

namespace erhe::physics {

class Box3d_rigid_body;

// Box3D backend for erhe::physics.
//
// Deferred / unsupported, all logged where they are hit:
//
// | Feature                              | Status                    | Why
// | ------------------------------------ | ------------------------- | ---
// | IWorld::debug_draw                   | no-op                     | b3World_Draw is not wired to IDebug_draw yet
// | save_state / restore_state           | not implemented, warns    | Box3D exposes no world snapshot API
// | static friction                      | ignored, dynamic used     | b3SurfaceMaterial carries a single friction
// | independent 6-DOF joints             | approximated              | Box3D has no generic six-DOF joint
// | universal joints (2 rotational DOF)  | spherical, twist locked   | no equivalent; a locked swing-twist twist admits every swing, a Hooke joint does not
// | multi-axis translation limits        | distance joint, warns     | with rotation free: the sphere inscribed in the ranges; otherwise a prismatic joint along the widest axis
// | independent swing limits             | one cone, warns           | the cone spans both swing axes with the widest reach
// | rotation limits beyond +/-0.99 pi    | clamped                   | Box3D range limit
// | soft limits                          | weld only, warns          | the other joints' limits are hard; the base constraint softness would soften the anchor too
// | position drive max force             | dropped, warns            | the revolute / prismatic / spherical springs are unbounded
// | velocity drive gain                  | per-step motor force cap  | Box3D motors are velocity constraints; prepare_step() sets the cap to damping * abs(target - v)
// | nested offset-center-of-mass         | ignored, errors           | Box3D carries the center of mass on the body
// | rotated mesh inside a compound       | rotation ignored, warns   | b3CreateMeshShape takes a scale but no transform
// | mesh on a dynamic body               | forced static, errors     | Box3D has no b3ComputeMeshMass
// | non-uniform scale on sphere/capsule  | inscribed hull            | an ellipsoid is not representable
// | non-uniform scale over a rotation    | approximated, warns       | the exact result is a shear; same as Jolt
// | collision systems per world          | 64                        | interned into a uint64 bitset
// | body woken without moving            | reported on first move    | synthesized from b3BodyMoveEvent
// | resting body added with joints       | enters awake              | sleeping a body sleeps its whole island
// | static shape change or removal       | wakes the touching bodies | b3DestroyShape() and b3DestroyBody() always wake them
// | height fields                        | not exposed               | erhe has no height field shape type
// | ICharacter                           | Box3d_character           | Box3D has mover queries and no character; stair stepping, floor sticking, the ground state and pushing are erhe's
// | character contacts per update        | 64                        | fixed capacity, so update() does not allocate
// | cast_shape of a triangle mesh        | no hit                    | Box3D casts convex proxies only
// | cast_shape distance                  | one-sided, 1.25 mm wide   | b3ShapeCast stops a core separation of radius - slop (5 mm) to a quarter slop above it: a sphere ends 3.75 - 5 mm into a surface, a hull 5 - 6.25 mm short
class Box3d_world : public IWorld
{
public:
    Box3d_world();
    ~Box3d_world() noexcept override;

    Box3d_world           (const Box3d_world&) = delete;
    Box3d_world& operator=(const Box3d_world&) = delete;

    // Implements IWorld
    auto create_rigid_body       (const IRigid_body_create_info& create_info) -> IRigid_body*                 override;
    auto create_rigid_body_shared(const IRigid_body_create_info& create_info) -> std::shared_ptr<IRigid_body> override;

    auto get_gravity         () const -> glm::vec3                override;
    auto get_rigid_body_count() const -> std::size_t              override;
    auto get_constraint_count() const -> std::size_t              override;
    auto describe            () const -> std::vector<std::string> override;

    void update_fixed_step      (double dt)                                             override;
    void add_rigid_body         (IRigid_body* rigid_body)                               override;
    void remove_rigid_body      (IRigid_body* rigid_body)                               override;
    void add_constraint         (IConstraint* constraint)                               override;
    void remove_constraint      (IConstraint* constraint)                               override;
    void set_gravity            (const glm::vec3& gravity)                              override;
    void debug_draw             (IDebug_draw& debug_draw, glm::vec3 camera_position)   override;
    void sanity_check           ()                                                      override;
    void set_on_body_activated  (std::function<void(IRigid_body*)> callback)            override;
    void set_on_body_deactivated(std::function<void(IRigid_body*)> callback)            override;
    void for_each_active_body   (std::function<void(IRigid_body*)> callback)            override;
    void activate_bodies_in_box (const erhe::math::Aabb& world_box)                     override;

    // The body's world bounds at its current transform (Box3d_rigid_body::get_world_bounds()).
    [[nodiscard]] static auto get_world_aabb(const Box3d_rigid_body& body) -> b3AABB;
    void set_on_trigger_enter   (std::function<void(const Trigger_event&)> callback)    override;
    void set_on_trigger_exit    (std::function<void(const Trigger_event&)> callback)    override;
    void set_collision_enabled  (IRigid_body* rigid_body_a, IRigid_body* rigid_body_b, bool enabled) override;

    auto save_state   () -> std::unique_ptr<State> override;
    void restore_state(State& state)               override;

    auto would_bodies_intersect(
        const IRigid_body& body_a, const Transform& transform_a,
        const IRigid_body& body_b, const Transform& transform_b,
        float penetration_tolerance
    ) const -> bool override;

    auto would_body_intersect_world(
        const IRigid_body& body, const Transform& transform,
        float penetration_tolerance
    ) const -> bool override;
    auto cast_ray        (const glm::vec3& origin, const glm::vec3& translation, const Scene_query_filter& filter, Scene_query_hit& hit) -> bool override;
    auto cast_shape      (const ICollision_shape& shape, const Transform& start, const glm::vec3& translation, const Scene_query_filter& filter, Scene_query_hit& hit) -> bool override;
    auto create_character(const Character_create_info& create_info) -> std::unique_ptr<ICharacter> override;

    // Box3D specific
    [[nodiscard]] auto get_box3d_world  () const -> b3WorldId                    { return m_world; }
    [[nodiscard]] auto get_filter_table ()       -> Box3d_collision_filter_table& { return m_filter_table; }
    [[nodiscard]] auto get_step_count   () const -> uint64_t                     { return m_step_count; }

    // The erhe body of a shape a scene query or a character may hit (doc/erhe/physics.md "Scene queries"):
    // null for a sensor, ignored_body, a body the filter does not collide with, a character's body the query ignores,
    // or a shape without an erhe body.
    [[nodiscard]] auto get_query_body(b3ShapeId shape_id, int filter_index, const IRigid_body* ignored_body, Query_characters characters) const -> Box3d_rigid_body*;

    // Category and mask bits that pass every shape whose body collides at all (Box3d_rigid_body's b3Filter).
    [[nodiscard]] static auto get_query_filter() -> b3QueryFilter;

    // Box3D joints require two valid bodies (src/joint.c rejects b3_nullBodyId),
    // so a six-DOF constraint with rigid_body_b == nullptr ("constrain to
    // world") is anchored to this lazily created static, shapeless body at the
    // origin. Joint frames are body-origin relative, so a world-space frame
    // passes through it unchanged.
    [[nodiscard]] auto get_or_create_world_anchor_body() -> b3BodyId;

    // Drops any filter joints referencing this body. Box3D destroys a body's
    // joints along with the body, so the bookkeeping must be purged BEFORE
    // b3DestroyBody or a later re-enable would use a dangling b3JointId.
    void forget_filter_joints_for_body(const Box3d_rigid_body* rigid_body);

    // Drops sensor overlap bookkeeping referencing this body, silently. Called
    // from the body destructor: the sensor end events Box3D reports for the
    // destroyed body arrive on the next step, by which time the wrapper the
    // Trigger_event would name is gone. remove_rigid_body() is the ordered
    // path and does emit the exits.
    void forget_sensor_overlaps_for_body(const Box3d_rigid_body* rigid_body);

private:
    // Box3D's contact filter hook. Fires when either shape has custom
    // filtering enabled, and unlike the friction / restitution callbacks it
    // does take a context pointer.
    [[nodiscard]] static auto custom_filter_callback(b3ShapeId shape_id_a, b3ShapeId shape_id_b, void* context) -> bool;

    // Per-step event pump, run at the end of update_fixed_step(). Box3D
    // buffers its events in the world and single-threads the step, so the
    // callbacks are invoked straight out of Box3D's arrays: unlike the Jolt
    // backend there is nothing to marshal off a worker thread, and so no
    // pending / dispatch scratch buffers are needed.
    void dispatch_body_events  ();
    void dispatch_sensor_events();
    [[nodiscard]] static auto make_trigger_event(Box3d_rigid_body* sensor, Box3d_rigid_body* other) -> Trigger_event;

    // Resolves a shape back to the erhe body wrapping it. Returns nullptr for
    // a shape that is already destroyed or is not owned by an erhe body (the
    // world anchor body carries no user data).
    [[nodiscard]] static auto resolve_body(b3ShapeId shape_id) -> Box3d_rigid_body*;

    // Trial-placement helpers. Both take bodies at hypothetical transforms and
    // never touch the simulation; see box3d_overlap_query.hpp for why the
    // manifold functions rather than Box3D's boolean overlap queries.
    [[nodiscard]] static auto bodies_intersect_at(
        const Box3d_rigid_body& body_a, const b3Transform& transform_a,
        const Box3d_rigid_body& body_b, const b3Transform& transform_b,
        float                   penetration_tolerance
    ) -> bool;

    [[nodiscard]] static auto get_world_aabb_at(const Box3d_rigid_body& body, const b3Transform& transform) -> b3AABB;
    [[nodiscard]] static auto wake_candidate_callback(b3ShapeId shape_id, void* context) -> bool;

    class Overlap_query_context
    {
    public:
        const Box3d_world*      world      {nullptr};
        const Box3d_rigid_body* tested_body{nullptr};
    };

    [[nodiscard]] static auto overlap_candidate_callback(b3ShapeId shape_id, void* context) -> bool;

    class Cast_query_context
    {
    public:
        const Box3d_world* world         {nullptr};
        int                filter_index  {Box3d_collision_filter_table::no_collision_filter};
        const IRigid_body* ignored_body  {nullptr};
        Query_characters   characters    {Query_characters::hit};
        float              fraction      {1.0f};
        Box3d_rigid_body*  body          {nullptr};
        b3Pos              point         {};
        b3Vec3             normal        {};
    };

    [[nodiscard]] static auto cast_result_callback(
        b3ShapeId shape_id, b3Pos point, b3Vec3 normal, float fraction, uint64_t user_material_id,
        int triangle_index, int child_index, void* context
    ) -> float;
    [[nodiscard]] auto get_query_filter_index(const Scene_query_filter& filter) -> int;

    // Ordered pair of body pointers, so a pair has one canonical key.
    using Body_pair_key = std::pair<const Box3d_rigid_body*, const Box3d_rigid_body*>;

    // (sensor, other) pair. Non-const because the pointers are handed back out
    // through Trigger_event, and the roles make the order meaningful.
    using Sensor_pair_key = std::pair<Box3d_rigid_body*, Box3d_rigid_body*>;

    class Body_pair_hash
    {
    public:
        [[nodiscard]] auto operator()(const Body_pair_key&   key) const -> std::size_t;
        [[nodiscard]] auto operator()(const Sensor_pair_key& key) const -> std::size_t;
    };

    b3WorldId                    m_world      {};
    uint64_t                     m_step_count {0};
    b3BodyId                     m_world_anchor_body{};
    bool                         m_has_world_anchor_body{false};
    std::vector<IRigid_body*>    m_rigid_bodies;
    std::vector<IConstraint*>    m_constraints;
    Box3d_collision_filter_table m_filter_table;

    // Per-pair collision exclusion (joint enableCollision = false) uses Box3D
    // filter joints, which exist precisely to disable collision between two
    // bodies. Indexed by body as well so removal can purge them.
    std::unordered_map<Body_pair_key, b3JointId, Body_pair_hash>                 m_filter_joints;
    std::unordered_map<const Box3d_rigid_body*, std::vector<Body_pair_key>>      m_filter_joints_by_body;

    // Sensor overlap counts, keyed (sensor, other) -- the roles are asymmetric,
    // so this key is NOT canonically ordered like the filter joint one. Box3D
    // reports sensor touches per SHAPE pair, so a compound-shaped visitor would
    // otherwise produce one enter per child shape; counting per body pair and
    // emitting enter on 0 -> 1 and exit on 1 -> 0 matches the Jolt backend.
    std::unordered_map<Sensor_pair_key, int, Body_pair_hash> m_sensor_overlaps;

    // Broad-phase hit list of would_body_intersect_world(), which is const.
    // Persistent so the trial-placement loop does not allocate per call;
    // cleared at point of use, keeping its capacity.
    mutable std::vector<const Box3d_rigid_body*> m_overlap_candidates;
    // Broad-phase hit list of activate_bodies_in_box(), cleared at point of use.
    std::vector<Box3d_rigid_body*>               m_wake_candidates;
    // Convex pieces of the shape of cast_shape(), cleared at point of use.
    std::vector<Box3d_cast_proxy>                m_cast_proxies;

    std::function<void(IRigid_body*)>         m_on_body_activated_callback;
    std::function<void(IRigid_body*)>         m_on_body_deactivated_callback;
    std::function<void(const Trigger_event&)> m_on_trigger_enter_callback;
    std::function<void(const Trigger_event&)> m_on_trigger_exit_callback;

    bool m_save_state_warning_logged{false};
};

} // namespace erhe::physics
