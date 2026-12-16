// The interactive clip edits (doc/erhe/scene.md "Clip edits"): the free time around a clip, the place a move stops at, and
// what each edge of a forward, a reversed and a repeated clip does. A clip plays (source_out - source_in) * repeat / speed.

#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_clip_edit.hpp"
#include "erhe_scene/xform.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace {

using erhe::scene::Animation;
using erhe::scene::Animation_arrangement;
using erhe::scene::Animation_clip;
using erhe::scene::Animation_interpolation_mode;
using erhe::scene::Animation_path;
using erhe::scene::Animation_sampler;
using erhe::scene::Animation_sequence;
using erhe::scene::Animation_track;
using erhe::scene::Clip_direction;
using erhe::scene::Clip_edge;
using erhe::scene::Clip_edge_edit;
using erhe::scene::Clip_move;
using erhe::scene::Free_time_range;
using erhe::scene::Xform;
using erhe::scene::get_clip_local_time;
using erhe::scene::get_free_time_range;
using erhe::scene::move_clips;
using erhe::scene::retime_clip;
using erhe::scene::trim_clip;

constexpr float c_frame = 1.0f / 30.0f;

// "Walk" and "Run" key the hip from 0 to 4 s, "Nod" the head.
class Clip_edit_fixture : public testing::Test
{
public:
    Clip_edit_fixture()
    {
        arrangement.tracks = { Animation_track{.name = "Body"}, Animation_track{.name = "Extra"}, Animation_track{.name = "Head"} };
    }

    [[nodiscard]] static auto make_animation(const char* name, const std::shared_ptr<Xform>& node) -> std::shared_ptr<Animation>
    {
        std::shared_ptr<Animation> animation = std::make_shared<Animation>(name);
        Animation_sampler          sampler{Animation_interpolation_mode::LINEAR};
        sampler.set(std::vector<float>{0.0f, 4.0f}, std::vector<float>(6, 1.0f));
        animation->samplers.push_back(std::move(sampler));
        animation->channels.push_back(erhe::scene::make_transform_channel(node, Animation_path::TRANSLATION, 0));
        return animation;
    }

    auto add(const std::shared_ptr<Animation>& animation, const std::size_t track, const float start, const float source_in, const float source_out) -> Animation_clip&
    {
        Animation_clip clip{animation, track, start};
        clip.source_in  = source_in;
        clip.source_out = source_out;
        arrangement.clips.push_back(clip);
        return arrangement.clips.back();
    }

    // The sequence takes what an edit made.
    void expect_accepted() const
    {
        Animation_sequence sequence{"s"};
        EXPECT_EQ(sequence.set_arrangement(arrangement), "");
    }
    void expect_accepted(const Clip_edge_edit& edit, const std::size_t clip)
    {
        Animation_arrangement edited = arrangement;
        edited.clips[clip] = edit.clip;
        Animation_sequence sequence{"s"};
        EXPECT_EQ(sequence.set_arrangement(edited), "");
    }
    // Both play the same animation time at each of the times.
    static void expect_same_content(const Animation_clip& lhs, const Animation_clip& rhs, const std::vector<float>& times)
    {
        for (const float time : times) {
            EXPECT_NEAR(get_clip_local_time(lhs, time), get_clip_local_time(rhs, time), 1.0e-5f) << time;
        }
    }

    std::shared_ptr<Xform>     hip {std::make_shared<Xform>("Hip")};
    std::shared_ptr<Xform>     head{std::make_shared<Xform>("Head")};
    std::shared_ptr<Animation> walk{make_animation("Walk", hip)};
    std::shared_ptr<Animation> run {make_animation("Run",  hip)};
    std::shared_ptr<Animation> nod {make_animation("Nod",  head)};
    Animation_arrangement      arrangement;
    std::array<std::size_t, 1> first{0};
};

} // anonymous namespace

