#include "game_fixture.hpp"
#include "random_game.hpp"

#include "coordinate.hpp"
#include "game_recording.hpp"
#include "map_animation.hpp"
#include "map_projection.hpp"
#include "replay_control.hpp"
#include "tile_shape.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <span>
#include <vector>

namespace hextiles::test {

// Steps of a map of 20 x 16 hexes that is all in sight of player 0, unless a test hides some, at times that the test gives
class Map_animation_test : public testing::Test
{
protected:
    void SetUp() override
    {
        step.player  = 0;
        step.terrain = &map;
        step.visible.assign(static_cast<std::size_t>(map.width()) * static_cast<std::size_t>(map.height()), true);
        animation.set_time(now);
    }

    void jump()
    {
        animation.add_step(step, Step_kind::jump);
        step.events.clear();
    }

    void next()
    {
        animation.add_step(step, Step_kind::next);
        step.events.clear();
    }

    void wait(const double seconds)
    {
        now += seconds;
        animation.set_time(now);
    }

    void hide(const Tile_coordinate position)
    {
        step.visible[static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(map.width()))] = false;
    }

    void add(const unit_id_t id, const int player, const Tile_coordinate location, const unit_t type = infantry_unit_type)
    {
        step.units.push_back(Unit_place{.id = id, .player = player, .type = type, .location = location});
    }

    [[nodiscard]] auto find(const unit_id_t id) -> std::vector<Unit_place>::iterator
    {
        return std::find_if(step.units.begin(), step.units.end(), [id](const Unit_place& unit) -> bool { return unit.id == id; });
    }

    void move(const unit_id_t id, const direction_t direction)
    {
        find(id)->location = map.neighbor(find(id)->location, direction);
    }

    void add_event(const Event_type type, const unit_id_t id, const Event_cause cause = Event_cause::combat)
    {
        const Unit_place unit = *find(id);
        step.events.push_back(Known_event{.type = type, .cause = cause, .player = unit.player, .unit = id, .unit_type = unit.type, .location = unit.location});
        if (type == Event_type::unit_destroyed) {
            step.units.erase(find(id));
        }
    }

    // Of unit_a, participant 0, on unit_b, participant 1
    void add_attack(const std::vector<Strike>& strikes)
    {
        const Unit_place a = *find(unit_a);
        const Unit_place b = *find(unit_b);
        step.events.push_back(
            Known_event{
                .type = Event_type::attack, .player = a.player, .other_player = b.player, .unit = a.id, .unit_type = a.type,
                .location     = a.location, .other_location = b.location,
                .participants = {
                    Battle_participant{.unit = a.id, .unit_type = a.type},
                    Battle_participant{.unit = b.id, .unit_type = b.type, .side = Battle_side_index::defender}
                },
                .strikes = strikes
            }
        );
    }

    [[nodiscard]] auto get_sprite(const unit_id_t id) -> std::optional<Unit_sprite>
    {
        animation.get_sprites(units, explosions);
        const std::vector<Unit_sprite>::const_iterator i = std::find_if(units.begin(), units.end(), [id](const Unit_sprite& unit) -> bool { return unit.unit == id; });
        return (i != units.end()) ? std::optional<Unit_sprite>{*i} : std::nullopt;
    }

    [[nodiscard]] auto get_explosions() -> const std::vector<Explosion_sprite>&
    {
        animation.get_sprites(units, explosions);
        return explosions;
    }

    // Until nothing runs
    [[nodiscard]] auto get_length() -> double
    {
        const double start = now;
        while (animation.is_running() && (now < start + 10.0)) {
            wait(0.002);
        }
        return now - start;
    }

    static constexpr unit_id_t   unit_a{1};
    static constexpr unit_id_t   unit_b{2};
    static constexpr unit_id_t   unit_c{3};
    Map                          map {make_map(20, 16, 3)};
    double                       now {100.0};
    View_step                    step;
    Map_animation                animation{get_shared_tiles()};
    std::vector<Unit_sprite>     units;
    std::vector<Explosion_sprite> explosions;
};

