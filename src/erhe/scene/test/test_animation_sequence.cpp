// The sequence model (doc/erhe/scene.md "Animation sequence"): the time
// mapping of a clip, the placements a sequence refuses, and the lanes.

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using erhe::property::Dependency_property;
using erhe::property::Weak_object_reference;
using erhe::scene::Animation;
using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_channel;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_interpolation_mode;
using erhe::scene::Animation_lane;
using erhe::scene::Animation_lane_clip;
using erhe::scene::Animation_lanes;
using erhe::scene::Animation_path;
using erhe::scene::Animation_sampler;
using erhe::scene::Animation_sequence;
using erhe::scene::Animation_track;
using erhe::scene::Clip_direction;
using erhe::scene::Clip_hold;
using erhe::scene::Sequence_loop;
using erhe::scene::Xform;
using erhe::scene::build_animation_lanes;
using erhe::scene::find_clip_local_time;
using erhe::scene::find_extended_source_out;
using erhe::scene::get_channel_placement_refusal;
using erhe::scene::get_clip_local_time;
using erhe::scene::get_clip_sequence_time;
using erhe::scene::get_placement_refusal;
using erhe::scene::split_clip;

// Keys at first_time and last_time on one transform component of the node.
void add_channel(Animation& animation, const std::shared_ptr<Xform>& node, const Animation_path path, const float first_time, const float last_time)
{
    Animation_sampler sampler{Animation_interpolation_mode::LINEAR};
    sampler.set(std::vector<float>{first_time, last_time}, std::vector<float>(2 * erhe::scene::get_component_count(path), 1.0f));
    animation.samplers.push_back(std::move(sampler));
    animation.channels.push_back(erhe::scene::make_transform_channel(node, path, animation.samplers.size() - 1));
}

[[nodiscard]] auto make_animation(const char* name, const std::shared_ptr<Xform>& node, const Animation_path path, const float first_time, const float last_time) -> std::shared_ptr<Animation>
{
    std::shared_ptr<Animation> animation = std::make_shared<Animation>(name);
    add_channel(*animation, node, path, first_time, last_time);
    return animation;
}

[[nodiscard]] auto make_clip(const float start, const float source_in, const float source_out) -> Animation_clip
{
    Animation_clip clip{};
    clip.start      = start;
    clip.source_in  = source_in;
    clip.source_out = source_out;
    return clip;
}

// "Walk" keys the hip translation, "Run" the same, "Nod" the head rotation; each is two seconds long.
class Sequence_fixture : public testing::Test
{
public:
    Sequence_fixture()
    {
        two_tracks.tracks = { Animation_track{.name = "Body"}, Animation_track{.name = "Extra"} };
    }

    [[nodiscard]] auto with_clips(const std::vector<Animation_clip>& clips) const -> Animation_arrangement
    {
        Animation_arrangement arrangement = two_tracks;
        arrangement.clips = clips;
        return arrangement;
    }

    std::shared_ptr<Xform>     hip {std::make_shared<Xform>("Hip")};
    std::shared_ptr<Xform>     head{std::make_shared<Xform>("Head")};
    std::shared_ptr<Animation> walk{make_animation("Walk", hip,  Animation_path::TRANSLATION, 0.0f, 2.0f)};
    std::shared_ptr<Animation> run {make_animation("Run",  hip,  Animation_path::TRANSLATION, 0.0f, 2.0f)};
    std::shared_ptr<Animation> nod {make_animation("Nod",  head, Animation_path::ROTATION,    0.0f, 2.0f)};
    Animation_arrangement      two_tracks;
};

} // anonymous namespace

// Time mapping. The length is (source_out - source_in) * repeat_count / speed.

TEST(animation_clip, a_new_clip_takes_the_keyed_range)
{
    const std::shared_ptr<Xform>     node      = std::make_shared<Xform>("n");
    const std::shared_ptr<Animation> animation = make_animation("a", node, Animation_path::TRANSLATION, 1.0f, 4.0f);
    const Animation_clip             clip{animation, 0, 10.0f};

    EXPECT_EQ(clip.animation.lock(), animation);
    EXPECT_EQ(clip.source_in,  1.0f);
    EXPECT_EQ(clip.source_out, 4.0f);
    EXPECT_EQ(clip.get_length(), 3.0f);
    EXPECT_EQ(clip.get_end_time(), 13.0f);
    EXPECT_EQ(clip.before, Clip_hold::hold);
    EXPECT_EQ(clip.after,  Clip_hold::hold);

    const Animation_clip keyless{std::make_shared<Animation>("no keys"), 0, 10.0f};
    EXPECT_EQ(keyless.source_in,  0.0f);
    EXPECT_EQ(keyless.source_out, 0.0f);
}

TEST(animation_clip, a_trimmed_clip_maps_its_start_to_source_in)
{
    const Animation_clip clip = make_clip(10.0f, 1.0f, 4.0f);
    EXPECT_EQ(get_clip_local_time(clip, 10.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.5f), 2.5f);
    EXPECT_EQ(get_clip_local_time(clip, 13.0f), 4.0f);
    // Outside: the first and the last sample.
    EXPECT_EQ(get_clip_local_time(clip,  3.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 99.0f), 4.0f);
}