TEST_F(Clip_edit_fixture, the_free_time_ends_at_the_clips_in_the_way)
{
    add(walk, 0, 5.0f, 0.0f, 1.0f); // 5 - 6
    add(nod,  0, 1.0f, 0.0f, 2.0f); // 1 - 3, the same track
    add(run,  1, 8.0f, 0.0f, 1.0f); // 8 - 9, the same property
    add(nod,  2, 3.5f, 0.0f, 1.0f); // in no way

    const Free_time_range range = get_free_time_range(arrangement, 0);
    EXPECT_EQ(range.begin, 3.0f);
    EXPECT_EQ(range.end,   8.0f);
    ASSERT_TRUE(range.before.has_value() && range.after.has_value());
    EXPECT_EQ(range.before->other_index, 1u);
    EXPECT_EQ(range.before->property, nullptr);
    EXPECT_EQ(range.after->other_index, 2u);
    EXPECT_EQ(range.after->target, hip);

    const Free_time_range free = get_free_time_range(arrangement, 3);
    EXPECT_EQ(free.begin, 3.0f); // Nod on track 0 drives the head too
    EXPECT_TRUE(std::isinf(free.end));
    EXPECT_FALSE(free.after.has_value());
}

TEST_F(Clip_edit_fixture, a_move_to_a_free_place_takes_it)
{
    add(walk, 0, 1.0f, 0.0f, 1.0f);
    add(run,  0, 5.0f, 0.0f, 1.0f);
    const Clip_move move = move_clips(arrangement, first, 1.5, 0);
    EXPECT_EQ(move.time_delta, 1.5);
    EXPECT_FALSE(move.conflict.has_value());
    EXPECT_EQ(arrangement.clips[0].start, 2.5f);
    expect_accepted();
}

TEST_F(Clip_edit_fixture, a_move_into_a_clip_stops_at_its_nearer_side)
{
    add(walk, 0, 1.0f, 0.0f, 1.0f);
    add(run,  0, 5.0f, 0.0f, 2.0f); // 5 - 7
    const Animation_arrangement before = arrangement;

    Clip_move move = move_clips(arrangement, first, 3.8, 0); // asks for 4.8, 4.0 is nearer than 7.0
    EXPECT_FLOAT_EQ(arrangement.clips[0].start, 4.0f);
    ASSERT_TRUE(move.conflict.has_value());
    EXPECT_EQ(move.conflict->other_index, 1u);
    EXPECT_EQ(move.refusal, "'Walk' and 'Run' overlap on track 'Body'");
    expect_accepted();

    arrangement = before;
    move = move_clips(arrangement, first, 5.2, 0); // asks for 6.2, 7.0 is nearer
    EXPECT_FLOAT_EQ(arrangement.clips[0].start, 7.0f);
    EXPECT_TRUE(move.conflict.has_value());
    expect_accepted();
}

TEST_F(Clip_edit_fixture, a_move_passes_a_gap_that_is_too_short)
{
    add(walk, 0, 9.0f, 0.0f, 1.0f);
    add(run,  0, 2.0f, 0.0f, 2.0f); // 2 - 4
    add(nod,  0, 4.5f, 0.0f, 2.0f); // 4.5 - 6.5
    static_cast<void>(move_clips(arrangement, first, -4.9, 0)); // asks for 4.1; 1.0 and 6.5 are the free ends
    EXPECT_FLOAT_EQ(arrangement.clips[0].start, 6.5f);
    expect_accepted();
}

TEST_F(Clip_edit_fixture, a_move_stops_at_zero_and_at_the_outer_tracks)
{
    add(walk, 1, 1.0f, 0.0f, 1.0f);
    const Clip_move move = move_clips(arrangement, first, -3.0, 7);
    EXPECT_EQ(arrangement.clips[0].start, 0.0f);
    EXPECT_EQ(arrangement.clips[0].track, 2u);
    EXPECT_EQ(move.track_delta, 1);
    EXPECT_FALSE(move.conflict.has_value());
}

