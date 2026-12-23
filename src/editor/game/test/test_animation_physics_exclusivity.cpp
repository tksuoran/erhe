#include "erhe_scene/animation_edit.hpp"
#include "game/character_navigation_defaults.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/node_physics.hpp"

#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

// The rule that a node is animated or simulated, not both (doc/editor/physics.md "Animation and physics on one node"),
// over detached nodes.

namespace editor {

// The scene's navigation agent, which no test here reads.
auto get_character_navigation_defaults(const erhe::property::Dependency_object&) -> Character_settings
{
    return Character_settings{};
}

} // namespace editor

namespace {

using editor::Character;
using editor::Character_kind;
using editor::Channel_scope;
using editor::Exclusivity_change;
using editor::Exclusivity_conflict;
using editor::Exclusivity_details;
using editor::Node_physics;
using editor::Physics_binding;
using editor::Pickup;
using erhe::physics::Motion_mode;
using erhe::scene::Animation;
using erhe::scene::Animation_channel;
using erhe::scene::Animation_path;
using erhe::scene::Node;
using erhe::scene::Xform;

[[nodiscard]] auto make_node(const char* name, const std::shared_ptr<Node>& parent = {}) -> std::shared_ptr<Node>
{
    std::shared_ptr<Node> node = std::make_shared<Xform>(name);
    if (parent) {
        node->set_parent(parent);
    }
    return node;
}

// Above, Middle and Below in a chain, Other beside them, and one animation, Clip.
class Animation_physics_exclusivity : public testing::Test
{
public:
    [[nodiscard]] auto refusal(const Node& node, const Exclusivity_change change, const Exclusivity_details& details = {}) const -> std::string
    {
        return editor::get_exclusivity_refusal(animations, node, change, details);
    }

    void add_channel(const std::shared_ptr<Node>& node, const Animation_path path)
    {
        animations.front()->channels.push_back(erhe::scene::make_transform_channel(node, path, 0));
    }

    void add_channel(const std::shared_ptr<erhe::Item_base>& target, const erhe::property::Dependency_property& property)
    {
        animations.front()->channels.push_back(Animation_channel{.property = &property, .target = target});
    }

    std::vector<std::shared_ptr<Animation>> animations{std::make_shared<Animation>("Clip")};
    std::shared_ptr<Node> above {make_node("Above")};
    std::shared_ptr<Node> middle{make_node("Middle", above)};
    std::shared_ptr<Node> below {make_node("Below", middle)};
    std::shared_ptr<Node> other {make_node("Other")};
};

// Catches: a motion mode that does not count (a static or a kinematic body), a refusal without a body.
TEST_F(Animation_physics_exclusivity, a_body_of_any_motion_mode_takes_no_channel)
{
    EXPECT_EQ(refusal(*middle, Exclusivity_change::add_channel), "");
    for (const Motion_mode mode : {Motion_mode::e_static, Motion_mode::e_kinematic_non_physical, Motion_mode::e_kinematic_physical, Motion_mode::e_dynamic}) {
        middle->set_value(Node_physics::motion_mode_property, mode);
        EXPECT_EQ(editor::get_physics_binding(*middle), Physics_binding::rigid_body);
        for (const Exclusivity_change change : {Exclusivity_change::add_channel, Exclusivity_change::add_transform_channel}) {
            EXPECT_EQ(refusal(*middle, change), "'Middle' has a rigid body; remove the body to key it");
        }
    }
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_none);
    EXPECT_EQ(editor::get_physics_binding(*middle), Physics_binding::none);
    EXPECT_EQ(refusal(*middle, Exclusivity_change::add_transform_channel), "");
}

// Catches: a value of a physics group that is declared animatable.
TEST(Animation_physics_values, no_value_of_a_physics_group_is_animatable)
{
    // The items link the registrations of their types into this executable.
    const erhe::physics::Physics_joint_settings joint_settings{"j"};
    const erhe::physics::Collision_filter       collision_filter{"c"};
    const erhe::property::Property_registry&    registry = erhe::property::Property_registry::get();
    for (const erhe::property::Owner_type owner : {
        Node_physics::property_owner_type(), Character::property_owner_type(), Pickup::property_owner_type(),
        joint_settings.get_property_owner_type(), erhe::physics::Physics_material::property_owner_type(),
        collision_filter.get_property_owner_type()
    }) {
        std::size_t count = 0;
        for (std::size_t i = 0, end = registry.get_count(); i < end; ++i) {
            const erhe::property::Dependency_property& property = registry.get(static_cast<uint16_t>(i));
            if (property.get_owner_type() != owner) {
                continue;
            }
            ++count;
            EXPECT_EQ(property.get_default_metadata().flags & erhe::property::Property_flags::animatable, 0u) << registry.qualified_name(property);
        }
        EXPECT_GT(count, 0u) << erhe::property::get_owner_type_name(owner);
    }
    const erhe::scene::Xform node{"n"};
    EXPECT_EQ(erhe::scene::get_animation_refusal(node, Node_physics::mass_property.get()), "it is not declared animatable");
}

