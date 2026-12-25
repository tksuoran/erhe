#include "renderers/indirect_light_changes.hpp"

#include <gtest/gtest.h>

namespace {

using editor::Indirect_light_changes;

TEST(Indirect_light_changes, take_gives_every_change_once)
{
    Indirect_light_changes pending;
    pending.add(Indirect_light_changes{.geometry = true});
    pending.add(Indirect_light_changes{.light_transport = true});

    const Indirect_light_changes frame = pending.take();
    EXPECT_TRUE(frame.geometry);
    EXPECT_TRUE(frame.light_transport);

    const Indirect_light_changes next_frame = pending.take();
    EXPECT_FALSE(next_frame.geometry);
    EXPECT_FALSE(next_frame.light_transport);
}

TEST(Indirect_light_changes, change_during_a_render_is_the_next_frames)
{
    Indirect_light_changes       pending;
    const Indirect_light_changes frame = pending.take();
    pending.add(Indirect_light_changes{.geometry = true}); // the frame above is being rendered
    EXPECT_FALSE(frame.geometry);
    EXPECT_TRUE(pending.take().geometry);
}

TEST(Indirect_light_changes, changes_of_a_frame_without_an_update_are_kept)
{
    Indirect_light_changes render_phase;
    render_phase.add(Indirect_light_changes{.light_transport = true});
    render_phase.add(Indirect_light_changes{});
    EXPECT_TRUE(render_phase.light_transport);
}

} // anonymous namespace