TEST_F(Clip_edit_fixture, a_clip_on_another_track_is_in_the_way_while_both_drive_one_property)
{
    add(walk, 0, 0.0f, 0.0f, 1.0f);
    add(run,  1, 3.0f, 0.0f, 1.0f);
    const Animation_arrangement before = arrangement;
    const Clip_move             move   = move_clips(arrangement, first, 2.7, 2);
    EXPECT_FLOAT_EQ(arrangement.clips[0].start, 2.0f);
    ASSERT_TRUE(move.conflict.has_value());
    EXPECT_EQ(move.conflict->target, hip);

    arrangement = before;
    arrangement.tracks[1].muted = true;
    EXPECT_FALSE(move_clips(arrangement, first, 2.7, 2).conflict.has_value());
    EXPECT_FLOAT_EQ(arrangement.clips[0].start, 2.7f);
}

TEST_F(Clip_edit_fixture, clips_move_together_and_keep_their_distances)
{
    add(walk, 0, 0.1f, 0.0f, 1.1f);
    add(walk, 0, arrangement.clips[0].get_end_time(), 0.0f, 0.7f); // touches the first
    add(nod,  1, 0.5f, 0.0f, 1.0f);
    add(run,  0, 6.0f, 0.0f, 1.0f); // stays
    const std::vector<std::size_t> group{2, 0, 1};
    const Animation_arrangement    before = arrangement;
    for (int i = 0; i <= 200; ++i) {
        arrangement = before;
        const double    delta = static_cast<double>(i) * 0.0371;
        const Clip_move move  = move_clips(arrangement, group, delta, 0);
        expect_accepted();
        for (const std::size_t clip : group) {
            EXPECT_NEAR(arrangement.clips[clip].start, before.clips[clip].start + move.time_delta, 2.0e-6) << i;
        }
        // The two on the track of Run end at 1.9 and start at 0.1.
        const bool is_free = (delta <= 4.1 - 1.0e-5) || (delta >= 6.9 + 1.0e-5);
        EXPECT_EQ(move.conflict.has_value(), !is_free) << delta;
    }
}

TEST_F(Clip_edit_fixture, clips_that_would_meet_on_unmuted_tracks_stay_on_theirs)
{
    arrangement.tracks[0].muted = true;
    add(walk, 0, 0.0f, 0.0f, 1.0f);
    add(run,  1, 0.0f, 0.0f, 1.0f);
    const std::vector<std::size_t> both{0, 1};
    const Clip_move move = move_clips(arrangement, both, 1.0, 1);
    EXPECT_EQ(move.track_delta, 0);
    EXPECT_TRUE(move.conflict.has_value());
    EXPECT_EQ(arrangement.clips[0].start, 1.0f);
    EXPECT_EQ(arrangement.clips[0].track, 0u);
    expect_accepted();
}

TEST_F(Clip_edit_fixture, an_edge_at_its_own_time_changes_nothing)
{
    Animation_clip& clip = add(walk, 0, 0.1f, 0.3f, 1.7f);
    clip.speed = 1.3f;
    for (const Clip_edge edge : {Clip_edge::start, Clip_edge::end}) {
        const float time = (edge == Clip_edge::start) ? clip.start : clip.get_end_time();
        EXPECT_TRUE(have_same_values(trim_clip  (arrangement, 0, edge, time, c_frame).clip, clip));
        EXPECT_TRUE(have_same_values(retime_clip(arrangement, 0, edge, time, c_frame).clip, clip));
    }
}

TEST_F(Clip_edit_fixture, trimming_a_forward_clip_keeps_the_rest_in_place)
{
    // 2 - 3 plays 1 - 3 at speed 2.
    add(walk, 0, 2.0f, 1.0f, 3.0f).speed = 2.0f;
    const Animation_clip& clip = arrangement.clips[0];

    const Clip_edge_edit start = trim_clip(arrangement, 0, Clip_edge::start, 2.25f, c_frame);
    EXPECT_FLOAT_EQ(start.clip.start, 2.25f);
    EXPECT_FLOAT_EQ(start.clip.source_in, 1.5f);
    EXPECT_FLOAT_EQ(start.clip.source_out, 3.0f);
    expect_same_content(start.clip, clip, {2.25f, 2.5f, 2.9f});

    const Clip_edge_edit end = trim_clip(arrangement, 0, Clip_edge::end, 2.75f, c_frame);
    EXPECT_FLOAT_EQ(end.clip.start, 2.0f);
    EXPECT_FLOAT_EQ(end.clip.source_in, 1.0f);
    EXPECT_FLOAT_EQ(end.clip.source_out, 2.5f);
    expect_same_content(end.clip, clip, {2.0f, 2.5f, 2.7f});

    const Clip_edge_edit longer = trim_clip(arrangement, 0, Clip_edge::end, 3.25f, c_frame);
    EXPECT_FLOAT_EQ(longer.clip.source_out, 3.5f);
    EXPECT_FALSE(longer.is_at_source_end);
}

