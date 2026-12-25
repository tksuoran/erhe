// The evaluator of an arrangement (doc/erhe/scene.md "Animation evaluator"): the value of a lane before, inside, between
// and after its clips, what lets go of a property, and one update per transformed node.

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_evaluator.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/scene_host.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_scene/xform_op.hpp"

#include <gtest/gtest.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Counts the heap allocations of this thread. Left out with an allocator library that replaces operator new itself, and
// with the MSVC debug library, where each container allocates, also an empty one.
#if !defined(ERHE_MALLOC_LIBRARY_MIMALLOC) && !defined(ERHE_MALLOC_LIBRARY_JEMALLOC) && !(defined(_ITERATOR_DEBUG_LEVEL) && (_ITERATOR_DEBUG_LEVEL > 0))
#   define ERHE_TEST_COUNTS_ALLOCATIONS
static thread_local std::size_t s_allocation_count = 0;

void* operator new(const std::size_t size, const std::nothrow_t&) noexcept
{
    ++s_allocation_count;
    return std::malloc((size > 0) ? size : 1);
}
void* operator new(const std::size_t size)
{
    void* const pointer = operator new(size, std::nothrow);
    if (pointer == nullptr) {
        throw std::bad_alloc{};
    }
    return pointer;
}
void operator delete(void* const pointer) noexcept { std::free(pointer); }
void operator delete(void* const pointer, std::size_t) noexcept { std::free(pointer); }
#endif

namespace {

using erhe::property::Dependency_property;
using erhe::property::Value_source;
using erhe::scene::Animation;
using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_channel;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_evaluator;
using erhe::scene::Animation_interpolation_mode;
using erhe::scene::Animation_path;
using erhe::scene::Animation_sampler;
using erhe::scene::Animation_track;
using erhe::scene::Clip_direction;
using erhe::scene::Clip_hold;
using erhe::scene::Light;
using erhe::scene::Xform;
using erhe::scene::Xformable;
using erhe::scene::make_preview_arrangement;

class Test_scene_host : public erhe::scene::Scene_host
{
public:
    Test_scene_host() : scene{"test scene", this} {}

    auto get_host_name   () const -> const char*        override { return "Test_scene_host"; }
    auto get_hosted_scene()       -> erhe::scene::Scene* override { return &scene; }

    void register_node    (const std::shared_ptr<erhe::scene::Node>&   node)   override { scene.register_node  (node); }
    void unregister_node  (const std::shared_ptr<erhe::scene::Node>&   node)   override { scene.unregister_node(node); }
    void register_camera  (const std::shared_ptr<erhe::scene::Camera>&)        override {}
    void unregister_camera(const std::shared_ptr<erhe::scene::Camera>&)        override {}
    void register_mesh    (const std::shared_ptr<erhe::scene::Mesh>&)          override {}
    void unregister_mesh  (const std::shared_ptr<erhe::scene::Mesh>&)          override {}
    void register_skin    (const std::shared_ptr<erhe::scene::Skin>&)          override {}
    void unregister_skin  (const std::shared_ptr<erhe::scene::Skin>&)          override {}
    void register_light   (const std::shared_ptr<erhe::scene::Light>&)         override {}
    void unregister_light (const std::shared_ptr<erhe::scene::Light>&)         override {}

