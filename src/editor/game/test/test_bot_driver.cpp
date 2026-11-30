#include "game/bot_driver.hpp"
#include "game/character_controller.hpp"
#include "game/character_input.hpp"
#include "game/character_settings.hpp"
#include "game/character_state.hpp"

#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/iworld.hpp"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <vector>

// Bot_driver on the build's backend character, against hand-built paths (doc/editor/character_controller.md "Bots").

namespace {

using editor::Bot_driver;
using editor::Bot_failure;
using editor::Bot_listener;
using editor::Bot_path_source;
using editor::Bot_report;
using editor::Bot_settings;
using editor::Bot_state;
using editor::Character_controller;
using editor::Character_input;
using editor::Character_settings;
using editor::Navigation_path_failure;
using editor::Navigation_path_result;
using erhe::physics::ICollision_shape;
using erhe::physics::IRigid_body;
using erhe::physics::IRigid_body_create_info;
using erhe::physics::IWorld;
using erhe::physics::Motion_mode;

constexpr float c_dt{1.0f / 240.0f};

[[nodiscard]] auto horizontal_distance(const glm::vec3& a, const glm::vec3& b) -> float
{
    return glm::length(glm::vec2{a.x - b.x, a.z - b.z});
}

// A path from the start (snapped by start_offset) through the waypoints to the goal, or to end_override (a partial
// path); a start below island_floor_height lies on another island.
class Hand_built_path_source : public Bot_path_source
{
public:
    auto find_path(const glm::vec3& start, const glm::vec3& goal, Navigation_path_result& out_path) -> bool override
    {
        ++call_count;
        last_start = start;
        last_goal  = goal;
        if (!has_mesh) {
            return false;
        }
        out_path.found    = false;
        out_path.complete = false;
        out_path.length   = 0.0f;
        out_path.failure  = failure;
        out_path.corners.clear();
        if (island_floor_height.has_value() && (start.y < island_floor_height.value())) {
            out_path.failure = Navigation_path_failure::different_islands;
            return true;
        }
        if (failure != Navigation_path_failure::none) {
            return true;
        }
        out_path.found    = true;
        out_path.complete = !end_override.has_value();
        out_path.corners.push_back(start + start_offset);
        for (const glm::vec3& waypoint : waypoints) {
            out_path.corners.push_back(waypoint);
        }
        out_path.corners.push_back(end_override.value_or(goal));
        for (std::size_t i = 1; i < out_path.corners.size(); ++i) {
            out_path.length += glm::distance(out_path.corners[i - 1], out_path.corners[i]);
        }
        return true;
    }

    auto get_cell_height() const -> float override
    {
        return 0.1f;
    }

    bool                     has_mesh{true};
    Navigation_path_failure  failure {Navigation_path_failure::none};
    glm::vec3                start_offset{0.0f};
    std::vector<glm::vec3>   waypoints;
    std::optional<glm::vec3> end_override{};
    std::optional<float>     island_floor_height{};
    int                      call_count{0};
    glm::vec3                last_start{0.0f};
    glm::vec3                last_goal {0.0f};
};

class Bot_scene_options
{
public:
    float              dt          {c_dt};
    Character_settings settings    {};
    Bot_settings       bot_settings{};
    glm::vec3          start       {0.0f};
    bool               floor       {true}; // a floor with its top at y = 0
    Bot_listener*      listener    {nullptr};
};

// One character on static boxes and its bot driver.
class Bot_scene
{
public:
    explicit Bot_scene(const Bot_scene_options& options = Bot_scene_options{})
        : m_world   {IWorld::create_unique()}
        , m_dt      {options.dt}
        , m_settings{options.settings}
    {
        m_world->set_gravity(glm::vec3{0.0f, -9.81f, 0.0f});
        if (options.floor) {
            add_box(glm::vec3{50.0f, 0.5f, 50.0f}, glm::vec3{0.0f, -0.5f, 0.0f});
        }
        m_controller = std::make_unique<Character_controller>(*m_world, m_settings, options.start, 0.0f);
        m_driver     = std::make_unique<Bot_driver>(m_source, m_settings, options.bot_settings, options.listener);
    }