TEST(animation_clip, speed_scales_the_length)
{
    Animation_clip clip = make_clip(10.0f, 1.0f, 4.0f);
    clip.speed = 2.0f;
    EXPECT_EQ(clip.get_length(), 1.5f);
    EXPECT_EQ(get_clip_local_time(clip, 10.5f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.5f), 4.0f);
    clip.speed = 0.5f;
    EXPECT_EQ(clip.get_length(), 6.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.0f), 1.5f);
    EXPECT_EQ(get_clip_local_time(clip, 16.0f), 4.0f);
}

TEST(animation_clip, a_reversed_clip_runs_from_source_out_to_source_in)
{
    Animation_clip clip = make_clip(10.0f, 1.0f, 4.0f);
    clip.direction = Clip_direction::reverse;
    EXPECT_EQ(get_clip_local_time(clip,  9.0f), 4.0f);
    EXPECT_EQ(get_clip_local_time(clip, 10.0f), 4.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.0f), 3.0f);
    EXPECT_EQ(get_clip_local_time(clip, 13.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 14.0f), 1.0f);
}

TEST(animation_clip, a_whole_repeat_count_ends_on_the_last_sample)
{
    Animation_clip clip = make_clip(10.0f, 1.0f, 3.0f);
    clip.repeat_count = 3.0f;
    EXPECT_EQ(clip.get_end_time(), 16.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 12.0f), 1.0f); // a seam starts the next repeat
    EXPECT_EQ(get_clip_local_time(clip, 14.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 15.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 16.0f), 3.0f);
    EXPECT_EQ(get_clip_local_time(clip, 20.0f), 3.0f);
}

TEST(animation_clip, a_fractional_repeat_ends_inside_the_source_range)
{
    Animation_clip clip = make_clip(10.0f, 1.0f, 3.0f);
    clip.repeat_count = 2.5f;
    EXPECT_EQ(clip.get_length(), 5.0f);
    EXPECT_EQ(get_clip_local_time(clip, 12.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 14.0f), 1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 14.5f), 1.5f);
    EXPECT_EQ(get_clip_local_time(clip, 15.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 50.0f), 2.0f);

    clip.direction = Clip_direction::reverse;
    EXPECT_EQ(get_clip_local_time(clip, 10.0f), 3.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 12.0f), 3.0f);
    EXPECT_EQ(get_clip_local_time(clip, 14.0f), 3.0f);
    EXPECT_EQ(get_clip_local_time(clip, 15.0f), 2.0f);

    // With the speed: four source seconds per second, seams every half second.
    clip.direction = Clip_direction::forward;
    clip.speed     = 4.0f;
    EXPECT_EQ(clip.get_length(), 1.25f);
    EXPECT_EQ(get_clip_local_time(clip, 10.25f),  2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 10.5f),   1.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.125f), 1.5f);
    EXPECT_EQ(get_clip_local_time(clip, 11.25f),  2.0f);
}

// Catches: the rounding of the end time putting the last sample into the next repeat.
TEST(animation_clip, the_end_time_plays_the_last_sample_for_values_without_an_exact_float)
{
    for (int i = 1; i < 200; ++i) {
        Animation_clip clip = make_clip(0.1f * static_cast<float>(i), 0.3f, 0.3f + 0.07f * static_cast<float>(i));
        clip.speed        = 0.9f + 0.013f * static_cast<float>(i);
        clip.repeat_count = static_cast<float>(1 + (i % 5));
        EXPECT_EQ(get_clip_local_time(clip, clip.get_end_time()), clip.source_out) << i;
        EXPECT_EQ(get_clip_local_time(clip, clip.start),          clip.source_in)  << i;
        clip.direction = Clip_direction::reverse;
        EXPECT_EQ(get_clip_local_time(clip, clip.get_end_time()), clip.source_in)  << i;
    }
}

TEST(animation_clip, the_sequence_time_of_an_animation_time_plays_it)
{
    Animation_clip clip = make_clip(1000.1f, 1.0f, 4.0f);
    for (const float speed : {1.0f, 0.7f, 2.0f}) {
        for (const Clip_direction direction : {Clip_direction::forward, Clip_direction::reverse}) {
            for (const float repeat_count : {1.0f, 2.0f, 2.5f}) {
                clip.speed        = speed;
                clip.direction    = direction;
                clip.repeat_count = repeat_count;
                SCOPED_TRACE(testing::Message{} << speed << " " << static_cast<int>(direction) << " " << repeat_count);
                for (const float local_time : {1.0f, 1.25f, 2.7f, 3.999f, 4.0f}) {
                    const float time = get_clip_sequence_time(clip, local_time);
                    EXPECT_NEAR(get_clip_local_time(clip, time), local_time, 5.0e-4f);
                    EXPECT_LT(time, clip.start + (3.0f / speed) + 1.0e-3f) << "in the first repeat";
                }
                const bool  is_forward = (direction == Clip_direction::forward);
                const float ahead      = is_forward ? -7.0f : 70.0f;
                const float behind     = is_forward ? 70.0f : -7.0f;
                EXPECT_EQ(get_clip_sequence_time(clip, ahead), clip.start);
                EXPECT_EQ(get_clip_sequence_time(clip, behind), get_clip_sequence_time(clip, is_forward ? 4.0f : 1.0f));
                if (repeat_count == 1.0f) {
                    EXPECT_EQ(get_clip_sequence_time(clip, behind), clip.get_end_time());
                }
            }
        }
    }
    EXPECT_EQ(get_clip_sequence_time(make_clip(3.0f, 2.0f, 2.0f), 5.0f), 3.0f) << "a clip of one key";
}