    void on_mesh_primitives_changed    (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_material_changed      (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_flags_changed         (const std::shared_ptr<erhe::scene::Mesh>&, uint64_t, uint64_t) override {}
    void on_mesh_transform_changed     (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_primitive_data_changed(const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_display_color_changed (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_mesh_lod_changed           (const std::shared_ptr<erhe::scene::Mesh>&, const erhe::scene::Lod_data&) override {}
    void on_mesh_bounds_changed        (const std::shared_ptr<erhe::scene::Mesh>&) override {}
    void on_light_changed              (const std::shared_ptr<erhe::scene::Light>&) override {}

    erhe::scene::Scene scene;
};

constexpr float c_authored = -1.0f;

void add_channel(
    Animation&                               animation,
    const std::shared_ptr<erhe::Item_base>&  target,
    const Dependency_property&               property,
    std::vector<float>                       timestamps,
    std::vector<float>                       values,
    const Animation_interpolation_mode       mode = Animation_interpolation_mode::LINEAR
)
{
    Animation_sampler sampler{mode};
    sampler.set(std::move(timestamps), std::move(values));
    animation.samplers.push_back(std::move(sampler));
    Animation_channel channel{};
    channel.property      = &property;
    channel.sampler_index = animation.samplers.size() - 1;
    channel.target        = target;
    animation.channels.push_back(channel);
}

// Two seconds long, one float from `first` to `last`.
[[nodiscard]] auto make_intensity(const std::shared_ptr<Light>& light, const float first, const float last) -> std::shared_ptr<Animation>
{
    std::shared_ptr<Animation> animation = std::make_shared<Animation>("intensity");
    add_channel(*animation, light, Light::intensity_property.get(), {0.0f, 2.0f}, {first, last});
    return animation;
}

// x from `first` to `last` in two seconds.
void add_translation(Animation& animation, const std::shared_ptr<Xform>& node, const float first, const float last)
{
    add_channel(animation, node, Xformable::translation_property.get(), {0.0f, 2.0f}, {first, 0.0f, 0.0f, last, 0.0f, 0.0f});
}

// A quarter turn around y in two seconds.
void add_rotation(Animation& animation, const std::shared_ptr<Xform>& node)
{
    const float half = std::sqrt(0.5f);
    add_channel(animation, node, Xformable::rotation_property.get(), {0.0f, 2.0f}, {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, half, 0.0f, half});
}

void add_scale(Animation& animation, const std::shared_ptr<Xform>& node)
{
    add_channel(animation, node, Xformable::scale_property.get(), {0.0f, 2.0f}, {1.0f, 1.0f, 1.0f, 3.0f, 3.0f, 3.0f});
}

[[nodiscard]] auto make_clip(const std::shared_ptr<Animation>& animation, const float start, const Clip_hold before, const Clip_hold after) -> Animation_clip
{
    Animation_clip clip{animation, 0, start};
    clip.before = before;
    clip.after  = after;
    return clip;
}

[[nodiscard]] auto make_arrangement(const std::vector<Animation_clip>& clips) -> Animation_arrangement
{
    Animation_arrangement arrangement;
    arrangement.tracks = { Animation_track{.name = "Track"} };
    arrangement.clips  = clips;
    return arrangement;
}

[[nodiscard]] auto make_light() -> std::shared_ptr<Light>
{
    std::shared_ptr<Light> light = std::make_shared<Light>("light");
    light->set_intensity(7.5f);
    return light;
}

// Null: the light shows the intensity it authored, with no layer over it.
void expect_intensity(const Light& light, const std::optional<float> expected, const std::string& where)
{
    EXPECT_EQ(light.has_animated_value(Light::intensity_property.get()), expected.has_value()) << where;
    EXPECT_FLOAT_EQ(light.get_value(Light::intensity_property), expected.value_or(7.5f)) << where;
    EXPECT_FLOAT_EQ(light.get_animation_base_value(Light::intensity_property), 7.5f) << where;
}

// Catches: a wrong neighbor, side or precedence in a gap, and a layer left behind by a released lane.
TEST(animation_evaluator, a_lane_holds_or_releases_by_its_neighbors)
{
    const std::shared_ptr<Light>     light  = make_light();
    const std::shared_ptr<Animation> first  = make_intensity(light, 1.0f, 3.0f);
    const std::shared_ptr<Animation> second = make_intensity(light, 5.0f, 9.0f);
    for (unsigned int bits = 0; bits < 16; ++bits) {
        const auto get_hold = [bits](const unsigned int bit) { return ((bits >> bit) & 1u) != 0u ? Clip_hold::hold : Clip_hold::release; };
        const bool first_before  = get_hold(0) == Clip_hold::hold;
        const bool first_after   = get_hold(1) == Clip_hold::hold;
        const bool second_before = get_hold(2) == Clip_hold::hold;
        const bool second_after  = get_hold(3) == Clip_hold::hold;
        const std::optional<float> released{};
        const std::optional<float> before = first_before ? std::optional<float>{1.0f} : released;
        const std::optional<float> gap    = first_after ? std::optional<float>{3.0f} : (second_before ? std::optional<float>{5.0f} : released);
        const std::optional<float> after  = second_after ? std::optional<float>{9.0f} : released;

        class Expected
        {
        public:
            float                time;
            std::optional<float> value;
        };
        // The clips own [2, 4) and [6, 8).
        const std::vector<Expected> all{
            {0.0f, before}, {1.5f, before}, {2.0f, 1.0f}, {3.0f, 2.0f}, {4.0f, gap}, {5.0f, gap},
            {6.0f, 5.0f}, {7.0f, 7.0f}, {8.0f, after}, {20.0f, after}
        };
        Animation_evaluator evaluator;
        // Placement order is not time order.
        evaluator.set_arrangement(make_arrangement({make_clip(second, 6.0f, get_hold(2), get_hold(3)), make_clip(first, 2.0f, get_hold(0), get_hold(1))}));
        for (const Expected& expected : all) {
            evaluator.evaluate(expected.time);
            expect_intensity(*light, expected.value, "holds " + std::to_string(bits) + " at " + std::to_string(expected.time));
        }
        for (std::size_t i = all.size(); i-- > 0;) {
            evaluator.evaluate(all[i].time);
            expect_intensity(*light, all[i].value, "backwards, holds " + std::to_string(bits) + " at " + std::to_string(all[i].time));
        }
        evaluator.clear();
        expect_intensity(*light, {}, "stopped");
    }
}

// The first sample of a clip is the first it plays, which for a reversed one is the end of its source range.
TEST(animation_evaluator, a_gap_holds_the_samples_the_clip_plays_first_and_last)
{
    const std::shared_ptr<Light> light = make_light();
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    Animation_clip clip = make_clip(animation, 1.0f, Clip_hold::hold, Clip_hold::hold);
    clip.direction    = Clip_direction::reverse;
    clip.repeat_count = 1.5f;
    clip.speed        = 2.0f; // [1, 2.5)
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_arrangement({clip}));
    evaluator.evaluate(0.0f);
    expect_intensity(*light, 3.0f, "before");
    evaluator.evaluate(1.5f);
    expect_intensity(*light, 2.0f, "inside");
    evaluator.evaluate(9.0f);
    expect_intensity(*light, 2.0f, "after half a repeat");
}

TEST(animation_evaluator, one_animation_placed_twice_plays_in_both_places)
{
    const std::shared_ptr<Light>     light     = make_light();
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    Animation_evaluator evaluator;
    evaluator.set_arrangement(
        make_arrangement({
            make_clip(animation, 0.0f, Clip_hold::release, Clip_hold::release),
            make_clip(animation, 5.0f, Clip_hold::release, Clip_hold::release)
        })
    );
    ASSERT_EQ(evaluator.get_lanes().lanes.size(), 1u);
    for (const float start : {0.0f, 5.0f, 0.0f}) {
        evaluator.evaluate(start + 0.5f);
        expect_intensity(*light, 1.5f, "early");
        evaluator.evaluate(start + 1.5f);
        expect_intensity(*light, 2.5f, "late");
        evaluator.evaluate(3.0f);
        expect_intensity(*light, {}, "gap");
    }
}

// Catches: a clear that leaves a lane out, and one that puts something else than the authored value back.
TEST(animation_evaluator, clear_gives_every_target_its_authored_values)
{
    Test_scene_host host;
    const std::shared_ptr<Light> light = make_light();
    const std::shared_ptr<Xform> node  = std::make_shared<Xform>("node");
    node->set_parent(host.scene.get_root_node());
    node->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{c_authored, 2.0f, 3.0f}});
    const erhe::scene::Trs_transform authored = node->parent_from_node_transform();
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    add_translation(*animation, node, 4.0f, 8.0f);
    add_rotation   (*animation, node);
    add_scale      (*animation, node);
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_arrangement({make_clip(animation, 0.0f, Clip_hold::hold, Clip_hold::hold)}));
    evaluator.evaluate(1.0f);
    expect_intensity(*light, 2.0f, "playing");
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], 6.0f);