TEST_F(Map_animation_test, a_low_unit_keeps_its_image_and_a_disbanded_one_only_vanishes)
{
    add(unit_a, 0, {5, 5});
    find(unit_a)->mode = Unit_mode::low;
    jump();
    move(unit_a, direction_south);
    next();
    ASSERT_TRUE(get_sprite(unit_a).has_value());
    EXPECT_EQ(get_sprite(unit_a)->mode, Unit_mode::low);
    wait(1.0);
    add(unit_b, 1, {8, 5});
    next();
    add_event(Event_type::unit_destroyed, unit_b, Event_cause::disbanded);
    next();
    EXPECT_FALSE(animation.is_running());
    EXPECT_FALSE(get_sprite(unit_b).has_value());

    add_event(Event_type::unit_destroyed, unit_a, Event_cause::terrain); // an event tells no mode
    next();
    ASSERT_TRUE(get_sprite(unit_a).has_value());
    EXPECT_EQ(get_sprite(unit_a)->mode, Unit_mode::low);
}

TEST_F(Map_animation_test, a_move_slides_to_the_neighbor)
{
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        step.units.clear();
        add(unit_a, 1, Tile_coordinate{5, 5});
        jump();
        wait(2.0);
        EXPECT_FALSE(animation.is_running());
        move(unit_a, direction);
        next();
        EXPECT_TRUE(animation.is_sliding(unit_a));
        EXPECT_EQ(get_sprite(unit_a)->texel_offset, (glm::vec2{0.0f, 0.0f}));
        wait(Map_animation::other_slide_s / 2.0);
        const glm::vec2 way{Map_projection::get_tile_corner(Tile_coordinate{5, 5}.neighbor(direction)) - Map_projection::get_tile_corner(Tile_coordinate{5, 5})};
        EXPECT_EQ(get_sprite(unit_a)->position, (Tile_coordinate{5, 5}));
        EXPECT_NEAR(glm::distance(get_sprite(unit_a)->texel_offset, 0.5f * way), 0.0f, 1.0e-3f) << direction;
        EXPECT_LE(glm::length(way), 12.6f);
        wait((Map_animation::other_slide_s / 2.0) + 0.001);
        EXPECT_FALSE(animation.is_running());
        EXPECT_FALSE(get_sprite(unit_a).has_value());
    }
    const std::span<const Animation_moment> moments = animation.get_moments();
    ASSERT_EQ(moments.size(), 12u);
    EXPECT_EQ(moments[0].kind, Moment_kind::move_begin);
    EXPECT_EQ(moments[1].kind, Moment_kind::move_end);
    EXPECT_EQ(moments[1].position, (Tile_coordinate{5, 4}));
}

TEST_F(Map_animation_test, own_moves_are_faster)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    jump();
    wait(2.0);
    move(unit_a, direction_south);
    next();
    EXPECT_NEAR(get_length(), Map_animation::own_slide_s, 0.003);
}

TEST_F(Map_animation_test, short_way_over_the_edge_of_the_torus)
{
    add(unit_a, 1, Tile_coordinate{19, 0});
    add(unit_b, 1, Tile_coordinate{0, 15});
    jump();
    wait(2.0);
    move(unit_a, direction_north_east);
    move(unit_b, direction_south);
    EXPECT_EQ(find(unit_a)->location.x, 0);
    EXPECT_EQ(find(unit_b)->location.y, 0);
    next();
    wait(Map_animation::other_slide_s * 0.75);
    EXPECT_EQ(get_sprite(unit_a)->position, (Tile_coordinate{19, 0}));
    EXPECT_NEAR(glm::distance(get_sprite(unit_a)->texel_offset, 0.75f * glm::vec2{11.0f, -6.0f}), 0.0f, 1.0e-3f);
    EXPECT_NEAR(glm::distance(get_sprite(unit_b)->texel_offset, 0.75f * glm::vec2{0.0f, 12.0f}), 0.0f, 1.0e-3f);
}

TEST_F(Map_animation_test, into_and_out_of_sight)
{
    jump();
    wait(2.0);
    add(unit_a, 1, Tile_coordinate{5, 5}); // comes into sight
    next();
    EXPECT_FALSE(animation.is_running());
    wait(2.0);
    move(unit_a, direction_south);
    next();
    wait(0.1);
    step.units.clear(); // goes out of sight while it slides: to the last hex that was seen
    next();
    ASSERT_TRUE(get_sprite(unit_a).has_value());
    EXPECT_EQ(get_sprite(unit_a)->position, (Tile_coordinate{5, 5}));
    EXPECT_LE(get_length(), 0.2);
    EXPECT_FALSE(get_sprite(unit_a).has_value());
}

