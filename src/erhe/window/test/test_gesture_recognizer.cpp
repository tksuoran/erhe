// Gestures (doc/erhe/window.md "Gestures") of recorded finger sequences: each frame has a time and the finger events that came in it.
#include "erhe_window/gesture_recognizer.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace {

using erhe::window::Finger_event;
using erhe::window::Finger_id;
using erhe::window::Finger_phase;
using erhe::window::Gesture;
using erhe::window::Gesture_phase;
using erhe::window::Gesture_recognizer;
using erhe::window::Gesture_settings;
using erhe::window::Gesture_type;
using erhe::window::Input_event;

constexpr Finger_phase down   = Finger_phase::down;
constexpr Finger_phase move   = Finger_phase::move;
constexpr Finger_phase up     = Finger_phase::up;
constexpr Finger_phase cancel = Finger_phase::cancel;

class Touch
{
public:
    uint64_t     finger;
    Finger_phase phase;
    glm::vec2    position;
};

class Frame
{
public:
    int64_t            time_ms;
    std::vector<Touch> touches{};
};

[[nodiscard]] auto make_event(const Touch& touch) -> Input_event
{
    Input_event event{};
    event.type           = erhe::window::Input_event_type::finger_event;
    event.u.finger_event = Finger_event{
        .id = {.device = 1, .finger = touch.finger}, .phase = touch.phase, .x = touch.position.x, .y = touch.position.y, .dx = 0.0f, .dy = 0.0f
    };
    return event;
}

[[nodiscard]] auto play(Gesture_recognizer& recognizer, const std::vector<Frame>& frames) -> std::vector<Gesture>
{
    std::vector<Gesture> result;
    for (const Frame& frame : frames) {
        std::vector<Input_event> events;
        for (const Touch& touch : frame.touches) {
            events.push_back(make_event(touch));
        }
        const std::span<const Gesture> gestures = recognizer.update(events, frame.time_ms * 1'000'000);
        result.insert(result.end(), gestures.begin(), gestures.end());
    }
    return result;
}

[[nodiscard]] auto play(const std::vector<Frame>& frames) -> std::vector<Gesture>
{
    Gesture_recognizer recognizer{Gesture_settings{}};
    return play(recognizer, frames);
}

[[nodiscard]] auto names(const std::vector<Gesture>& gestures) -> std::vector<std::string>
{
    std::vector<std::string> result;
    for (const Gesture& gesture : gestures) {
        std::string name = std::string{c_str(gesture.type)} + " " + c_str(gesture.phase);
        if (gesture.type == Gesture_type::tap) {
            name = "tap " + std::to_string(gesture.tap_count);
        }
        result.push_back(name);
    }
    return result;
}

using Names = std::vector<std::string>;

TEST(Gesture_recognizer, tap_comes_with_the_lift_at_the_place_of_the_touch)
{
    Gesture_recognizer recognizer{Gesture_settings{}};
    EXPECT_TRUE(play(recognizer, {{0, {{1, down, {100, 50}}}}, {30, {{1, move, {103, 52}}}}}).empty());
    const std::vector<Gesture> gestures = play(recognizer, {{60, {{1, up, {103, 52}}}}});
    ASSERT_EQ(names(gestures), Names{"tap 1"});
    EXPECT_EQ(gestures[0].phase, Gesture_phase::end);
    EXPECT_EQ(gestures[0].position, (glm::vec2{100, 50}));
}

TEST(Gesture_recognizer, tap_within_one_frame)
{
    EXPECT_EQ(names(play({{0, {{1, down, {5, 5}}, {1, up, {5, 5}}}}})), Names{"tap 1"});
}

TEST(Gesture_recognizer, double_tap_is_told_by_the_second_tap)
{
    const std::vector<Frame> frames{
        {0,   {{1, down, {100, 100}}}}, {50,  {{1, up, {100, 100}}}},
        {200, {{1, down, {110, 100}}}}, {250, {{1, up, {110, 100}}}},
        {400, {{1, down, {110, 100}}}}, {450, {{1, up, {110, 100}}}}
    };
    EXPECT_EQ(names(play(frames)), (Names{"tap 1", "tap 2", "tap 1"}));
}

TEST(Gesture_recognizer, late_or_distant_second_tap_is_a_first_one)
{
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}}}, {50, {{1, up, {0, 0}}}}, {351, {{1, down, {0, 0}}}}, {380, {{1, up, {0, 0}}}}})), (Names{"tap 1", "tap 1"}));
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}}}, {50, {{1, up, {0, 0}}}}, {100, {{1, down, {25, 0}}}}, {150, {{1, up, {25, 0}}}}})), (Names{"tap 1", "tap 1"}));
}

