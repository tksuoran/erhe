#pragma once

#include "graph_editor/linked_property_value.hpp"
#include "operations/live_edit.hpp"
#include "erhe_property/expression.hpp"
#include "erhe_property/owner_type.hpp"
#include "erhe_property/property_value.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace erhe           { class Item_base; }
namespace erhe::property { class Dependency_property; class Property_metadata; class Property_object_ui; class Property_ui; }

namespace editor {

class App_context;
class Keying_request;
class Operation;
class Property_editor;
enum class Key_mark : unsigned int;

// How a row shows a value the selected items disagree on.
inline constexpr const char* c_mixed_format = "mixed"; // a format without a conversion: the drag prints it verbatim
inline constexpr ImVec4      c_mixed_frame_color{0.45f, 0.35f, 0.15f, 0.6f};

// `count` drag widgets side by side, one per component (the layout of ImGui::DragScalarN); a mixed component shows
// "mixed" in a tinted frame, and Ctrl+click still opens the text input with the given value. True when a value changed;
// `entered` gets a bit for each component whose typed text was committed, the value it had included.
[[nodiscard]] auto drag_components(
    ImGuiDataType data_type,
    void*         values,
    int           count,
    uint32_t      mixed,
    float         speed,
    const void*   min,
    const void*   max,
    const char*   format,
    uint32_t      linked  = 0u, // these are read only
    uint32_t*     entered = nullptr
) -> bool;

// Generic Properties-window rows for the registered properties of one or
// more items (doc/erhe/property_system.md D12): one widget per
// Property_type shaped by the property's Property_ui metadata, a value
// source indicator, "Reset to default", Copy / Paste Properties, mixed-value
// display for multi-selection, undo through Property_set_operation /
// Property_set_apply_operation (one operation per completed drag), and the
// formula text in place of the widget for a property driven by an
// expression (D22), with "Edit as expression" / "Remove expression" in the
// context menu. Each item section ends with an "Add Property" row whose
// button opens a filterable picker of the attached properties (R7) the
// D12 rule does not list for the items; choosing one makes the item's
// effective value local so the row appears. An attached row offers
// "Remove Property" in its context menu, and an "x" after its widget when
// the local value is the only reason it is listed; both clear the local
// value (doc/erhe/property_system.md D12).
// An action offered as a button row directly below one property's row, in
// that property's group - for a write that belongs with the value it writes
// but is not a plain edit of it (capture a value from elsewhere). The row is
// listed exactly when the property's row is, and disabled while the property
// is write-sealed.
class Property_row_action
{
public:
    const erhe::property::Dependency_property*                                   property{nullptr};
    std::string                                                                  label;       // row label
    std::string                                                                  button_text;
    std::string                                                                  tooltip;
    std::function<void(const std::vector<std::shared_ptr<erhe::Item_base>>&)>    execute;     // the row's items
};

// Hand-written rows drawn at the end of one UI group, inside it - the
// runtime state a group implies (a rigid body's collision shape and
// inertia, a texture's preview, a mesh's primitive shapes) that is read back
// from the object or the system owning it rather than held as a value. The
// group is listed when a registered property lists it, or when `applies`
// holds for the items (a group of hand-written rows only); the rows are
// drawn with the items the group's rows address, after the property rows.
class Property_group_rows
{
public:
    std::string_view                                                                               group{};
    uint16_t                                                                                       group_id{0}; // set by add_group_rows()
    std::function<bool(const std::vector<std::shared_ptr<erhe::Item_base>>&)>                     applies{};  // lists the group without property rows; unset = property rows only
    std::function<void(Property_editor&, const std::vector<std::shared_ptr<erhe::Item_base>>&)>   add_rows{};
};

// The live writes of a row edit (a drag, typed input) for the code owning
// what the value drives (doc/editor/properties_window.md "Where rows come from").
class Property_edit_hook
{
public:
    using Items = std::vector<std::shared_ptr<erhe::Item_base>>;
    // Before the first write of an edit; begin runs after it.
    std::function<void(const Items&)>                                                                                      before_first_write{};
    std::function<void(const Items&, const erhe::property::Dependency_property&)>                                          begin{};
    std::function<void()>                                                                                                  step{};
    // Before each write of a begun edit: a preview gives the items back the state the write goes over.
    std::function<void()>                                                                                                  before_write{};
    std::function<void()>                                                                                                  end{};
    // Appends the operations the committed edit implies after its writes; when any are appended, the writes record none.
    std::function<void(const Items&, const erhe::property::Dependency_property&, std::vector<std::shared_ptr<Operation>>&)> commit{};
};

// Whether the property groups of an object's rows have their header.
enum class Property_row_headers : unsigned int {
    shown = 0,
    hidden,    // the rows alone: a small window that shows one sub-object, whose enclosing group names it
    sub_object // the rows alone, labelled by the sub-object: one row among those of other sub-objects of the item
};

class Dependency_property_rows
{
public:
    explicit Dependency_property_rows(App_context& context);

