#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace editor {

enum class Item_tree_state_file : unsigned int {
    none = 0, // the state lives for the session only
    used
};

// Persistent open / closed state of item tree rows, in state/item_trees.json
// (doc/editor/windows.md "Row open state"). Main thread only. An AI-driven run
// has Item_tree_state_file::none: it neither reads nor writes the file.
class Item_tree_state_store
{
public:
    explicit Item_tree_state_store(Item_tree_state_file file_use, const std::filesystem::path& path = "state/item_trees.json");

    [[nodiscard]] auto get_open(std::string_view scope, std::string_view key) const -> std::optional<bool>;
    // Writes the file when the stored value changes.
    void set_open(std::string_view scope, std::string_view key, bool open);

    [[nodiscard]] auto get_path() const -> const std::filesystem::path&;

private:
    void load();
    void report_damage(std::string_view problem);
    void save() const;

    using Tree_state = std::map<std::string, bool, std::less<>>;

    std::filesystem::path                          m_path;
    Item_tree_state_file                           m_file_use;
    std::map<std::string, Tree_state, std::less<>> m_trees;
};

} // namespace editor