// Catches: the body alone counts, not the two other value groups.
TEST_F(Animation_physics_exclusivity, a_character_and_a_pickup_take_no_channel)
{
    for (const Character_kind kind : {Character_kind::player, Character_kind::bot}) {
        middle->set_value(Character::kind_property, kind);
        EXPECT_EQ(refusal(*middle, Exclusivity_change::add_channel), "'Middle' is a character; set its Character Kind to none to key it");
    }
    middle->clear_value(Character::kind_property);
    middle->set_value(Pickup::enabled_property, true);
    EXPECT_EQ(refusal(*middle, Exclusivity_change::add_channel), "'Middle' is a pickup; turn its Pickup off to key it");
}

// Catches: the mode read from the local value, so that a style's or a template's body is missed.
TEST_F(Animation_physics_exclusivity, the_effective_value_binds_whichever_layer_holds_it)
{
    const std::shared_ptr<Node> source = make_node("Source");
    source->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
    EXPECT_TRUE(middle->set_reference(source));
    EXPECT_EQ(editor::get_physics_binding(*middle), Physics_binding::rigid_body);
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_none);
    EXPECT_EQ(editor::get_physics_binding(*middle), Physics_binding::none);
}

// Catches: a binding that reaches the nodes below.
TEST_F(Animation_physics_exclusivity, a_binding_is_not_inherited)
{
    above->set_value(Node_physics::motion_mode_property, Motion_mode::e_static);
    above->set_value(Character::kind_property, Character_kind::player);
    above->set_value(Pickup::enabled_property, true);
    EXPECT_EQ(editor::get_physics_binding(*middle), Physics_binding::none);
}

// Catches: an ancestor keyed over a body, a descendant refused, a value channel of the ancestor refused.
TEST_F(Animation_physics_exclusivity, a_key_above_a_body_is_refused_and_one_below_is_not)
{
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
    EXPECT_EQ(
        refusal(*above, Exclusivity_change::add_transform_channel),
        "'Middle' has a rigid body and is below 'Above'; remove the body to key the transform of 'Above'"
    );
    EXPECT_EQ(refusal(*above, Exclusivity_change::add_channel), "");
    EXPECT_EQ(refusal(*below, Exclusivity_change::add_transform_channel), "");
    EXPECT_EQ(refusal(*other, Exclusivity_change::add_transform_channel), "");
}

// Catches: a scale-only channel that does not count, the own node missed, a descendant's channel counted.
TEST_F(Animation_physics_exclusivity, a_body_is_refused_on_and_below_a_transform_channel)
{
    for (const Animation_path path : {Animation_path::TRANSLATION, Animation_path::ROTATION, Animation_path::SCALE}) {
        animations.front()->channels.clear();
        add_channel(middle, path);
        EXPECT_EQ(refusal(*middle, Exclusivity_change::add_body), "'Middle' is animated by 'Clip'; remove its channels to give 'Middle' a rigid body");
        EXPECT_EQ(
            refusal(*below, Exclusivity_change::add_body, Exclusivity_details{.binding = Physics_binding::character}),
            "'Below' is below 'Middle', which 'Clip' moves; remove the transform channels of 'Middle' to make 'Below' a character"
        );
        EXPECT_EQ(refusal(*above, Exclusivity_change::add_body), "");
        EXPECT_EQ(refusal(*other, Exclusivity_change::add_body), "");
    }
}

