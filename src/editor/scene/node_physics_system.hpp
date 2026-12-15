#pragma once

#include "erhe_physics/irigid_body.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_property/dependency_object.hpp"
#include "erhe_scene/node_system.hpp"
#include "erhe_scene/transform_observer.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace erhe::physics {
    class ICollision_shape;
    class IWorld;
}

namespace editor {

class Scene_root;

// Metres around a static body's bounds whose dynamic bodies wake when it changes.
static constexpr float c_static_wake_margin = 0.05f;

// Whether a body created for a node starts simulating at once. Bodies enter
// the world deactivated (quiet scene loading); a body the user just made is
// woken right after it is added, so it needs no separate wake pass.
enum class Wake_on_attach : unsigned int {
    no = 0,
    yes
};

// A body activation change the physics world reported (Jolt activation
// listener events, dispatched by the world on the thread that steps it or
// removes a body).
enum class Body_activation : unsigned int {
    activated = 0,
    deactivated
};

// The runtime state one node's rigid-body values imply: the collision shape
// built for the node, the body made from the shape and the values, the create
// info it was made from and the material / filter subscriptions that keep the
// live body current.
//
// The collision shape is not a value of the group - it is built geometry, not
// an opinion - so the system remembers it for the node. It outlives the body:
// an undo takes the node out of the scene and a redo puts it back, and the
// shape built for it must still be there. An entry whose node is gone is
// purged when the next node registers.
class Node_physics_entry
{
public:
    // The node this entry belongs to. Raw while the node is registered, and
    // the weak reference tells whether the node is still alive after it left.
    erhe::scene::Node*                               node{nullptr};
    std::weak_ptr<erhe::scene::Node>                 node_weak{};
    // The shape the body's shape is made from: in node space at source_scale (1 for every caller but a folded import
    // compound), without the center-of-mass wrapper.
    std::shared_ptr<erhe::physics::ICollision_shape> source_shape{};
    glm::vec3                                        source_scale{1.0f};
    // The shape as the body uses it: the source at the node's world scale, wrapped in the offset-center-of-mass
    // wrapper while the node's center_of_mass_offset is non-zero; shape_scale is the absolute world scale it was built for.
    std::shared_ptr<erhe::physics::ICollision_shape> collision_shape{};
    glm::vec3                                        shape_scale{1.0f};
    // Set while the body shape uses a scale the source cannot take exactly (warned once).
    bool                                             inexact_scale{false};
    std::shared_ptr<erhe::physics::IRigid_body>      rigid_body{};
    erhe::physics::IRigid_body_create_info           create_info{};
    // The intended motion mode: always the value the node holds, even while
    // the body is temporarily overridden to kinematic for an interaction.
    erhe::physics::Motion_mode                       motion_mode{erhe::physics::Motion_mode::e_none};
    Wake_on_attach                                   wake_on_attach{Wake_on_attach::no};
    bool                                             in_world{false};
    erhe::property::Observer_token                   physics_material_observer{};
    erhe::property::Observer_token                   collision_filter_observer{};
    // Node -> body: the node's transform observer, alive with the body. Every
    // transform write that is not the system's own body -> node writeback
    // queues the entry (node_pose_pending, Node_physics_system::
    // m_pending_node_poses) for the next pose pass.
    erhe::scene::Transform_observer_token            transform_observer{};
    bool                                             node_pose_pending{false};
    // Queued for apply_pending_shape_scales(), which runs whether or not the simulation does.
    bool                                             shape_scale_pending{false};
    // The apply_pending_node_poses() pass that last wrote this body, so a
    // kinematic physical body moved by its node is not re-targeted twice.
    std::uint64_t                                    node_pose_applied_pass{0};
    // Debug visualization points, filled by the physics tool.
    std::vector<glm::vec3>                           markers{};
};

// The per-scene owner of the `Node_physics` value group's runtime state
// (doc/erhe/scene.md "Node systems"). One of these is owned by
// each Scene_root and added to its scene, which drives it from the three
// change sites.
//
// A node has a live rigid body exactly while it carries the group
// (Node_physics.motion_mode differs from Motion_mode::e_none), is registered
// in this scene and its derived active bit is set.
class Node_physics_system : public erhe::scene::INode_system
{
public:
    explicit Node_physics_system(Scene_root& scene_root);
    ~Node_physics_system() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // The entry of `node`, or nullptr when this scene has none for it. An
    // entry exists while the node carries the group or a collision shape was
    // built for it.
    [[nodiscard]] auto find      (const erhe::scene::Node& node) const -> const Node_physics_entry*;
    [[nodiscard]] auto find      (const erhe::scene::Node& node)       ->       Node_physics_entry*;
    // The live rigid body of `node`, or nullptr.
    [[nodiscard]] auto get_rigid_body    (const erhe::scene::Node& node) const -> erhe::physics::IRigid_body*;
    // The node of a body this system made, from the body's owner; nullptr for any other body.
    [[nodiscard]] static auto get_rigid_body_node(const erhe::physics::IRigid_body& rigid_body) -> erhe::scene::Node*;
    // The shape as the body uses it (at the node's world scale), and the source it is made from (node space).
    [[nodiscard]] auto get_collision_shape       (const erhe::scene::Node& node) const -> std::shared_ptr<erhe::physics::ICollision_shape>;
    [[nodiscard]] auto get_source_collision_shape(const erhe::scene::Node& node) const -> std::shared_ptr<erhe::physics::ICollision_shape>;
    [[nodiscard]] auto get_source_scale          (const erhe::scene::Node& node) const -> glm::vec3;

