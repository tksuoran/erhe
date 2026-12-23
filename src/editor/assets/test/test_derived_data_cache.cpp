#include "assets/derived_data_cache.hpp"

#include "erhe_asset_store/asset_store.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using editor::Cache_item;
using editor::Derived_data_cache;
using editor::Item_key_set;
using erhe::asset_store::Asset_store;
using erhe::asset_store::Item_data;
using erhe::asset_store::Item_kind;
using erhe::asset_store::Key;

namespace {

[[nodiscard]] auto make_key(const std::uint8_t value) -> Key
{
    Key key{};
    key.bytes[0] = value;
    return key;
}

// A directory of the running test, removed at its end.
class Derived_data_cache_test : public testing::Test
{
protected:
    void SetUp() override
    {
        directory = std::filesystem::temp_directory_path() / (std::string{"erhe_derived_data_cache_"} + testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::remove_all(directory);
    }
    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(directory, error_code);
    }
    void put(Asset_store& store, const std::uint8_t value, const std::size_t size) const
    {
        const std::vector<std::byte> payload(size, std::byte{value});
        ASSERT_TRUE(store.put(Item_data{.key = make_key(value), .kind = Item_kind::graph_bake, .meta = "{}", .payload = payload}));
    }

    std::filesystem::path directory;
};

} // anonymous namespace

TEST(Select_cache_drops, oldest_first_until_the_rest_fits)
{
    std::vector<Cache_item> items{{make_key(1), 100, 30}, {make_key(2), 100, 10}, {make_key(3), 100, 20}};
    EXPECT_TRUE(editor::select_cache_drops(items, {}, 300).empty());
    EXPECT_EQ(editor::select_cache_drops(items, {}, 299), (std::vector<Key>{make_key(2)}));
    EXPECT_EQ(editor::select_cache_drops(items, {}, 100), (std::vector<Key>{make_key(2), make_key(3)}));
    EXPECT_EQ(editor::select_cache_drops(items, {}, 0).size(), 3u);
}

TEST(Select_cache_drops, items_in_use_stay_over_the_limit)
{
    std::vector<Cache_item> items{{make_key(1), 100, 10}, {make_key(2), 100, 20}, {make_key(3), 100, 30}};
    EXPECT_EQ(editor::select_cache_drops(items, {make_key(1)}, 200), (std::vector<Key>{make_key(2)}));
    EXPECT_EQ(editor::select_cache_drops(items, {make_key(1), make_key(2)}, 0), (std::vector<Key>{make_key(3)}));
}

TEST_F(Derived_data_cache_test, an_update_records_the_use_and_applies_the_limit)
{
    Derived_data_cache cache{directory / "cache.erhe_cache"};
    const std::shared_ptr<Asset_store> store = cache.get_store();
    ASSERT_TRUE(store);
    for (const std::uint8_t value : std::initializer_list<std::uint8_t>{1, 2, 3}) {
        put(*store, value, 1000);
    }
    EXPECT_TRUE(editor::update_cache(*store, {make_key(1)}, 3000, 50));
    EXPECT_TRUE(editor::update_cache(*store, {make_key(2), make_key(9)}, 3000, 60)); // 9 is not stored
    EXPECT_EQ(store->get_item_count(), 3u);
    EXPECT_EQ(store->get_info(make_key(2))->info, "60");
    // 3 has no recorded use, then 1.
    EXPECT_TRUE(editor::update_cache(*store, {}, 1000, 70));
    EXPECT_FALSE(store->contains(make_key(1)));
    EXPECT_TRUE (store->contains(make_key(2)));
    EXPECT_FALSE(store->contains(make_key(3)));
}

TEST_F(Derived_data_cache_test, a_file_that_is_no_container_is_recreated)
{
    std::filesystem::create_directories(directory);
    const std::filesystem::path path = directory / "cache.erhe_cache";
    std::ofstream{path, std::ios::binary} << std::string(100000, 'x');
    Derived_data_cache cache{path};
    const std::shared_ptr<Asset_store> store = cache.get_store();
    ASSERT_TRUE(store);
    EXPECT_EQ(store->get_item_count(), 0u);
}

TEST_F(Derived_data_cache_test, a_damaged_file_is_recreated_after_a_failed_write)
{
    const std::filesystem::path path = directory / "cache.erhe_cache";
    {
        Derived_data_cache cache{path};
        const std::shared_ptr<Asset_store> store = cache.get_store();
        ASSERT_TRUE(store);
        put(*store, 1, 1000000);
        cache.check_after_failed_write(store);
        EXPECT_EQ(cache.get_store(), store); // an intact file stays
    }
    {
        // Every page after the first two, so the b-trees of the tables are gone.
        std::fstream file{path, std::ios::binary | std::ios::in | std::ios::out};
        const std::uintmax_t size = std::filesystem::file_size(path);
        file.seekp(2 * 65536);
        const std::string garbage(static_cast<std::size_t>(size) - (2 * 65536), '\x5a');
        file.write(garbage.data(), static_cast<std::streamsize>(garbage.size()));
    }
    Derived_data_cache cache{path};
    std::shared_ptr<Asset_store> store = cache.get_store();
    ASSERT_TRUE(store);
    cache.check_after_failed_write(store);
    store = cache.get_store();
    ASSERT_TRUE(store);
    EXPECT_TRUE(store->is_intact());
    put(*store, 2, 1000);
    EXPECT_TRUE(store->contains(make_key(2)));
}

TEST_F(Derived_data_cache_test, a_path_that_cannot_be_written_gives_no_store)
{
    std::filesystem::create_directories(directory);
    std::ofstream{directory / "file"} << "a file where the directory should be";
    Derived_data_cache cache{directory / "file" / "cache.erhe_cache"};
    EXPECT_FALSE(cache.get_store());
    EXPECT_FALSE(cache.get_store());
}