// Catches: a value channel that does not count on its own node, or one that counts for the nodes below.
TEST_F(Animation_physics_exclusivity, a_value_channel_counts_on_its_node_alone)
{
    const std::shared_ptr<erhe::scene::Light> light = std::make_shared<erhe::scene::Light>("Lamp");
    below->set_parent(light);
    add_channel(light, erhe::scene::Light::intensity_property.get());
    EXPECT_EQ(
        refusal(*light, Exclusivity_change::add_body, Exclusivity_details{.binding = Physics_binding::pickup}),
        "'Lamp' is animated by 'Clip'; remove its channels to make 'Lamp' a pickup"
    );
    EXPECT_EQ(refusal(*below, Exclusivity_change::add_body), "");

    EXPECT_EQ(editor::find_animation_of_node(animations, *light, Channel_scope::transform), nullptr);
    EXPECT_EQ(editor::find_animation_of_node(animations, *light, Channel_scope::any_property), animations.front().get());
}

// Catches: a channel whose target is no node making a node animated.
TEST_F(Animation_physics_exclusivity, a_channel_on_a_material_animates_no_node)
{
    const std::shared_ptr<erhe::primitive::Material> material = std::make_shared<erhe::primitive::Material>();
    add_channel(material, erhe::primitive::Material::roughness_property.get());
    for (const std::shared_ptr<Node>& node : {above, middle, below, other}) {
        EXPECT_EQ(refusal(*node, Exclusivity_change::add_body), "");
    }
}

// Catches: the joints of a skin treated apart from other nodes: a ragdoll's bones carry bodies and no channel.
TEST_F(Animation_physics_exclusivity, skin_joints_are_nodes_like_any_other)
{
    erhe::scene::Skin skin{"Skin"};
    skin.skin_data.joints = {middle, below};
    add_channel(middle, Animation_path::ROTATION);
    EXPECT_NE(refusal(*middle, Exclusivity_change::add_body), "");
    EXPECT_NE(refusal(*below, Exclusivity_change::add_body), "");
    animations.front()->channels.clear();
    below->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
    EXPECT_NE(refusal(*middle, Exclusivity_change::add_transform_channel), "");
    EXPECT_NE(refusal(*below, Exclusivity_change::add_transform_channel), "");
}

// Catches: a move under an animated node admitted, a body deep in the moved part missed, a move that brings the body no
// new animated node refused.
TEST_F(Animation_physics_exclusivity, a_move_answers_for_the_nodes_above_the_new_place)
{
    below->set_value(Node_physics::motion_mode_property, Motion_mode::e_static);
    add_channel(other, Animation_path::TRANSLATION);
    const std::shared_ptr<Node> under_other = make_node("Under", other);
    EXPECT_EQ(
        refusal(*middle, Exclusivity_change::reparent, Exclusivity_details{.parent = under_other.get()}),
        "'Below' has a rigid body and 'Clip' moves 'Other'; 'Middle' cannot go below 'Other'"
    );
    EXPECT_EQ(refusal(*below, Exclusivity_change::reparent, Exclusivity_details{.parent = above.get()}), "");

    // A conflict a file brought: the node may move below the animated node it is under already.
    below->set_parent(under_other);
    EXPECT_EQ(refusal(*below, Exclusivity_change::reparent, Exclusivity_details{.parent = other.get()}), "");
    // A moved part without a body may go anywhere.
    EXPECT_EQ(refusal(*middle, Exclusivity_change::reparent, Exclusivity_details{.parent = other.get()}), "");
}

// Catches: a conflict that names the wrong side: the scan of a loaded scene is built on it.
TEST_F(Animation_physics_exclusivity, a_conflict_names_the_nearest_animated_node_and_its_animation)
{
    animations.push_back(std::make_shared<Animation>("Second"));
    animations.back()->channels.push_back(erhe::scene::make_transform_channel(above, Animation_path::TRANSLATION, 0));
    add_channel(middle, Animation_path::ROTATION);
    const std::optional<Exclusivity_conflict> nearest = editor::find_exclusivity_conflict(animations, *below, Physics_binding::rigid_body);
    ASSERT_TRUE(nearest.has_value());
    EXPECT_EQ(nearest->bound_node, below.get());
    EXPECT_EQ(nearest->animated_node, middle.get());
    EXPECT_EQ(nearest->animation, animations.front().get());

    animations.front()->channels.clear();
    const std::optional<Exclusivity_conflict> farther = editor::find_exclusivity_conflict(animations, *below, Physics_binding::rigid_body);
    ASSERT_TRUE(farther.has_value());
    EXPECT_EQ(farther->animated_node, above.get());
    EXPECT_EQ(farther->animation, animations.back().get());
    EXPECT_FALSE(editor::find_exclusivity_conflict(animations, *below, Physics_binding::none).has_value());
}

