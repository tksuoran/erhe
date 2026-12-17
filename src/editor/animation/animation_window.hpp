#pragma once

#include "erhe_scene/animation_edit.hpp"
#include "animation/animation_keying.hpp"
#include "animation/snapping.hpp"
#include "animation/time_axis.hpp"

#include "app_message.hpp"
#include "operations/live_edit.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_message_bus/message_bus.hpp"

#include <imgui/imgui.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace erhe        { class Item_base; class Item_host; }
namespace erhe::property { class Dependency_property; }
namespace erhe::imgui { class Imgui_windows; }
namespace erhe::scene {
    class Animation;
    class Xformable; using Node = Xformable;
}

namespace editor {

// What the channel list shows of a channel (doc/editor/editor.md "Animation window and playback").
// The label is the target's name and the driven property qualified by its owner (a transform channel: the path).
[[nodiscard]] auto make_channel_label(const erhe::scene::Animation_channel& channel) -> std::string;
// Component names by the property's presentation: r g b a for a color, x y z w otherwise, none for a scalar.
[[nodiscard]] auto get_channel_component_names(const erhe::scene::Animation_channel& channel) -> std::span<const char* const>;
// The modes the interpolation menu offers: STEP alone for a step-valued property.
[[nodiscard]] auto get_channel_interpolation_modes(const erhe::scene::Animation_channel& channel) -> std::span<const erhe::scene::Animation_interpolation_mode>;

class App_context;
class App_message_bus;
class Scene_animation;
class Scene_root;

// Animation timeline / curve graph editor (issue #243), in the spirit of
// Blender's Graph Editor. Shows the keyframe curves of a glTF animation as
// editable 2D curves over time:
//   - animation selector + transport controls (play / pause / loop / speed)
//   - channel list with per-component curve visibility
//   - curve canvas: pan / zoom, adaptive grid, time ruler with scrubbing
//     playhead, keyframe selection (click / box select), keyframe dragging
//     (time and value), keyframe insert (Ctrl+click near a curve) and delete
//     (Delete / X), all undoable through the operation stack.
//
// The window is the UI in front of the Scene_animation of one scene: the one
// of its target, else of the hovered viewport (doc/editor/editor.md
// "Animation window and playback").
class Animation_window : public erhe::imgui::Imgui_window
{
public:
    Animation_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        App_context&                 app_context,
        App_message_bus&             app_message_bus
    );

    // Implements Imgui_window
    void imgui() override;
    void hidden() override;

    [[nodiscard]] auto owns_delete_key() const -> bool;
    void delete_selected_keys();

    // Makes the animation the window's target and the source of its scene's
    // playback; no other scene's playback changes. Null takes the target out
    // of both. Used by the animation combo, the Properties window and MCP.
    void set_animation(const std::shared_ptr<erhe::scene::Animation>& animation);
    [[nodiscard]] auto get_animation() const -> const std::shared_ptr<erhe::scene::Animation>&;

    // Finished edits of the Transform tool and of the Properties rows key the
    // edited properties (make_autokey_operation()); one mode for the editor.
    void set_autokey_mode(Autokey_mode mode);
    [[nodiscard]] auto get_autokey_mode() const -> Autokey_mode;

    // The animation's channels changed: rebuilds the cached labels.
    void on_channels_changed();

    // Frames all visible curves in the view on the next draw.
    void frame_all();

    // Shows the window with the curves of the property of the items alone.
    void show_channels(const std::vector<std::shared_ptr<erhe::Item_base>>& items, const erhe::property::Dependency_property& property);

    // Curve visibility (used by the UI and by MCP for deterministic
    // screenshots): one bit per component, bit index == component index.
    void set_channel_visibility(std::size_t channel_index, uint32_t component_mask);

private:
    // One selectable / draggable point on a curve: a (channel, component)
    // curve's key. The same underlying sampler key appears once per visible
    // component.
    //
    // Do not use value-based std::find / std::remove / std::count on this
    // type: MSVC STL's vectorized-find gate admits any type clang reports
    // __is_trivially_equality_comparable (such as this one) but implements
    // only element sizes 1/2/4/8, so clang-cl fails with "static assertion
    // failed: unexpected size" for this 24-byte type. Use predicate-based
    // algorithms (std::find_if, std::erase_if) instead.
    class Curve_point
    {
    public:
        std::size_t channel_index{0};
        std::size_t component    {0};
        std::size_t key_index    {0};