TEST_F(Map_animation_test, several_hexes_only_in_a_line_in_sight)
{
    const Tile_coordinate start {5, 5};
    const Tile_coordinate middle = map.neighbor(start,  direction_south_east);
    const Tile_coordinate end    = map.neighbor(middle, direction_south_east);
    add(unit_a, 1, start);
    jump();
    wait(2.0);
    find(unit_a)->location = end;
    next();
    wait(Map_animation::other_slide_s * 1.5);
    ASSERT_TRUE(get_sprite(unit_a).has_value());
    EXPECT_EQ(get_sprite(unit_a)->position, middle);
    wait(2.0);

    hide(middle);
    find(unit_a)->location = start;
    next();
    EXPECT_FALSE(animation.is_running()); // the way is not in sight
    wait(2.0);
    find(unit_a)->location = Tile_coordinate{6, 8};
    next();
    EXPECT_FALSE(animation.is_running()); // no line
}

TEST_F(Map_animation_test, what_is_no_move_does_not_slide)
{
    const unit_t city = get_tiles().get_city_unit_type(1);
    add(unit_a, 0, Tile_coordinate{5, 5});
    jump();
    wait(2.0);
    find(unit_a)->type = city;             // captured
    add(unit_b, 0, Tile_coordinate{6, 5}); // produced or unloaded
    next();
    EXPECT_FALSE(animation.is_running());
    wait(2.0);
    step.units.pop_back(); // loaded: its place goes
    next();
    EXPECT_FALSE(animation.is_running());
}

TEST_F(Map_animation_test, battle_explodes_one_after_another_and_the_dead_stay)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{5, 6});
    jump();
    wait(2.0);
    add_event(Event_type::unit_destroyed, unit_b);
    add_event(Event_type::unit_damaged,   unit_a);
    next();
    ASSERT_EQ(get_explosions().size(), 1u);
    EXPECT_EQ(get_explosions()[0].position, (Tile_coordinate{5, 6}));
    for (int frame = 0; frame < Map_animation::explosion_frame_count; ++frame) {
        wait((frame == 0) ? (Map_animation::explosion_s / 14.0) : (Map_animation::explosion_s / 7.0));
        ASSERT_EQ(get_explosions().size(), 1u);
        EXPECT_EQ(get_explosions()[0].frame, frame);
        EXPECT_TRUE(get_sprite(unit_b).has_value());
    }
    wait(Map_animation::explosion_s / 7.0);
    EXPECT_FALSE(get_sprite(unit_b).has_value());
    ASSERT_EQ(get_explosions().size(), 1u);
    EXPECT_EQ(get_explosions()[0].position, (Tile_coordinate{5, 5}));
    EXPECT_FALSE(get_sprite(unit_a).has_value()); // it lives: a tile
    wait(Map_animation::explosion_s);
    EXPECT_FALSE(animation.is_running());
    EXPECT_EQ(std::count_if(animation.get_moments().begin(), animation.get_moments().end(), [](const Animation_moment& moment) -> bool { return moment.kind == Moment_kind::explosion; }), 2);
}

TEST_F(Map_animation_test, each_strike_explodes_and_the_damage_is_not_shown_again)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{5, 6});
    for (const bool is_fatal : {false, true}) {
        jump();
        wait(2.0);
        animation.clear_moments();
        add_attack({{0, 1, 0}, {1, 0, 2}, {0, 1, 3}});
        add_event(is_fatal ? Event_type::unit_destroyed : Event_type::unit_damaged, unit_b);
        add_event(Event_type::unit_damaged, unit_a);
        next();
        const double      start = now;
        std::vector<bool> is_shown;
        while (animation.is_running()) {
            is_shown.push_back(get_sprite(unit_b).has_value());
            wait(0.01);
        }
        EXPECT_NEAR(now - start, 3.0 * Map_animation::explosion_s, 0.03);
        EXPECT_EQ(std::count(is_shown.begin(), is_shown.end(), is_fatal), static_cast<std::ptrdiff_t>(is_shown.size())); // until the last explosion
        std::vector<unit_id_t> exploded;
        for (const Animation_moment& moment : animation.get_moments()) {
            EXPECT_EQ(moment.kind, Moment_kind::explosion);
            exploded.push_back(moment.unit);
        }
        EXPECT_EQ(exploded, (std::vector<unit_id_t>{unit_b, unit_a, unit_b}));
    }
}

