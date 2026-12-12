#pragma once

#include "erhe_asset_store/key.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_set>
#include <vector>

namespace erhe::asset_store { class Asset_store; }

namespace editor {

using Item_key_set = std::unordered_set<erhe::asset_store::Key, erhe::asset_store::Key_hash>;

// The cache database of the prepared runs (doc/editor/prepared_assets.md "Cache database"). Thread-safe.
class Derived_data_cache
{
public:
    explicit Derived_data_cache(const std::filesystem::path& path);
    ~Derived_data_cache() noexcept;
    Derived_data_cache(const Derived_data_cache&) = delete;
    auto operator=(const Derived_data_cache&) -> Derived_data_cache& = delete;

    [[nodiscard]] auto get_path() const -> const std::filesystem::path&;
    // Opened on first use; null when no file can be written there (logged once).
    [[nodiscard]] auto get_store() -> std::shared_ptr<erhe::asset_store::Asset_store>;
    // After a failed write, off the main thread: a damaged file is recreated empty by the next get_store().
    void check_after_failed_write(const std::shared_ptr<erhe::asset_store::Asset_store>& store);

private:
    const std::filesystem::path                     m_path;
    std::mutex                                      m_mutex;
    std::shared_ptr<erhe::asset_store::Asset_store> m_store;
    bool                                            m_open_failed{false};
    bool                                            m_damaged    {false};
};

class Cache_item
{
public:
    erhe::asset_store::Key key;
    std::uint64_t          byte_count{0};
    std::int64_t           last_use_ms{0};
};

// The items to remove so that the rest fits limit_bytes: the least recently used first, none of in_use. Sorts items.
[[nodiscard]] auto select_cache_drops(std::vector<Cache_item>& items, const Item_key_set& in_use, std::uint64_t limit_bytes) -> std::vector<erhe::asset_store::Key>;

// Records the use of in_use at now_ms, then applies the limit; false when the store took no write.
auto update_cache(erhe::asset_store::Asset_store& store, const Item_key_set& in_use, std::uint64_t limit_bytes, std::int64_t now_ms) -> bool;

} // namespace editor