TEST(animation_clip, a_clip_of_one_key_plays_that_key)
{
    const Animation_clip clip = make_clip(10.0f, 2.0f, 2.0f);
    EXPECT_EQ(clip.get_length(), 0.0f);
    EXPECT_EQ(get_clip_local_time(clip,  9.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 10.0f), 2.0f);
    EXPECT_EQ(get_clip_local_time(clip, 11.0f), 2.0f);
}

// Placement

TEST_F(Sequence_fixture, clips_of_one_track_do_not_overlap_whatever_they_drive)
{
    Animation_sequence sequence{"s"};
    EXPECT_EQ(
        sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{nod, 0, 1.0f}})),
        "'Walk' and 'Nod' overlap on track 'Body'"
    );
    EXPECT_TRUE(sequence.get_arrangement().clips.empty()); // unchanged
    EXPECT_TRUE(sequence.get_arrangement().tracks.empty());

    // A muted clip keeps its place on the track.
    Animation_clip muted{nod, 0, 1.0f};
    muted.muted = true;
    EXPECT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, muted})), "'Walk' and 'Nod' overlap on track 'Body'");
}

TEST_F(Sequence_fixture, clips_that_drive_one_property_do_not_overlap_across_tracks)
{
    Animation_sequence sequence{"s"};
    EXPECT_EQ(
        sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 1, 1.5f}})),
        "'Walk' and 'Run' overlap and both drive 'translation' of 'Hip'"
    );
    // One animation twice is two writers as well; a clip's own name is the one named.
    Animation_clip again{walk, 1, 1.5f};
    again.name = "Walk again";
    EXPECT_EQ(
        sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, again})),
        "'Walk' and 'Walk again' overlap and both drive 'translation' of 'Hip'"
    );
    // Disjoint properties may overlap in time.
    EXPECT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{nod, 1, 1.0f}})), "");
    EXPECT_EQ(sequence.get_arrangement().clips.size(), 2u);
}

TEST_F(Sequence_fixture, a_muted_clip_or_track_drives_nothing_until_it_is_unmuted)
{
    Animation_sequence    sequence{"s"};
    Animation_arrangement arrangement = with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 1, 1.0f}});
    arrangement.clips[1].muted = true;
    EXPECT_EQ(sequence.set_arrangement(arrangement), "");
    std::string refusal;
    EXPECT_FALSE(sequence.get_property_sub_object(1)->validate_value(Animation_clip::muted_property, false, refusal));
    EXPECT_EQ(refusal, "'Run' and 'Walk' overlap and both drive 'translation' of 'Hip'");

    arrangement.clips[1].muted  = false;
    arrangement.tracks[1].muted = true;
    EXPECT_EQ(sequence.set_arrangement(arrangement), "");
    arrangement.tracks[1].muted = false;
    EXPECT_NE(sequence.set_arrangement(arrangement), "");
    EXPECT_TRUE(sequence.get_arrangement().tracks[1].muted);
}

TEST_F(Sequence_fixture, a_placement_that_touches_its_neighbours_is_accepted)
{
    Animation_sequence sequence{"s"};
    EXPECT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 0, 4.0f}})), "");
    const Animation_clip between{walk, 0, 2.0f};
    EXPECT_EQ(get_placement_refusal(sequence.get_arrangement(), 2, between), "");
    const Animation_clip on_other_track{walk, 1, 2.0f};
    EXPECT_EQ(get_placement_refusal(sequence.get_arrangement(), 2, on_other_track), "");
    const Animation_clip late{walk, 0, 2.25f};
    EXPECT_EQ(get_placement_refusal(sequence.get_arrangement(), 2, late), "'Walk' and 'Run' overlap on track 'Body'");

    // A clip placed at get_end_time() touches, whatever the rounding of the values.
    for (int i = 1; i < 200; ++i) {
        Animation_clip first = make_clip(0.1f * static_cast<float>(i), 0.0f, 0.07f * static_cast<float>(i));
        first.speed = 0.9f + 0.013f * static_cast<float>(i);
        const Animation_clip second = make_clip(first.get_end_time(), 0.0f, 1.0f);
        EXPECT_EQ(get_placement_refusal(with_clips({first}), 1, second), "") << i;
    }
}