TEST_F(Map_animation_test, a_battle_without_damage_shows_its_strikes)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{5, 6});
    jump();
    wait(2.0);
    add_attack(std::vector<Strike>(12, Strike{.striker = 0, .target = 1, .damage = 0}));
    next();
    EXPECT_EQ(get_explosions().size(), 1u);
    EXPECT_NEAR(get_length(), Map_animation::longest_battle_s, 0.01);
    EXPECT_EQ(animation.get_moments().size(), 12u);
}

TEST_F(Map_animation_test, the_largest_battle_is_not_longer)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{5, 6});
    jump();
    wait(2.0);
    std::vector<Strike> strikes;
    for (int i = 0; i < max_strike_count; ++i) {
        strikes.push_back(Strike{.striker = i % 2, .target = 1 - (i % 2), .damage = 1});
    }
    add_attack(strikes);
    next();
    std::size_t  most  = 0;
    const double start = now;
    while (animation.is_running()) {
        EXPECT_TRUE(animation.is_exploding());
        most = std::max(most, get_explosions().size());
        wait(0.01);
    }
    EXPECT_NEAR(now - start, Map_animation::longest_battle_s, 0.02);
    EXPECT_LE(most, 2u * static_cast<std::size_t>(Map_animation::explosion_frame_count)); // those that look the same are drawn once
    EXPECT_EQ(animation.get_moments().size(), static_cast<std::size_t>(max_strike_count));
}

TEST_F(Map_animation_test, a_shot_from_out_of_sight_shows_only_the_target)
{
    add(unit_b, 0, Tile_coordinate{5, 6});
    jump();
    wait(2.0);
    step.events.push_back(
        Known_event{
            .type = Event_type::ranged_attack, .other_player = 0, .other_location = Tile_coordinate{5, 6},
            .participants = {Battle_participant{.unit = unit_b, .unit_type = infantry_unit_type, .side = Battle_side_index::defender}},
            .strikes      = {Strike{.target = 0, .damage = 1}}
        }
    );
    add_event(Event_type::unit_damaged, unit_b, Event_cause::ranged_attack);
    // And one where the player sees only who fires
    step.events.push_back(
        Known_event{
            .type = Event_type::ranged_attack, .player = 1, .unit = unit_c, .unit_type = 25, .location = Tile_coordinate{9, 9},
            .participants = {Battle_participant{.unit = unit_c, .unit_type = 25}}
        }
    );
    next();
    ASSERT_EQ(animation.get_moments().size(), 1u);
    EXPECT_EQ(animation.get_moments()[0].unit,     unit_b);
    EXPECT_EQ(animation.get_moments()[0].player,   0);
    EXPECT_EQ(animation.get_moments()[0].position, (Tile_coordinate{5, 6}));
    EXPECT_NEAR(get_length(), Map_animation::explosion_s, 0.003);
    EXPECT_EQ(animation.get_moments().size(), 1u);
}

// Rule R21: a shot that shows no strike explodes once in its hex, whatever the viewer learns of the terrain
TEST_F(Map_animation_test, a_shot_at_terrain_explodes_in_the_hex)
{
    const Known_event shot{
        .type = Event_type::ranged_attack, .player = 0, .unit = unit_a, .unit_type = 25, .location = Tile_coordinate{5, 5}, .other_location = Tile_coordinate{5, 9},
        .participants = {Battle_participant{.unit = unit_a, .unit_type = 25}}
    };
    const Known_event damage{.type = Event_type::terrain_damaged, .location = Tile_coordinate{5, 9}, .amount = 22};
    add(unit_a, 0, Tile_coordinate{5, 5}, 25);
    jump();
    for (const std::vector<Known_event>& events : {std::vector<Known_event>{shot}, std::vector<Known_event>{shot, damage}, std::vector<Known_event>{damage}}) {
        wait(1.0);
        animation.clear_moments();
        step.events = events;
        next();
        ASSERT_EQ(get_explosions().size(), 1u);
        EXPECT_EQ(get_explosions()[0].position, (Tile_coordinate{5, 9}));
        ASSERT_EQ(animation.get_moments().size(), 1u);
        EXPECT_EQ(animation.get_moments()[0].kind, Moment_kind::explosion);
        EXPECT_NEAR(get_length(), Map_animation::explosion_s, 0.003);
    }
}

