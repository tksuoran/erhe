#pragma once

#include "scene/animation_physics_exclusivity.hpp"

#include "erhe_property/property_value.hpp"

#include <string>
#include <vector>

namespace erhe {
    class Hierarchy;
    class Item_base;
}

namespace editor {

class App_context;

// get_exclusivity_refusal() with the animations of the item's scene, or of the new parent's; a reparent also answers for the channels, nodes and sequences that enter that scene.
[[nodiscard]] auto get_scene_exclusivity_refusal(
    const erhe::Hierarchy&     item,
    Exclusivity_change         change,
    const Exclusivity_details& details = Exclusivity_details{}
) -> std::string;

// Asked by an operation's execute before it changes anything; empty outside the first execute of a new entry (doc/editor/operations.md "Animation or physics").
[[nodiscard]] auto get_parent_change_refusal(const App_context& context, const erhe::Hierarchy& item, const erhe::Hierarchy* parent) -> std::string;
// The same for an operation that gives the node a binding; a node that is bound already is not refused.
[[nodiscard]] auto get_new_binding_refusal(const App_context& context, const erhe::scene::Node& node, Physics_binding binding) -> std::string;

// For a caller that reports the refusal before it hands over the write's operation.
[[nodiscard]] auto get_value_write_refusal(
    const erhe::Item_base&                     item,
    const erhe::property::Dependency_property& property,
    const erhe::property::Property_value&      value
) -> std::string;

// A property is driven by an expression or by the channels of its scene, not by both (doc/editor/operations.md "Animation or expression").
// Why a channel may not drive the property: it has an expression.
[[nodiscard]] auto get_channel_expression_refusal(const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> std::string;
// Why an expression may not: a channel of an animation of the item's scene does. Walks those channels: for an edit, not for a frame.
[[nodiscard]] auto get_expression_write_refusal(App_context& context, const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> std::string;
// The same for an operation's execute: empty outside the first execute of a new entry.
[[nodiscard]] auto get_new_expression_refusal(App_context& context, const erhe::Item_base& item, const erhe::property::Dependency_property& property) -> std::string;

// Made before a property write and asked after it, since the effective value binds (an expression, an uncovered value); the caller takes a refused write back.
class Physics_binding_write_guard
{
public:
    explicit Physics_binding_write_guard(const App_context& context);

    // Before the write: a plain value is refused without touching the item; empty for what only the write can tell.
    [[nodiscard]] auto get_refusal_of(
        const erhe::Item_base&                     item,
        const erhe::property::Dependency_property& property,
        const erhe::property::Property_value&      value
    ) const -> std::string;
    void watch(const erhe::Item_base& item);
    [[nodiscard]] auto get_refusal() const -> std::string;

private:
    bool                                  m_recording{false};
    std::vector<const erhe::scene::Node*> m_unbound_nodes;
};

} // namespace editor
