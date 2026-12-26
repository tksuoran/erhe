// Shader_variant_queue: need classes, the order, leaving and re-queueing and
// the start list (doc/erhe/shader_variants.md "Build queue").

#include "erhe_scene_renderer/shader_variant_queue.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace {

using erhe::scene_renderer::Shader_variant_need;
using erhe::scene_renderer::Shader_variant_queue;
using erhe::scene_renderer::Shader_variant_queue_entry;

constexpr std::size_t ample = 16; // concurrency that starts every queued entry

TEST(Shader_variant_queue, need_classes)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry entry;
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::none);

    queue.tag_walk_need(entry, Shader_variant_need::library);
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::library);
    queue.tag_walk_need(entry, Shader_variant_need::scene);
    queue.tag_walk_need(entry, Shader_variant_need::library);
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::scene);

    queue.reset_walk_needs();
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::none);
    queue.tag_walk_need(entry, Shader_variant_need::library);
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::library);

    entry.add_holder();
    EXPECT_EQ(queue.evaluate_need(entry, 0), Shader_variant_need::scene);

    entry.stamp_drawn(100);
    EXPECT_EQ(queue.evaluate_need(entry, 100), Shader_variant_need::visible);
    EXPECT_EQ(queue.evaluate_need(entry, 107), Shader_variant_need::visible);
    EXPECT_EQ(queue.evaluate_need(entry, 108), Shader_variant_need::scene);

    entry.release_holder();
    EXPECT_EQ(queue.evaluate_need(entry, 108), Shader_variant_need::library);
}

// The render thread's draw stamp and the resolution stamp are separate fields; the newer one counts.
TEST(Shader_variant_queue, newer_of_drawn_and_resolved_stamps)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry entry;
    entry.stamp_resolved(100);
    entry.stamp_drawn(2);
    EXPECT_EQ(queue.evaluate_need(entry, 107), Shader_variant_need::visible);
    EXPECT_EQ(queue.evaluate_need(entry, 108), Shader_variant_need::none);
    entry.stamp_drawn(200);
    EXPECT_EQ(queue.evaluate_need(entry, 207), Shader_variant_need::visible);
    EXPECT_EQ(queue.evaluate_need(entry, 208), Shader_variant_need::none);

    Shader_variant_queue_entry resolved_only;
    resolved_only.stamp_resolved(5);
    EXPECT_EQ(queue.evaluate_need(resolved_only, 12), Shader_variant_need::visible);
    EXPECT_EQ(queue.evaluate_need(resolved_only, 13), Shader_variant_need::none);
}

TEST(Shader_variant_queue, order_is_need_rank_then_queueing)
{
    Shader_variant_queue                      queue;
    std::array<Shader_variant_queue_entry, 6> entries;
    queue.tag_walk_need(entries[0], Shader_variant_need::library);
    entries[1].add_holder();
    entries[2].stamp_drawn(10);
    queue.tag_walk_need(entries[3], Shader_variant_need::library);
    entries[4].add_holder();
    entries[5].stamp_drawn(10);
    for (Shader_variant_queue_entry& entry : entries) {
        queue.push(entry);
    }
    queue.push(entries[0]); // already queued: keeps its place

    queue.choose_start_list(10, ample, 0);
    for (const std::size_t i : {2, 5, 1, 4, 0, 3}) {
        EXPECT_EQ(queue.take(), &entries[i]);
        EXPECT_FALSE(entries[i].is_queued());
    }
    EXPECT_EQ(queue.take(), nullptr);
    EXPECT_TRUE(queue.get_queued().empty());
}

TEST(Shader_variant_queue, reprioritized_at_each_boundary)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry first;
    Shader_variant_queue_entry second;
    first.add_holder();
    second.add_holder();
    queue.push(first);
    queue.push(second);

    queue.choose_start_list(1, ample, 0);
    EXPECT_EQ(queue.get_start_list().front(), &first);

    second.stamp_drawn(2);
    queue.choose_start_list(2, ample, 0);
    EXPECT_EQ(queue.get_start_list().front(), &second);

    queue.choose_start_list(2 + Shader_variant_queue::visible_frame_count, ample, 0);
    EXPECT_EQ(queue.get_start_list().front(), &first);
}

