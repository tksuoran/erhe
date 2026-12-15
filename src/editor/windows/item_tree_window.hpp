#pragma once

#include "app_message.hpp"
#include "scene/hover_placement.hpp"

#include "erhe_message_bus/message_bus.hpp"

#include "operations/compound_operation.hpp"
#include "operations/live_edit.hpp"

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_item/item.hpp"
#include "erhe_profile/profile.hpp"

#include <imgui/imgui.h>

#include <glm/glm.hpp>

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace erhe {
    class Hierarchy;
}
namespace erhe::imgui {
    class Imgui_windows;
}
namespace erhe::primitive { class Material; }
namespace erhe::scene { class Light; class Xformable; using Node = Xformable; }

namespace editor {

class App_scenes;
class App_settings;
class Brush;
class Icon_set;
class Item_tree_drop_row;
class Operation;
class Operation_stack;
class Scene_root;
class Selection_tool;

enum class Placement : unsigned int {
    Before_anchor = 0, // Place node before anchor
    After_anchor,      // Place node after anchor
    Last               // Place node as last child of parent, ignore anchor
};

enum class Selection_usage : unsigned int {
    Selection_ignored = 0,
    Selection_used
};

// Where a context menu of an Item_tree is shown: on a row of the tree, or in a viewport (doc/editor/windows.md).
enum class Context_menu_site : unsigned int {
    tree = 0,
    viewport
};

class Item_tree
{
public:
    Item_tree(App_context& context);
    virtual ~Item_tree() noexcept;

    // Every live Item_tree, in construction order. There is no other registry:
    // instances are owned by four unrelated places (Scene_root, Tools,
    // Asset_browser, Editor), so this is what lets the MCP reference query and
    // its test hook reach them (doc/editor/import_undo_reference_clearing.md).
    [[nodiscard]] static auto get_instances() -> const std::vector<Item_tree*>&;

    // Identifies this tree in the reference query / test hook. Defaults to the
    // window title for Item_tree_window; bare trees get a caller-set label.
    void set_tree_label(std::string_view label);
    [[nodiscard]] auto get_tree_label() const -> const std::string&;

    // Names the tree in the persistent row open state (doc/editor/windows.md
    // "Row open state"). Empty: the scene's source file or name for a scene
    // hierarchy, else the tree label.
    void set_open_state_scope(std::string_view scope);

    // Cached references this tree holds across frames, for the MCP query.
    // m_hovered_item / m_popup_item are reset only by the render path, so a
    // tree that stops rendering keeps whatever it last hovered alive.
    [[nodiscard]] auto get_popup_item      () const -> const std::shared_ptr<erhe::Item_base>&;
    [[nodiscard]] auto get_drag_payload_item() const -> const std::shared_ptr<erhe::Item_base>&;
    // ImGui has no drag-end notification: every place a tree may stop drawing releases the pin.
    void release_ended_drag_payload();
    [[nodiscard]] auto get_cached_row_count() const -> std::size_t;

    // Test hook: drives the hover / popup pin that only ImGui interaction
    // sets, so its release can be verified headless.
    void debug_set_hovered_item(const std::shared_ptr<erhe::Item_base>& item);

    // Callback to render custom context menu items before the generic
    // Cut/Copy/Paste/Duplicate/Delete section.  Set `close` to true
    // when an item is selected to close the popup.
    using Context_menu_callback = std::function<void(
        const std::shared_ptr<erhe::Item_base>& item,
        std::vector<std::function<void()>>&     deferred_operations,
        bool&                                   close
    )>;

    void set_root                       (const std::shared_ptr<erhe::Hierarchy>& root);
    [[nodiscard]] auto get_root         () const -> const std::shared_ptr<erhe::Hierarchy>&;
    // Optional item flattened before the root, at indent 0 (a sibling of the
    // root's rows). Used by the scene hierarchy window to show a selectable
    // Scene item with the Content Library nested under it (issue #240); left
    // null by other windows, which are then unaffected.
    void set_header_item                (const std::shared_ptr<erhe::Item_base>& item);
    void set_item_filter                (const erhe::Item_filter& filter);
    void clear_cached_rows              ();
    void set_item_callback              (std::function<bool(const std::shared_ptr<erhe::Item_base>&)> fun);
    void set_hover_callback             (std::function<void()> fun);
    // Whether a callback's entries change a scene or an asset: those are drawn disabled while a scene plays.
    enum class Context_menu_effect : unsigned int {
        edits = 0,
        reads
    };
    void add_item_context_menu_callback (Context_menu_callback fun, Context_menu_effect effect = Context_menu_effect::edits);
    // Entries of the empty-area context menu; the callbacks get the root as item.
    void add_root_context_menu_callback (Context_menu_callback fun, Context_menu_effect effect = Context_menu_effect::edits);