    evaluator.clear();
    expect_intensity(*light, {}, "stopped");
    EXPECT_FALSE(node->is_local_transform_animated());
    EXPECT_TRUE(node->parent_from_node_transform() == authored);
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], c_authored);

    evaluator.evaluate(1.0f); // the lanes stayed
    expect_intensity(*light, 2.0f, "again");
}

// Catches: an update per channel, and a child that keeps the previous pose of its parent.
TEST(animation_evaluator, three_lanes_of_a_node_update_it_once_and_move_its_child)
{
    Test_scene_host host;
    const std::shared_ptr<Xform> node  = std::make_shared<Xform>("node");
    const std::shared_ptr<Xform> child = std::make_shared<Xform>("child");
    node->set_parent(host.scene.get_root_node());
    child->set_parent(node);
    child->set_parent_from_node(erhe::scene::Trs_transform{glm::vec3{0.0f, 1.0f, 0.0f}});
    const std::shared_ptr<Animation> animation = std::make_shared<Animation>("animation");
    add_translation(*animation, node, 4.0f, 8.0f);
    add_rotation   (*animation, node);
    add_scale      (*animation, node);
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_arrangement({make_clip(animation, 1.0f, Clip_hold::release, Clip_hold::release)}));
    host.scene.update_node_transforms();

    int node_updates = 0;
    const erhe::scene::Transform_observer_token token = node->add_transform_observer([&node_updates](erhe::scene::Node&) { ++node_updates; });
    evaluator.evaluate(2.0f);
    EXPECT_EQ(node_updates, 1);
    EXPECT_FLOAT_EQ(child->world_from_node()[3][0], 6.0f);
    EXPECT_FLOAT_EQ(child->world_from_node()[3][1], 2.0f); // scaled by two

    node_updates = 0;
    evaluator.evaluate(0.0f); // all three are released
    EXPECT_EQ(node_updates, 1);
    EXPECT_FLOAT_EQ(child->world_from_node()[3][0], 0.0f);
    EXPECT_FLOAT_EQ(child->world_from_node()[3][1], 1.0f);

    node_updates = 0;
    evaluator.evaluate(0.5f); // nothing to release any more
    EXPECT_EQ(node_updates, 0);
}

