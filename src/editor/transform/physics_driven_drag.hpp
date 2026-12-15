#pragma once

#include <glm/glm.hpp>

#include <memory>
#include <vector>

namespace erhe {
    class Item_host;
}
namespace erhe::physics {
    class IRigid_body;
}
namespace erhe::scene {
    class Xformable; using Node = Xformable;
}

namespace editor {

class Physics_drag_constraint;
class Transform_entry;
struct Removed_items;

// Which gizmo drag a node drag is.
enum class Transform_drag_kind : unsigned int {
    translate = 0,
    rotate    = 1,
    scale     = 2
};

// The pull of jointed dynamic bodies by a Transform tool node drag in a playing scene (doc/editor/transform.md "Edits while a scene plays").
class Physics_driven_drag
{
public:
    Physics_driven_drag();
    ~Physics_driven_drag() noexcept;
    Physics_driven_drag(const Physics_driven_drag&) = delete;
    auto operator=(const Physics_driven_drag&) -> Physics_driven_drag& = delete;

    // Re-captures the drag-start pose of each entry it takes over (a dynamic
    // body may have moved since the entries were built).
    void begin(std::vector<Transform_entry>& entries, Transform_drag_kind kind);

    // True when begin() would pull every entry through a spring: the drag of a play that changes nothing recorded (doc/editor/transform.md "Edits while a scene plays").
    [[nodiscard]] static auto is_pull_of_jointed_bodies(const std::vector<Transform_entry>& entries, Transform_drag_kind kind) -> bool;

    // Called with the pose the gizmo asks for; returns true when the node is
    // pulled by a spring, so the caller must not write the node transform.
    auto drive(const erhe::scene::Node* node, const glm::mat4& world_from_node) -> bool;

    // True when the node is pulled by a spring in the current drag.
    [[nodiscard]] auto is_spring_driven(const erhe::scene::Node* node) const -> bool;
    [[nodiscard]] auto is_active       () const -> bool;

    // Detaches every spring.
    void end();

    // Scene close / content removal during a drag: release what belongs to it.
    void on_close_scene  (const erhe::Item_host* closing_host);
    void on_items_removed(const Removed_items& removed);

private:
    class Driven_node
    {
    public:
        Driven_node();
        Driven_node(Driven_node&&) noexcept;
        auto operator=(Driven_node&&) noexcept -> Driven_node&;
        ~Driven_node() noexcept;

        // Held strong while the drag runs: the node is what the drag drives,
        // and releasing it needs the node to still be there.
        std::shared_ptr<erhe::scene::Node>       node;
        const erhe::Item_host*                   item_host{nullptr};
        std::unique_ptr<Physics_drag_constraint> spring;
        glm::vec3                                center_of_mass_in_node{0.0f};
    };

    // The jointed dynamic body a translate or rotate drag of the entry pulls in a playing scene, or nullptr.
    [[nodiscard]] static auto get_pulled_body(const Transform_entry& entry, Transform_drag_kind kind) -> erhe::physics::IRigid_body*;

    static void release(Driven_node& driven_node);

    std::vector<Driven_node> m_driven_nodes;
};

}
