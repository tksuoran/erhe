#pragma once

#include "erhe_scene/mesh.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <memory>

namespace erhe::geometry  { class Geometry; }
namespace erhe::primitive { class Primitive; class Primitive_render_shape; }

namespace editor {

class App_context;
class Operation;

// One mesh primitive a live component edit writes: the optimization hold of the edit, and the fork of a shared Geometry
// (doc/editor/transform.md "Live vertex writes").
class Mesh_edit_target
{
public:
    [[nodiscard]] auto get_render_shape() const -> std::shared_ptr<erhe::primitive::Primitive_render_shape>;

    // Whether something else than this edit gave the mesh another Geometry since the edit began. The edit then ends by a cancel.
    [[nodiscard]] auto is_geometry_replaced() const -> bool;

    // The optimized variant goes now, and the hold keeps a running build from publishing one from before the edit.
    void begin_hold();
    void end_hold  ();

    // Gives the mesh another primitive and moves the hold to it.
    void replace_primitive(App_context& context, const erhe::scene::Mesh_primitive& mesh_primitive);

    // In Fork mode, a Geometry with another user is copied for this mesh. Call it before the first write.
    void fork_if_shared(App_context& context);
    // The edit cannot go on, for example because a primitive cannot be built: notes it and queues the cancel of the edit.
    void refuse(App_context& context, const char* reason);
    // Null when the target has not forked.
    [[nodiscard]] auto make_fork_operation() const -> std::shared_ptr<Operation>;

    // Ends a cancelled edit: the primitive from before it comes back (null: it was kept) and is optimized again. A mesh
    // whose Geometry was replaced keeps what it has now.
    void end_cancelled(App_context& context, const erhe::scene::Mesh_primitive* before);

    std::weak_ptr<erhe::scene::Mesh>            mesh;
    std::size_t                                 primitive_index{0};
    std::shared_ptr<erhe::geometry::Geometry>   geometry;       // the fork after fork_if_shared()
    std::shared_ptr<erhe::primitive::Primitive> held_primitive; // null without a hold
    bool                                        forked{false};
    bool                                        refused{false}; // no write follows, and the edit ends by a cancel
    erhe::scene::Mesh_primitive                 fork_before;
    erhe::scene::Mesh_primitive                 fork_after;
};

// Whether the matrix differs from identity by more than rounding.
[[nodiscard]] auto is_nontrivial_delta(const glm::mat4& m) -> bool;

// Whether a gizmo went further from `from` to `to` than float places there tell apart: a turn or a scale, or a
// translation of more than a few units in the last place of the two positions.
[[nodiscard]] auto is_resolved_travel(const glm::mat4& world_delta, const glm::mat4& from, const glm::mat4& to) -> bool;

// World units per mesh unit of a node: the cube root of what it does to a volume.
[[nodiscard]] auto get_mean_scale(const glm::mat4& world_from_node) -> float;

// A rotation with the normal as +Y and the tangent, made square to it, as +X.
[[nodiscard]] auto make_frame_rotation_normal_up(glm::vec3 normal_ws, glm::vec3 tangent_ws) -> glm::quat;

} // namespace editor
