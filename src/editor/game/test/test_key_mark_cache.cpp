#include "animation/key_mark_cache.hpp"

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_edit.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <memory>

// The key marks of the Properties rows (doc/editor/editor.md "Keyframing").

namespace {

using editor::Key_mark;
using editor::Key_mark_cache;
using erhe::scene::Animation;
using erhe::scene::Node;
using erhe::scene::Xform;

class Key_mark_cache_test : public testing::Test
{
public:
    [[nodiscard]] auto mark(const erhe::property::Dependency_property& property) -> Key_mark
    {
        return cache.get(&animation, time, *node, property);
    }

    void key(const erhe::property::Dependency_property& property, const float key_time)
    {
        const glm::vec4 value = erhe::scene::get_key_value(*node, property);
        static_cast<void>(erhe::scene::set_key(animation, erhe::scene::ensure_channel(animation, node, property, key_time, value), key_time, value));
    }

    void move_playhead(const float new_time)
    {
        time = new_time;
        cache.on_playhead_moved();
    }

    const erhe::property::Dependency_property& translation{Node::translation_property.get()};
    const erhe::property::Dependency_property& scale      {Node::scale_property.get()};
    std::shared_ptr<Node> node{std::make_shared<Xform>("n")};
    Animation             animation{"Clip"};
    Key_mark_cache        cache;
    float                 time{0.0f};
};

// Catches: a mark of one property given to another, a mark that does not follow the playhead.
TEST_F(Key_mark_cache_test, the_mark_follows_the_playhead)
{
    key(translation, 0.0f);
    key(translation, 1.0f);
    key(scale,       0.5f);
    EXPECT_EQ(mark(translation), Key_mark::key);
    EXPECT_EQ(mark(scale),       Key_mark::channel);
    EXPECT_EQ(mark(Node::rotation_property.get()), Key_mark::none);
    move_playhead(0.5f);
    EXPECT_EQ(mark(translation), Key_mark::channel);
    EXPECT_EQ(mark(scale),       Key_mark::key);
    move_playhead(1.0f);
    EXPECT_EQ(mark(translation), Key_mark::key);
}

// Catches: a mark that stays after the keys or the animation went.
TEST_F(Key_mark_cache_test, the_mark_follows_the_keys_and_the_animation)
{
    EXPECT_EQ(mark(translation), Key_mark::none);
    const erhe::scene::Animation_state before = erhe::scene::capture_animation_state(animation);
    key(translation, 0.0f);
    cache.on_channels_changed();
    EXPECT_EQ(mark(translation), Key_mark::key);
    erhe::scene::restore_animation_state(animation, before);
    cache.on_channels_changed();
    EXPECT_EQ(mark(translation), Key_mark::none);
    cache.on_channels_changed();
    EXPECT_EQ(cache.get(nullptr, time, *node, translation), Key_mark::none);
}

} // anonymous namespace