    void add_row_action(Property_row_action action);
    void add_group_rows(Property_group_rows rows);
    void add_edit_hook (Property_edit_hook hook);
    // A row shows, read only, what the source has for the property of a single item in place of its own value.
    using Linked_value_source = std::function<std::optional<Linked_property_value>(const erhe::Item_base&, const erhe::property::Dependency_property&)>;
    void set_linked_value_source(Linked_value_source source);

    // An edit the window gives up (doc/editor/properties_window.md "Where rows come from").
    void abandon_edit      ();
    void end_lost_edit     (); // after the rows are drawn: a session whose row was not drawn this frame is given up
    void release_edit_items(const std::function<bool(const erhe::Item_base&)>& gone);

    // Adds rows to `editor` for the properties every item's type has, in
    // registration order, grouped by Property_ui::group. Call between the
    // caller's push_group() / pop_group(); the rows draw when the caller
    // calls show_entries().
    void add_rows(Property_editor& editor, const std::vector<std::shared_ptr<erhe::Item_base>>& items);

    // Rows for the properties of one of the item's property sub-objects
    // (doc/erhe/property_system.md D29, e.g. a mesh primitive): the sub-object's
    // owner type lists the properties, every write is a Property_set_operation
    // on (item, index), and the bag entries of the context menu (copy, paste,
    // style) are not offered. Same push_group() / show_entries() protocol.
    void add_sub_object_rows(
        Property_editor&                        editor,
        const std::shared_ptr<erhe::Item_base>& item,
        std::size_t                             sub_object,
        Property_row_headers                    headers = Property_row_headers::shown
    );

private:
    void draw_rows(Property_editor& editor, Property_row_headers headers);
    void row(Property_editor& editor, const erhe::property::Dependency_property& property, Property_row_headers headers);

    // The Dependency_object row i reads and writes: item i itself, or its
    // m_sub_object (null when the sub-object no longer exists).
    [[nodiscard]] auto target(std::size_t i) const -> erhe::property::Dependency_object*;

    // Returns true when the widget produced a new value this frame.
    // `mixed` is the per-component mask of values the selected items
    // disagree on (bit c = component c; one bit for a one-component
    // type): those components show "mixed" instead of a value.
    // `linked` is the mask of the components of a float vector to draw read only.
    // `immediate` is set for widgets that commit on selection (combo)
    // instead of on deactivation.
    // `entered`: as of drag_components(), all bits for a value without components.
    auto draw_widget(
        const erhe::property::Dependency_property& property,
        const erhe::property::Property_ui&         ui,
        const erhe::property::Property_object_ui&  object_ui,
        erhe::property::Property_value&            value,
        uint32_t                                   mixed,
        uint32_t                                   linked,
        bool&                                      immediate,
        uint32_t&                                  entered
    ) -> bool;

    // The formula row of a driven property; commits on Enter or deactivation.
    void draw_expression(const erhe::property::Dependency_property& property, std::string_view text);

