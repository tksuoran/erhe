#include "windows/item_tree_state_store.hpp"

#include "editor_log.hpp"
#include "json_read.hpp"

#include "erhe_codegen/config_persistence.hpp"
#include "erhe_file/damaged_file.hpp"
#include "erhe_file/file.hpp"
#include "erhe_profile/profile.hpp"

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <system_error>

namespace editor {

namespace {

constexpr int c_item_tree_state_version = 1;

} // anonymous namespace

Item_tree_state_store::Item_tree_state_store(const Item_tree_state_file file_use, const std::filesystem::path& path)
    : m_path    {path}
    , m_file_use{file_use}
{
    if (m_file_use == Item_tree_state_file::none) {
        log_tree->info("{} is neither read nor written", m_path.generic_string());
        return;
    }
    load();
}

auto Item_tree_state_store::get_path() const -> const std::filesystem::path&
{
    return m_path;
}

// The file is written anew at once, else each start would report it again; a read-only run leaves it.
void Item_tree_state_store::report_damage(const std::string_view problem)
{
    const bool is_kept = erhe::file::report_damaged_file(m_path, problem, erhe::file::Damaged_file_copy::make);
    if (is_kept && (erhe::codegen::get_config_persistence() == erhe::codegen::Config_persistence::read_write)) {
        save();
    }
}

void Item_tree_state_store::load()
{
    ERHE_PROFILE_FUNCTION();

    std::error_code error_code;
    if (!std::filesystem::exists(m_path, error_code)) {
        return;
    }
    const std::optional<std::string> text = erhe::file::read("item tree state", m_path); // reports a failure
    if (!text.has_value()) {
        return;
    }
    const nlohmann::json root = parse_json(text.value());
    if (root.is_discarded() || !root.is_object()) {
        report_damage("it is not a JSON object; the trees start folded");
        return;
    }
    const nlohmann::json::const_iterator version = root.find("_version");
    if ((version == root.end()) || !version->is_number_integer()) {
        report_damage("it has no version; the trees start folded");
        return;
    }
    if (*version != c_item_tree_state_version) { // of another build of the editor, and no damage
        log_tree->info("{} has version {} and not {}: the trees start folded", m_path.generic_string(), version->dump(), c_item_tree_state_version);
        return;
    }
    const nlohmann::json::const_iterator trees = root.find("trees");
    if (trees == root.end()) {
        return;
    }
    if (!trees->is_object()) {
        report_damage("it has no table of trees; the trees start folded");
        return;
    }
    std::size_t row_count = 0;
    for (const auto& [scope, rows] : trees->items()) {
        if (!rows.is_object()) {
            continue;
        }
        Tree_state& tree_state = m_trees[scope];
        for (const auto& [key, value] : rows.items()) {
            if (value.is_boolean()) {
                tree_state[key] = value.get<bool>();
                ++row_count;
            }
        }
    }
    log_tree->info("Item tree state loaded from {} ({} trees, {} rows)", m_path.generic_string(), m_trees.size(), row_count);
}

void Item_tree_state_store::save() const
{
    ERHE_PROFILE_FUNCTION();

    nlohmann::json trees = nlohmann::json::object();
    for (const auto& [scope, tree_state] : m_trees) {
        nlohmann::json rows = nlohmann::json::object();
        for (const auto& [key, open] : tree_state) {
            rows[key] = open;
        }
        trees[scope] = std::move(rows);
    }
    const nlohmann::json root{
        {"_version", c_item_tree_state_version},
        {"trees",    std::move(trees)}
    };

    std::error_code error_code;
    if (m_path.has_parent_path()) {
        std::filesystem::create_directories(m_path.parent_path(), error_code);
    }
    if (!erhe::file::write_file_via_temp(m_path, root.dump(4) + '\n')) {
        log_tree->warn("Item tree state: {} was not saved", m_path.generic_string());
    }
}

auto Item_tree_state_store::get_open(const std::string_view scope, const std::string_view key) const -> std::optional<bool>
{
    const auto tree_i = m_trees.find(scope);
    if (tree_i == m_trees.end()) {
        return std::nullopt;
    }
    const auto row_i = tree_i->second.find(key);
    if (row_i == tree_i->second.end()) {
        return std::nullopt;
    }
    return row_i->second;
}

void Item_tree_state_store::set_open(const std::string_view scope, const std::string_view key, const bool open)
{
    auto tree_i = m_trees.find(scope);
    if (tree_i == m_trees.end()) {
        tree_i = m_trees.emplace(std::string{scope}, Tree_state{}).first;
    }
    Tree_state& tree_state = tree_i->second;
    const auto row_i = tree_state.find(key);
    if (row_i != tree_state.end()) {
        if (row_i->second == open) {
            return;
        }
        row_i->second = open;
    } else {
        tree_state.emplace(std::string{key}, open);
    }
    if (m_file_use == Item_tree_state_file::used) {
        save();
    }
}

} // namespace editor