    ~Bot_scene()
    {
        m_driver.reset();
        m_controller.reset();
        for (const std::shared_ptr<IRigid_body>& body : m_bodies) {
            m_world->remove_rigid_body(body.get());
        }
        m_bodies.clear();
        m_world.reset();
    }

    void add_box(const glm::vec3& half_extents, const glm::vec3& center, const glm::quat& orientation = glm::quat{1.0f, 0.0f, 0.0f, 0.0f})
    {
        IRigid_body_create_info create_info;
        create_info.collision_shape = ICollision_shape::create_box_shape_shared(half_extents);
        create_info.motion_mode     = Motion_mode::e_static;
        create_info.position        = center;
        create_info.orientation     = orientation;
        create_info.debug_label     = "test body";
        const std::shared_ptr<IRigid_body> body = m_world->create_rigid_body_shared(create_info);
        m_world->add_rigid_body(body.get());
        m_bodies.push_back(body);
    }

    void step()
    {
        m_driver->update(m_controller->get_state(), m_dt, m_input);
        m_controller->update_fixed_step(m_input, m_dt);
        m_world->update_fixed_step(m_dt);
    }

    // Steps until the bot leaves the following state; the steps taken, or -1.
    auto run_while_following(const int max_step_count) -> int
    {
        for (int i = 0; i < max_step_count; ++i) {
            step();
            if (m_driver->get_state() != Bot_state::following) {
                return i + 1;
            }
        }
        return -1;
    }

    auto steps_of(const float seconds) const -> int { return static_cast<int>(std::lround(seconds / m_dt)); }
    auto position() const -> glm::vec3 { return m_controller->get_state().position; }

    std::unique_ptr<IWorld>                   m_world;
    float                                     m_dt;
    std::vector<std::shared_ptr<IRigid_body>> m_bodies;
    Character_settings                        m_settings;
    Hand_built_path_source                    m_source;
    std::unique_ptr<Character_controller>     m_controller;
    std::unique_ptr<Bot_driver>               m_driver;
    Character_input                           m_input{};
};

} // anonymous namespace

// Catches: a corner never reached or skipped, a bot that overshoots its goal (no braking ahead of the end), or one that
// keeps pushing after it arrived.
TEST(Bot_driver, follows_the_corners_and_arrives_within_the_arrival_radius)
{
    Bot_scene scene;
    const glm::vec3 corner{0.0f, 0.0f, -5.0f};
    const glm::vec3 goal  {5.0f, 0.0f, -5.0f};
    scene.m_source.waypoints = {corner};
    scene.m_driver->set_goal(goal);

    float closest_to_corner = 1.0e9f;
    int   steps             = 0;
    for (; steps < 10 * 240; ++steps) {
        scene.step();
        closest_to_corner = std::min(closest_to_corner, horizontal_distance(scene.position(), corner));
        if (scene.m_driver->get_state() != Bot_state::following) {
            break;
        }
    }
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
    EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
    EXPECT_EQ(scene.m_driver->get_corner_index(), 2u);
    EXPECT_LE(closest_to_corner, scene.m_driver->get_arrival_radius());
    // Rests at the goal: braking from the achieved speed ends within the arrival radius, and the bot stays.
    for (int i = 0; i < 240; ++i) {
        scene.step();
    }
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
    EXPECT_LT(glm::length(scene.m_controller->get_state().velocity), 1.0e-3f);
    EXPECT_LE(horizontal_distance(scene.position(), goal), scene.m_driver->get_arrival_radius());
    EXPECT_EQ(scene.m_input.move_direction, glm::vec3{0.0f});
}

// Catches: a bot that walks without a path, or a lost failure reason.
TEST(Bot_driver, reports_no_path_and_stands)
{
    {
        Bot_scene scene;
        scene.m_source.has_mesh = false;
        scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -5.0f});
        const glm::vec3 start = scene.position();
        for (int i = 0; i < 60; ++i) {
            scene.step();
        }
        EXPECT_EQ(scene.m_driver->get_state(), Bot_state::no_path);
        EXPECT_EQ(scene.m_driver->get_failure(), Bot_failure::no_navigation_mesh);
        EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
        EXPECT_LT(glm::distance(scene.position(), start), 1.0e-5f);
    }
    {
        Bot_scene scene;
        scene.m_source.failure = Navigation_path_failure::different_islands;
        scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -5.0f});
        const glm::vec3 start = scene.position();
        for (int i = 0; i < 60; ++i) {
            scene.step();
        }
        EXPECT_EQ(scene.m_driver->get_state(), Bot_state::no_path);
        EXPECT_EQ(scene.m_driver->get_failure(), Bot_failure::different_islands);
        EXPECT_EQ(scene.m_input.move_direction, glm::vec3{0.0f});
        EXPECT_LT(glm::distance(scene.position(), start), 1.0e-5f);
    }
}