// Catches: a release of one component that takes the pose of the others or writes the pose into the authored stack.
TEST(animation_evaluator, a_component_is_released_while_another_plays)
{
    Test_scene_host host;
    const std::shared_ptr<Xform> node = std::make_shared<Xform>("node");
    node->set_parent(host.scene.get_root_node());
    erhe::scene::Xform_op_stack stack;
    erhe::scene::Xform_op       op{};
    op.type  = erhe::scene::Xform_op_type::translate;
    op.value = glm::dvec3{-1.0, 2.0, 3.0};
    stack.ops.push_back(op);
    node->set_xform_op_stack(stack);

    const std::shared_ptr<Animation> move = std::make_shared<Animation>("move");
    const std::shared_ptr<Animation> grow = std::make_shared<Animation>("grow");
    add_translation(*move, node, 4.0f, 8.0f);
    add_scale      (*grow, node);
    Animation_arrangement arrangement = make_arrangement(
        {make_clip(move, 0.0f, Clip_hold::release, Clip_hold::release), make_clip(grow, 1.0f, Clip_hold::release, Clip_hold::release)}
    );
    arrangement.tracks.push_back(Animation_track{.name = "Second"});
    arrangement.clips[1].track = 1;
    Animation_evaluator evaluator;
    evaluator.set_arrangement(arrangement);

    evaluator.evaluate(1.5f);
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], 7.0f);
    EXPECT_FLOAT_EQ(node->get_value(Xformable::scale_property).x, 1.5f);

    int node_updates = 0;
    const erhe::scene::Transform_observer_token token = node->add_transform_observer([&node_updates](erhe::scene::Node&) { ++node_updates; });
    evaluator.evaluate(2.0f); // "move" ended, "grow" is half way
    EXPECT_EQ(node_updates, 1);
    EXPECT_FALSE(node->has_animated_value(Xformable::translation_property.get()));
    EXPECT_TRUE (node->has_animated_value(Xformable::scale_property.get()));
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], -1.0f);
    EXPECT_FLOAT_EQ(node->world_from_node()[3][1],  2.0f);
    EXPECT_FLOAT_EQ(node->world_from_node()[1][1],  2.0f);

    evaluator.evaluate(5.0f);
    EXPECT_FALSE(node->is_local_transform_animated());
    ASSERT_TRUE(node->has_xform_op_stack());
    EXPECT_TRUE(*node->get_xform_op_stack() == stack);
}