TEST(Gesture_recognizer, forgotten_tap_makes_no_double_tap)
{
    Gesture_recognizer recognizer{Gesture_settings{}};
    EXPECT_FALSE(recognizer.has_finger());
    EXPECT_TRUE(play(recognizer, {{0, {{1, down, {100, 100}}}}}).empty());
    EXPECT_TRUE(recognizer.has_finger());
    EXPECT_EQ(names(play(recognizer, {{50, {{1, up, {100, 100}}}}})), Names{"tap 1"});
    EXPECT_FALSE(recognizer.has_finger());
    recognizer.forget_tap(); // the program was in the background
    EXPECT_EQ(names(play(recognizer, {{60, {{1, down, {100, 100}}}}, {90, {{1, up, {100, 100}}}}})), Names{"tap 1"});
}

TEST(Gesture_recognizer, drag_between_two_taps_makes_no_double_tap)
{
    const std::vector<Frame> frames{
        {0,   {{1, down, {0, 0}}, {1, up, {0, 0}}}},
        {50,  {{1, down, {0, 0}}, {1, move, {20, 0}}, {1, up, {20, 0}}}},
        {100, {{1, down, {0, 0}}, {1, up, {0, 0}}}}
    };
    EXPECT_EQ(names(play(frames)), (Names{"tap 1", "drag begin", "drag end", "tap 1"}));
}

TEST(Gesture_recognizer, long_press_comes_while_the_finger_is_down_and_without_an_event)
{
    Gesture_recognizer recognizer{Gesture_settings{}};
    EXPECT_TRUE(play(recognizer, {{0, {{1, down, {10, 20}}}}, {499}}).empty());
    const std::vector<Gesture> begin = play(recognizer, {{500}});
    ASSERT_EQ(names(begin), Names{"long press begin"});
    EXPECT_EQ(begin[0].position, (glm::vec2{10, 20}));
    EXPECT_TRUE(play(recognizer, {{600}, {700, {{1, move, {90, 20}}}}}).empty()); // it does not become a drag
    EXPECT_EQ(names(play(recognizer, {{800, {{1, up, {90, 20}}}}})), Names{"long press end"});
    EXPECT_TRUE(play(recognizer, {{2000}}).empty());
}

TEST(Gesture_recognizer, lift_in_a_slow_frame_is_a_tap)
{
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}}}, {900, {{1, up, {0, 0}}}}})), Names{"tap 1"});
}

TEST(Gesture_recognizer, drag_begins_past_the_threshold_with_the_whole_way)
{
    const std::vector<Gesture> gestures = play({
        {0,  {{1, down, {100, 100}}}},
        {10, {{1, move, {108, 100}}}}, // 8 dp
        {20, {{1, move, {109, 100}}}},
        {30, {{1, move, {120, 105}}}},
        {40, {{1, up,   {120, 105}}}}
    });
    ASSERT_EQ(names(gestures), (Names{"drag begin", "drag change", "drag end"}));
    EXPECT_EQ(gestures[0].delta,    (glm::vec2{9, 0}));
    EXPECT_EQ(gestures[0].total,    (glm::vec2{9, 0}));
    EXPECT_EQ(gestures[1].delta,    (glm::vec2{11, 5}));
    EXPECT_EQ(gestures[1].total,    (glm::vec2{20, 5}));
    EXPECT_EQ(gestures[2].delta,    (glm::vec2{0, 0}));
    EXPECT_EQ(gestures[2].total,    (glm::vec2{20, 5}));
    EXPECT_EQ(gestures[2].position, (glm::vec2{120, 105}));
}

TEST(Gesture_recognizer, distances_are_in_dp)
{
    Gesture_recognizer recognizer{Gesture_settings{}};
    recognizer.set_pixels_per_dp(2.0f);
    EXPECT_TRUE(play(recognizer, {{0, {{1, down, {0, 0}}, {1, move, {16, 0}}}}}).empty());
    EXPECT_EQ(names(play(recognizer, {{10, {{1, move, {17, 0}}}}})), Names{"drag begin"});
}

TEST(Gesture_recognizer, pinch_has_the_center_its_way_and_the_factor)
{
    const std::vector<Gesture> gestures = play({
        {0,  {{1, down, {100, 100}}, {2, down, {200, 100}}}},
        {10, {{2, move, {300, 100}}}},
        {20, {{1, move, {200, 100}}}},
        {30, {{1, up, {200, 100}}, {2, up, {300, 100}}}}
    });
    ASSERT_EQ(names(gestures), (Names{"pinch begin", "pinch change", "pinch change", "pinch end", "drag begin", "drag end"}));
    EXPECT_EQ(gestures[0].position, (glm::vec2{150, 100}));
    EXPECT_FLOAT_EQ(gestures[0].scale, 1.0f);
    EXPECT_EQ(gestures[1].position, (glm::vec2{200, 100}));
    EXPECT_EQ(gestures[1].delta,    (glm::vec2{50, 0}));
    EXPECT_FLOAT_EQ(gestures[1].scale, 2.0f);
    EXPECT_EQ(gestures[2].position, (glm::vec2{250, 100}));
    EXPECT_FLOAT_EQ(gestures[2].scale, 0.5f);
    EXPECT_EQ(gestures[2].total,    (glm::vec2{100, 0}));
    EXPECT_EQ(gestures[4].total,    (glm::vec2{0, 0})); // the finger that is lifted last has not moved
}