// Catches: endless pushing into an obstacle the path crosses, a stuck report later than the derived stuck time, a
// stuck time derived from anything but the settings, and a stuck bot that plans again by itself.
TEST(Bot_driver, reports_stuck_within_the_stuck_time_and_stops_pushing)
{
    Bot_scene scene;
    // A wall across the straight path, its face at z = -3.
    scene.add_box(glm::vec3{5.0f, 1.5f, 0.25f}, glm::vec3{0.0f, 1.5f, -3.25f});
    const Character_settings& settings = scene.m_settings;
    const float speed         = settings.walk_speed;
    const float expected_time = (2.0f * speed / settings.ground_acceleration) + (settings.radius / (speed * std::cos(glm::radians(settings.max_slope))));
    EXPECT_FLOAT_EQ(scene.m_driver->get_stuck_time(), expected_time);
    EXPECT_FLOAT_EQ(scene.m_driver->get_arrival_radius(), settings.radius);
    EXPECT_FLOAT_EQ(scene.m_driver->get_leave_distance(), settings.radius + ((speed * speed) / settings.ground_acceleration));

    scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -6.0f});
    int blocked_step = -1;
    int stuck_step   = -1;
    for (int step = 1; step <= 10 * 240; ++step) {
        scene.step();
        const glm::vec3 velocity = scene.m_controller->get_state().velocity;
        if ((blocked_step < 0) && (step > 10) && (glm::length(glm::vec2{velocity.x, velocity.z}) < 0.05f)) {
            blocked_step = step;
        }
        if (scene.m_driver->get_state() == Bot_state::stuck) {
            stuck_step = step;
            break;
        }
    }
    ASSERT_GT(blocked_step, 0);
    ASSERT_GT(stuck_step, 0);
    EXPECT_GE(stuck_step, blocked_step);
    // The stuck time plus the two steps of its rounding, and the step that reads it.
    const int stuck_steps = static_cast<int>(std::ceil(expected_time / c_dt)) + 3;
    EXPECT_LE(stuck_step - blocked_step, stuck_steps);
    // Stopped at the face.
    EXPECT_GT(scene.position().z, -3.0f + settings.radius - 0.05f);

    // It brakes to rest and stays: no input, no plan, no second stuck report.
    for (int i = 0; i < 60; ++i) {
        scene.step();
    }
    const glm::vec3 rest = scene.position();
    for (int i = 0; i < 240; ++i) {
        scene.step();
        EXPECT_EQ(scene.m_input.move_direction, glm::vec3{0.0f});
    }
    EXPECT_LT(glm::distance(scene.position(), rest), 1.0e-3f);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::stuck);
    EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
    Bot_report report{};
    scene.m_driver->get_report(scene.position(), report);
    EXPECT_EQ(report.stuck_count, 1u);
}

// Catches: a plan per goal set within the arrival radius (per-step replanning when a goal is set every step), a goal
// change that keeps the old path, and a replan that reallocates the path storage.
TEST(Bot_driver, plans_again_for_a_goal_moved_farther_than_the_arrival_radius)
{
    Bot_scene scene;
    const glm::vec3 goal_a{0.0f, 0.0f, -8.0f};
    scene.m_driver->set_goal(goal_a);
    for (int i = 0; i < 60; ++i) {
        scene.step();
    }
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::following);
    EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
    const glm::vec3* const corners_before = scene.m_driver->get_path().corners.data();

    const glm::vec3 near_a = goal_a + glm::vec3{0.5f * scene.m_driver->get_arrival_radius(), 0.0f, 0.0f};
    scene.m_driver->set_goal(near_a);
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
    EXPECT_EQ(scene.m_driver->get_goal().value(), near_a);

    const glm::vec3 goal_b{6.0f, 0.0f, -2.0f};
    scene.m_driver->set_goal(goal_b);
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    EXPECT_EQ(scene.m_source.last_goal, goal_b);
    EXPECT_EQ(scene.m_driver->get_path().corners.back(), goal_b);
    EXPECT_EQ(scene.m_driver->get_path().corners.data(), corners_before);

    ASSERT_GT(scene.run_while_following(10 * 240), 0);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
    EXPECT_LE(horizontal_distance(scene.position(), goal_b), scene.m_driver->get_arrival_radius());
}