    // The entries of a row's / the empty area's context menu, submitted into the popup the caller has begun.
    // placement is the point a viewport menu was opened at; Create and Paste place the item there.
    void item_context_menu_entries(
        const std::shared_ptr<erhe::Item_base>& item,
        Context_menu_site                       site,
        const std::optional<Hover_placement>&   placement,
        bool&                                   close
    );
    void root_context_menu_entries(const std::optional<Hover_placement>& placement, bool& close);
    // Valid while the entries are submitted; empty for a menu of the tree itself.
    [[nodiscard]] auto get_context_menu_placement() const -> const std::optional<Hover_placement>&;
    // Hands the operations the entries deferred to Imgui_windows::queue().
    void queue_context_menu_operations();

    auto drag_and_drop_target(const std::shared_ptr<erhe::Item_base>& node) -> bool;

    // The next time the tree is drawn, opens every collapsed ancestor of the
    // items, then scrolls scroll_to's row into view (Fly_camera.frame, F key).
    // An item this tree does not show (filtered out) gets no row and leaves
    // the scroll as is.
    void request_reveal(
        std::span<const std::shared_ptr<erhe::Item_base>> items,
        const std::shared_ptr<erhe::Item_base>&           scroll_to
    );

    void imgui_tree(float ui_scale);

    ERHE_PROFILE_MUTEX(std::mutex, item_tree_mutex);

    [[nodiscard]] auto get_hovered_item() const -> const std::shared_ptr<erhe::Item_base>&;

protected:
    App_context& m_context;

private:
    // Content removed without a scene closing (undo of a glTF import): the
    // row cache and the hover / popup pins hold shared_ptrs to items and
    // brushes, so they must let go or the "removed" content stays alive.
    void on_items_removed(const Removed_items& removed);

    void set_item_selection_terminator(const std::shared_ptr<erhe::Item_base>& item);
    void set_item_selection           (const std::shared_ptr<erhe::Item_base>& item, bool selected);
    void clear_selection              ();
    void collect_items_recursive      (const std::shared_ptr<erhe::Item_base>& item, std::vector<std::shared_ptr<erhe::Item_base>>& out_items);
    void select_all                   ();
    void move_selection               (const std::shared_ptr<erhe::Item_base>& target, erhe::Item_base* payload_item, Placement placement);
    void attach_selection_to          (const std::shared_ptr<erhe::Item_base>& target_node, erhe::Item_base* payload_item);
    void root_popup_menu              ();
    void item_popup_menu              (const std::shared_ptr<erhe::Item_base>& item);

    // Inline rename (F2 / context menu Rename). With several items selected
    // the one added to the selection last is renamed; only a row visible in
    // this tree can be renamed, since the edit field replaces its label.
    [[nodiscard]] auto get_rename_target() const -> std::shared_ptr<erhe::Item_base>;
    [[nodiscard]] auto find_row_index   (const erhe::Item_base* item) const -> std::optional<std::size_t>;
    void begin_rename    (const std::shared_ptr<erhe::Item_base>& item);
    void end_rename      ();
    auto try_commit_rename() -> bool;

    // A resolved icon glyph ready to draw: no type queries or measurement at render time
    class Row_icon
    {
    public:
        ImFont*          font      {nullptr};
        const char*      code      {nullptr}; // nullptr = no icon
        glm::vec4        color     {1.0f, 1.0f, 1.0f, 1.0f};
        const erhe::scene::Light* live_color_light{nullptr}; // overrides color at draw time with the light color property
        const erhe::primitive::Material* live_color_material{nullptr}; // overrides color with the material base color property
        float            x_offset  {0.0f};    // from the right-icons block start
    };

    // One entry per currently visible tree row, fully resolved and laid out so
    // that rendering needs no casts, no icon resolution and no text
    // measurement. Rendering submits only the on-screen range through
    // ImGuiListClipper. Cached across frames; rebuilt when the item mutation
    // serial moves or when this tree's own inputs (open/close state, filters,
    // root, fonts, layout) change.
    class Flat_row
    {
    public:
        static constexpr std::size_t max_right_icon_count = 6;