TEST_F(Sequence_fixture, a_clip_without_length_takes_the_moment_it_starts_at)
{
    const Animation_arrangement arrangement = with_clips({make_clip(2.0f, 0.0f, 3.0f)});
    EXPECT_EQ(get_placement_refusal(arrangement, 1, make_clip(2.0f, 0.0f, 0.0f)), "'Clip 1' and 'Clip 0' overlap on track 'Body'");
    EXPECT_EQ(get_placement_refusal(arrangement, 1, make_clip(3.0f, 0.0f, 0.0f)), "'Clip 1' and 'Clip 0' overlap on track 'Body'");
    EXPECT_EQ(get_placement_refusal(arrangement, 1, make_clip(5.0f, 0.0f, 0.0f)), "");
}

TEST_F(Sequence_fixture, moving_trimming_and_retiming_into_an_overlap_is_refused)
{
    Animation_sequence sequence{"s"};
    Animation_clip     first{walk, 0, 0.0f};
    first.source_out = 1.0f;
    ASSERT_EQ(sequence.set_arrangement(with_clips({first, Animation_clip{run, 1, 1.0f}})), "");
    erhe::property::Dependency_object& clip = *sequence.get_property_sub_object(0);
    const char* const                  text = "'Walk' and 'Run' overlap and both drive 'translation' of 'Hip'";

    std::string refusal;
    EXPECT_FALSE(clip.validate_value(Animation_clip::start_property, 0.5f, refusal));
    EXPECT_EQ(refusal, text);
    EXPECT_FALSE(clip.set_value(Animation_clip::source_out_property.get(), 1.5f));
    EXPECT_FALSE(clip.set_value(Animation_clip::speed_property.get(), 0.5f));
    EXPECT_FALSE(clip.set_value(Animation_clip::repeat_count_property.get(), 1.25f));
    EXPECT_EQ(sequence.get_arrangement().clips[0].get_end_time(), 1.0f);

    // An expression is a write too.
    static_cast<void>(clip.set_expression(Animation_clip::start_property, "0.25 + 0.25"));
    EXPECT_EQ(clip.get_expression_error(Animation_clip::start_property), text);
    EXPECT_EQ(sequence.get_arrangement().clips[0].start, 0.0f);

    EXPECT_TRUE(clip.set_value(Animation_clip::start_property.get(), 3.0f));
    EXPECT_EQ(sequence.get_arrangement().clips[0].start, 3.0f);
}

TEST_F(Sequence_fixture, a_clip_with_a_value_out_of_range_is_refused)
{
    Animation_clip clip{walk, 0, 1.0f};
    std::string    refusal;
    EXPECT_FALSE(clip.validate_value(Animation_clip::speed_property, 0.0f, refusal));
    EXPECT_EQ(refusal, "the speed of a clip is above zero");
    EXPECT_FALSE(clip.validate_value(Animation_clip::repeat_count_property, 0.5f, refusal));
    EXPECT_EQ(refusal, "a clip plays its source range at least once");
    EXPECT_FALSE(clip.validate_value(Animation_clip::source_in_property, 3.0f, refusal));
    EXPECT_EQ(refusal, "the source range of a clip ends at its start or later");
    EXPECT_FALSE(clip.validate_value(Animation_clip::start_property, -1.0f, refusal));
    EXPECT_EQ(refusal, "a clip starts at zero or later");

    Animation_sequence sequence{"s"};
    clip.speed = 0.0f;
    EXPECT_EQ(sequence.set_arrangement(with_clips({clip})), "'Walk': the speed of a clip is above zero");
    clip.speed = 1.0f;
    clip.track = 2;
    EXPECT_EQ(sequence.set_arrangement(with_clips({clip})), "'Walk': the sequence has no track 2");
}

// Lanes

TEST_F(Sequence_fixture, animations_that_share_a_property_share_its_lane_by_start)
{
    add_channel(*run, head, Animation_path::TRANSLATION, 0.0f, 2.0f);
    const Animation_arrangement arrangement = with_clips({Animation_clip{walk, 0, 5.0f}, Animation_clip{run, 1, 1.0f}, Animation_clip{nod, 0, 1.0f}, Animation_clip{walk, 0, 8.0f}});
    Animation_lanes             lanes;
    build_animation_lanes(arrangement, lanes);

    const auto find_lane = [&lanes](const std::shared_ptr<Xform>& target, const Animation_path path) -> const Animation_lane* {
        const Dependency_property* const property = erhe::scene::get_transform_property(path);
        const auto i = std::find_if(lanes.lanes.begin(), lanes.lanes.end(), [&](const Animation_lane& lane) -> bool { return (lane.target == target) && (lane.property == property); });
        return (i != lanes.lanes.end()) ? &*i : nullptr;
    };
    ASSERT_EQ(lanes.lanes.size(), 3u);
    const Animation_lane* const hip_translation  = find_lane(hip,  Animation_path::TRANSLATION);
    const Animation_lane* const head_translation = find_lane(head, Animation_path::TRANSLATION);
    const Animation_lane* const head_rotation    = find_lane(head, Animation_path::ROTATION);
    ASSERT_NE(hip_translation,  nullptr);
    ASSERT_NE(head_translation, nullptr);
    ASSERT_NE(head_rotation,    nullptr);

    const std::span<const Animation_lane_clip> hip_clips = lanes.get_clips(*hip_translation);
    ASSERT_EQ(hip_clips.size(), 3u);
    EXPECT_EQ(hip_clips[0].clip_index, 1u);
    EXPECT_EQ(hip_clips[1].clip_index, 0u);
    EXPECT_EQ(hip_clips[2].clip_index, 3u);

    const std::span<const Animation_lane_clip> head_translation_clips = lanes.get_clips(*head_translation);
    ASSERT_EQ(head_translation_clips.size(), 1u);
    EXPECT_EQ(head_translation_clips[0].clip_index,    1u);
    EXPECT_EQ(head_translation_clips[0].channel_index, 1u); // the second channel of "Run"
    ASSERT_EQ(lanes.get_clips(*head_rotation).size(), 1u);
    EXPECT_EQ(lanes.get_clips(*head_rotation)[0].clip_index, 2u);
}