// Catches: a bot that keeps a path of a replaced navigation mesh, an arrived bot that plans again for a mesh change,
// and a teleported bot that steers by its old path.
TEST(Bot_driver, plans_again_after_a_navigation_change_and_a_teleport)
{
    Bot_scene scene;
    const glm::vec3 goal{0.0f, 0.0f, -4.0f};
    scene.m_driver->set_goal(goal);
    for (int i = 0; i < 30; ++i) {
        scene.step();
    }
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::following);
    scene.m_driver->on_navigation_changed();
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    EXPECT_EQ(scene.m_source.last_start, scene.m_driver->get_path().corners.front());

    ASSERT_GT(scene.run_while_following(10 * 240), 0);
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
    scene.m_driver->on_navigation_changed();
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);

    const glm::vec3 placed{3.0f, 0.0f, 0.0f};
    scene.m_controller->teleport(placed, 0.0f);
    scene.m_driver->on_teleported();
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 3u);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::following);
    EXPECT_LT(glm::distance(scene.m_source.last_start, placed), 1.0e-3f);
}

// Catches: a bot pushed off its path (no teleport report) that steers along a segment it is no longer on.
TEST(Bot_driver, plans_again_when_it_leaves_its_path)
{
    Bot_scene scene;
    scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -10.0f});
    for (int i = 0; i < 30; ++i) {
        scene.step();
    }
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::following);
    const glm::vec3 aside = scene.position() + glm::vec3{scene.m_driver->get_leave_distance() + 0.5f, 0.0f, 0.0f};
    scene.m_controller->teleport(aside, 0.0f);
    scene.step();
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    EXPECT_LT(glm::distance(scene.m_source.last_start, aside), 1.0e-3f);
    ASSERT_GT(scene.run_while_following(10 * 240), 0);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
}

// Catches: a bot that stops for good at a partial path's end, or plans there every step without getting closer.
TEST(Bot_driver, plans_again_at_a_partial_paths_end_and_reports_when_it_gets_no_closer)
{
    Bot_scene scene;
    scene.m_source.end_override = glm::vec3{0.0f, 0.0f, -3.0f};
    scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -8.0f});
    ASSERT_GT(scene.run_while_following(10 * 240), 0);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::no_path);
    EXPECT_EQ(scene.m_driver->get_failure(), Bot_failure::partial_path_exhausted);
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    for (int i = 0; i < 120; ++i) {
        scene.step();
    }
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
}

namespace {

// Steps a scene until the bot stops following, checking at every step that arrived is reported only within the
// arrival radius and reach height of `end`; the steps taken, or -1.
auto run_checking_arrival(Bot_scene& scene, const glm::vec3& end, const int max_step_count) -> int
{
    for (int i = 0; i < max_step_count; ++i) {
        scene.step();
        if (scene.m_driver->get_state() == Bot_state::arrived) {
            EXPECT_LE(horizontal_distance(scene.position(), end), scene.m_driver->get_arrival_radius());
            EXPECT_LE(std::abs(scene.position().y - end.y), scene.m_driver->get_reach_height());
        }
        if (scene.m_driver->get_state() != Bot_state::following) {
            return i + 1;
        }
    }
    return -1;
}

} // anonymous namespace

// Catches: a plan that starts on the segment after the snapped start, so a bot farther than the leave distance from
// the mesh plans again every step and never moves.
TEST(Bot_driver, walks_onto_a_snapped_start_beyond_the_leave_distance_without_planning_again)
{
    for (const float speed_scale : {0.5f, 1.0f}) {
        Bot_scene_options options;
        options.bot_settings.speed_scale = speed_scale;
        Bot_scene scene{options};
        const float aside = scene.m_driver->get_leave_distance() + 0.5f;
        scene.m_source.start_offset = glm::vec3{aside, 0.0f, 0.0f};
        const glm::vec3 goal{aside, 0.0f, -6.0f};
        scene.m_driver->set_goal(goal);
        ASSERT_GT(run_checking_arrival(scene, goal, scene.steps_of(20.0f)), 0) << "speed scale " << speed_scale;
        EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived) << "speed scale " << speed_scale;
        EXPECT_EQ(scene.m_driver->get_plan_count(), 1u) << "speed scale " << speed_scale;
    }
}

