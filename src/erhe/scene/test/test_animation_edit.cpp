// The keyframe edit helpers of erhe_scene/animation_edit.hpp: edits keep the
// sampler layout valid, and ensure_channel() seeds a channel from any
// animatable property.

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <memory>

namespace {

using erhe::scene::Animation;
using erhe::scene::Animation_interpolation_mode;
using erhe::scene::Animation_sampler;

// One translation channel, three keys at 0, 1, 2 with x = 0, 10, 20.
void make_animation(Animation& animation, const Animation_interpolation_mode mode, const std::shared_ptr<erhe::scene::Xform>& node)
{
    Animation_sampler sampler{Animation_interpolation_mode::LINEAR};
    sampler.set(
        std::vector<float>{0.0f, 1.0f, 2.0f},
        std::vector<float>{0.0f, 0.0f, 0.0f,  10.0f, 0.0f, 0.0f,  20.0f, 0.0f, 0.0f}
    );
    animation.samplers.push_back(std::move(sampler));
    animation.channels.push_back(erhe::scene::make_transform_channel(node, erhe::scene::Animation_path::TRANSLATION, 0));
    if (mode == Animation_interpolation_mode::CUBICSPLINE) {
        ASSERT_TRUE(erhe::scene::set_sampler_interpolation_mode(animation, 0, mode));
    }
}

[[nodiscard]] auto is_sorted_strictly(const std::vector<float>& timestamps) -> bool
{
    return std::adjacent_find(timestamps.begin(), timestamps.end(), [](const float a, const float b) -> bool { return !(a < b); }) == timestamps.end();
}

}

TEST(animation_edit, insert_delete_and_retime_keep_sorted_timestamps_linear)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    Animation animation{"a"};
    make_animation(animation, Animation_interpolation_mode::LINEAR, node);
    const Animation_sampler& sampler = animation.samplers[0];

    const std::size_t inserted = erhe::scene::insert_keyframe(animation, 0, 0.5f);
    EXPECT_EQ(inserted, 1u);
    ASSERT_EQ(sampler.timestamps.size(), 4u);
    EXPECT_EQ(sampler.data.size(), 12u);
    EXPECT_TRUE(is_sorted_strictly(sampler.timestamps));
    EXPECT_FLOAT_EQ(sampler.data[3], 5.0f); // the curve's value is kept

    EXPECT_EQ(erhe::scene::insert_keyframe(animation, 0, 0.5f), 1u); // existing key, none added
    EXPECT_EQ(sampler.timestamps.size(), 4u);

    const float applied = erhe::scene::set_keyframe_time(animation, 0, 1, 5.0f); // clamped by the neighbor
    EXPECT_LT(applied, sampler.timestamps[2]);
    EXPECT_TRUE(is_sorted_strictly(sampler.timestamps));

    EXPECT_TRUE(erhe::scene::delete_keyframe(animation, 0, 1));
    EXPECT_EQ(sampler.timestamps.size(), 3u);
    EXPECT_EQ(sampler.data.size(), 9u);
    EXPECT_TRUE(is_sorted_strictly(sampler.timestamps));
}

// Catches: a key named at a time where delete_key_at_time() finds none, and the reverse.
TEST(animation_edit, find_key_at_time_names_the_key_a_delete_takes)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    Animation animation{"a"};
    make_animation(animation, Animation_interpolation_mode::LINEAR, node);

    EXPECT_EQ(erhe::scene::find_key_at_time(animation, 0, 1.0f), std::optional<std::size_t>{1});
    EXPECT_EQ(erhe::scene::find_key_at_time(animation, 0, 1.0005f), std::optional<std::size_t>{1});
    EXPECT_FALSE(erhe::scene::find_key_at_time(animation, 0, 1.5f).has_value());
    EXPECT_FALSE(erhe::scene::delete_key_at_time(animation, 0, 1.5f));
    EXPECT_TRUE(erhe::scene::delete_key_at_time(animation, 0, 1.0f));
    EXPECT_FALSE(erhe::scene::find_key_at_time(animation, 0, 1.0f).has_value());
}

TEST(animation_edit, cubic_edits_keep_the_triplet_layout)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    Animation animation{"a"};
    make_animation(animation, Animation_interpolation_mode::CUBICSPLINE, node);
    const Animation_sampler& sampler = animation.samplers[0];

    EXPECT_EQ(sampler.data.size(), 3u * 9u);
    EXPECT_EQ(animation.channels[0].value_offset, 3u);
    EXPECT_EQ(erhe::scene::get_sampler_value_stride(sampler), 9u);

    static_cast<void>(erhe::scene::insert_keyframe(animation, 0, 1.5f));
    ASSERT_EQ(sampler.timestamps.size(), 4u);
    EXPECT_EQ(sampler.data.size(), 4u * 9u);
    EXPECT_TRUE(is_sorted_strictly(sampler.timestamps));
    EXPECT_EQ(animation.channels[0].value_offset, 3u);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 2, 0), 15.0f);

    EXPECT_TRUE(erhe::scene::delete_keyframe(animation, 0, 2));
    EXPECT_EQ(sampler.data.size(), 3u * 9u);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 2, 0), 20.0f);

    erhe::scene::set_keyframe_tangent(animation, 0, 1, 0, erhe::scene::Tangent_side::out, 7.0f);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_tangent(animation, 0, 1, 0, erhe::scene::Tangent_side::out), 7.0f);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 1, 0), 10.0f);
}