TEST_F(Sequence_fixture, a_lane_holds_no_muted_clip_and_no_channel_that_does_not_play)
{
    Animation_arrangement arrangement = with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 0, 4.0f}, Animation_clip{nod, 1, 0.0f}});
    arrangement.clips[0].muted  = true;
    arrangement.tracks[1].muted = true;
    // "Run" also names a target that is gone and a property no channel may drive.
    run->channels.push_back(Animation_channel{.property = run->channels[0].property});
    run->channels.push_back(Animation_channel{.property = erhe::Item_base::name_property.get_ptr(), .target = head});
    Animation_lanes lanes;
    build_animation_lanes(arrangement, lanes);
    ASSERT_EQ(lanes.lanes.size(), 1u);
    ASSERT_EQ(lanes.clips.size(), 1u);
    EXPECT_EQ(lanes.lanes[0].target, hip);
    EXPECT_EQ(lanes.clips[0].clip_index, 1u);
}

TEST_F(Sequence_fixture, the_last_of_two_channels_on_one_property_is_the_writer)
{
    add_channel(*walk, hip, Animation_path::TRANSLATION, 0.0f, 1.0f);
    Animation_lanes lanes;
    build_animation_lanes(with_clips({Animation_clip{walk, 0, 0.0f}}), lanes);
    ASSERT_EQ(lanes.lanes.size(), 1u);
    ASSERT_EQ(lanes.lanes[0].clip_count, 1u);
    EXPECT_EQ(lanes.clips[0].channel_index, 1u);
}

// C8

TEST_F(Sequence_fixture, a_clip_whose_animation_is_gone_stays_and_drives_nothing)
{
    Animation_sequence sequence{"s"};
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{run, 0, 1.0f}, Animation_clip{nod, 1, 0.0f}})), "");
    run.reset();

    const Animation_clip& clip = sequence.get_arrangement().clips[0];
    EXPECT_EQ(clip.animation.lock(), nullptr);
    EXPECT_EQ(erhe::property::get_referenced_object(clip.get_value(Animation_clip::animation_property)), nullptr);
    EXPECT_EQ(clip.get_end_time(), 3.0f); // it keeps its place
    EXPECT_EQ(sequence.get_property_sub_object_label(0), "Clip 0");

    Animation_lanes lanes;
    build_animation_lanes(sequence.get_arrangement(), lanes);
    ASSERT_EQ(lanes.lanes.size(), 1u);
    EXPECT_EQ(lanes.lanes[0].target, head);

    // Across tracks it is in nobody's way, on its own track it is.
    EXPECT_EQ(get_placement_refusal(sequence.get_arrangement(), 2, Animation_clip{walk, 1, 2.0f}), "");
    EXPECT_EQ(get_placement_refusal(sequence.get_arrangement(), 2, Animation_clip{walk, 0, 2.0f}), "'Walk' and 'Clip 0' overlap on track 'Body'");

    // Naming an animation again makes it a writer again.
    const std::shared_ptr<Animation> other_nod = make_animation("Other nod", head, Animation_path::ROTATION, 0.0f, 2.0f);
    std::string                      refusal;
    erhe::property::Dependency_object& object = *sequence.get_property_sub_object(0);
    EXPECT_FALSE(object.validate_value(Animation_clip::animation_property, Weak_object_reference{other_nod}, refusal));
    EXPECT_EQ(refusal, "'Other nod' and 'Nod' overlap and both drive 'rotation' of 'Head'");
    EXPECT_TRUE(object.set_value(Animation_clip::animation_property.get(), Weak_object_reference{walk}));
    EXPECT_EQ(sequence.get_arrangement().clips[0].animation.lock(), walk);
    EXPECT_FALSE(object.set_value(Animation_clip::animation_property.get(), Weak_object_reference{hip})); // not an animation
}

