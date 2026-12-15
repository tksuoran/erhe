#pragma once

#include "windows/property_row_id.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class Property_group_states;

enum class Editor_state : unsigned int
{
    clean           = 0,
    dirty_editing   = 1,
    dirty_completed = 2
};

class Property_editor
{
public:
    void reset              ();
    // Every entry carries a Property_row_key; its ImGui id is made of the keys
    // of its enclosing groups and its own (doc/editor/properties_window.md "Row ids").
    void push_group         (Property_row_key key, std::string&& label, ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_None, float indent = 0.0f, bool* open_state = nullptr);
    // A property group shared by every Properties window: its header reads
    // and writes the persisted fold state in `states` (closed until the
    // user opens it), and dragging the header onto another such header
    // reorders the groups in `states` (a yellow line shows the drop slot).
    void push_group         (Property_row_key key, std::string&& label, float indent, Property_group_states& states);
    void pop_group          ();
    // The indent the window gives the rows of a group below the group header.
    [[nodiscard]] auto get_group_indent() const -> float { return m_indent; }
    // label_text_color tints the label text (IM_COL32); a row of a
    // registered property (Dependency_property_rows) is tinted so the
    // rows still hand-written for an item are told apart at a glance.
    void add_entry          (Property_row_key key, std::string&& label, std::function<void()> editor, std::string&& tooltip = {}, std::optional<uint32_t> label_text_color = {});
    // Axis-style label: a small button in label_background_color.
    void add_entry          (Property_row_key key, std::string&& label, uint32_t label_text_color, uint32_t label_background_color, std::function<void()> editor);
    // Extra tooltip text for the entry just added, produced only while that
    // row is hovered: the composition origin of a property value
    // (doc/erhe/usd_compatibility_design.md X5) costs an ancestor walk and a few
    // strings, which no frame should pay for every row.
    void set_entry_tooltip_extra(std::function<std::string()> provider);
    // A diamond before the label of the entry just added (a row's key mark, doc/editor/properties_window.md "Keying").
    enum class Label_mark : unsigned int {
        none = 0,
        hollow,
        filled
    };
    void set_entry_label_mark   (Label_mark mark);
    // Opt in to the text search filter row drawn at the top of show_entries().
    // Only windows that ask for it get the row; the filter text is owned by
    // this Property_editor, so it survives across frames.
    void enable_filter      ();
    void show_entries       (const char* label = "##", ImVec2 cell_padding = ImVec2{0.0f, 0.0f});
    void use_state          (Editor_state* state);
    void set_dirty_editing  ();
    void set_dirty_completed();

protected:
    class Entry
    {
    public:
        bool                    push_group{false};
        bool                    pop_group{false};
        Property_row_key        key{};
        std::string             label{};
        std::string             tooltip{};
        std::function<std::string()> tooltip_extra{};
        std::function<void()>   editor{};
        ImGuiTreeNodeFlags      flags{ImGuiTreeNodeFlags_None};
        float                   indent{0.0f};
        std::optional<uint32_t> label_text_color{};
        std::optional<uint32_t> label_background_color{};
        Label_mark              label_mark{Label_mark::none};
        bool*                   open_state{nullptr};
        Property_group_states*  group_states{nullptr}; // set for a shared property group header
    };

    // Fills m_entry_visible for the current m_entries: an entry is visible
    // when its own label matches the filter, when an enclosing group's label
    // matches (the whole subtree of a matching group is shown), or - for a
    // group - when any of its descendants matches, so every ancestor of a
    // match is shown.
    void update_entry_visibility();
    void show_filter_row        ();
    void property_group_drag_drop(const Entry& entry);

    class Filter_group
    {
    public:
        std::size_t index;
        bool        inside_match;
    };

    float                    m_indent{10.0f};
    Editor_state*            m_state {nullptr};
    std::vector<Entry>       m_entries;
    std::string              m_tooltip_scratch; // built while a row with a tooltip_extra is hovered
    bool                     m_filter_enabled{false};
    ImGuiTextFilter          m_filter{};        // same search syntax as the Operations window filter
    std::vector<uint8_t>      m_entry_visible;  // scratch, one per entry; capacity kept
    std::vector<Filter_group> m_filter_stack;   // scratch; capacity kept

    struct Stack_entry
    {
        bool subtree_open;
        float indent_amount;
        uint64_t scope; // of the group's entries: the keys of the enclosing groups and its own, combined
    };

    std::vector<Stack_entry> m_stack;
    class Shown_id
    {
    public:
        ImGuiID     id;
        std::size_t entry_index;
    };
    // Logs the entries of m_shown_ids that share an id; sorts m_shown_ids.
    void report_duplicate_ids();

    std::vector<Shown_id>    m_shown_ids;            // the ids of one show_entries(); capacity kept
    uint64_t                 m_checked_signature{0}; // of the id set last checked for duplicates
};

}
