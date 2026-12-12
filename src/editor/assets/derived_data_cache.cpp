#include "assets/derived_data_cache.hpp"

#include "editor_log.hpp"

#include "erhe_asset_store/asset_store.hpp"
#include "erhe_file/file.hpp"

#include <algorithm>
#include <charconv>
#include <string>
#include <system_error>
#include <utility>

namespace editor {

using erhe::asset_store::Asset_store;
using erhe::asset_store::Item_info;
using erhe::asset_store::Key;

namespace {

// Free pages are reused by later writes; only more of them than this are worth rewriting the file for.
constexpr std::uint64_t c_min_vacuum_bytes = std::uint64_t{64} * 1024 * 1024;

// Item_info::info of a cached item is the time of its last use, in ms since the epoch.
[[nodiscard]] auto parse_last_use(const std::string& info) -> std::int64_t
{
    std::int64_t value = 0;
    static_cast<void>(std::from_chars(info.data(), info.data() + info.size(), value));
    return value; // 0, the oldest, when there is none
}

void remove_cache_files(const std::filesystem::path& path)
{
    std::error_code error_code;
    for (const char* suffix : {"", "-wal", "-shm"}) {
        std::filesystem::path file = path;
        file += suffix;
        std::filesystem::remove(file, error_code);
    }
}

} // anonymous namespace

Derived_data_cache::Derived_data_cache(const std::filesystem::path& path)
    : m_path{path}
{
}

Derived_data_cache::~Derived_data_cache() noexcept = default;

auto Derived_data_cache::get_path() const -> const std::filesystem::path&
{
    return m_path;
}

auto Derived_data_cache::get_store() -> std::shared_ptr<Asset_store>
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (m_damaged) {
        log_export->warn("Cache database '{}' is damaged - recreating it empty", erhe::file::to_string(m_path));
        m_damaged = false;
        m_store.reset();
        remove_cache_files(m_path);
    }
    if (m_store || m_open_failed) {
        return m_store;
    }
    static_cast<void>(erhe::file::ensure_directory_exists(m_path.parent_path()));
    m_store = Asset_store::open(m_path, erhe::asset_store::Open_mode::editor_read_write);
    if (m_store && !m_store->get_item_headers().has_value()) {
        log_export->warn("Cache database '{}' cannot be listed - recreating it empty", erhe::file::to_string(m_path));
        m_store.reset();
        remove_cache_files(m_path);
        m_store = Asset_store::open(m_path, erhe::asset_store::Open_mode::editor_read_write);
    }
    if (m_store) {
        log_export->info("Cache database '{}' opened", erhe::file::to_string(m_path));
    } else {
        m_open_failed = true;
        log_export->warn("Cache database '{}' cannot be written - prepared runs compute their data at every start", erhe::file::to_string(m_path));
    }
    return m_store;
}

void Derived_data_cache::check_after_failed_write(const std::shared_ptr<Asset_store>& store)
{
    if (store->is_intact()) {
        return; // a full disk, or another process held the writer turn
    }
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (m_store == store) {
        m_damaged = true;
    }
}

auto select_cache_drops(std::vector<Cache_item>& items, const Item_key_set& in_use, const std::uint64_t limit_bytes) -> std::vector<Key>
{
    std::uint64_t byte_count = 0;
    for (const Cache_item& item : items) {
        byte_count += item.byte_count;
    }
    std::sort(
        items.begin(), items.end(),
        [](const Cache_item& lhs, const Cache_item& rhs) -> bool {
            return (lhs.last_use_ms != rhs.last_use_ms) ? (lhs.last_use_ms < rhs.last_use_ms) : (lhs.key < rhs.key);
        }
    );
    std::vector<Key> drops;
    for (const Cache_item& item : items) {
        if (byte_count <= limit_bytes) {
            break;
        }
        if (!in_use.contains(item.key)) {
            drops.push_back(item.key);
            byte_count -= item.byte_count;
        }
    }
    return drops;
}

auto update_cache(Asset_store& store, const Item_key_set& in_use, const std::uint64_t limit_bytes, const std::int64_t now_ms) -> bool
{
    std::size_t drop_count = 0;
    {
        erhe::asset_store::Write_transaction transaction{store};
        if (!transaction.is_active()) {
            return false;
        }
        const std::string now = std::to_string(now_ms);
        for (const Key& key : in_use) {
            static_cast<void>(transaction.set_info(key, now)); // false for an item that was not stored
        }
        std::vector<Cache_item> items;
        const bool listed = store.for_each_item([&items](const Item_info& info) {
            items.push_back(Cache_item{.key = info.key, .byte_count = info.payload_size, .last_use_ms = parse_last_use(info.info)});
        });
        if (!listed) {
            return false;
        }
        const std::vector<Key> drops = select_cache_drops(items, in_use, limit_bytes);
        for (const Key& key : drops) {
            static_cast<void>(transaction.remove(key));
        }
        if (!transaction.commit()) {
            return false;
        }
        drop_count = drops.size();
    }
    if (drop_count == 0) {
        return true;
    }
    std::uint64_t held_bytes = 0;
    for (const Item_info& info : store.get_item_headers().value_or(std::vector<Item_info>{})) {
        held_bytes += info.payload_size;
    }
    log_export->info(
        "Cache database '{}': {} least recently used item(s) dropped, {} bytes held, limit {}",
        erhe::file::to_string(store.get_path()), drop_count, held_bytes, limit_bytes
    );
    const std::uint64_t file_bytes = store.get_database_size().value_or(0);
    if (file_bytes > held_bytes + std::max(limit_bytes / 4, c_min_vacuum_bytes)) {
        static_cast<void>(store.vacuum());
    }
    return true;
}

} // namespace editor