        std::shared_ptr<erhe::Item_base>           item;
        std::shared_ptr<Brush>                     brush;              // brush thumbnail rows (content library)
        erhe::utility::Debug_label                 debug_label;        // "<name>##<id>" - tree node id
        std::string_view                           label_text;         // points into the item name; cache is rebuilt on rename
        ImGuiTreeNodeFlags                         tree_node_flags{0}; // everything except Selected (queried live)
        float                                      indent         {0.0f};
        Row_icon                                   primary_icon;
        float                                      icon_x_offset  {0.0f}; // primary icon, from row content start
        float                                      label_x_offset {0.0f}; // from row content start
        float                                      label_width    {0.0f};
        std::array<Row_icon, max_right_icon_count> right_icons;
        std::size_t                                right_icon_count {0};
        float                                      right_icons_width{0.0f};
        // R5.8 reference badge: content-library REFERENCE entries show a dim
        // suffix naming the defining container (filename) after the label,
        // plus a link glyph in right_icons. Empty for every other row.
        // Allocates only when the row cache is rebuilt, never per frame.
        std::string                                reference_suffix;
        float                                      reference_suffix_width{0.0f};
    };

    // Row open state lives in ImGui window storage; these copy it from / to
    // Item_tree_state_store when a row's ID is first seen and when it toggles.
    [[nodiscard]] auto import_open_state  (const erhe::Item_base& item, ImGuiID id, bool default_open) -> bool;
    void               export_open_state  (const erhe::Item_base& item, bool open);
    [[nodiscard]] auto get_open_state_scope() const -> std::string;

    void imgui_row                    (const Flat_row& row);
    void imgui_rename_field           (const ImVec2& position, float width);
    void item_icon_and_text           (const std::shared_ptr<erhe::Item_base>& item); // drag payload preview
    void item_update_selection        (const std::shared_ptr<erhe::Item_base>& item, bool hovered_in_folded_subtree);
    void flatten_visible_rows         (const std::shared_ptr<erhe::Item_base>& item, float indent);

    enum class Show_mode : unsigned int {
        Hide          = 0,
        Show          = 1,
        Show_expanded = 2
    };

    [[nodiscard]] auto should_show(const std::shared_ptr<erhe::Item_base>& item) -> Show_mode;

    // Item type filter (doc/editor/windows.md): types present are collected when the rows rebuild.
    void collect_present_types(const std::shared_ptr<erhe::Item_base>& item);
    void type_filter_combo    ();
    [[nodiscard]] auto is_type_hidden(std::string_view type_name) const -> bool;

    void try_add_to_attach(
        Compound_operation::Parameters&         compound_parameters,
        const std::shared_ptr<erhe::Item_base>& target_node,
        const std::shared_ptr<erhe::Item_base>& node,
        Selection_usage                         selection_usage
    );

    void reposition(
        Compound_operation::Parameters&         compound_parameters,
        const std::shared_ptr<erhe::Item_base>& anchor_node,
        const std::shared_ptr<erhe::Item_base>& child_node,
        Placement                               placement,
        Selection_usage                         selection_usage
    );
    void drag_and_drop_source(const std::shared_ptr<erhe::Item_base>& node);

    // Drop targets of a row. Each returns whether the row is the hovered drop
    // target; the std::optional forms return nullopt when the drop does not
    // apply to this payload / row pair.
    [[nodiscard]] auto move_drop_target(
        const Item_tree_drop_row&               row,
        const std::shared_ptr<erhe::Item_base>& item,
        const std::shared_ptr<erhe::Item_base>& payload_prim
    ) -> bool;
    [[nodiscard]] auto action_drop_target(
        const Item_tree_drop_row&               row,
        const std::shared_ptr<erhe::Item_base>& item,
        const std::shared_ptr<erhe::Item_base>& payload_prim
    ) -> std::optional<bool>;
    [[nodiscard]] auto material_assign_drop_target(
        const Item_tree_drop_row&                         row,
        const std::shared_ptr<erhe::scene::Node>&         node,
        const std::shared_ptr<erhe::primitive::Material>& material,
        const char*                                       payload_type
    ) -> std::optional<bool>;
    [[nodiscard]] auto brush_drop_target(
        const Item_tree_drop_row&                         row,
        const std::shared_ptr<erhe::Hierarchy>&           prim,
        const std::shared_ptr<Brush>&                     brush,
        const std::shared_ptr<erhe::primitive::Material>& material,
        const char*                                       payload_type
    ) -> std::optional<bool>;

    erhe::Item_filter                                            m_filter;
    ImGuiTextFilter                                              m_text_filter;
    std::vector<std::string_view>                                m_present_types;       // get_type_name(), sorted
    std::vector<std::string>                                     m_present_type_labels; // '_' shown as ' '
    std::vector<std::string_view>                                m_hidden_types;
    std::shared_ptr<erhe::Hierarchy>                             m_root;
    std::shared_ptr<erhe::Item_base>                             m_header_item;
    std::function<bool(const std::shared_ptr<erhe::Item_base>&)> m_item_callback;
    std::function<void()>                                        m_hover_callback;
    [[nodiscard]] auto wrap_context_menu_callback(Context_menu_callback fun, Context_menu_effect effect) -> Context_menu_callback;
    std::vector<Context_menu_callback>                           m_item_context_menu_callbacks;
    std::vector<Context_menu_callback>                           m_root_context_menu_callbacks;