TEST_F(Clip_edit_fixture, trimming_a_reversed_clip_takes_the_other_end_of_the_source)
{
    // 2 - 4 plays 3 down to 1.
    add(walk, 0, 2.0f, 1.0f, 3.0f).direction = Clip_direction::reverse;
    const Animation_clip& clip = arrangement.clips[0];

    const Clip_edge_edit start = trim_clip(arrangement, 0, Clip_edge::start, 2.5f, c_frame);
    EXPECT_FLOAT_EQ(start.clip.start, 2.5f);
    EXPECT_FLOAT_EQ(start.clip.source_in, 1.0f);
    EXPECT_FLOAT_EQ(start.clip.source_out, 2.5f);
    expect_same_content(start.clip, clip, {2.5f, 3.0f, 3.9f});

    const Clip_edge_edit end = trim_clip(arrangement, 0, Clip_edge::end, 3.5f, c_frame);
    EXPECT_FLOAT_EQ(end.clip.start, 2.0f);
    EXPECT_FLOAT_EQ(end.clip.source_in, 1.5f);
    EXPECT_FLOAT_EQ(end.clip.source_out, 3.0f);
    expect_same_content(end.clip, clip, {2.0f, 3.0f, 3.4f});

    EXPECT_FLOAT_EQ(trim_clip(arrangement, 0, Clip_edge::end, 4.5f, c_frame).clip.source_in, 0.5f);
    EXPECT_FLOAT_EQ(trim_clip(arrangement, 0, Clip_edge::start, 1.5f, c_frame).clip.source_out, 3.5f);
}

TEST_F(Clip_edit_fixture, an_edge_stops_at_the_last_key_at_zero_and_at_the_shortest_length)
{
    add(walk, 0, 2.0f, 1.0f, 3.0f); // 2 - 4; the keys reach 1 s further on each side

    const Clip_edge_edit end = trim_clip(arrangement, 0, Clip_edge::end, 9.0f, c_frame);
    EXPECT_EQ(end.clip.source_out, 4.0f);
    EXPECT_FLOAT_EQ(end.clip.get_end_time(), 5.0f);
    EXPECT_TRUE(end.is_at_source_end);
    EXPECT_FALSE(end.conflict.has_value());

    const Clip_edge_edit start = trim_clip(arrangement, 0, Clip_edge::start, 0.0f, c_frame);
    EXPECT_EQ(start.clip.source_in, 0.0f);
    EXPECT_FLOAT_EQ(start.clip.start, 1.0f);
    EXPECT_TRUE(start.is_at_source_end);

    arrangement.clips[0].start = 0.25f;
    const Clip_edge_edit at_zero = trim_clip(arrangement, 0, Clip_edge::start, -1.0f, c_frame);
    EXPECT_EQ(at_zero.clip.start, 0.0f);
    EXPECT_FLOAT_EQ(at_zero.clip.source_in, 0.75f);
    EXPECT_FALSE(at_zero.conflict.has_value());

    EXPECT_NEAR(trim_clip(arrangement, 0, Clip_edge::end,   0.0f, c_frame).clip.get_length(), c_frame, 1.0e-6f);
    EXPECT_NEAR(trim_clip(arrangement, 0, Clip_edge::start, 9.0f, c_frame).clip.get_length(), c_frame, 1.0e-6f);
}