    // The node's source shape, in node space or at source_scale (doc/editor/physics.md "Collision shapes follow the node's scale").
    void set_collision_shape(
        erhe::scene::Node&                                      node,
        const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape,
        const glm::vec3&                                        source_scale = glm::vec3{1.0f}
    );

    // Swaps the live static body's shape in place and wakes only the bodies around changed_bounds, the world box where
    // the new shape differs from the old (a terrain chunk whose heights changed in part); without a static body it
    // is set_collision_shape().
    void set_static_collision_shape(
        erhe::scene::Node&                                      node,
        const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape,
        const erhe::math::Aabb&                                 changed_bounds
    );

    void set_wake_on_attach(erhe::scene::Node& node, Wake_on_attach wake_on_attach);

    // Temporarily overrides the body to kinematic for user interaction; the
    // node's motion mode value is unchanged.
    void begin_interaction(const erhe::scene::Node& node);
    void end_interaction  (const erhe::scene::Node& node);

    // Snaps the body instantly to the node's current world pose with zero
    // velocities (and wakes it if dynamic), so the simulation does not react
    // with a corrective impulse. A no-op for a body that cannot produce such a
    // reaction.
    void teleport_to_node(const erhe::scene::Node& node);

    // Gives every dynamic body its node's initial velocities, in world space (a play's start).
    void give_initial_velocities();

    // Wakes every dynamic body (a play's start): bodies enter the world asleep, and an asleep one would hang in the air.
    void wake_dynamic_bodies();

    // Every body at its node's world pose without velocity (a play's end); the bodies keep their activation.
    void place_bodies_at_rest();

    // The entries with a live body, parents before children, so a body-driven
    // node's transform is written after its ancestor's.
    [[nodiscard]] auto get_bodies() -> const std::vector<Node_physics_entry*>&;

    // Node -> body, called by Scene_root before the frame's simulation steps
    // (overlap phase, M1, under the physics step mutex). Writes the bodies
    // whose node transform was written since the previous pass - by a tool,
    // MCP, undo, animation or the propagation of an ancestor's edit; the
    // transform observer of each body's node queues them, so the pass costs
    // the changes, not the scene - parents before children, then re-targets
    // every kinematic physical body (a dragged body, or one authored so):
    // Jolt keeps the velocity of the last MoveKinematic, so a body whose node
    // stopped moving must be told to stay.
    void apply_pending_node_poses();
    // The same pass for a scene that does not simulate: each queued body stands at its node without velocity.
    void place_pending_bodies();
    // The bodies whose node transform was written since the previous call get their shape rebuilt where the node's
    // world scale changed. Called by Scene_root each frame (overlap phase, M1) also while the simulation is off, so a
    // body's shape never waits for the simulation to resume.
    void apply_pending_shape_scales();
    // Body -> node, called by Scene_root after the steps (prepare phase, M2)
    // for every active body. The writes keep the node's world scale and do not queue the body.
    void after_physics_simulation(Node_physics_entry& entry);