        auto operator==(const Curve_point&) const -> bool = default;
    };

    enum class Drag_mode : int {
        none = 0,
        pan,
        scrub,
        box_select,
        move_keys,
        move_handle
    };

    // A tangent handle of a selected key on a CUBICSPLINE curve, as drawn
    // this frame (Blender-style: handles show on selected keys only).
    class Tangent_handle
    {
    public:
        Curve_point  point;
        erhe::scene::Tangent_side side{erhe::scene::Tangent_side::out};
        ImVec2       px     {0.0f, 0.0f}; // handle end
        ImVec2       key_px {0.0f, 0.0f}; // the key it belongs to
    };

    // What the timeline strip's key markers show.
    enum class Key_marker_source : int {
        selected_objects = 0, // keys of channels whose target node is selected
        active_animation = 1, // keys of every channel of the animation
        shown_channels   = 2  // keys of the channels visible in the curve editor
    };

    // Scene close: drop the edited animation when the closing scene's
    // content library hosts it (set_animation({}) also clears its scene's playback).
    void on_close_scene     (erhe::Item_host* closing_host);
    // Content removed without a scene closing (undo of a glTF import): drop
    // the edited animation when it is one of the removed items.
    void on_items_removed   (const Removed_items& removed);

    // The scene the window shows and its playback: the target's, else the hovered viewport's, else the active one.
    [[nodiscard]] auto get_shown_scene() const -> Scene_root*;
    [[nodiscard]] auto get_playback   () const -> Scene_animation*;
    // The time in the target animation at the playhead; empty when the playback keys another one or is outside its clip.
    [[nodiscard]] auto get_target_time() const -> std::optional<float>;
    // Seeks the playback to where the target animation is at the time; nothing when the playback keys another one.
    void               scrub_target_to(float target_time);
    // The scrubs of the ruler and the strip seek to a frame while the magnet is on, Ctrl inverts.
    void               scrub_seek(Scene_animation& playback, float time) const;
    // The frame rate of the sequence of the shown scene, else the default of the property.
    [[nodiscard]] auto get_frame_rate() const -> float;
    // The time a drag of keys moves the pressed key to, snapped like a scrub; the drag moves all selected keys by the same delta.
    [[nodiscard]] auto get_snapped_key_delta(float time_delta) const -> float;

    void animation_combo    ();
    void shown_scene_label  ();
    void transport_toolbar  ();
    void keying_toolbar     ();
    void timeline_strip     ();
    void channel_list_pane  ();
    void channel_row        (std::size_t channel_index);
    void curve_canvas       ();

    void create_key_for_selection(Keying_bodies bodies);
    // Offers the removal of the bodies that refused "+ Key".
    void key_refused_popup();
    void delete_key_for_selection();
    // The window shows what a key button changed, which is in the scene of the selection.
    void show_edit_target_of(const erhe::scene::Node& node);
    void collect_key_marker_times();
    // Seeks to the nearest key time before / after the current time among
    // the strip's marker source (collect_key_marker_times); no-op at the ends.
    enum class Key_step { previous, next };
    void seek_to_adjacent_key(Key_step step);
    void collect_selected_nodes  (std::vector<std::shared_ptr<erhe::scene::Node>>& out_nodes) const;

    [[nodiscard]] auto channel_passes_filter(std::size_t channel_index) const -> bool;

    void refresh_channel_labels ();
    void ensure_visibility_size ();
    void prune_stale_selection  ();
    void compute_frame_all_view (float canvas_height_px);
    void begin_drag_movement    ();
    void finish_drag            ();
    void cancel_drag            ();
    void restore_drag           ();
    void apply_key_drag         (float time_delta, float value_delta);
    // Interpolation mode of the channel's sampler, as one undo entry; a
    // CUBICSPLINE sampler can also have its tangents reset to the smooth
    // default.
    void set_channel_interpolation(std::size_t channel_index, erhe::scene::Animation_interpolation_mode mode);
    void smooth_channel_tangents  (std::size_t channel_index);
    // Handles of the selected CUBICSPLINE keys for this frame's view.
    void build_tangent_handles  ();
    void apply_handle_drag      (ImVec2 mouse_px);
    void insert_key_at          (float time, ImVec2 mouse_px);
    // Blender's I: a key at the playhead on the channels of the selected
    // keys (or, with none selected, every shown channel), with the curve's
    // own value so the animation does not change; one undo entry.
    void insert_keys_at_current_time();