    void begin_edit (const erhe::property::Dependency_property& property);
    void step_edit_hooks(const erhe::property::Dependency_property& property); // after a live write
    void end_edit_hooks ();
    void clear_edit_session();
    void restore_edit_values(); // every item's recorded property back to its value from before the session
    [[nodiscard]] auto is_session_row(const erhe::property::Dependency_property& property) const -> bool;
    void end_edit   (const erhe::property::Dependency_property& property);
    void end_held_edit(const erhe::property::Dependency_property& property); // Property_ui::Commit::on_release
    // The edit's operations as one entry, with the autokey of the items whose property they write; a refused one is taken back.
    void queue_edit (const erhe::property::Dependency_property& recorded, std::vector<std::shared_ptr<Operation>>&& operations);
    void queue_set  (const erhe::property::Dependency_property& property, const std::optional<erhe::property::Local_state>& after); // the same for every item
    class Item_write
    {
    public:
        std::size_t                                index; // in m_items
        std::optional<erhe::property::Local_state> after;
    };
    void queue_writes(const erhe::property::Dependency_property& property, const std::vector<Item_write>& writes);
    // D3.9: a Kit_layout write of item i its node cannot take is taken back here and not queued; true when refused.
    [[nodiscard]] auto refuse_kit_write(std::size_t i, const erhe::property::Dependency_property& property, const std::optional<erhe::property::Local_state>& after) -> bool;
    // Item i's shown pose value becomes its authored value before the session's write, when the pose may be adopted (K4).
    void adopt_shown_value(std::size_t i);
    void restore_edit_value(std::size_t i);
    // The value an edit of item i starts from: the authored one under a pose the edit may not adopt, else the shown one.
    [[nodiscard]] auto get_edited_value(std::size_t i, const erhe::property::Dependency_property& property) const -> erhe::property::Property_value;
    // Whether a one-click commit is written before it is queued: it adopts a pose, or autokey reads the edited value.
    [[nodiscard]] auto is_written_before_queue(const erhe::property::Dependency_property& property, const std::vector<Item_write>& writes) const -> bool;
    [[nodiscard]] auto is_autokeyed(const erhe::Item_base& item, const erhe::property::Dependency_property& property) const -> bool;
    // The property an edit of `property` records: `property` itself, or
    // for a writable computed property (D26) the stored property its
    // setter writes.
    [[nodiscard]] auto recorded_property(const erhe::property::Dependency_property& property) const -> const erhe::property::Dependency_property&;
    void context_menu(const erhe::property::Dependency_property& property, const erhe::property::Property_metadata& metadata);
    // Keying (doc/editor/properties_window.md "Keying").
    [[nodiscard]] auto get_key_mark        (const erhe::property::Dependency_property& property) const -> Key_mark;
    [[nodiscard]] auto make_keying_requests(const erhe::property::Dependency_property& property) const -> std::vector<Keying_request>;
    void open_key_menu (const erhe::property::Dependency_property& property);
    void key_menu      (const erhe::property::Dependency_property& property);
    void show_in_animation_window(const erhe::property::Dependency_property& property);
    void remove_key    (const erhe::property::Dependency_property& property);
    void remove_channel(const erhe::property::Dependency_property& property);
    void reset_to_default  (const erhe::property::Dependency_property& property);
    void edit_as_expression(const erhe::property::Dependency_property& property);
    void remove_expression (const erhe::property::Dependency_property& property);
    // The "Add Property" row and its picker (doc/erhe/property_system.md D12):
    // the candidates are collect_addable_properties over the
    // items, the add is one Property_set_operation per item without a
    // local value, writing its current effective value.
    void add_property_row       (Property_editor& editor);
    void draw_add_property_popup();
    void queue_add              (const erhe::property::Dependency_property& property);
    // Remove Property (R7): the clear of reset_to_default under the name
    // of what it does to an attached row. `inline_remove_offered` is true
    // when the first item's attached row is listed only because of its
    // local value, so removing it makes the row disappear.
    void remove_property        (const erhe::property::Dependency_property& property);
    [[nodiscard]] auto inline_remove_offered(const erhe::property::Dependency_property& property, const erhe::property::Property_metadata& metadata) const -> bool;
    void draw_inline_remove     (const erhe::property::Dependency_property& property);
    void copy_properties ();
    void paste_properties();
    void paste_properties_as_style(); // D25
    void clear_style              ();

    App_context& m_context;

    std::vector<Property_row_action> m_row_actions;
    // draw_rows: the groups of one call in draw order, one list per nesting
    // depth because a group's hand-written rows may draw a sub-object's rows
    // (a mesh primitive's) through this object again; capacity kept.
    std::vector<std::vector<std::string_view>> m_groups_scratch;
    // draw_rows: the listed properties, by nesting depth as above; a deque, so a deeper level leaves the outer lists in place.
    std::deque<std::vector<const erhe::property::Dependency_property*>> m_properties_scratch;
    std::size_t                                m_draw_depth{0};
    std::vector<Property_group_rows> m_group_rows;
    std::vector<Property_edit_hook>  m_edit_hooks;
    Linked_value_source              m_linked_value_source;

