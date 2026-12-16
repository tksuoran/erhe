#pragma once

#include "animation/time_axis.hpp"
#include "animation/timeline_drag.hpp"
#include "app_message.hpp"
#include "operations/live_edit.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "windows/dependency_property_rows.hpp"
#include "windows/property_editor.hpp"

#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }
namespace erhe::scene {
    class Animation_clip;
    class Animation_lanes;
    class Animation_sequence;
}

namespace editor {

class App_context;
class App_message_bus;
class Operation;
class Scene_animation;
class Scene_root;

// What the window keeps of each sequence it has shown.
class Sequence_view
{
public:
    std::weak_ptr<erhe::scene::Animation_sequence> sequence;
    std::vector<std::size_t>                       selection;       // clip indices, in the order they were selected
    Time_axis                                      axis;
    bool                                           frame_all{true}; // in the next frame that draws it
};

// The sequence of a scene as clips on tracks, and the transport of the scene (doc/editor/editor.md "Timeline window").
class Timeline_window : public erhe::imgui::Imgui_window
{
public:
    Timeline_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        App_message_bus&             app_message_bus
    );

    // Implements Imgui_window
    void imgui () override;
    void hidden() override;
    [[nodiscard]] auto flags() -> ImGuiWindowFlags override;

    // The channels of an animation changed, so what clips hold may have.
    void on_animation_edited();

    // Sequence_edit_operation took clips out of the sequence and then put clips in; both lists ascend.
    void on_clips_changed(const erhe::scene::Animation_sequence& sequence, std::span<const std::size_t> removed, std::span<const std::size_t> added);

    // Null for a sequence the window has not shown.
    [[nodiscard]] auto find_view(const erhe::scene::Animation_sequence& sequence) const -> const Sequence_view*;

    // While it has the focus the Delete key removes the selected clips of the sequence it shows.
    [[nodiscard]] auto has_focus() const -> bool;
    void delete_selected_clips();

    [[nodiscard]] auto get_drag() const -> const Timeline_drag&;

private:
    // What the frame shows, one set per imgui().
    class Shown
    {
    public:
        Scene_root&                                             scene_root;
        Scene_animation&                                        playback;
        const std::shared_ptr<erhe::scene::Animation_sequence>& sequence;
        Sequence_view&                                          view;
    };

    // Where the gaps a clip holds its pose in end; its own start and end without one.
    class Hold_span
    {
    public:
        float before_start{0.0f};
        float after_end   {0.0f};
    };

    enum class Menu_check : unsigned int {
        none = 0,
        checked
    };

    // A clip the window has queued the placement of, which it selects once it is there.
    class Placed_clip
    {
    public:
        std::shared_ptr<Operation>                       operation;
        std::shared_ptr<erhe::scene::Animation_sequence> sequence;
        std::size_t                                      clip{0};
    };

    void drop_views        (const Removed_items& removed);
    void drop_views        (const erhe::Item_host* closing_host);
    [[nodiscard]] auto get_view(const std::shared_ptr<erhe::scene::Animation_sequence>& sequence) -> Sequence_view&;

    void refresh_cache     (const Shown& shown);
    void refresh_hold_spans(const Shown& shown);

    void contents          ();
    void hide_tracks       ();
    void empty_state       (Scene_root& scene_root);
    void toolbar_row       (const Shown& shown);
    void frame_rate_field  (const Shown& shown);
    void tracks_pane       (const Shown& shown, float ruler_height);
    void ruler             (const Shown& shown, ImVec2 size);
    void track_rows        (const Shown& shown, float canvas_width);
    void track_header      (const Shown& shown, std::size_t track, ImVec2 position);
    void track_name        (const Shown& shown, std::size_t track, ImVec2 position, float width);
    void canvas_input      (const Shown& shown);
    void press_clip        (const Shown& shown, std::size_t clip);
    void drag_input        (const Shown& shown);
    void cancel_drag       ();
    void end_box_select    (const Shown& shown);
    void drop_target       (const Shown& shown);
    void drop_on_empty     (Scene_root& scene_root);
    void select_placed_clip(const Shown& shown);
    void place_clip_of     (Scene_root& scene_root, std::shared_ptr<erhe::scene::Animation_sequence> sequence, const erhe::scene::Animation_clip& clip);
    void restore_selection ();
    void set_cursor        (const Shown& shown);
    void clip_menu         (const Shown& shown);
    void track_menu        (const Shown& shown);
    // An entry of a context menu, disabled with the refusal as its tooltip when there is one.
    [[nodiscard]] auto menu_entry(const char* label, const char* shortcut, Menu_check check, const std::string& refusal) -> bool;
    void draw_track        (const Shown& shown, std::size_t track, float y);
    void draw_clip         (const Shown& shown, std::size_t clip, float y);
    void draw_edge         (const Shown& shown, std::size_t clip, Clip_part part, Clip_gesture gesture);
    void draw_drag         (const Shown& shown);
    void draw_drop         (const Shown& shown);
    void draw_stops        (const Shown& shown, std::optional<float> snap_time, std::optional<std::size_t> blocking_clip);
    void draw_readout      (const Shown& shown, const erhe::scene::Animation_clip& clip, const char* text);
    void clip_tooltip      (const Shown& shown, std::size_t clip) const;
    void inspector         (const Shown& shown);