TEST(animation_sequence, an_empty_sequence_is_valid)
{
    Animation_sequence sequence{"s"};
    EXPECT_EQ(sequence.get_prim_type_name(), "Animation_sequence");
    EXPECT_EQ(sequence.get_type_name(), "Animation_sequence");
    EXPECT_EQ(sequence.get_value(Animation_sequence::frame_rate_property), 30.0f);
    EXPECT_EQ(sequence.get_value(Animation_sequence::loop_property), Sequence_loop::once);
    EXPECT_EQ(sequence.get_end_time(), 0.0f);
    EXPECT_EQ(sequence.set_arrangement(Animation_arrangement{.tracks = {Animation_track{.name = "Empty"}}, .clips = {}}), "");
    Animation_lanes lanes;
    build_animation_lanes(sequence.get_arrangement(), lanes);
    EXPECT_TRUE(lanes.lanes.empty());
}

TEST_F(Sequence_fixture, clips_extend_the_end_and_never_shorten_it)
{
    Animation_sequence sequence{"s"};
    ASSERT_TRUE(sequence.set_value(Animation_sequence::end_time_property.get(), 5.0f));
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 1.0f}})), "");
    EXPECT_EQ(sequence.get_end_time(), 5.0f);
    ASSERT_TRUE(sequence.get_property_sub_object(0)->set_value(Animation_clip::start_property.get(), 6.0f));
    EXPECT_EQ(sequence.get_end_time(), 8.0f);
    EXPECT_EQ(sequence.get_value(Animation_sequence::end_time_property), 5.0f);
    ASSERT_EQ(sequence.set_arrangement(two_tracks), "");
    EXPECT_EQ(sequence.get_end_time(), 5.0f);
}

// Sub-object index (D29): what an undo entry names a clip by.
TEST_F(Sequence_fixture, a_clip_keeps_its_index_through_property_writes_and_a_restored_arrangement)
{
    Animation_sequence sequence{"s"};
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{nod, 0, 2.0f}, Animation_clip{run, 1, 4.0f}})), "");

    // Past its neighbour on the track: the order in time changes, the index does not.
    ASSERT_TRUE(sequence.get_property_sub_object(0)->set_value(Animation_clip::start_property.get(), 10.0f));
    EXPECT_EQ(sequence.get_property_sub_object_label(0), "Walk");
    EXPECT_EQ(sequence.get_property_sub_object_label(1), "Nod");

    // A removal moves the indices behind it, the snapshot brings them back.
    const Animation_arrangement before = sequence.get_arrangement();
    Animation_arrangement       after  = before;
    after.clips.erase(after.clips.begin() + 1);
    ASSERT_EQ(sequence.set_arrangement(after), "");
    EXPECT_EQ(sequence.get_property_sub_object_label(1), "Run");
    ASSERT_EQ(sequence.set_arrangement(before), "");
    ASSERT_EQ(sequence.get_property_sub_object_count(), 3u);
    EXPECT_EQ(sequence.get_property_sub_object_label(1), "Nod");
    EXPECT_EQ(sequence.get_property_sub_object_label(2), "Run");
    EXPECT_EQ(sequence.get_property_sub_object(1), &sequence.get_arrangement().clips[1]);
    EXPECT_EQ(sequence.get_property_sub_object(3), nullptr);

    // The restored clip answers for its place in the sequence.
    EXPECT_FALSE(sequence.get_property_sub_object(1)->set_value(Animation_clip::start_property.get(), 9.0f));
}

TEST_F(Sequence_fixture, a_copy_places_the_same_animations_and_is_edited_on_its_own)
{
    Animation_sequence sequence{"s"};
    ASSERT_TRUE(sequence.set_value(Animation_sequence::frame_rate_property.get(), 24.0f));
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 1, 4.0f}})), "");

    const std::shared_ptr<Animation_sequence> copy = std::dynamic_pointer_cast<Animation_sequence>(sequence.clone());
    ASSERT_TRUE(copy);
    EXPECT_EQ(copy->get_value(Animation_sequence::frame_rate_property), 24.0f);
    ASSERT_EQ(copy->get_arrangement().clips.size(), 2u);
    EXPECT_EQ(copy->get_arrangement().tracks[1].name, "Extra");
    EXPECT_EQ(copy->get_arrangement().clips[0].animation.lock(), walk);

    // The copy's clips answer to the copy: what its source refuses is free there.
    ASSERT_EQ(copy->set_arrangement(with_clips({copy->get_arrangement().clips[0]})), "");
    EXPECT_TRUE (copy   ->get_property_sub_object(0)->set_value(Animation_clip::start_property.get(), 3.0f));
    EXPECT_FALSE(sequence.get_property_sub_object(0)->set_value(Animation_clip::start_property.get(), 3.0f));
    EXPECT_EQ(sequence.get_arrangement().clips[0].start, 0.0f);

    // A copied clip is in no sequence.
    Animation_clip loose = sequence.get_arrangement().clips[0];
    EXPECT_TRUE(loose.set_value(Animation_clip::start_property.get(), 3.0f));
}