// Catches: a layer left on a property whose channel went, and a kept lane that loses its pose with it.
TEST(animation_evaluator, a_dropped_channel_leaves_no_layer)
{
    Test_scene_host host;
    const std::shared_ptr<Light> light = make_light();
    const std::shared_ptr<Xform> node  = std::make_shared<Xform>("node");
    node->set_parent(host.scene.get_root_node());
    const std::shared_ptr<Animation> animation = std::make_shared<Animation>("animation");
    add_translation(*animation, node, 4.0f, 8.0f);
    add_scale      (*animation, node);
    add_channel    (*animation, light, Light::intensity_property.get(), {0.0f, 2.0f}, {1.0f, 3.0f});
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_preview_arrangement(animation));
    evaluator.evaluate(1.0f);

    animation->channels.erase(animation->channels.begin());     // the translation
    animation->channels.erase(animation->channels.begin() + 1); // the intensity
    evaluator.set_arrangement(make_preview_arrangement(animation));
    expect_intensity(*light, {}, "dropped");
    EXPECT_FALSE(node->has_animated_value(Xformable::translation_property.get()));
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], 0.0f);
    EXPECT_FLOAT_EQ(node->get_value(Xformable::scale_property).x, 2.0f);

    Animation_arrangement muted = make_preview_arrangement(animation);
    muted.clips.front().muted = true;
    evaluator.set_arrangement(muted);
    EXPECT_FALSE(node->is_local_transform_animated());
}

// Catches: a lane that keeps the target of a closed scene alive, or its pose on it.
TEST(animation_evaluator, a_released_target_is_let_go)
{
    const std::shared_ptr<Light>     kept      = make_light();
    std::shared_ptr<Light>           closed    = make_light();
    const std::shared_ptr<Animation> animation = make_intensity(closed, 1.0f, 3.0f);
    add_channel(*animation, kept, Light::intensity_property.get(), {0.0f, 2.0f}, {4.0f, 6.0f});
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_preview_arrangement(animation));
    evaluator.evaluate(1.0f);
    expect_intensity(*closed, 2.0f, "playing");

    animation->channels.front().target.reset();
    evaluator.set_arrangement(make_preview_arrangement(animation));
    expect_intensity(*closed, {}, "released");
    const std::weak_ptr<Light> watch = closed;
    closed.reset();
    EXPECT_TRUE(watch.expired());

    evaluator.evaluate(2.0f);
    expect_intensity(*kept, 6.0f, "the other lane plays on");
}