    // Makes the sequence what the scene plays; the selection then says which clip takes the keys.
    void play_sequence       (const Shown& shown);
    void on_selection_changed(const Shown& shown);
    void delete_clips        (const std::shared_ptr<erhe::scene::Animation_sequence>& sequence, std::vector<std::size_t> clips);
    void open_clip           (const Shown& shown, std::size_t clip);
    void queue_edit          (const Shown& shown, std::string_view label, Sequence_edit_function edit);

    // An edit control, disabled with the reason while a scene plays physics or the sequence is locked.
    template <typename Control>
    void edit_control(const erhe::scene::Animation_sequence& sequence, std::string_view action, Control&& control);

    [[nodiscard]] auto is_track_shown_muted(const Shown& shown, std::size_t track) const -> bool;
    [[nodiscard]] auto get_clip_x0         (const Shown& shown, const erhe::scene::Animation_clip& clip) const -> float;
    [[nodiscard]] auto get_clip_x1         (const Shown& shown, const erhe::scene::Animation_clip& clip) const -> float;
    [[nodiscard]] auto get_track_clips     (std::size_t track) const -> std::span<const std::size_t>;
    [[nodiscard]] auto can_edit            (const Shown& shown) const -> bool;
    [[nodiscard]] auto get_row_y           (std::size_t track) const -> float;
    [[nodiscard]] auto get_pointer_track   () const -> std::ptrdiff_t; // outside of the tracks too
    [[nodiscard]] auto get_clip_part       (const Shown& shown, std::size_t clip, float x) const -> Clip_part;
    [[nodiscard]] auto get_snap_settings   (const Shown& shown, Snapping snapping) const -> Snap_settings;
    [[nodiscard]] auto get_edit_refusal    (const erhe::scene::Animation_sequence& sequence, std::string_view action) const -> std::string;
    [[nodiscard]] auto find_clip_at        (const Shown& shown, ImVec2 position) const -> std::optional<std::size_t>;

    App_context&             m_context;
    Dependency_property_rows m_property_rows;
    Property_editor          m_property_editor;

    erhe::message_bus::Subscription<Close_scene_message>               m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message>             m_items_removed_subscription;
    erhe::message_bus::Subscription<Animation_sequence_edited_message> m_sequence_edited_subscription;

    std::vector<Sequence_view> m_views;

    // Derived from the shown sequence by refresh_cache().
    bool                                           m_cache_stale{true};
    std::weak_ptr<erhe::scene::Animation_sequence> m_cached_sequence;
    uint64_t                                       m_cached_item_serial{0};
    std::vector<std::string>                       m_clip_labels;
    std::vector<Hold_span>                         m_hold_spans;    // per clip
    std::vector<std::size_t>                       m_track_clips;   // by track, then start
    std::vector<std::size_t>                       m_track_first;   // per track its first in m_track_clips, and the end
    float                                          m_end_time{0.0f};

    std::optional<std::size_t> m_renamed_track;
    std::string                m_rename_text;
    bool                       m_rename_starts{false}; // the field takes the keyboard in its first frame

    std::weak_ptr<Scene_root>                      m_shown_scene;
    std::weak_ptr<erhe::scene::Animation_sequence> m_shown_sequence;
    Timeline_drag                                  m_drag;
    ImVec2                                         m_press_position   {0.0f, 0.0f};
    bool                                           m_press_has_ctrl   {false};
    bool                                           m_ctrl_asks_copy   {false}; // until it is released once
    std::weak_ptr<erhe::scene::Animation_sequence> m_restorable; // the sequence of an open drag, which began with the next two
    std::vector<std::size_t>                       m_selection_before;
    std::optional<std::size_t>                     m_edit_clip_before;
    std::optional<Clip_drop>                       m_drop; // of the frame: where the animation that hovers the tracks lands
    std::string                                    m_drop_label;
    std::optional<Placed_clip>                     m_placed_clip;
    std::optional<std::size_t>                     m_hovered_clip;
    Clip_part                                      m_hovered_part     {Clip_part::body};
    std::size_t                                    m_menu_clip        {0};
    std::size_t                                    m_menu_track       {0};
    Snapping                                       m_snapping         {Snapping::on};
    std::optional<float>                           m_frame_rate_edit;  // the value of the field while it is edited
    bool                                           m_has_focus        {false};

    // Of the frame
    Play_hold m_play_hold    {Play_hold::none};
    float     m_header_width {0.0f};
    float     m_row_height   {0.0f};
    ImVec2    m_canvas_min   {0.0f, 0.0f}; // of the rows, scrolled
    ImVec2    m_canvas_max   {0.0f, 0.0f};
    bool      m_ruler_only   {false};

    // The corner a box select started at, in what does not move with zoom, pan and scroll.
    bool  m_is_box_selecting{false};
    float m_box_time        {0.0f};
    float m_box_y           {0.0f}; // below m_canvas_min
};

} // namespace editor