// Above, Other and what is below them, in the tree a scene walk sees.
class Exclusivity_scan : public Animation_physics_exclusivity
{
public:
    Exclusivity_scan()
    {
        above->set_parent(root);
        other->set_parent(root);
    }

    // "Bound: Animated Clip Clip2, Animated2 Clip" for each conflict, in the list's order.
    [[nodiscard]] auto scan() const -> std::vector<std::string>
    {
        std::vector<editor::Node_conflict> conflicts;
        editor::collect_exclusivity_conflicts(animations, *root, conflicts);
        std::vector<std::string> result;
        for (const editor::Node_conflict& conflict : conflicts) {
            std::string text      = conflict.bound_node.lock()->get_name();
            const char* separator = ": ";
            for (const editor::Conflict_source& source : conflict.sources) {
                text += separator + source.node.lock()->get_name();
                separator = ", ";
                for (const std::weak_ptr<Animation>& animation : source.animations) {
                    text += " " + animation.lock()->get_name();
                }
            }
            result.push_back(text);
        }
        return result;
    }

    std::shared_ptr<Node> root{make_node("Root")};
};

// Catches: a missed binding kind, a conflict without a channel, an animation listed once per channel.
TEST_F(Exclusivity_scan, lists_each_bound_node_once_with_every_animation_that_meets_it)
{
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_static);
    below ->set_value(Character::kind_property, Character_kind::bot);
    other ->set_value(Pickup::enabled_property, true);
    EXPECT_TRUE(scan().empty()) << "no channel, no conflict";

    animations.push_back(std::make_shared<Animation>("Second"));
    add_channel(middle, Animation_path::TRANSLATION);
    add_channel(middle, Animation_path::ROTATION);
    add_channel(above, Animation_path::SCALE);
    animations.back()->channels.push_back(erhe::scene::make_transform_channel(middle, Animation_path::SCALE, 0));
    EXPECT_EQ(scan(), (std::vector<std::string>{"Middle: Middle Clip Second, Above Clip", "Below: Middle Clip Second, Above Clip"}));

    add_channel(other, Animation_path::TRANSLATION);
    EXPECT_EQ(scan().size(), 3u);
    EXPECT_EQ(scan().back(), "Other: Other Clip");
    middle->clear_value(Node_physics::motion_mode_property);
    EXPECT_EQ(scan().front(), "Below: Middle Clip Second, Above Clip");
}

// Catches: the scan and the rule the edits ask apart from each other: a value channel above a body, a material's channel,
// a channel below a body, a node outside the tree.
TEST_F(Exclusivity_scan, agrees_with_the_rule_of_the_edits)
{
    const std::shared_ptr<erhe::scene::Light> light = std::make_shared<erhe::scene::Light>("Lamp");
    light->set_parent(root);
    other->set_parent(light);
    const std::shared_ptr<erhe::primitive::Material> material = std::make_shared<erhe::primitive::Material>();
    add_channel(light, erhe::scene::Light::intensity_property.get());
    add_channel(material, erhe::primitive::Material::roughness_property.get());
    add_channel(below, Animation_path::TRANSLATION);
    const std::shared_ptr<Node> outside = make_node("Outside");
    add_channel(outside, Animation_path::TRANSLATION);
    outside->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);

    const std::vector<std::shared_ptr<Node>> nodes{root, above, middle, below, light, other};
    for (const std::shared_ptr<Node>& bound_node : nodes) {
        bound_node->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
        const std::optional<Exclusivity_conflict> conflict = editor::find_exclusivity_conflict(animations, *bound_node, Physics_binding::rigid_body);
        const std::vector<std::string>            found    = scan();
        EXPECT_EQ(found.size(), conflict.has_value() ? 1u : 0u) << bound_node->get_name();
        EXPECT_EQ(conflict.has_value(), (bound_node == below) || (bound_node == light)) << bound_node->get_name();
        bound_node->clear_value(Node_physics::motion_mode_property);
    }
}

