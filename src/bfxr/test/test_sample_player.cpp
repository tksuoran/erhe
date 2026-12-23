#include "sample_player.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

namespace bfxr::test {

namespace {

using Samples = std::shared_ptr<const std::vector<float>>;

[[nodiscard]] auto make_samples(std::vector<float> values) -> Samples
{
    return std::make_shared<const std::vector<float>>(std::move(values));
}

[[nodiscard]] auto read(Sample_player& player, const std::size_t count) -> std::vector<float>
{
    std::vector<float> out_samples(count, 9.0f);
    player.read(out_samples);
    return out_samples;
}

void expect_playing_at(const Sample_player& player, const std::size_t frame)
{
    const Playback_state state = player.get_state();
    EXPECT_TRUE(state.is_playing);
    EXPECT_EQ(state.frame, frame);
}

void expect_not_playing(const Sample_player& player)
{
    const Playback_state state = player.get_state();
    EXPECT_FALSE(state.is_playing);
    EXPECT_EQ(state.frame, 0u);
}

} // anonymous namespace

TEST(Sample_player, is_silent_without_a_sound)
{
    Sample_player player;
    EXPECT_EQ(read(player, 2), (std::vector<float>{0.0f, 0.0f}));
    player.stop();
    expect_not_playing(player);
}

TEST(Sample_player, once_ends_with_silence)
{
    Sample_player player;
    player.play(make_samples({1.0f, 2.0f, 3.0f}), Playback::once);
    expect_playing_at(player, 0);
    EXPECT_EQ(read(player, 2), (std::vector<float>{1.0f, 2.0f}));
    expect_playing_at(player, 2);
    EXPECT_EQ(read(player, 3), (std::vector<float>{3.0f, 0.0f, 0.0f}));
    expect_not_playing(player);
    EXPECT_EQ(read(player, 1), (std::vector<float>{0.0f}));
}

TEST(Sample_player, loop_has_no_gap)
{
    Sample_player player;
    player.play(make_samples({1.0f, 2.0f, 3.0f}), Playback::loop);
    EXPECT_EQ(read(player, 8), (std::vector<float>{1.0f, 2.0f, 3.0f, 1.0f, 2.0f, 3.0f, 1.0f, 2.0f}));
    expect_playing_at(player, 2);
    EXPECT_EQ(read(player, 1), (std::vector<float>{3.0f}));
    expect_playing_at(player, 0);
}

TEST(Sample_player, a_sound_without_samples_ends_at_once)
{
    Sample_player player;
    player.play(make_samples({}), Playback::loop);
    expect_not_playing(player);
    EXPECT_EQ(read(player, 1), (std::vector<float>{0.0f}));
}

TEST(Sample_player, play_and_stop_release_the_samples_of_before)
{
    Sample_player player;
    Samples first  = make_samples({1.0f, 2.0f});
    Samples second = make_samples({3.0f, 4.0f});
    const std::weak_ptr<const std::vector<float>> weak_first  = first;
    const std::weak_ptr<const std::vector<float>> weak_second = second;

    player.play(first, Playback::once);
    first.reset();
    EXPECT_EQ(read(player, 3), (std::vector<float>{1.0f, 2.0f, 0.0f}));
    EXPECT_FALSE(weak_first.expired()) << "read() must not be the one that releases";

    player.play(second, Playback::loop);
    second.reset();
    EXPECT_TRUE(weak_first.expired());
    EXPECT_EQ(read(player, 1), (std::vector<float>{3.0f}));

    player.stop();
    EXPECT_TRUE(weak_second.expired());
    expect_not_playing(player);
    EXPECT_EQ(read(player, 1), (std::vector<float>{0.0f}));
}

} // namespace bfxr::test
