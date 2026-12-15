#include "transform/node_edit.hpp"

#include "animation/animation_keying.hpp"
#include "animation/pose_adoption.hpp"
#include "app_context.hpp"
#include "operations/node_transform_operation.hpp"

#include "erhe_scene/node.hpp"

#include <algorithm>

namespace editor {

namespace {

using Property_list = std::vector<const erhe::property::Dependency_property*>;

constexpr float c_rounding = 1.0e-5f; // of a transform that went through the matrices of its parents

[[nodiscard]] auto contains(const Property_list& properties, const erhe::property::Dependency_property* const property) -> bool
{
    return std::find(properties.begin(), properties.end(), property) != properties.end();
}

[[nodiscard]] auto differs(const glm::vec3 a, const glm::vec3 b) -> bool
{
    const glm::vec3 tolerance = c_rounding * glm::max(glm::vec3{1.0f}, glm::abs(a));
    return glm::any(glm::greaterThan(glm::abs(b - a), tolerance));
}

// A quaternion and its negative are one rotation.
[[nodiscard]] auto differs(const glm::quat a, const glm::quat b) -> bool
{
    const glm::quat near_b = (glm::dot(a, b) < 0.0f) ? -b : b;
    return
        (std::abs(near_b.x - a.x) > c_rounding) ||
        (std::abs(near_b.y - a.y) > c_rounding) ||
        (std::abs(near_b.z - a.z) > c_rounding) ||
        (std::abs(near_b.w - a.w) > c_rounding);
}

[[nodiscard]] auto holds_authored_start(const Node_edit_start& start) -> bool
{
    return
        (start.node->authored_parent_from_node_transform() == start.authored_from_node_before) &&
        (start.node->copy_xform_op_stack() == start.xform_op_stack_before);
}

} // anonymous namespace

auto get_transform_properties() -> const Property_list&
{
    static const Property_list properties{
        erhe::scene::Xformable::translation_property.get_ptr(),
        erhe::scene::Xformable::rotation_property.get_ptr(),
        erhe::scene::Xformable::scale_property.get_ptr()
    };
    return properties;
}

auto get_changed_transform_properties(const erhe::scene::Trs_transform& before, const erhe::scene::Trs_transform& after) -> Property_list
{
    if (differs(before.get_skew(), after.get_skew())) {
        return get_transform_properties();
    }
    Property_list changed;
    if (differs(before.get_translation(), after.get_translation())) {
        changed.push_back(erhe::scene::Xformable::translation_property.get_ptr());
    }
    if (differs(before.get_rotation(), after.get_rotation())) {
        changed.push_back(erhe::scene::Xformable::rotation_property.get_ptr());
    }
    if (differs(before.get_scale(), after.get_scale())) {
        changed.push_back(erhe::scene::Xformable::scale_property.get_ptr());
    }
    return changed;
}

auto with_transform_properties(
    const erhe::scene::Trs_transform& target,
    const erhe::scene::Trs_transform& source,
    const Property_list&                 properties
) -> erhe::scene::Trs_transform
{
    if (properties.size() == get_transform_properties().size()) {
        return source;
    }
    erhe::scene::Trs_transform result = target;
    if (contains(properties, erhe::scene::Xformable::translation_property.get_ptr())) {
        result.set_translation(source.get_translation());
    }
    if (contains(properties, erhe::scene::Xformable::rotation_property.get_ptr())) {
        result.set_rotation(source.get_rotation());
    }
    if (contains(properties, erhe::scene::Xformable::scale_property.get_ptr())) {
        result.set_scale(source.get_scale());
    }
    return result;
}

void capture_node_edit(const std::shared_ptr<erhe::scene::Node>& node, Node_edit_start& out_start)
{
    out_start.node                      = node;
    out_start.parent_from_node_before   = node->parent_from_node_transform();
    out_start.authored_from_node_before = node->authored_parent_from_node_transform();
    out_start.xform_op_stack_before     = node->copy_xform_op_stack();
    out_start.is_posed                  = node->is_local_transform_animated();
    out_start.has_adopted               = false;
}

void adopt_node_pose(App_context& context, Node_edit_start& start)
{
    if (!start.node->is_local_transform_animated() || !can_adopt_playback_pose(context, *start.node)) {
        return;
    }
    if (start.has_adopted || !start.is_posed) {
        start.node->clear_animated_local_transform(); // posed by a seek during the edit, over the edited values
    } else {
        static_cast<void>(adopt_playback_pose(*start.node));
    }
    start.has_adopted = true;
}

auto is_node_edit_changed(const Node_edit_start& start) -> bool
{
    if (!start.is_posed) {
        return !holds_authored_start(start);
    }
    if (!start.has_adopted && holds_authored_start(start)) {
        return false;
    }
    return !get_changed_transform_properties(start.parent_from_node_before, start.node->authored_parent_from_node_transform()).empty();
}

auto end_node_edit(App_context& context, Node_edit_start& start) -> Node_edit_end
{
    erhe::scene::Node& node = *start.node;
    Node_edit_end result;
    result.is_changed = is_node_edit_changed(start);
    const erhe::scene::Trs_transform written = node.authored_parent_from_node_transform();
    if (result.is_changed) {
        result.components = get_changed_transform_properties(start.parent_from_node_before, written);
    }
    if (start.has_adopted) {
        node.clear_animated_local_transform(); // a seek during the edit
    }
    if (start.is_posed) {
        // From the authored state again: the pose of the other components passed through the xformOp stack.
        node.restore_local_transform(start.authored_from_node_before, start.xform_op_stack_before);
        if (result.is_changed) {
            node.set_parent_from_node(with_transform_properties(start.authored_from_node_before, written, result.components));
        }
    }
    Pose_adoption adoption;
    if (start.has_adopted) {
        start.has_adopted = false;
        Property_list kept;
        for (const erhe::property::Dependency_property* const property : get_transform_properties()) {
            if (!contains(result.components, property)) {
                kept.push_back(property);
            }
        }
        Pose_adoption{start.node, std::move(kept)}.show(context);
        adoption = Pose_adoption{start.node, result.components};
    }
    if (result.is_changed || !start.is_posed) {
        result.operation = std::make_shared<Node_transform_operation>(
            Node_transform_operation::Parameters{
                .node                    = start.node,
                .parent_from_node_before = start.authored_from_node_before,
                .parent_from_node_after  = node.authored_parent_from_node_transform(),
                .xform_op_stack_before   = start.xform_op_stack_before,
                .pose_adoption           = std::move(adoption)
            }
        );
    }
    return result;
}

void give_up_node_edit(App_context& context, Node_edit_start& start)
{
    if (start.has_adopted) {
        start.node->clear_animated_local_transform(); // a seek during the edit
    }
    start.node->restore_local_transform(start.authored_from_node_before, start.xform_op_stack_before);
    if (start.has_adopted) {
        start.has_adopted = false;
        Pose_adoption{start.node, get_transform_properties()}.show(context);
    }
}

}