TEST_F(Map_animation_test, terrain_damage_comes_after_the_slide)
{
    for (const Event_type type : {Event_type::unit_damaged, Event_type::unit_destroyed}) {
        step.units.clear();
        add(unit_a, 0, Tile_coordinate{5, 5});
        jump();
        wait(2.0);
        move(unit_a, direction_south);
        add_event(type, unit_a, Event_cause::terrain);
        next();
        wait(Map_animation::own_slide_s * 0.9);
        EXPECT_TRUE(animation.is_sliding(unit_a));
        EXPECT_TRUE(get_explosions().empty());
        wait(Map_animation::own_slide_s * 0.2);
        EXPECT_FALSE(animation.is_sliding(unit_a));
        ASSERT_EQ(get_explosions().size(), 1u);
        EXPECT_EQ(get_explosions()[0].position, (Tile_coordinate{5, 6}));
        EXPECT_EQ(get_sprite(unit_a).has_value(), type == Event_type::unit_destroyed);
        EXPECT_NEAR(get_length(), Map_animation::explosion_s, 0.03);
    }
}

TEST_F(Map_animation_test, cargo_and_resignation)
{
    for (unit_id_t id = 1; id <= 5; ++id) {
        add(id, 1, Tile_coordinate{static_cast<coordinate_t>(2 * id), 5});
    }
    jump();
    wait(2.0);
    for (unit_id_t id = 1; id <= 4; ++id) {
        add_event(Event_type::unit_destroyed, id, Event_cause::resigned);
    }
    add_event(Event_type::unit_destroyed, 5, Event_cause::carrier_destroyed); // its carrier explodes
    next();
    EXPECT_EQ(get_explosions().size(), 4u);
    EXPECT_NEAR(get_length(), Map_animation::explosion_s, 0.003);
}

TEST_F(Map_animation_test, units_under_a_city_are_not_drawn_over_it)
{
    add(unit_a, 1, Tile_coordinate{5, 5}, get_tiles().get_city_unit_type(1));
    add(unit_b, 1, Tile_coordinate{5, 5});
    jump();
    wait(2.0);
    add_event(Event_type::unit_destroyed, unit_b);
    add_event(Event_type::unit_destroyed, unit_a);
    next();
    EXPECT_FALSE(get_sprite(unit_b).has_value());
    EXPECT_TRUE(get_sprite(unit_a).has_value());
}

TEST_F(Map_animation_test, input_finishes_what_runs)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{9, 5});
    jump();
    wait(2.0);
    move(unit_a, direction_south);
    move(unit_b, direction_south);
    next();
    wait(0.01);
    animation.finish(unit_a);
    EXPECT_TRUE (animation.is_sliding(unit_a));
    EXPECT_FALSE(animation.is_sliding(unit_b));
    EXPECT_EQ(animation.get_moments().back().kind, Moment_kind::move_end);
    EXPECT_EQ(animation.get_moments().back().unit, unit_b);
    animation.finish();
    EXPECT_FALSE(animation.is_running());
}

TEST_F(Map_animation_test, quick_keypad_moves_do_not_lag)
{
    for (const double interval_s : {0.2, 0.1, 0.05}) {
        step.units.clear();
        add(unit_a, 0, Tile_coordinate{5, 2});
        jump();
        wait(2.0);
        glm::vec2 last{0.0f, 0.0f};
        for (int i = 0; i < 8; ++i) {
            animation.finish(unit_a);
            move(unit_a, direction_south);
            next();
            // It goes on from where it is, without a jump
            if (const std::optional<Unit_sprite> sprite = get_sprite(unit_a); sprite.has_value() && (i > 0)) {
                const glm::vec2 place = glm::vec2{Map_projection::get_tile_corner(sprite->position)} + sprite->texel_offset;
                EXPECT_LT(glm::distance(place, last), 1.0f) << interval_s << " " << i;
            }
            wait(interval_s);
            const std::optional<Unit_sprite> sprite = get_sprite(unit_a);
            last = sprite.has_value()
                ? (glm::vec2{Map_projection::get_tile_corner(sprite->position)} + sprite->texel_offset)
                : glm::vec2{Map_projection::get_tile_corner(find(unit_a)->location)};
        }
        EXPECT_LE(get_length(), 0.105) << interval_s;
    }
}