TEST(Gesture_recognizer, fingers_at_one_place_give_a_finite_factor)
{
    const std::vector<Gesture> gestures = play({
        {0,  {{1, down, {100, 100}}, {2, down, {100, 100}}}},
        {10, {{2, move, {110, 100}}}},
        {20, {{2, move, {100, 100}}}}
    });
    ASSERT_EQ(names(gestures), (Names{"pinch begin", "pinch change", "pinch change"}));
    EXPECT_FLOAT_EQ(gestures[1].scale, 10.0f);
    EXPECT_FLOAT_EQ(gestures[2].scale, 0.1f);
}

TEST(Gesture_recognizer, one_finger_to_two_and_back_goes_on_without_a_jump)
{
    const std::vector<Gesture> gestures = play({
        {0,  {{1, down, {100, 100}}}},
        {10, {{1, move, {150, 100}}}},
        {20, {{2, down, {250, 100}}}},
        {30, {{2, move, {350, 100}}}},
        {40, {{1, up,   {150, 100}}}},
        {50, {{2, move, {355, 100}}}},
        {60, {{2, up,   {355, 100}}}}
    });
    ASSERT_EQ(names(gestures), (Names{"drag begin", "drag end", "pinch begin", "pinch change", "pinch end", "drag begin", "drag change", "drag end"}));
    EXPECT_EQ(gestures[2].delta,    (glm::vec2{0, 0}));
    EXPECT_EQ(gestures[5].position, (glm::vec2{350, 100}));
    EXPECT_EQ(gestures[5].delta,    (glm::vec2{0, 0}));
    EXPECT_EQ(gestures[6].delta,    (glm::vec2{5, 0})); // also under the threshold
}

TEST(Gesture_recognizer, third_finger_takes_the_place_of_a_lifted_one)
{
    const std::vector<Gesture> gestures = play({
        {0,  {{1, down, {0, 0}}, {2, down, {100, 0}}, {3, down, {0, 300}}}},
        {10, {{3, move, {0, 200}}}},
        {20, {{1, up, {0, 0}}}},
        {30, {{3, up, {0, 200}}}}
    });
    ASSERT_EQ(names(gestures), (Names{"pinch begin", "pinch end", "pinch begin", "pinch end", "drag begin"}));
    EXPECT_EQ(gestures[2].position, (glm::vec2{50, 100}));
}

TEST(Gesture_recognizer, second_finger_ends_a_long_press)
{
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}}}, {600}, {700, {{2, down, {50, 0}}}}})), (Names{"long press begin", "long press end", "pinch begin"}));
}

TEST(Gesture_recognizer, cancel_ends_without_acting)
{
    EXPECT_TRUE(play({{0, {{1, down, {0, 0}}}}, {10, {{1, cancel, {0, 0}}}}, {900}}).empty());
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}}}, {600}, {700, {{1, cancel, {0, 0}}}}})), (Names{"long press begin", "long press cancel"}));
    EXPECT_EQ(names(play({{0, {{1, down, {0, 0}}, {1, move, {50, 0}}, {1, cancel, {50, 0}}}}})), (Names{"drag begin", "drag cancel"}));
    const std::vector<Frame> pinch{
        {0,   {{1, down, {0, 0}}, {2, down, {50, 0}}}},
        {10,  {{1, cancel, {0, 0}}}},
        {20,  {{2, move, {90, 0}}, {3, down, {10, 10}}, {3, up, {10, 10}}}}, // nothing until all fingers are gone
        {30,  {{2, cancel, {90, 0}}}},
        {900, {{4, down, {0, 0}}, {4, up, {0, 0}}}}
    };
    EXPECT_EQ(names(play(pinch)), (Names{"pinch begin", "pinch cancel", "tap 1"}));
}

TEST(Gesture_recognizer, canceled_tap_makes_no_double_tap)
{
    const std::vector<Frame> frames{
        {0,   {{1, down, {0, 0}}, {1, up, {0, 0}}}},
        {50,  {{1, down, {0, 0}}, {1, cancel, {0, 0}}}},
        {100, {{1, down, {0, 0}}, {1, up, {0, 0}}}}
    };
    EXPECT_EQ(names(play(frames)), (Names{"tap 1", "tap 1"}));
}

TEST(Gesture_recognizer, handled_fingers_and_other_events_are_left_out)
{
    Gesture_recognizer       recognizer{Gesture_settings{}};
    std::vector<Input_event> events{make_event({1, down, {0, 0}}), make_event({1, up, {0, 0}}), make_event({2, down, {0, 0}}), make_event({2, up, {0, 0}})};
    events[0].handled = true;
    events[1].handled = true;
    Input_event key{};
    key.type = erhe::window::Input_event_type::key_event;
    events.push_back(key);
    EXPECT_EQ(recognizer.update(events, 0).size(), 1u);
}

}