TEST(Shader_variant_queue, entry_without_need_leaves_and_requeues)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry stale;
    Shader_variant_queue_entry kept;
    stale.add_holder();
    kept.add_holder();
    queue.push(stale);
    queue.push(kept);
    stale.release_holder();

    queue.choose_start_list(1, ample, 0);
    ASSERT_EQ(queue.get_dropped().size(), 1u);
    EXPECT_EQ(queue.get_dropped().front(), &stale);
    EXPECT_FALSE(stale.is_queued());
    EXPECT_EQ(queue.get_queued().size(), 1u);

    stale.add_holder();
    queue.push(stale);
    queue.choose_start_list(2, ample, 0);
    EXPECT_TRUE(queue.get_dropped().empty());
    EXPECT_EQ(queue.take(), &kept); // the re-queued entry is behind it
    EXPECT_EQ(queue.take(), &stale);
}

TEST(Shader_variant_queue, start_list_limit)
{
    Shader_variant_queue                       queue;
    std::array<Shader_variant_queue_entry, 10> entries;
    for (Shader_variant_queue_entry& entry : entries) {
        entry.add_holder();
        queue.push(entry);
    }
    EXPECT_EQ(queue.take(), nullptr); // nothing starts before a frame boundary

    queue.choose_start_list(1, 3, 0);
    EXPECT_EQ(queue.get_start_list().size(), 6u);
    queue.choose_start_list(2, 3, 2);
    EXPECT_EQ(queue.get_start_list().size(), 4u);
    queue.choose_start_list(3, 3, 7);
    EXPECT_TRUE(queue.get_start_list().empty());
    queue.choose_start_list(4, 0, 0);
    EXPECT_TRUE(queue.get_start_list().empty());
    EXPECT_EQ(queue.get_queued().size(), 10u);
}

TEST(Shader_variant_queue, push_does_not_join_the_start_list)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry library;
    Shader_variant_queue_entry visible;
    queue.tag_walk_need(library, Shader_variant_need::library);
    queue.push(library);
    queue.choose_start_list(1, ample, 0);

    visible.stamp_drawn(1);
    queue.push(visible);
    EXPECT_EQ(queue.take(), &library);
    EXPECT_EQ(queue.take(), nullptr);

    queue.push(library); // taken, then queued again before the boundary
    EXPECT_EQ(queue.get_queued().size(), 2u);
    queue.choose_start_list(2, ample, 0);
    EXPECT_EQ(queue.take(), &visible);
    EXPECT_EQ(queue.take(), &library);
    EXPECT_EQ(queue.take(), nullptr);
}

TEST(Shader_variant_queue, clear)
{
    Shader_variant_queue       queue;
    Shader_variant_queue_entry taken;
    Shader_variant_queue_entry pending;
    taken.add_holder();
    pending.add_holder();
    queue.push(taken);
    queue.push(pending);
    queue.choose_start_list(1, ample, 0);
    EXPECT_EQ(queue.take(), &taken);

    queue.clear();
    EXPECT_FALSE(pending.is_queued());
    EXPECT_TRUE(queue.get_queued().empty());
    EXPECT_TRUE(queue.get_start_list().empty());
    EXPECT_EQ(queue.take(), nullptr);
}

TEST(Shader_variant_queue, steady_state_keeps_capacity)
{
    Shader_variant_queue                       queue;
    std::array<Shader_variant_queue_entry, 32> entries;
    const Shader_variant_queue_entry* const*   queued_data = nullptr;
    const Shader_variant_queue_entry* const*   dropped_data = nullptr;
    for (uint64_t frame = 0; frame < 64; ++frame) {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if ((i % 2) == 0) {
                entries[i].stamp_drawn(frame);
            }
            queue.push(entries[i]);
        }
        queue.choose_start_list(frame, 4, 0);
        EXPECT_EQ(queue.get_dropped().size(), entries.size() / 2);
        if (frame == 8) {
            queued_data  = queue.get_queued().data();
            dropped_data = queue.get_dropped().data();
        } else if (frame > 8) {
            EXPECT_EQ(queue.get_queued().data(), queued_data);
            EXPECT_EQ(queue.get_dropped().data(), dropped_data);
        }
        while (queue.take() != nullptr) {
        }
    }
}

} // anonymous namespace