// Keying in clip-local time (doc/editor/editor.md "Keyframing").

TEST_F(Sequence_fixture, a_time_outside_the_clip_has_no_local_time)
{
    Animation_clip clip{walk, 0, 10.0f};
    clip.source_in = 0.5f;
    clip.speed     = 2.0f; // 10 s to 10.75 s
    EXPECT_EQ(find_clip_local_time(clip, 10.0f),  std::optional<float>{0.5f});
    EXPECT_EQ(find_clip_local_time(clip, 10.5f),  std::optional<float>{1.5f});
    EXPECT_EQ(find_clip_local_time(clip, 10.75f), std::optional<float>{2.0f}) << "the end is of the clip";
    EXPECT_FALSE(find_clip_local_time(clip, 9.99f).has_value());
    EXPECT_FALSE(find_clip_local_time(clip, 10.76f).has_value());
}

TEST_F(Sequence_fixture, a_clip_that_ends_at_the_last_key_extends_to_a_later_time)
{
    Animation_clip clip{walk, 0, 7.3f};
    clip.speed = 0.7f;
    for (const float time : {10.4f, 11.1f, 1000.3f}) {
        const std::optional<float> source_out = find_extended_source_out(clip, time);
        ASSERT_TRUE(source_out.has_value());
        Animation_clip extended{clip};
        extended.source_out = source_out.value();
        EXPECT_EQ(find_clip_local_time(extended, time), source_out) << "the time it was extended to is inside";
        EXPECT_FALSE(find_extended_source_out(extended, time).has_value());
    }
    EXPECT_FALSE(find_extended_source_out(clip, 8.0f).has_value()) << "inside";

    Animation_clip trimmed{clip};
    trimmed.source_out = 1.5f;
    EXPECT_FALSE(find_extended_source_out(trimmed, 20.0f).has_value());
    Animation_clip reversed{clip};
    reversed.direction = Clip_direction::reverse;
    EXPECT_FALSE(find_extended_source_out(reversed, 20.0f).has_value());
    Animation_clip repeated{clip};
    repeated.repeat_count = 2.0f;
    EXPECT_FALSE(find_extended_source_out(repeated, 20.0f).has_value());
}

TEST_F(Sequence_fixture, a_channel_that_would_make_two_clips_drive_one_property_is_refused)
{
    const Animation_arrangement arrangement = with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{nod, 1, 1.0f}});
    EXPECT_TRUE(get_placement_refusal(arrangement, 0, arrangement.clips[0]).empty());
    const Dependency_property& translation = *erhe::scene::get_transform_property(Animation_path::TRANSLATION);
    const Dependency_property& scale       = *erhe::scene::get_transform_property(Animation_path::SCALE);
    const std::string          text        = get_channel_placement_refusal(arrangement, *nod, *hip, translation);
    EXPECT_EQ(text, "'Nod' and 'Walk' overlap and would both drive 'translation' of 'Hip'");
    EXPECT_TRUE(get_channel_placement_refusal(arrangement, *nod, *hip, scale).empty());
    EXPECT_TRUE(get_channel_placement_refusal(arrangement, *walk, *hip, translation).empty()) << "it has the channel";
    EXPECT_TRUE(get_channel_placement_refusal(arrangement, *run, *hip, translation).empty()) << "it is not placed";

    Animation_arrangement apart = arrangement;
    apart.clips[1].start = 2.0f;
    EXPECT_TRUE(get_channel_placement_refusal(apart, *nod, *hip, translation).empty());
    Animation_arrangement muted = arrangement;
    muted.tracks[1].muted = true;
    EXPECT_TRUE(get_channel_placement_refusal(muted, *nod, *hip, translation).empty());

    // One animation twice: any new channel would be driven by both clips.
    const std::shared_ptr<Animation> empty = std::make_shared<Animation>("Empty");
    Animation_clip                   long_clip{empty, 0, 0.0f};
    long_clip.source_out = 2.0f;
    Animation_clip                   later{long_clip};
    later.track = 1;
    later.start = 1.0f;
    EXPECT_EQ(get_channel_placement_refusal(with_clips({long_clip, later}), *empty, *hip, scale), "'Empty' and 'Empty' overlap and would both drive 'scale' of 'Hip'");
}

TEST_F(Sequence_fixture, the_parts_of_a_split_clip_touch_and_play_what_it_played)
{
    Animation_clip clip{walk, 0, 1000.1f};
    clip.speed = 0.7f;
    const float cut = 1001.3f;
    for (const Clip_direction direction : {Clip_direction::forward, Clip_direction::reverse}) {
        clip.direction = direction;
        Animation_clip first;
        Animation_clip second;
        ASSERT_EQ(split_clip(clip, cut, first, second), "");
        EXPECT_EQ(first.start, clip.start);
        EXPECT_EQ(second.start, cut);
        EXPECT_LE(first.get_end_time(), cut);
        EXPECT_LE(second.get_end_time(), clip.get_end_time());
        EXPECT_NEAR(second.get_end_time(), clip.get_end_time(), 2.0e-4f);
        EXPECT_NEAR(get_clip_local_time(first,  1000.5f), get_clip_local_time(clip, 1000.5f), 1.0e-5f);
        EXPECT_NEAR(get_clip_local_time(second, 1002.0f), get_clip_local_time(clip, 1002.0f), 2.0e-4f);
        Animation_sequence sequence{"s"};
        EXPECT_EQ(sequence.set_arrangement(with_clips({first, second})), "");
    }
    Animation_clip first;
    Animation_clip second;
    EXPECT_NE(split_clip(clip, clip.start, first, second), "");
    EXPECT_NE(split_clip(clip, clip.get_end_time(), first, second), "");
}