    // Body activation changes drive Item_flags::no_transform_update on the
    // body's node (set while an awake dynamic body drives it). The world
    // reports them from inside the simulation steps, which run in the
    // overlap phase (M1) while the render phase of the previous frame may
    // read the nodes, so between begin_simulation_steps() and
    // end_simulation_steps() a change is queued; apply_queued_body_activations()
    // applies the queue in the prepare phase (M2). A change reported outside
    // the steps (remove_rigid_body() drains the world's pending events, M2)
    // is applied at once. The queue keeps its capacity.
    void on_body_activation           (erhe::physics::IRigid_body& rigid_body, Body_activation activation);
    void begin_simulation_steps       ();
    void end_simulation_steps         ();
    void apply_queued_body_activations();

private:
    // The entry of `node`, created when there is none. The caller has already
    // decided the node needs one.
    [[nodiscard]] auto get_or_create(erhe::scene::Node& node) -> Node_physics_entry&;
    // Drops an entry that holds neither a body nor a shape worth remembering.
    void drop_if_empty(erhe::scene::Node& node);
    // Entries whose node died are of no use to anyone.
    void purge_expired();

    // Creates the body and adds it to the world when the node carries the
    // group, is active and this scene has a physics world; a no-op otherwise.
    void create_body (erhe::scene::Node& node, Node_physics_entry& entry);
    // Removes the body from the world and drops it, after tearing down the
    // joint constraints that referenced it.
    void destroy_body(Node_physics_entry& entry);
    // Destroy plus create, for a change only a fresh body realizes.
    void recreate_body(erhe::scene::Node& node, Node_physics_entry& entry);
    // Makes the body shape from the source at the node's current world scale.
    void build_body_shape(const erhe::scene::Node& node, Node_physics_entry& entry);
    // The pose pass's half of the transform change: swaps the body's shape in place when the world scale changed.
    void follow_world_scale(Node_physics_entry& entry);

    // Wakes the dynamic bodies around the old place of a static body that moved, was reshaped or removed (they do not
    // wake by themselves, doc/editor/physics.md "Static bodies wake what they leave").
    void wake_around_static_body(const erhe::math::Aabb& bounds);

    // Sets or clears the body's node flag for one activation change.
    void apply_body_activation(erhe::physics::IRigid_body& rigid_body, Body_activation activation);
    // Applies (in order) and removes the queued changes of one body; called
    // before the body is destroyed, so no queued change outlives it.
    void apply_queued_body_activations_of(const erhe::physics::IRigid_body& rigid_body);

    // Refreshes the create-info mirror from the node's effective values.
    void refresh_create_info(const erhe::scene::Node& node, Node_physics_entry& entry);
    // The mode the body is created with: the intended one, except that a
    // static trigger body is created kinematic non-physical (Jolt sensors must
    // be non-static to detect static bodies).
    [[nodiscard]] static auto get_effective_motion_mode(const Node_physics_entry& entry) -> erhe::physics::Motion_mode;

    // Subscribes the entry to its current material / filter; the subscription
    // dies with the entry, so the callback never outlives it.
    void observe_physics_material(Node_physics_entry& entry);
    void observe_collision_filter(Node_physics_entry& entry);
    void reapply_physics_material(Node_physics_entry& entry);
    void reapply_collision_filter(Node_physics_entry& entry);