// Catches: arrived declared from the speed's magnitude instead of the approach, outside the arrival radius (sideways
// motion, a fast bot, a short last segment at an angle), at the editor's and a coarse fixed step.
TEST(Bot_driver, reports_arrived_only_within_the_arrival_radius)
{
    for (const float dt : {1.0f / 240.0f, 1.0f / 60.0f}) {
        for (const float speed_scale : {1.0f, 2.0f}) {
            Bot_scene_options options;
            options.dt                       = dt;
            options.bot_settings.speed_scale = speed_scale;
            Bot_scene scene{options};
            // A long leg, then a short one at a right angle.
            const glm::vec3 corner{0.0f, 0.0f, -6.0f};
            const glm::vec3 goal  {0.5f, 0.0f, -6.0f};
            scene.m_source.waypoints = {corner};
            scene.m_driver->set_goal(goal);
            ASSERT_GT(run_checking_arrival(scene, goal, scene.steps_of(20.0f)), 0) << "dt " << dt << " speed scale " << speed_scale;
            EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
            for (int i = 0; i < scene.steps_of(1.0f); ++i) {
                scene.step();
            }
            EXPECT_LT(glm::length(scene.m_controller->get_state().velocity), 1.0e-3f);
            EXPECT_LE(horizontal_distance(scene.position(), goal), scene.m_driver->get_arrival_radius()) << "dt " << dt << " speed scale " << speed_scale;
            EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
            Bot_report report{};
            scene.m_driver->get_report(scene.position(), report);
            ASSERT_TRUE(report.distance_to_goal.has_value());
            ASSERT_TRUE(report.distance_to_path_end.has_value());
            EXPECT_FLOAT_EQ(report.distance_to_goal.value(), report.distance_to_path_end.value());
        }
    }
}

// Catches: following seen from above only - a bot pushed off a raised walkway that keeps following underneath and
// reports arrived below the goal.
TEST(Bot_driver, a_bot_that_falls_off_its_path_plans_again_and_never_arrives_below)
{
    Bot_scene_options options;
    options.start = glm::vec3{0.0f, 2.0f, 0.0f};
    Bot_scene scene{options};
    // A walkway 1 m wide with its top at y = 2 along -Z; the floor's island is another one.
    scene.add_box(glm::vec3{0.5f, 1.0f, 8.0f}, glm::vec3{0.0f, 1.0f, -6.0f});
    scene.m_source.island_floor_height = 1.0f;
    const glm::vec3 goal{0.0f, 2.0f, -10.0f};
    scene.m_driver->set_goal(goal);
    for (int i = 0; i < scene.steps_of(1.0f); ++i) {
        scene.step();
    }
    ASSERT_EQ(scene.m_driver->get_state(), Bot_state::following);
    // Pushed just off the walkway's edge, without a teleport report, and less than the leave distance from the path:
    // only the fall tells the bot.
    const float aside = 0.5f + scene.m_settings.radius + 0.05f;
    ASSERT_LT(aside, scene.m_driver->get_leave_distance());
    scene.m_controller->teleport(scene.position() + glm::vec3{aside, 0.0f, 0.0f}, 0.0f);
    for (int i = 0; i < scene.steps_of(10.0f); ++i) {
        scene.step();
        EXPECT_NE(scene.m_driver->get_state(), Bot_state::arrived);
    }
    EXPECT_EQ(scene.m_driver->get_plan_count(), 2u);
    EXPECT_EQ(scene.m_driver->get_state(), Bot_state::no_path);
    EXPECT_EQ(scene.m_driver->get_failure(), Bot_failure::different_islands);
    EXPECT_LT(scene.position().y, 0.1f);
}