    [[nodiscard]] auto is_point_selected   (const Curve_point& point) const -> bool;
    [[nodiscard]] auto is_component_visible(std::size_t channel_index, std::size_t component) const -> bool;
    [[nodiscard]] auto get_component_color (std::size_t component) const -> ImU32;
    [[nodiscard]] auto find_curve_near(
        ImVec2       mouse_px,
        float        max_distance_px,
        std::size_t& out_channel_index,
        std::size_t& out_component
    ) const -> bool;

    // Value mapping (set up at the start of curve_canvas() each frame); the time mapping is m_curve_axis
    [[nodiscard]] auto value_to_y(float value) const -> float;
    [[nodiscard]] auto y_to_value(float y)     const -> float;

    App_context& m_context;

    erhe::message_bus::Subscription<Close_scene_message>   m_close_scene_subscription;
    erhe::message_bus::Subscription<Items_removed_message> m_items_removed_subscription;

    std::shared_ptr<erhe::scene::Animation> m_animation;
    Autokey_mode                            m_autokey_mode{Autokey_mode::off};

    // One label per channel, rebuilt by on_channels_changed() and when an item name changes.
    std::vector<std::string> m_channel_labels;
    uint64_t                 m_labels_item_serial{0};

    // Per-channel component visibility bitmask (bit i == component i).
    std::vector<uint32_t> m_channel_visibility;

    // Name filter for the "Channels" list; All / None / Animated apply only
    // to channels passing it.
    ImGuiTextFilter m_channel_filter;

    // Manual Create Key path toggles (LightWave Create Motion Key dialog's
    // Position / Rotation / Scale toggles).
    bool m_key_translation{true};
    bool m_key_rotation   {true};
    bool m_key_scale      {true};

    // Written where "+ Key" is refused; the popup only reads them.
    std::string m_key_refusal;
    std::string m_remove_body_label; // empty: no removal is offered

    // Timeline strip state
    Key_marker_source  m_key_marker_source{Key_marker_source::selected_objects};
    std::vector<float> m_marker_times; // scratch, rebuilt each frame

    // The time axes of the curve canvas and of the strip (the strip's range is the playback's).
    Time_axis m_curve_axis;
    Time_axis m_strip_axis;
    float     m_range_edit_value{0.0f};

    // The value range of the curve canvas.
    float m_view_value_min {-1.0f};
    float m_view_value_max {1.0f};
    bool  m_frame_all_queued{true};

    // Canvas pixel rectangle of the current frame.
    ImVec2 m_canvas_min{0.0f, 0.0f};
    ImVec2 m_canvas_max{0.0f, 0.0f};
    float  m_ruler_height{22.0f};

    // Selection and drag state
    std::vector<Curve_point> m_selection;
    bool                     m_owns_delete_key{false};
    Play_hold                m_play_hold{Play_hold::none}; // set by imgui()
    Snapping                 m_snapping{Snapping::on}; // its own state, apart from the Timeline window
    Drag_mode                m_drag_mode{Drag_mode::none};
    ImVec2                   m_drag_start_px{0.0f, 0.0f};
    Live_edit_token          m_drag_edit;
    Curve_point              m_pressed_point{};
    bool                     m_pressed_point_was_selected{false};
    int                      m_hovered_point{-1}; // index into m_visible_points, -1 = none

    // Initial (time, value) of each selected point at drag start, parallel
    // to m_selection.
    std::vector<ImVec2> m_drag_initial;

    // Undo snapshots of the samplers affected by the current gesture.
    std::vector<erhe::scene::Animation_sampler_state> m_edit_before;

    // Tangent handles of the selected cubic keys (rebuilt each frame,
    // capacity kept) and the one a move_handle drag holds.
    std::vector<Tangent_handle> m_tangent_handles;
    int                         m_hovered_handle{-1}; // index into m_tangent_handles, -1 = none
    Tangent_handle              m_dragged_handle{};

    // Scratch: all visible curve points of the current frame and their pixel
    // positions (rebuilt each frame, capacity kept).
    std::vector<Curve_point> m_visible_points;
    std::vector<ImVec2>      m_visible_point_px;

    float m_channel_pane_width{260.0f};
};

}