TEST_F(Map_animation_test, a_burst_of_one_unit_is_one_path)
{
    add(unit_a, 1, Tile_coordinate{5, 2});
    jump();
    wait(2.0);
    for (int i = 0; i < 8; ++i) { // a move-to: a step in each frame
        move(unit_a, direction_south);
        next();
        animation.get_sprites(units, explosions);
        EXPECT_EQ(units.size(), 1u);
        wait(1.0 / 60.0);
    }
    EXPECT_LE(get_length(), 8.0 * Map_animation::shortest_hop_s);
}

TEST_F(Map_animation_test, a_burst_of_many_units_overlaps_and_each_can_be_followed)
{
    for (unit_id_t id = 1; id <= 12; ++id) {
        add(id, 1, Tile_coordinate{static_cast<coordinate_t>(id), 5});
    }
    jump();
    wait(2.0);
    std::vector<double> begin(13, 0.0);
    for (unit_id_t id = 1; id <= 12; ++id) { // all in one frame
        move(id, direction_south);
        next();
    }
    std::size_t most = 0;
    const double start = now;
    while (animation.is_running()) {
        std::size_t running = 0;
        for (const Animation_moment& moment : animation.get_moments()) {
            if (moment.kind == Moment_kind::move_begin) {
                begin[static_cast<std::size_t>(moment.unit)] = now;
            } else {
                EXPECT_GE(now - begin[static_cast<std::size_t>(moment.unit)], Map_animation::shortest_s - 0.003);
            }
        }
        animation.clear_moments();
        for (unit_id_t id = 1; id <= 12; ++id) {
            running += ((begin[static_cast<std::size_t>(id)] > 0.0) && animation.is_sliding(id)) ? 1 : 0;
        }
        most = std::max(most, running);
        wait(0.002);
    }
    EXPECT_GT(most, 2u);
    EXPECT_LE(now - start, 0.35);
    EXPECT_TRUE(std::is_sorted(begin.begin() + 1, begin.end())); // in the order of the steps
}

TEST_F(Map_animation_test, a_steady_pace_keeps_up)
{
    for (const double interval_s : {1.0, 0.25, 1.0 / 16.0, 1.0 / 64.0}) {
        step.units.clear();
        for (unit_id_t id = 1; id <= 9; ++id) {
            add(id, 1, Tile_coordinate{static_cast<coordinate_t>(2 * id), 5});
        }
        jump();
        for (int i = 0; i < 90; ++i) {
            wait(interval_s);
            const unit_id_t id = static_cast<unit_id_t>(1 + (i % 9));
            if ((i % 7) == 6) {
                add_event(Event_type::unit_damaged, id);
                add_event(Event_type::unit_damaged, id);
            } else {
                move(id, direction_south);
            }
            next();
            EXPECT_TRUE(animation.is_running());
        }
        EXPECT_LE(get_length(), std::max(interval_s, 0.21) + 0.003) << interval_s;
    }
}

TEST_F(Map_animation_test, a_jump_shows_the_end_at_once)
{
    add(unit_a, 1, Tile_coordinate{5, 5});
    jump();
    wait(2.0);
    move(unit_a, direction_south);
    next();
    move(unit_a, direction_south);
    jump();
    EXPECT_FALSE(animation.is_running());
}

