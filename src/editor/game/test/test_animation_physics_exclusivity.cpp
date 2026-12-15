#include "game/character_navigation_defaults.hpp"
#include "game/character_properties.hpp"
#include "game/pickup_properties.hpp"
#include "scene/animation_physics_exclusivity.hpp"
#include "scene/node_physics.hpp"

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

} // anonymous namespace