TEST(animation_edit, a_value_is_set_per_component)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    Animation animation{"a"};
    make_animation(animation, Animation_interpolation_mode::LINEAR, node);

    erhe::scene::set_keyframe_value(animation, 0, 1, 1, 3.0f);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 1, 0), 10.0f);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 1, 1), 3.0f);
    EXPECT_FLOAT_EQ(erhe::scene::get_keyframe_value(animation, 0, 1, 2), 0.0f);
    EXPECT_FLOAT_EQ(animation.samplers[0].data[4], 3.0f);
}

TEST(animation_edit, a_structural_edit_resets_the_channel_cursor)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    Animation animation{"a"};
    make_animation(animation, Animation_interpolation_mode::LINEAR, node);

    animation.channels[0].start_position = 2;
    static_cast<void>(erhe::scene::insert_keyframe(animation, 0, 0.5f));
    EXPECT_EQ(animation.channels[0].start_position, 0u);

    animation.channels[0].start_position = 2;
    EXPECT_TRUE(erhe::scene::delete_keyframe(animation, 0, 1));
    EXPECT_EQ(animation.channels[0].start_position, 0u);
}

namespace {

[[nodiscard]] auto ensure_channel(
    Animation&                                 animation,
    const std::shared_ptr<erhe::Item_base>&    target,
    const erhe::property::Dependency_property& property,
    const float                                time
) -> std::size_t
{
    return erhe::scene::ensure_channel(animation, target, property, time, erhe::scene::get_key_value(*target, property));
}

} // anonymous namespace

TEST(animation_edit, ensure_channel_on_a_float_property)
{
    auto light = std::make_shared<erhe::scene::Light>("l");
    light->set_intensity(4.0f);
    Animation animation{"a"};

    const std::size_t index = ensure_channel(animation, light, *erhe::scene::Light::intensity_property.get_ptr(), 1.0f);
    ASSERT_EQ(animation.channels.size(), 1u);
    EXPECT_EQ(ensure_channel(animation, light, *erhe::scene::Light::intensity_property.get_ptr(), 2.0f), index);
    EXPECT_EQ(animation.channels.size(), 1u);
    ASSERT_EQ(animation.samplers.size(), 1u);
    EXPECT_EQ(animation.samplers[0].interpolation_mode, Animation_interpolation_mode::LINEAR);
    EXPECT_EQ(animation.samplers[0].timestamps, std::vector<float>{1.0f});
    EXPECT_EQ(animation.samplers[0].data, std::vector<float>{4.0f});

    std::size_t found = 99;
    EXPECT_TRUE(erhe::scene::find_channel(animation, light.get(), erhe::scene::Light::intensity_property.get_ptr(), found));
    EXPECT_EQ(found, index);
    EXPECT_FALSE(erhe::scene::find_channel(animation, light.get(), erhe::scene::Light::range_property.get_ptr(), found));

    light->set_intensity(9.0f);
    static_cast<void>(erhe::scene::set_key(animation, index, 3.0f, erhe::scene::get_key_value(*light, *erhe::scene::Light::intensity_property.get_ptr())));
    ASSERT_EQ(animation.samplers[0].timestamps.size(), 2u);
    EXPECT_FLOAT_EQ(animation.samplers[0].data[1], 9.0f);
}

TEST(animation_edit, ensure_channel_on_a_color_property)
{
    auto light = std::make_shared<erhe::scene::Light>("l");
    light->set_color(glm::vec3{0.25f, 0.5f, 0.75f});
    Animation animation{"a"};

    static_cast<void>(ensure_channel(animation, light, *erhe::scene::Light::color_property.get_ptr(), 0.0f));
    ASSERT_EQ(animation.samplers.size(), 1u);
    EXPECT_EQ(animation.samplers[0].data, (std::vector<float>{0.25f, 0.5f, 0.75f}));
}

TEST(animation_edit, ensure_channel_on_a_bool_property)
{
    auto light = std::make_shared<erhe::scene::Light>("l");
    Animation animation{"a"};

    static_cast<void>(ensure_channel(animation, light, *erhe::Item_base::visible_property.get_ptr(), 0.0f));
    ASSERT_EQ(animation.samplers.size(), 1u);
    EXPECT_EQ(animation.samplers[0].data, std::vector<float>{1.0f});
    EXPECT_EQ(animation.samplers[0].interpolation_mode, Animation_interpolation_mode::STEP);
}

TEST(animation_edit, ensure_channel_on_a_quaternion_property)
{
    auto node = std::make_shared<erhe::scene::Xform>("n");
    node->set_parent_from_node(glm::rotate(glm::mat4{1.0f}, 1.0f, glm::vec3{0.0f, 0.0f, 1.0f}));
    Animation animation{"a"};

    static_cast<void>(ensure_channel(animation, node, *erhe::scene::Xformable::rotation_property.get_ptr(), 0.0f));
    ASSERT_EQ(animation.samplers.size(), 1u);
    ASSERT_EQ(animation.samplers[0].data.size(), 4u);
    const glm::quat expected = glm::angleAxis(1.0f, glm::vec3{0.0f, 0.0f, 1.0f});
    EXPECT_NEAR(animation.samplers[0].data[2], expected.z, 1.0e-5f);
    EXPECT_NEAR(animation.samplers[0].data[3], expected.w, 1.0e-5f);
}