TEST_F(Map_animation_test, opacity_of_the_selected_unit)
{
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 0, Tile_coordinate{7, 5});
    jump();
    wait(0.4);
    animation.select(unit_a);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(0.6999);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(0.0751);
    EXPECT_NEAR(animation.get_selection_opacity(), 2.0f / 3.0f, 1.0e-4f);
    wait(0.075);
    EXPECT_NEAR(animation.get_selection_opacity(), 1.0f / 3.0f, 1.0e-4f);
    animation.select(unit_a); // the same one: it goes on
    EXPECT_NEAR(animation.get_selection_opacity(), 1.0f / 3.0f, 1.0e-4f);
    wait(0.15);
    EXPECT_NEAR(animation.get_selection_opacity(), 1.0f, 1.0e-4f);
    wait(0.85);
    EXPECT_NEAR(animation.get_selection_opacity(), 1.0f / 3.0f, 1.0e-4f);
    animation.select(unit_b);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);

    // Full while it slides, and it starts again at the end
    wait(0.8);
    move(unit_b, direction_south);
    next();
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(0.121);
    EXPECT_FALSE(animation.is_running());
    wait(0.69);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
}

TEST_F(Map_animation_test, options)
{
    animation.set_settings(View_settings{.animation = Animation_mode::off, .selection = Selection_style::blink});
    add(unit_a, 0, Tile_coordinate{5, 5});
    add(unit_b, 1, Tile_coordinate{5, 8});
    jump();
    animation.select(unit_a);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(0.39);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(0.02);
    EXPECT_EQ(animation.get_selection_opacity(), 0.0f);
    wait(0.27);
    EXPECT_EQ(animation.get_selection_opacity(), 1.0f);
    wait(1.0);
    move(unit_a, direction_south);
    add_event(Event_type::unit_destroyed, unit_b);
    next();
    EXPECT_FALSE(animation.is_running());
    EXPECT_FALSE(get_sprite(unit_b).has_value());
    ASSERT_EQ(animation.get_moments().size(), 1u); // the explosion is heard
    EXPECT_EQ(animation.get_moments().front().kind, Moment_kind::explosion);

    animation.set_settings(View_settings{});
    wait(1.0);
    move(unit_a, direction_south);
    next();
    EXPECT_TRUE(animation.is_running());
    animation.set_settings(View_settings{.animation = Animation_mode::off});
    EXPECT_FALSE(animation.is_running());
}

// A recorded game of random commands through Replay_control
class Replay_animation_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::vector<std::string>     names{"Ann", "Bob"};
        const std::vector<Recorded_player> players{{.name = "Ann", .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::bot}};
        const Map                          map        = make_random_game_map(Start::with_city);
        const Game_parameters              parameters = make_random_game_parameters(1, Start::with_city);
        Game_state                         state;
        std::vector<Game_event>            events;
        Random                             random{7};
        recording->header = make_recording_header(get_tiles(), map, parameters, players);
        ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
        for (int attempt = 0; (attempt < 20000) && (recording->commands.size() < 900) && (state.winner == no_player); ++attempt) {
            static_cast<void>(
                execute_and_record(
                    get_tiles(), state, state.current_player, Command_issuer::player,
                    make_random_command(state, Start::with_city, random), *recording, events
                )
            );
        }
        ASSERT_GT(recording->commands.size(), 400u);
        control.set_step_handler(
            [this](const View_step& step, const Step_kind kind) -> void {
                (kind == Step_kind::next) ? ++next_count : ++jump_count;
                animation.add_step(step, kind);
            }
        );
        control.open(get_shared_tiles(), recording, Replay_source::file);
        EXPECT_EQ(jump_count, 1);
        jump_count = 0;
    }

    void update(const double seconds)
    {
        now += seconds;
        animation.set_time(now);
        for (const Animation_moment& moment : animation.get_moments()) {
            slide_count     += (moment.kind == Moment_kind::move_end ) ? 1 : 0;
            explosion_count += (moment.kind == Moment_kind::explosion) ? 1 : 0;
        }
        animation.clear_moments();
        control.update(now);
    }

    std::shared_ptr<Game_recording> recording{std::make_shared<Game_recording>()};
    Replay_control                  control;
    Map_animation                   animation{get_shared_tiles()};
    double                          now            {50.0};
    int                             next_count     {0};
    int                             jump_count     {0};
    int                             slide_count    {0};
    int                             explosion_count{0};
};