TEST_F(Clip_edit_fixture, an_edge_stops_at_the_clip_in_the_way)
{
    add(walk, 0, 2.1f, 1.0f, 2.0f).speed = 1.1f;
    add(run,  0, 0.3f, 0.0f, 1.3f);               // ends at 1.6
    add(run,  1, 3.3f, 0.0f, 1.0f);
    for (const Clip_direction direction : {Clip_direction::forward, Clip_direction::reverse}) {
        arrangement.clips[0].direction = direction;
        for (const bool retime : {false, true}) {
            const auto edit = [this, retime](const Clip_edge edge, const float time) -> Clip_edge_edit {
                return retime ? retime_clip(arrangement, 0, edge, time, c_frame) : trim_clip(arrangement, 0, edge, time, c_frame);
            };
            const Clip_edge_edit start = edit(Clip_edge::start, 0.5f);
            EXPECT_EQ(start.clip.start, arrangement.clips[1].get_end_time());
            ASSERT_TRUE(start.conflict.has_value());
            EXPECT_EQ(start.conflict->other_index, 1u);
            expect_accepted(start, 0);

            const Clip_edge_edit end = edit(Clip_edge::end, 3.5f);
            EXPECT_NEAR(end.clip.get_end_time(), 3.3f, 1.0e-6f);
            ASSERT_TRUE(end.conflict.has_value());
            EXPECT_EQ(end.conflict->other_index, 2u);
            EXPECT_EQ(end.refusal, "'Walk' and 'Run' overlap and both drive 'translation' of 'Hip'");
            expect_accepted(end, 0);
        }
    }
}

TEST_F(Clip_edit_fixture, the_end_of_a_repeated_clip_changes_the_repeat_count)
{
    // 1 - 4 plays 1 - 3 three times at speed 2.
    Animation_clip& clip = add(walk, 0, 1.0f, 1.0f, 3.0f);
    clip.speed        = 2.0f;
    clip.repeat_count = 3.0f;

    const Clip_edge_edit longer = trim_clip(arrangement, 0, Clip_edge::end, 5.5f, c_frame);
    EXPECT_FLOAT_EQ(longer.clip.repeat_count, 4.5f);
    EXPECT_EQ(longer.clip.source_out, 3.0f);
    expect_same_content(longer.clip, clip, {1.0f, 2.25f, 3.9f});

    EXPECT_EQ(trim_clip(arrangement, 0, Clip_edge::end, 3.00001f, c_frame).clip.repeat_count, 2.0f); // a whole one

    // Below one repeat the source range is cut.
    const Clip_edge_edit part = trim_clip(arrangement, 0, Clip_edge::end, 1.75f, c_frame);
    EXPECT_EQ(part.clip.repeat_count, 1.0f);
    EXPECT_FLOAT_EQ(part.clip.source_out, 2.5f);
    expect_same_content(part.clip, clip, {1.0f, 1.5f, 1.7f});

    clip.direction = Clip_direction::reverse;
    const Clip_edge_edit reversed = trim_clip(arrangement, 0, Clip_edge::end, 1.75f, c_frame);
    EXPECT_EQ(reversed.clip.repeat_count, 1.0f);
    EXPECT_FLOAT_EQ(reversed.clip.source_in, 1.5f);
    EXPECT_EQ(reversed.clip.source_out, 3.0f);
    expect_same_content(reversed.clip, clip, {1.0f, 1.5f, 1.7f});
}