// Catches: a list that keeps the last scan's entries, or a removed animation alive.
TEST_F(Exclusivity_scan, starts_afresh_and_holds_nothing_alive)
{
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
    add_channel(middle, Animation_path::TRANSLATION);
    std::vector<editor::Node_conflict> conflicts;
    editor::collect_exclusivity_conflicts(animations, *root, conflicts);
    ASSERT_EQ(conflicts.size(), 1u);
    std::string text;
    editor::describe_conflict(conflicts.front(), text);
    EXPECT_EQ(text, "'Middle' has a rigid body and is animated by 'Clip'");
    animations.clear();
    EXPECT_TRUE(conflicts.front().sources.front().animations.front().expired());
    editor::collect_exclusivity_conflicts(animations, *root, conflicts);
    EXPECT_TRUE(conflicts.empty());
}

// Catches: a text that names one of several bindings or animated nodes.
TEST_F(Exclusivity_scan, the_text_names_every_side)
{
    middle->set_value(Node_physics::motion_mode_property, Motion_mode::e_dynamic);
    middle->set_value(Pickup::enabled_property, true);
    animations.push_back(std::make_shared<Animation>("Second"));
    add_channel(above, Animation_path::TRANSLATION);
    animations.back()->channels.push_back(erhe::scene::make_transform_channel(above, Animation_path::SCALE, 0));
    add_channel(middle, Animation_path::ROTATION);
    std::vector<editor::Node_conflict> conflicts;
    editor::collect_exclusivity_conflicts(animations, *root, conflicts);
    ASSERT_EQ(conflicts.size(), 1u);
    std::string text{"left over"};
    editor::describe_conflict(conflicts.front(), text);
    EXPECT_EQ(text, "'Middle' has a rigid body and is a pickup and is animated by 'Clip' and is below 'Above', which is moved by 'Clip', 'Second'");
}

// Catches: a property named once per channel, one without an expression, and a channel that does not play.
TEST_F(Animation_physics_exclusivity, the_channels_over_an_expression_are_listed_once_per_property)
{
    using erhe::scene::Light;
    const std::shared_ptr<Light> lamp = std::make_shared<Light>("Lamp");
    ASSERT_TRUE(lamp->set_expression(Light::intensity_property.get(), "2"));
    ASSERT_TRUE(lamp->set_expression(Light::cast_shadow_property.get(), "0"));
    const auto make_clip = [&lamp](const char* const name) {
        const std::shared_ptr<Animation> clip = std::make_shared<Animation>(name);
        for (const erhe::property::Dependency_property* const property : {
            Light::range_property.get_ptr(), Light::intensity_property.get_ptr(), Light::cast_shadow_property.get_ptr()
        }) {
            clip->channels.push_back(Animation_channel{.property = property, .sampler_index = 0, .target = lamp, .start_position = 0, .value_offset = 0});
        }
        return clip;
    };
    const std::vector<std::shared_ptr<Animation>> clips{make_clip("First clip"), make_clip("Second clip")};
    std::vector<editor::Expression_channel>       found;
    editor::collect_expression_channels(clips, found);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found.front().item.lock(), lamp);
    EXPECT_EQ(found.front().property, Light::intensity_property.get_ptr());
    EXPECT_EQ(found.front().animation.lock(), clips.front());
}

// Catches: a kept channel that reads another channel's keys, a shared sampler that goes, an unused one that goes.
TEST_F(Animation_physics_exclusivity, removed_channels_take_the_samplers_only_they_used)
{
    erhe::scene::Animation_state state;
    for (int i = 0; i < 4; ++i) {
        erhe::scene::Animation_sampler sampler;
        sampler.timestamps = {static_cast<float>(i)};
        state.samplers.push_back(std::move(sampler));
    }
    const auto channel = [&state](const std::shared_ptr<Node>& node, const Animation_path path, const std::size_t sampler_index) {
        state.channels.push_back(erhe::scene::make_transform_channel(node, path, sampler_index));
    };
    channel(middle, Animation_path::TRANSLATION, 0); // alone on 0
    channel(middle, Animation_path::SCALE,       1); // shares 1
    channel(other,  Animation_path::SCALE,       1);
    channel(other,  Animation_path::TRANSLATION, 3); // nothing uses 2
    erhe::scene::remove_channels(state, [&](const Animation_channel& entry) { return entry.target == middle; });
    ASSERT_EQ(state.channels.size(), 2u);
    ASSERT_EQ(state.samplers.size(), 3u);
    EXPECT_EQ(state.samplers[state.channels[0].sampler_index].timestamps.front(), 1.0f);
    EXPECT_EQ(state.samplers[state.channels[1].sampler_index].timestamps.front(), 3.0f);
    EXPECT_EQ(state.samplers[1].timestamps.front(), 2.0f);
}

} // anonymous namespace