TEST_F(Replay_animation_test, slides_and_explosions_at_every_speed)
{
    for (const int view_player : {no_player, 0}) {
        control.set_view_player(view_player);
        for (const Replay_speed speed : {Replay_speed::commands_1, Replay_speed::commands_4, Replay_speed::commands_16, Replay_speed::commands_64}) {
            control.go_to(0);
            next_count = jump_count = slide_count = explosion_count = 0;
            control.set_speed(speed);
            control.play();
            while (control.get_position() < 400) {
                update(1.0 / 60.0);
            }
            control.pause();
            const double stop = now;
            while (animation.is_running()) {
                update(0.002);
            }
            EXPECT_LE(now - stop, 1.2);
            EXPECT_EQ(next_count, static_cast<int>(control.get_position()));
            EXPECT_EQ(jump_count, 0);
            EXPECT_GT(slide_count, 20) << c_str(speed);
        }
    }
}

TEST_F(Replay_animation_test, as_they_come_shows_the_last_commands)
{
    update(1.0);
    control.set_speed(Replay_speed::unlimited);
    control.play();
    update(1.0 / 60.0);
    EXPECT_EQ(control.get_position(), recording->commands.size());
    EXPECT_EQ(next_count, 64);
    EXPECT_EQ(jump_count, 1); // to where these begin
    EXPECT_TRUE(animation.is_running());
    const double start = now;
    while (animation.is_running()) {
        update(0.01);
    }
    EXPECT_LE(now - start, 2.0);
    EXPECT_GT(slide_count, 5);
}

TEST_F(Replay_animation_test, only_steps_forward_are_animated)
{
    control.go_to(200);
    control.begin_scrub();
    control.scrub_to(230);
    control.scrub_to(210);
    control.end_scrub();
    control.step(Replay_unit::command, Search_direction::previous);
    control.step(Replay_unit::round,   Search_direction::previous);
    control.jump(Replay_marker::battle, Search_direction::next);
    control.go_live();
    control.pause();
    control.set_view_player(1);
    EXPECT_EQ(next_count, 0);
    EXPECT_FALSE(animation.is_running());
    control.set_view_player(no_player);
    control.go_to(100);

    for (int i = 0; (i < 100) && !animation.is_running(); ++i) {
        update(0.5);
        control.step(Replay_unit::command, Search_direction::next);
        EXPECT_EQ(next_count, i + 1);
    }
    EXPECT_TRUE(animation.is_running());
    update(5.0);
    const std::size_t before = control.get_position();
    next_count = 0;
    control.step(Replay_unit::turn, Search_direction::next);
    EXPECT_EQ(static_cast<std::size_t>(next_count), control.get_position() - before);
    EXPECT_TRUE(animation.is_running());
}

// A step over a long round or turn is one way of many commands, like a jump of the pace
TEST_F(Replay_animation_test, a_step_over_many_commands_shows_the_last_ones)
{
    const std::vector<std::string>     names{"Ann", "Bob"};
    const std::vector<Recorded_player> players{{.name = "Ann", .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::bot}};
    const Map                          map        = make_random_game_map(Start::with_city);
    const Game_parameters              parameters = make_random_game_parameters(1, Start::with_city);
    Game_state                         state;
    std::vector<Game_event>            events;
    std::shared_ptr<Game_recording>    long_round = std::make_shared<Game_recording>();
    long_round->header = make_recording_header(get_tiles(), map, parameters, players);
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    const std::vector<Unit>::const_iterator city = std::find_if(
        state.units.begin(), state.units.end(), [](const Unit& unit) -> bool { return (unit.player == 0) && is_city(get_tiles(), unit); }
    );
    ASSERT_NE(city, state.units.end());
    const unit_id_t city_id = city->id;
    for (int i = 0; i < 600; ++i) {
        const Game_command command = (i < 500) ? Game_command{Rename_city_command{.city = city_id, .name = std::to_string(i)}} : Game_command{End_round_command{}};
        ASSERT_EQ(execute_and_record(get_tiles(), state, state.current_player, Command_issuer::player, command, *long_round, events), Command_result::ok);
    }
    for (const Replay_source source : {Replay_source::file, Replay_source::live}) {
        control.open(get_shared_tiles(), long_round, source);
        next_count = jump_count = 0;
        control.step(Replay_unit::round, Search_direction::next);
        EXPECT_EQ(control.get_position(), 501u);
        EXPECT_EQ(next_count, 64);
        EXPECT_EQ(jump_count, 1); // to where these begin
    }
}

} // namespace hextiles::test