    // Subscribes the entry to its node's transform updates; released with the
    // body.
    void observe_node_transform(Node_physics_entry& entry);
    // The transform observer's work: queues the entry once.
    void queue_node_pose(Node_physics_entry& entry);
    [[nodiscard]] auto is_node_pose_pending(const Node_physics_entry& entry) -> bool;
    // Takes the entry out of the queue (a body about to go).
    void unqueue_node_pose(Node_physics_entry& entry);
    // Teleports the body to the node's world pose and takes its velocity.
    static void place_body_at_rest(Node_physics_entry& entry);
    // At the node's world pose, without velocity whatever the motion mode.
    void place_body(Node_physics_entry& entry);
    // Moves the queue to m_pending_processing, parents before children.
    void take_pending_node_poses();
    // Writes the node's world pose into the body.
    void write_body_from_node(Node_physics_entry& entry);
    // Every body motion mode change goes through here, so the kinematic
    // physical list stays current.
    void set_body_motion_mode(Node_physics_entry& entry, erhe::physics::Motion_mode motion_mode);
    void update_kinematic_physical_membership(Node_physics_entry& entry);

    Scene_root&                                                       m_scene_root;
    std::unordered_map<const erhe::scene::Node*, Node_physics_entry>  m_entries;
    std::vector<Node_physics_entry*>                                  m_bodies;
    bool                                                              m_bodies_sorted{false};

    class Queued_body_activation
    {
    public:
        erhe::physics::IRigid_body* rigid_body{nullptr};
        Body_activation             activation{Body_activation::activated};
    };
    std::vector<Queued_body_activation>                               m_queued_body_activations;
    bool                                                              m_in_simulation_steps{false};

    // The node -> body queue. The observers fill it from whichever thread
    // writes a node transform or runs the propagation pass;
    // take_pending_node_poses() swaps it out under the mutex and the pass
    // works on the copy.
    ERHE_PROFILE_MUTEX(std::mutex, m_pending_mutex);
    std::vector<Node_physics_entry*>                                  m_pending_node_poses;
    std::vector<Node_physics_entry*>                                  m_pending_processing;
    std::vector<Node_physics_entry*>                                  m_pending_shape_scales;
    std::vector<Node_physics_entry*>                                  m_pending_shape_processing;
    std::vector<Node_physics_entry*>                                  m_kinematic_physical_bodies;
    std::uint64_t                                                     m_node_pose_pass{0};
    // True while after_physics_simulation() writes a node, so the node's
    // transform observer does not queue the body for its own pose.
    bool                                                              m_writing_nodes_from_bodies{false};
};

// The physics system of the scene holding `node`, or nullptr when the node is
// in no scene.
[[nodiscard]] auto find_node_physics_system(const erhe::scene::Node& node) -> Node_physics_system*;

// The collision shape built for `node`, through its scene's system; null when
// the node is in no scene or has none.
[[nodiscard]] auto get_node_collision_shape(const erhe::scene::Node& node) -> std::shared_ptr<erhe::physics::ICollision_shape>;
// The source of that shape (Node_physics_system::get_source_collision_shape()), for a caller that hands it back later.
[[nodiscard]] auto get_node_source_collision_shape(const erhe::scene::Node& node) -> std::shared_ptr<erhe::physics::ICollision_shape>;

// The live rigid body of `node`, through its scene's system; null when there
// is none.
[[nodiscard]] auto get_node_rigid_body(const erhe::scene::Node& node) -> erhe::physics::IRigid_body*;

// The shape at a node's world scale (absolute values): the shape itself at scale 1, a uniform scaling wrapper for
// a uniform scale, else a non-uniform scaled wrapper; null for an all-zero scale (doc/erhe/physics.md).
[[nodiscard]] auto make_node_scaled_collision_shape(
    const std::shared_ptr<erhe::physics::ICollision_shape>& shape,
    const glm::vec3&                                        world_scale
) -> std::shared_ptr<erhe::physics::ICollision_shape>;

// Hands `node`'s scene's system the collision shape. A no-op when the node is
// in no scene.
void set_node_collision_shape(erhe::scene::Node& node, const std::shared_ptr<erhe::physics::ICollision_shape>& collision_shape);

} // namespace editor