TEST_F(Sequence_fixture, a_repeated_clip_splits_where_a_repeat_ends)
{
    Animation_clip clip{walk, 0, 0.0f};
    clip.repeat_count = 3.5f; // 2 s each
    Animation_clip first;
    Animation_clip second;
    EXPECT_EQ(split_clip(clip, 3.0f, first, second), "the clip repeats; it is split where a repeat ends");
    ASSERT_EQ(split_clip(clip, 4.0f, first, second), "");
    EXPECT_EQ(first.repeat_count,  2.0f);
    EXPECT_EQ(second.repeat_count, 1.5f);
    ASSERT_EQ(split_clip(clip, 6.0f, first, second), "");
    EXPECT_EQ(first.repeat_count,  3.0f);
    EXPECT_EQ(second.repeat_count, 1.0f);
    EXPECT_EQ(second.source_out,   1.0f) << "half a repeat";
    EXPECT_EQ(second.get_end_time(), clip.get_end_time());
}

TEST_F(Sequence_fixture, every_change_of_the_arrangement_runs_the_callback)
{
    Animation_sequence sequence{"s"};
    int                count = 0;
    sequence.set_arrangement_changed_callback([&count]() { ++count; });
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 0, 2.0f}})), "");
    EXPECT_EQ(count, 1);
    erhe::property::Dependency_object& clip = *sequence.get_property_sub_object(1);
    clip.set_value(Animation_clip::start_property, 5.0f);
    EXPECT_EQ(count, 2);
    clip.set_value(Animation_clip::start_property, 1.0f); // an overlap
    EXPECT_NE(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}, Animation_clip{run, 0, 1.0f}})), "");
    EXPECT_EQ(count, 2);

    Animation_sequence copy{sequence};
    copy.get_property_sub_object(1)->set_value(Animation_clip::start_property, 9.0f);
    EXPECT_EQ(count, 2);
}

// Catches: a replaced clip that keeps its formula and follows its source at the next read of the value alone.
TEST_F(Sequence_fixture, an_expression_of_a_clip_follows_its_source_after_every_replacement)
{
    const auto expect_follows = [](Animation_sequence& sequence, const float repeat_count) {
        int count = 0;
        sequence.set_arrangement_changed_callback([&count]() { ++count; });
        sequence.get_property_sub_object(0)->set_value(Animation_clip::repeat_count_property, repeat_count);
        EXPECT_EQ(sequence.get_arrangement().clips[0].start, 2.0f * repeat_count);
        EXPECT_GT(count, 0);
        const int count_before_read = count;
        EXPECT_EQ(sequence.get_property_sub_object(0)->get_value(Animation_clip::start_property), 2.0f * repeat_count);
        EXPECT_EQ(count, count_before_read) << "a read changed the arrangement";
        sequence.set_arrangement_changed_callback({});
    };
    const std::shared_ptr<Animation_sequence> owner    = std::make_shared<Animation_sequence>("s");
    Animation_sequence&                       sequence = *owner;
    ASSERT_EQ(sequence.set_arrangement(with_clips({Animation_clip{walk, 0, 0.0f}})), "");
    ASSERT_TRUE(sequence.get_property_sub_object(0)->set_expression(Animation_clip::start_property, "2 * {repeat_count}"));
    expect_follows(sequence, 2.0f);

    ASSERT_EQ(sequence.set_arrangement(sequence.get_arrangement()), "");
    expect_follows(sequence, 3.0f);
    EXPECT_TRUE(sequence.set_accepted_arrangement(Animation_arrangement{sequence.get_arrangement()}).empty());
    expect_follows(sequence, 4.0f);
    const std::shared_ptr<Animation_sequence> copy = std::make_shared<Animation_sequence>(sequence);
    expect_follows(*copy, 5.0f);
    const std::shared_ptr<Animation_sequence> assigned = std::make_shared<Animation_sequence>("assigned");
    *assigned = sequence;
    expect_follows(*assigned, 6.0f);
    expect_follows(sequence, 7.0f);

    // The formula gives the value, not what the snapshot holds.
    Animation_arrangement snapshot = sequence.get_arrangement();
    snapshot.clips[0].start = 100.0f;
    ASSERT_EQ(sequence.set_arrangement(snapshot), "");
    EXPECT_EQ(sequence.get_arrangement().clips[0].start, 14.0f);
}