TEST_F(Clip_edit_fixture, the_start_of_a_repeated_clip_moves_by_whole_repeats)
{
    // 2 - 4.5 plays 1 - 2 two and a half times.
    Animation_clip& clip = add(walk, 0, 2.0f, 1.0f, 2.0f);
    clip.repeat_count = 2.5f;

    const Clip_edge_edit shorter = trim_clip(arrangement, 0, Clip_edge::start, 2.8f, c_frame);
    EXPECT_EQ(shorter.clip.start, 3.0f);
    EXPECT_EQ(shorter.clip.repeat_count, 1.5f);
    expect_same_content(shorter.clip, clip, {3.0f, 3.5f, 4.2f});

    const Clip_edge_edit longer = trim_clip(arrangement, 0, Clip_edge::start, 0.9f, c_frame);
    EXPECT_EQ(longer.clip.start, 1.0f);
    EXPECT_EQ(longer.clip.repeat_count, 3.5f);
    expect_same_content(longer.clip, clip, {2.0f, 2.5f, 4.2f});

    // In the last part, 4 - 4.5 playing 1 - 1.5, it trims as a clip that plays once.
    const Clip_edge_edit last = trim_clip(arrangement, 0, Clip_edge::start, 4.2f, c_frame);
    EXPECT_FLOAT_EQ(last.clip.start, 4.2f);
    EXPECT_EQ(last.clip.repeat_count, 1.0f);
    EXPECT_NEAR(last.clip.source_in,  1.2f, 1.0e-5f);
    EXPECT_NEAR(last.clip.source_out, 1.5f, 1.0e-5f);

    // There is room for two repeats before zero and for one before a clip.
    EXPECT_EQ(trim_clip(arrangement, 0, Clip_edge::start, -5.0f, c_frame).clip.start, 0.0f);
    add(run, 0, 0.0f, 0.0f, 0.6f);
    const Clip_edge_edit blocked = trim_clip(arrangement, 0, Clip_edge::start, 0.2f, c_frame);
    EXPECT_EQ(blocked.clip.start, 1.0f);
    EXPECT_TRUE(blocked.conflict.has_value());
}

TEST_F(Clip_edit_fixture, retiming_keeps_the_source_range_and_the_other_edge)
{
    // 2 - 4; twice as fast it is 1 s long.
    add(walk, 0, 2.0f, 1.0f, 3.0f);
    for (const Clip_direction direction : {Clip_direction::forward, Clip_direction::reverse}) {
        arrangement.clips[0].direction = direction;
        const Clip_edge_edit end = retime_clip(arrangement, 0, Clip_edge::end, 3.0f, c_frame);
        EXPECT_FLOAT_EQ(end.clip.speed, 2.0f);
        EXPECT_EQ(end.clip.start, 2.0f);
        EXPECT_EQ(end.clip.source_in, 1.0f);
        EXPECT_EQ(end.clip.source_out, 3.0f);

        const Clip_edge_edit start = retime_clip(arrangement, 0, Clip_edge::start, 0.0f, c_frame);
        EXPECT_FLOAT_EQ(start.clip.speed, 0.5f);
        EXPECT_EQ(start.clip.start, 0.0f);
        EXPECT_FLOAT_EQ(start.clip.get_end_time(), 4.0f);
    }
    arrangement.clips[0].repeat_count = 2.0f; // 2 - 6
    const Clip_edge_edit repeated = retime_clip(arrangement, 0, Clip_edge::end, 10.0f, c_frame);
    EXPECT_FLOAT_EQ(repeated.clip.speed, 0.5f);
    EXPECT_EQ(repeated.clip.repeat_count, 2.0f);
}

TEST_F(Clip_edit_fixture, a_clip_of_one_key_has_no_speed_to_change)
{
    add(walk, 0, 2.0f, 1.0f, 1.0f);
    const Clip_edge_edit edit = retime_clip(arrangement, 0, Clip_edge::end, 3.0f, c_frame);
    EXPECT_FALSE(edit.refusal.empty());
    EXPECT_TRUE(have_same_values(edit.clip, arrangement.clips[0]));
}

TEST_F(Clip_edit_fixture, every_edit_of_values_without_an_exact_float_is_accepted)
{
    add(walk, 0, 100.1f, 0.3f, 1.4f).speed = 0.7f;
    add(run,  0, 98.7f,  0.1f, 1.2f).speed = 1.3f;
    add(run,  0, 103.3f, 0.1f, 1.2f).speed = 1.1f;
    for (int i = 0; i < 400; ++i) {
        const float time = 98.0f + (static_cast<float>(i) * 0.0173f);
        for (const float repeat : {1.0f, 1.3f}) {
            arrangement.clips[0].repeat_count = repeat;
            for (const Clip_edge edge : {Clip_edge::start, Clip_edge::end}) {
                expect_accepted(trim_clip  (arrangement, 0, edge, time, c_frame), 0);
                expect_accepted(retime_clip(arrangement, 0, edge, time, c_frame), 0);
            }
        }
    }
}
