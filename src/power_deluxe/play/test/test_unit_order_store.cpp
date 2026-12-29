#include "game_fixture.hpp"

#include "unit_order_store.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace power_deluxe::test {

class Unit_order_store_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
        const long long time = std::chrono::steady_clock::now().time_since_epoch().count(); // two test runs at once do not meet
        directory = std::filesystem::path{testing::TempDir()} / ("power_deluxe_unit_orders_" + std::to_string(time));
        path      = directory / "state" / "unit_orders.json";
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory);
        Game_fixture::TearDown();
    }

    [[nodiscard]] auto save(const Unit_orders& orders) const -> std::vector<Saved_order>
    {
        std::vector<Saved_order> saved;
        orders.save(state, 0, saved);
        return saved;
    }

    std::filesystem::path directory;
    std::filesystem::path path;
};

TEST_F(Unit_order_store_test, orders_come_back_after_a_restart)
{
    const unit_id_t guard  = add(0, infantry_unit_type, {10, 10});
    const unit_id_t walker = add(0, infantry_unit_type, {12, 10});
    const unit_id_t idle   = add(0, infantry_unit_type, {14, 10});
    Unit_orders orders;
    orders.set_sentry(guard);
    orders.set_move_to(state, walker, {12, 14});
    orders.skip(infantry[0]);
    const std::vector<Saved_order> saved = save(orders);
    ASSERT_EQ(saved.size(), 3u);
    const uint64_t id = Unit_order_store{path}.save(Saved_game_orders{.players = 5, .turn = state.turn, .orders = saved});
    EXPECT_NE(id, 0u);

    const Unit_order_store         restarted{path};
    const Saved_game_orders* const found = restarted.find(5, state, 0);
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->id, id);
    EXPECT_EQ(found->orders, saved);
    EXPECT_EQ(restarted.find(6, state, 0), nullptr); // other players
    EXPECT_EQ(restarted.find(5, state, 1), nullptr); // not the own units

    Unit_orders back;
    back.restore(state, 0, found->orders, Skip_rule::restore);
    EXPECT_TRUE (back.is_on_sentry(guard));
    EXPECT_TRUE (back.is_skipped(infantry[0]));
    EXPECT_EQ   (back.get_move_to(walker), (Tile_coordinate{12, 14}));
    EXPECT_FALSE(back.is_skipped(idle) || back.is_on_sentry(idle));
    EXPECT_EQ   (save(back), saved);

    Unit_orders later;
    later.restore(state, 0, found->orders, Skip_rule::drop); // of another turn
    EXPECT_FALSE(later.is_skipped(infantry[0]));
    EXPECT_TRUE (later.is_on_sentry(guard));
}

TEST_F(Unit_order_store_test, only_orders_that_fit_come_back)
{
    const unit_id_t moved = add(0, infantry_unit_type, {10, 10});
    const unit_id_t gone  = add(0, infantry_unit_type, {12, 10});
    const unit_id_t same  = add(0, infantry_unit_type, {14, 10});
    Unit_orders orders;
    orders.set_sentry(moved);
    orders.set_sentry(gone);
    orders.set_move_to(state, same, {14, 14});
    std::vector<Saved_order> saved = save(orders);
    state.find_unit(moved)->location = Tile_coordinate{10, 11};
    state.find_unit(gone)->player    = 1;
    Unit_orders back;
    back.restore(state, 0, saved, Skip_rule::restore);
    EXPECT_FALSE(back.is_on_sentry(moved));
    EXPECT_FALSE(back.is_on_sentry(gone));
    EXPECT_TRUE (back.get_move_to(same).has_value());

    // An enemy that came while the player was away stops the unit, as one that comes during the game does
    add(1, infantry_unit_type, {14, 9});
    back.update(get_tiles(), state, 0);
    std::string reason;
    EXPECT_FALSE(back.take_step(get_tiles(), state, reason).has_value());
    EXPECT_NE(reason.find("an enemy is next to it"), std::string::npos) << reason;

    for (Saved_order& order : saved) {
        order.target = Tile_coordinate{4000, 4000};
    }
    Unit_orders off_map;
    off_map.restore(state, 0, saved, Skip_rule::restore);
    EXPECT_FALSE(off_map.get_move_to(same).has_value());
}

TEST_F(Unit_order_store_test, two_games_of_the_same_players_are_told_apart_by_their_units)
{
    const unit_id_t unit = add(0, infantry_unit_type, {10, 10});
    Unit_orders orders;
    orders.set_sentry(unit);
    std::vector<Saved_order> saved = save(orders);
    Unit_order_store store{path};
    const uint64_t first = store.save(Saved_game_orders{.players = 5, .turn = 1, .orders = saved});
    saved[0].location = Tile_coordinate{20, 12};
    const uint64_t second = store.save(Saved_game_orders{.players = 5, .turn = 9, .orders = saved});
    ASSERT_NE(store.find(5, state, 0), nullptr);
    EXPECT_EQ(store.find(5, state, 0)->id, first);
    state.find_unit(unit)->location = Tile_coordinate{20, 12};
    EXPECT_EQ(store.find(5, state, 0)->id, second);
    EXPECT_EQ(store.save(Saved_game_orders{.id = second, .players = 5}), second); // no orders are left
    EXPECT_EQ(store.find(5, state, 0), nullptr);

    for (std::size_t i = 0; i < Unit_order_store::max_game_count; ++i) {
        static_cast<void>(store.save(Saved_game_orders{.players = 6, .orders = saved}));
    }
    state.find_unit(unit)->location = Tile_coordinate{10, 10};
    EXPECT_EQ(store.find(5, state, 0), nullptr); // the oldest one is removed
}

TEST_F(Unit_order_store_test, a_bad_file_has_no_orders)
{
    std::filesystem::create_directories(path.parent_path());
    for (const std::string text : {
        "", "{", "[]", "{\"games\":1}", "{\"games\":[1,{}]}", "{\"games\":[{\"id\":1,\"players\":5,\"turn\":-1,\"orders\":[]}]}",
        "{\"games\":[{\"id\":1,\"players\":5,\"turn\":1,\"orders\":[1]}]}",
        "{\"games\":[{\"id\":1,\"players\":5,\"turn\":1,\"orders\":[{\"unit\":1,\"type\":1,\"at\":[1,\"a\"]}]}]}"
    }) {
        std::ofstream{path} << text;
        EXPECT_EQ(Unit_order_store{path}.find(5, state, 0), nullptr) << text;
    }
}

} // namespace power_deluxe::test