    // Items the currently executing code operates on, bound only while
    // add_rows() / add_sub_object_rows() build the rows and while a row
    // lambda runs, and null in between: add_rows() can be called more than
    // once per frame (once per item and once per mesh primitive), so every row
    // lambda captures its own call's snapshot and re-binds m_items from it;
    // and a snapshot kept past the draw would hold the items of a closed
    // scene alive (the scene-close leak class, doc/editor/coding_rules.md).
    std::shared_ptr<const std::vector<std::shared_ptr<erhe::Item_base>>> m_items;
    Play_hold                                                             m_play_hold{Play_hold::none}; // set by draw_rows()
    std::optional<std::size_t>                                            m_sub_object; // D29: rows address items' sub-object of this index

    // Drag / type session: `before` captured at widget activation, one per
    // item, committed as an operation at deactivation.
    const erhe::property::Dependency_property*               m_edit_property{nullptr};
    std::vector<std::optional<erhe::property::Local_state>>  m_edit_before;
    std::vector<std::optional<erhe::property::Property_value>> m_edit_adopted;           // per item, the pose value the session made authored
    glm::vec3                                                m_edit_euler_degrees{0.0f}; // quaternion rows edit in Euler space
    bool                                                     m_edit_hooks_begun{false};  // the session's first live write reached the hooks
    const erhe::property::Dependency_property*               m_edit_recorded{nullptr};
    std::optional<erhe::property::Property_value>            m_edit_held;                // Property_ui::Commit::on_release: the edited value, not written yet
    // The session's items, kept past the draw only while the session is open; released when their scene closes.
    std::shared_ptr<const std::vector<std::shared_ptr<erhe::Item_base>>> m_edit_items;
    std::optional<std::size_t>                               m_edit_sub_object;
    int                                                      m_edit_seen_frame{0};       // ImGui frame the session's row was last drawn in
    bool                                                     m_edit_written{false};      // a live write changed the items
    bool                                                     m_edit_entered{false}; // typed text was committed on a mixed value
    bool                                                     m_edit_abandoned{false};    // release_edit_items() gave the session up
    class Key_menu_target
    {
    public:
        std::optional<std::size_t> animation_id;
        std::string                label;
        std::string                refusal;
        bool                       selected{false};
    };

    std::vector<Key_menu_target>                            m_key_menu_targets;

    // What the open context menu offers for keys, asked once when it appears.
    std::string                                              m_key_refusal;
    std::size_t                                              m_key_removable_body_count{0};
    Key_mark                                                 m_key_menu_mark{};
    Play_hold                                                m_key_menu_hold{Play_hold::none}; // of the frame the key menu opened
    bool                                                     m_key_removable{false}; // a key at the playhead that is not the last of its channel
    std::string                                              m_text_scratch;
    // Array rows (D34): the element fields edit these, cleared and refilled
    // from the row's value each frame so no steady frame allocates.
    std::vector<float>                                       m_float_array_scratch;
    std::vector<int>                                         m_int_array_scratch;
    std::vector<std::string>                                 m_string_array_scratch;
    std::vector<std::shared_ptr<erhe::Item_base>>            m_reference_candidates; // object rows: picker candidates, cleared after each draw
    std::string                                              m_expression_scratch; // the formula being typed in the active expression row
    std::vector<const erhe::property::Dependency_property*>  m_add_candidates;     // Add Property: the picker's entries, refilled each frame the row draws
    std::vector<const erhe::property::Dependency_property*>  m_add_scratch;        // Add Property: one item's candidates while forming the union
    // Owner types a Scope offers first in Add Property: the classes of the
    // prims below it (doc/editor/content_library_folders.md D8).
    std::vector<erhe::property::Owner_type>                  m_add_preferred_owner_types;
    std::string                                              m_add_filter;         // Add Property: the filter text
    std::string                                              m_add_filter_lower;   // Add Property: the filter lowered for matching
    std::string                                              m_add_label_lower;    // Add Property: a candidate's label lowered for matching
    std::string                                              m_add_owner_scratch;  // Add Property: the owner group header text
    bool                                                     m_add_focus_filter{false}; // Add Property: focus the filter on the popup's first frame
};

}