// A clip whose animation is gone drives nothing (C8).
TEST(animation_evaluator, a_lane_whose_animation_is_gone_shows_the_authored_value)
{
    const std::shared_ptr<Light> light     = make_light();
    std::shared_ptr<Animation>   animation = make_intensity(light, 1.0f, 3.0f);
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_preview_arrangement(animation));
    evaluator.evaluate(1.0f);
    animation.reset();
    evaluator.evaluate(1.0f);
    expect_intensity(*light, {}, "gone");
}

TEST(animation_evaluator, the_last_of_two_channels_on_one_property_writes_it)
{
    const std::shared_ptr<Light>     light     = make_light();
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    add_channel(*animation, light, Light::intensity_property.get(), {0.0f, 2.0f}, {10.0f, 20.0f});
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_preview_arrangement(animation));
    ASSERT_EQ(evaluator.get_lanes().lanes.size(), 1u);
    evaluator.evaluate(1.0f);
    expect_intensity(*light, 15.0f, "last channel");
    evaluator.clear();
    expect_intensity(*light, {}, "stopped");
}

// Catches: a write skipped because the sample did not change, after an edit adopted the pose.
TEST(animation_evaluator, the_next_evaluation_covers_an_adopted_pose)
{
    Test_scene_host host;
    const std::shared_ptr<Light> light = make_light();
    const std::shared_ptr<Xform> node  = std::make_shared<Xform>("node");
    node->set_parent(host.scene.get_root_node());
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    add_translation(*animation, node, 4.0f, 8.0f);
    add_scale      (*animation, node);
    Animation_evaluator evaluator;
    evaluator.set_arrangement(make_preview_arrangement(animation));
    evaluator.evaluate(1.0f);
    light->clear_animated_value(Light::intensity_property.get());
    node->clear_animated_local_transform();

    // Only what is asked for.
    const std::array<const Dependency_property*, 1> properties{Xformable::translation_property.get_ptr()};
    evaluator.evaluate_properties(*node, properties, 1.0f);
    EXPECT_FLOAT_EQ(node->world_from_node()[3][0], 6.0f);
    EXPECT_FALSE(node->has_animated_value(Xformable::scale_property.get()));
    expect_intensity(*light, {}, "another item");

    evaluator.evaluate(1.0f);
    expect_intensity(*light, 2.0f, "the same time again");
    EXPECT_FLOAT_EQ(node->get_value(Xformable::scale_property).x, 2.0f);
}

#if defined(ERHE_TEST_COUNTS_ALLOCATIONS)
// Nodes on their own: the update of a scene has allocations of its own.
TEST(animation_evaluator, a_steady_frame_allocates_nothing)
{
    const std::shared_ptr<Light>     light     = make_light();
    const std::shared_ptr<Animation> animation = make_intensity(light, 1.0f, 3.0f);
    std::vector<std::shared_ptr<Xform>> nodes;
    for (int i = 0; i < 20; ++i) {
        nodes.push_back(std::make_shared<Xform>("node"));
        add_translation(*animation, nodes.back(), 4.0f, 8.0f);
        add_rotation   (*animation, nodes.back());
        add_scale      (*animation, nodes.back());
    }
    Animation_evaluator evaluator;
    evaluator.set_arrangement(
        make_arrangement({
            make_clip(animation, 0.0f, Clip_hold::hold, Clip_hold::hold),
            make_clip(animation, 3.0f, Clip_hold::hold, Clip_hold::hold)
        })
    );
    evaluator.evaluate(0.0f);
    const std::size_t lanes    = evaluator.get_lanes().lanes.capacity();
    const std::size_t clips    = evaluator.get_lanes().clips.capacity();
    const std::size_t expected = s_allocation_count;
    for (int i = 0; i < 100; ++i) {
        evaluator.evaluate(0.06f * static_cast<float>(i)); // both clips, the gap and the end
    }
    EXPECT_EQ(s_allocation_count, expected);
    EXPECT_EQ(evaluator.get_lanes().lanes.capacity(), lanes);
    EXPECT_EQ(evaluator.get_lanes().clips.capacity(), clips);
    EXPECT_FLOAT_EQ(light->get_intensity(), 3.0f);
}
#endif