    std::shared_ptr<Operation>         m_operation;
    std::vector<std::function<void()>> m_operations;
    std::optional<Hover_placement>     m_context_menu_placement;

    bool                               m_toggled_open{false};
    std::weak_ptr<erhe::Item_base>     m_last_focus_item;
    std::shared_ptr<erhe::Item_base>   m_hovered_item;
    // Which menu the open popup is: a row's root item and the empty area share m_popup_item.
    enum class Popup_target : unsigned int { none, item, root };
    std::shared_ptr<erhe::Item_base>   m_popup_item;
    Popup_target                       m_popup_target{Popup_target::none};
    // The item whose raw pointer the active drag payload carries, kept alive until the drag ends.
    std::shared_ptr<erhe::Item_base>   m_drag_payload_item;
    Play_hold                          m_play_hold{Play_hold::none}; // the play state of this frame, set by imgui_tree()
    std::string                        m_popup_id_string;
    unsigned int                       m_popup_id{0};
    bool                               m_shift_down_range_selection_started{false};
    float                              m_ui_scale{1.0f};

    std::string                        m_tree_label;
    std::string                        m_open_state_scope;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;

    std::vector<Flat_row>              m_flat_rows;
    bool                               m_flat_rows_dirty{true};
    uint64_t                           m_last_mutation_serial{0};
    erhe::Item_filter                  m_cached_filter{};
    float                              m_cached_indent_spacing{0.0f};
    float                              m_cached_font_size{0.0f};
    float                              m_cached_icon_font_size{0.0f};
    bool                               m_range_selection_edited{false};

    // Inline rename state. Weak: a pending rename never keeps an item alive.
    std::weak_ptr<erhe::Item_base>     m_rename_item;
    std::string                        m_rename_buffer;
    std::string                        m_rename_error;
    int                                m_rename_focus_frames {0};     // frames left to request keyboard focus for the field
    bool                               m_rename_was_active   {false}; // field has held keyboard focus at least once

    // Reveal request (request_reveal). Weak: a pending request never keeps an
    // item alive. m_reveal_ancestors holds the ancestors of the items while
    // one flatten runs; flatten_visible_rows() opens them with the same ID
    // and storage it reads the open state from. m_scroll_target is the row
    // imgui_row() scrolls to while the rows of one imgui_tree() call are
    // submitted, null otherwise. Filled on user action only.
    std::vector<std::weak_ptr<erhe::Item_base>> m_reveal_items;
    std::weak_ptr<erhe::Item_base>              m_scroll_to_item;
    std::unordered_set<const erhe::Item_base*>  m_reveal_ancestors;
    const erhe::Item_base*                      m_scroll_target{nullptr};

    // Row layout constants derived from font and style at rebuild time
    float                              m_icon_x_offset {0.0f}; // primary icon, from row content start
    float                              m_icon_y_offset {0.0f}; // icon glyphs, from row top
    float                              m_label_y_offset{0.0f}; // label text, from row top
};

class Item_tree_window : public erhe::imgui::Imgui_window, public Item_tree
{
public:
    Item_tree_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 context,
        std::string_view             window_title,
        std::string_view             ini_label
    );

    // Marks this tree window as a scene-hierarchy browser (as opposed to the
    // generic content-library / tools tree windows built from the same class).
    // Used by window placement (#258) to dock a new Hierarchy window with an
    // existing one.
    void set_scene_hierarchy(bool value);
    [[nodiscard]] auto is_scene_hierarchy() const -> bool;

    // Stable per-window slot (1, 2, ...) carried in the "Scene Hierarchy [N]"
    // title and the "Hierarchy_window N" ini label. The lowest free slot is
    // reused after a Hierarchy window is destroyed, so window layout and open
    // state persist across sessions independent of scene names and open order
    // (issue #265). 0 for tree windows that are not scene-hierarchy browsers.
    void set_scene_hierarchy_slot(int slot) { m_scene_hierarchy_slot = slot; }
    [[nodiscard]] auto get_scene_hierarchy_slot() const -> int { return m_scene_hierarchy_slot; }

    // Implements Imgui_window
    void imgui   () override;
    void on_begin() override;
    void on_end  () override;
    void hidden  () override;

private:
    // The Scene_root this window browses; nullptr for non-scene-hierarchy
    // trees (content library, tools scene browser).
    [[nodiscard]] auto get_tree_scene_root() const -> Scene_root*;

    bool m_is_scene_hierarchy{false};
    int  m_scene_hierarchy_slot{0};
    int  m_active_scene_tint_count{0};
    bool m_was_focused{false};
};

}
