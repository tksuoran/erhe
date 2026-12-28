#include "audio_output.hpp"
#include "bfxr_log.hpp"

#include <gtest/gtest.h>

#include <spdlog/sinks/ringbuffer_sink.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

// Sound_device::standard is never opened here: it would play on the machine of the user

namespace bfxr::test {

namespace {

using Samples = std::shared_ptr<const std::vector<float>>;

[[nodiscard]] auto make_samples(const std::size_t count) -> Samples
{
    return std::make_shared<const std::vector<float>>(count, 0.5f);
}

// False when the device never gets there
[[nodiscard]] auto wait_until(const std::function<bool()>& condition) -> bool
{
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::minutes{5};
    while (!condition()) {
        if (std::chrono::steady_clock::now() > deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}

// Or for the end of a sound that plays once: it can come before this thread looks
[[nodiscard]] auto wait_for_progress(const Audio_output& output) -> bool
{
    return wait_until(
        [&output]() -> bool {
            const Playback_state state = output.get_playback_state();
            return (state.frame > 0) || !state.is_playing;
        }
    );
}

// The position goes back to the start of the sound
[[nodiscard]] auto wait_for_wrap(const Audio_output& output) -> bool
{
    std::size_t previous = 0;
    return wait_until(
        [&output, &previous]() -> bool {
            const std::size_t frame      = output.get_playback_state().frame;
            const bool        is_wrapped = frame < previous;
            previous = frame;
            return is_wrapped;
        }
    );
}

} // anonymous namespace

TEST(Audio_output, silent_device_plays_once)
{
    Audio_output output{Sound_device::silent};
    EXPECT_EQ(output.get_device_state(), Device_state::closed);
    output.play(make_samples(8820), Playback::once);
    EXPECT_EQ(output.get_device_state(), Device_state::open);
    EXPECT_TRUE(wait_for_progress(output));
    EXPECT_TRUE(wait_until([&output]() -> bool { return !output.get_playback_state().is_playing; }));
    EXPECT_EQ(output.get_playback_state().frame, 0u);

    output.play(make_samples(4410), Playback::loop); // which does not end before this thread looks
    EXPECT_TRUE(output.get_playback_state().is_playing);
    EXPECT_TRUE(wait_for_progress(output));
}

TEST(Audio_output, silent_device_loops_replaces_and_stops)
{
    Audio_output output{Sound_device::silent};
    output.stop();
    EXPECT_EQ(output.get_device_state(), Device_state::closed);

    Samples looped = make_samples(4410);
    const std::weak_ptr<const std::vector<float>> weak_looped = looped;
    output.play(looped, Playback::loop);
    looped.reset();
    EXPECT_TRUE(wait_for_wrap(output));
    EXPECT_TRUE(wait_for_wrap(output));
    EXPECT_TRUE(output.get_playback_state().is_playing);
    EXPECT_FALSE(weak_looped.expired());

    Samples replacement = make_samples(441000);
    const std::weak_ptr<const std::vector<float>> weak_replacement = replacement;
    output.play(replacement, Playback::once);
    replacement.reset();
    EXPECT_TRUE(weak_looped.expired());
    const auto is_past_the_first = [&output]() -> bool {
        const Playback_state state = output.get_playback_state();
        return (state.frame > 4410) || !state.is_playing; // the first sound does neither
    };
    EXPECT_TRUE(wait_until(is_past_the_first)) << "the first sound still plays";

    output.stop();
    EXPECT_TRUE(weak_replacement.expired());
    EXPECT_FALSE(output.get_playback_state().is_playing);
    EXPECT_EQ(output.get_playback_state().frame, 0u);
    output.stop();
    EXPECT_EQ(output.get_device_state(), Device_state::open);
}

TEST(Audio_output, ends_while_a_sound_plays)
{
    const Samples samples = make_samples(4410);
    {
        Audio_output output{Sound_device::silent};
        output.play(samples, Playback::loop);
        EXPECT_TRUE(wait_for_progress(output));
    }
    EXPECT_EQ(samples.use_count(), 1);
}

TEST(Audio_output, missing_device_gives_one_log_line)
{
    const std::shared_ptr<spdlog::sinks::ringbuffer_sink_mt> sink = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(8);
    log_audio->sinks().push_back(sink);
    Audio_output output{Sound_device::missing};
    output.play(make_samples(100), Playback::loop);
    output.play(make_samples(100), Playback::once);
    output.stop();
    log_audio->sinks().pop_back();
    EXPECT_EQ(output.get_device_state(), Device_state::failed);
    EXPECT_FALSE(output.get_playback_state().is_playing);
    const std::vector<std::string> lines = sink->last_formatted();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_NE(lines.front().find("There is no sound"), std::string::npos) << lines.front();
}

TEST(Audio_output, none_opens_nothing)
{
    Audio_output output{Sound_device::none};
    output.play(make_samples(100), Playback::loop);
    EXPECT_EQ(output.get_device_state(), Device_state::closed);
    EXPECT_FALSE(output.get_playback_state().is_playing);
    output.stop();
}

} // namespace bfxr::test