void expect_same_bits(const float lhs, const float rhs, const std::string& where)
{
    EXPECT_EQ(std::bit_cast<uint32_t>(lhs), std::bit_cast<uint32_t>(rhs)) << where << ": " << lhs << " " << rhs;
}

// Catches: a preview time that is not the animation time to the bit, and a range outside the keys that shows something else.
TEST(animation_evaluator, the_preview_gives_the_bits_of_the_sampler_and_of_apply)
{
    for (const float first : {0.0f, 1.0f / 3.0f, -0.7f}) {
        const std::shared_ptr<Xform>     played    = std::make_shared<Xform>("played");
        const std::shared_ptr<Xform>     applied   = std::make_shared<Xform>("applied");
        const std::shared_ptr<Animation> animation = std::make_shared<Animation>("preview");
        const std::shared_ptr<Animation> other     = std::make_shared<Animation>("apply");
        const std::vector<float>         times{first, first + 0.4f, first + 1.7f};
        const std::vector<float>         later{first + 0.1f, first + 0.9f, first + 1.3f}; // ends before the other channels
        for (const auto& [target, owner] : {std::pair{played, animation}, std::pair{applied, other}}) {
            add_channel(*owner, target, Xformable::rotation_property.get(), times, {0.0f, 0.0f, 0.0f, 1.0f, 0.1f, 0.7f, 0.0f, 0.7f, 0.5f, 0.1f, 0.3f, 0.4f});
            add_channel(*owner, target, Xformable::scale_property.get(), later, {1.0f, 2.0f, 3.0f, 1.1f, 1.7f, 0.3f, 2.3f, 0.9f, 1.9f}, Animation_interpolation_mode::STEP);
            add_channel(
                *owner, target, Xformable::translation_property.get(), times,
                {
                    0.0f, 0.0f, 0.0f,   1.3f, 2.1f, 0.7f,   0.3f, 5.0f, 1.0f,
                    2.0f, 1.0f, 0.4f,   4.7f, 1.9f, 8.3f,   1.0f, 0.2f, 3.0f,
                    0.1f, 0.9f, 2.2f,   6.1f, 0.3f, 2.9f,   0.0f, 0.0f, 0.0f
                },
                Animation_interpolation_mode::CUBICSPLINE
            );
        }
        Animation_evaluator evaluator;
        evaluator.set_arrangement(make_preview_arrangement(animation));
        for (int frame = -60; frame < 180; ++frame) {
            // The playhead: whole nanoseconds, as seconds.
            const float       time  = static_cast<float>(static_cast<double>(frame * 16'666'667ll) / 1.0e9);
            const std::string where = "first key " + std::to_string(first) + " at " + std::to_string(time);
            evaluator.evaluate(time);
            other->apply(time);
            const glm::vec3 translation = played->get_value(Xformable::translation_property);
            const glm::quat rotation    = played->get_value(Xformable::rotation_property);
            const glm::vec3 scale       = played->get_value(Xformable::scale_property);

            Animation_channel sampled_translation = other->channels[2];
            Animation_channel sampled_scale       = other->channels[1];
            const glm::vec4   expected_translation = other->samplers[2].evaluate(sampled_translation, time);
            const glm::vec4   expected_scale       = other->samplers[1].evaluate(sampled_scale, time);
            for (int i = 0; i < 3; ++i) {
                expect_same_bits(translation[i], expected_translation[i], where + " translation");
                expect_same_bits(scale[i],       expected_scale[i],       where + " scale");
            }
            const glm::quat applied_rotation = applied->get_value(Xformable::rotation_property);
            for (int i = 0; i < 4; ++i) {
                expect_same_bits(rotation[i], applied_rotation[i], where + " rotation");
                for (int row = 0; row < 4; ++row) {
                    expect_same_bits(played->world_from_node()[i][row], applied->world_from_node()[i][row], where + " matrix");
                }
            }
        }
    }
}

} // anonymous namespace