// Catches: a stuck time too short for the slowest legitimate progress - up the steepest walkable ramp, at half
// speed, and turning back at a corner with a high ground acceleration.
TEST(Bot_driver, the_stuck_time_does_not_fire_on_legitimate_progress)
{
    {
        // A ramp along +X just under the slope limit, from x = 1 up to its top 3 m along.
        for (const float speed_scale : {0.5f, 1.0f}) {
            Bot_scene_options options;
            options.bot_settings.speed_scale = speed_scale;
            Bot_scene scene{options};
            const float     angle  = glm::radians(scene.m_settings.max_slope - 1.0f);
            const glm::quat tilt   = glm::angleAxis(angle, glm::vec3{0.0f, 0.0f, 1.0f});
            const glm::vec3 along  = tilt * glm::vec3{1.0f, 0.0f, 0.0f};
            const glm::vec3 normal = tilt * glm::vec3{0.0f, 1.0f, 0.0f};
            const float     half_length = 4.0f;
            scene.add_box(glm::vec3{half_length, 0.5f, 4.0f}, glm::vec3{1.0f, 0.0f, 0.0f} + (half_length * along) - (0.5f * normal), tilt);
            const glm::vec3 goal = glm::vec3{1.0f, 0.0f, 0.0f} + (3.0f * along);
            scene.m_source.waypoints = {glm::vec3{1.0f, 0.0f, 0.0f}};
            scene.m_driver->set_goal(goal);
            ASSERT_GT(scene.run_while_following(scene.steps_of(20.0f)), 0);
            EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived) << "speed scale " << speed_scale << ", at " << scene.position().x << " " << scene.position().y;
        }
    }
    {
        // Back and to the side at two corners, at ten times the default ground acceleration.
        Bot_scene_options options;
        options.settings.ground_acceleration = 200.0f;
        Bot_scene scene{options};
        scene.m_source.waypoints = {glm::vec3{0.0f, 0.0f, -4.0f}, glm::vec3{0.6f, 0.0f, 0.0f}};
        const glm::vec3 goal{4.0f, 0.0f, 0.0f};
        scene.m_driver->set_goal(goal);
        ASSERT_GT(scene.run_while_following(scene.steps_of(20.0f)), 0);
        EXPECT_EQ(scene.m_driver->get_state(), Bot_state::arrived);
        EXPECT_EQ(scene.m_driver->get_plan_count(), 1u);
    }
}

namespace {

class Recording_bot_listener : public Bot_listener
{
public:
    void on_bot_stopped(const Bot_driver& driver, const Bot_state state) override
    {
        drivers.push_back(&driver);
        states.push_back(state);
    }

    std::vector<const Bot_driver*> drivers;
    std::vector<Bot_state>         states;
};

} // anonymous namespace

// Catches: a stop the game's retargeting never hears of, a stop reported again at every step (a goal set per step), and
// a report for the wrong driver.
TEST(Bot_driver, tells_its_listener_each_stop_once)
{
    {
        Recording_bot_listener listener;
        Bot_scene scene{Bot_scene_options{.listener = &listener}};
        scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -4.0f});
        for (int i = 0; i < 6 * 240; ++i) {
            scene.step();
        }
        ASSERT_EQ(listener.states.size(), 1u);
        EXPECT_EQ(listener.states[0], Bot_state::arrived);
        EXPECT_EQ(listener.drivers[0], scene.m_driver.get());
    }
    {
        Recording_bot_listener listener;
        Bot_scene scene{Bot_scene_options{.listener = &listener}};
        scene.add_box(glm::vec3{5.0f, 1.5f, 0.25f}, glm::vec3{0.0f, 1.5f, -3.25f});
        scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -6.0f});
        for (int i = 0; i < 10 * 240; ++i) {
            scene.step();
        }
        ASSERT_EQ(listener.states.size(), 1u);
        EXPECT_EQ(listener.states[0], Bot_state::stuck);
    }
    {
        Recording_bot_listener listener;
        Bot_scene scene{Bot_scene_options{.listener = &listener}};
        scene.m_source.has_mesh = false;
        scene.m_driver->set_goal(glm::vec3{0.0f, 0.0f, -5.0f});
        for (int i = 0; i < 240; ++i) {
            scene.step();
        }
        ASSERT_EQ(listener.states.size(), 1u);
        EXPECT_EQ(listener.states[0], Bot_state::no_path);
    }
}
