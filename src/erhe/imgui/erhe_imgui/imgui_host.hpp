#pragma once

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_rendergraph/rendergraph_node.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

namespace erhe::window {
    class Key_event;
    class Char_event;
    class Window_focus_event;
    class Cursor_enter_event;
    class Mouse_move_event;
    class Mouse_button_event;
    class Mouse_wheel_event;
}

namespace erhe::imgui {

class Imgui_renderer;
enum class Layout_scaling : unsigned int;

// Inverse of the erhe -> ImGui input mapping Imgui_host feeds ImGui with:
// the erhe::window::Keycode for an ImGuiKey (Key_unknown when erhe has
// none), and the erhe::window::Mouse_button for an ImGui mouse button index
// (Mouse_button_none when erhe has none).
[[nodiscard]] auto to_erhe_keycode     (ImGuiKey key) -> erhe::window::Keycode;
[[nodiscard]] auto to_erhe_mouse_button(int imgui_mouse_button) -> erhe::window::Mouse_button;

// One draw list of an Imgui_draw_data_copy: its ranges in the copy's flat
// vertex, index and command vectors.
class Imgui_draw_list_range
{
public:
    std::size_t vertex_offset {0};
    std::size_t vertex_count  {0};
    std::size_t index_offset  {0};
    std::size_t index_count   {0};
    std::size_t command_offset{0};
    std::size_t command_count {0};
};

// What the render thread draws of one ImGui context in one frame: a deep
// copy of the context's ImDrawData, made by the ImGui phase right after
// ImGui::Render() (Imgui_renderer::copy_draw_data), so the next frame's
// NewFrame() .. Render() can rewrite the live draw data while this frame
// renders. The commands carry their resolved texture ids (no ImTextureData
// pointer) and no callbacks. Each Imgui_host keeps one per device frame in
// flight; the vectors are cleared and refilled with their capacity kept.
class Imgui_draw_data_copy
{
public:
    uint64_t                           frame_index      {0};     // device frame the copy was made for
    bool                               is_frame_stamped {false}; // false until the first copy
    bool                               valid            {false}; // false when the context rendered no draw data this frame
    ImVec2                             display_pos      {};
    ImVec2                             display_size     {};
    ImVec2                             framebuffer_scale{};
    std::vector<ImDrawVert>            vertices;
    std::vector<ImDrawIdx>             indices;
    std::vector<ImDrawCmd>             commands;
    std::vector<Imgui_draw_list_range> draw_lists;
};

// Base class for derived Imgui_host classes - where ImGui windows can be hosted.
//
// - Current Imgui_host classes are Window_imgui_host and Rendertarget_imgui_host.
// - Every Imgui_window must be hosted in exactly one Imgui_host.
// - Each Imgui_host maintains a separate ImGui context.
// - Each Imgui_host is a Rendergraph_node and as such must implement
//   execute_rendergraph_node() method for rendering ImGui data with
//   Imgui_renderer::render_draw_data().
class Imgui_host : public erhe::rendergraph::Rendergraph_node, public erhe::window::Input_event_handler
{
public:
    Imgui_host(
        erhe::rendergraph::Rendergraph& rendergraph,
        Imgui_renderer&                 imgui_renderer,
        erhe::utility::Debug_label      debug_label,
        bool                            imgui_ini,
        ImFontAtlas*                    font_atlas
    );
    ~Imgui_host() noexcept override;

    virtual void begin_imgui_frame  () = 0;
    virtual void process_events     (float dt_s, int64_t time_ns) = 0;
    virtual void end_imgui_frame    () = 0;
    virtual void set_text_input_area(int x, int y, int w, int h) = 0;
    virtual void start_text_input   () = 0;
    virtual void stop_text_input    () = 0;

    void set_begin_callback(const std::function<void(Imgui_host& viewport)>& callback);

    [[nodiscard]] virtual auto is_visible     () const -> bool = 0; // TODO XXX FIX
    [[nodiscard]] virtual auto get_scale_value() const -> float;

    // Called by Imgui_renderer. A host scales its style and layout only when it was set up for that (Window_imgui_host).
    virtual void on_ui_font_size_changed(float old_font_size, float new_font_size, Layout_scaling layout_scaling);
    virtual void begin_layout_scaling   ();
    virtual void end_layout_scaling     ();

    // Factor of the sizes in pixels that the code of the windows states; 1 in a host that does not scale
    [[nodiscard]] auto get_ui_scale() const -> float;

    [[nodiscard]] auto name                       () const -> const std::string&;
    [[nodiscard]] auto want_capture_keyboard      () const -> bool;
    // An Escape press while a combo, menu or other popup is open: ImGui closes it at its next frame.
    [[nodiscard]] auto is_popup_escape            (const erhe::window::Input_event& input_event) const -> bool;
    [[nodiscard]] auto want_capture_mouse         () const -> bool;
    [[nodiscard]] auto get_window_request_keyboard() const -> bool;
    [[nodiscard]] auto get_window_request_mouse   () const -> bool;
    [[nodiscard]] auto has_cursor                 () const -> bool;
    [[nodiscard]] auto imgui_context              () const -> ImGuiContext*;
    [[nodiscard]] auto get_root_dock_id           () const -> ImGuiID;

    void update_input_request(bool request_keyboard, bool request_mouse);
    void request_cursor_relative_hold();
    // The windows drawn in this frame whose want_finger_events() is true
    void clear_finger_windows();
    void add_finger_window   (ImGuiID root_window_id);

    auto on_window_focus_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_cursor_enter_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_key_event         (const erhe::window::Input_event& input_event) -> bool override;
    auto on_text_event        (const erhe::window::Input_event& input_event) -> bool override;
    auto on_char_event        (const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_move_event  (const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_button_event(const erhe::window::Input_event& input_event) -> bool override;
    auto on_mouse_wheel_event (const erhe::window::Input_event& input_event) -> bool override;

    [[nodiscard]] auto get_mouse_position() const -> glm::vec2;
    [[nodiscard]] auto get_imgui_renderer() -> Imgui_renderer&;
    [[nodiscard]] auto get_imgui_context () -> ImGuiContext*;

    // Save / load this host's ImGui layout (window positions, sizes and docking)
    // to / from an explicit .ini path, independent of get_imgui_ini_path(). Used to
    // persist a per-scene window layout next to the scene file so that loading a
    // scene restores how its windows were docked when it was saved.
    void save_imgui_ini(const std::string& path);
    void load_imgui_ini(const std::string& path);

    // Path of the persisted layout ini; empty when this host does not persist
    // its layout. Under a read_only erhe::codegen::Config_persistence policy
    // the ini is read but never written.
    [[nodiscard]] auto get_imgui_ini_path() const -> const std::string&;

    // Replace the automatic layout ini path (derived from the debug label) with
    // an explicit one, or disable persistence with an empty path. Must be called
    // before this host's first imgui frame, so that saves are not split across
    // two files.
    void set_imgui_ini_path(const std::string& path);

    // Item recording (doc/erhe/imgui.md). A request arms
    // ImGuiContext::TestEngineHookItems for exactly the next NewFrame ..
    // Render of this host; the frame's records stay readable until the next
    // request. Recording is off in every other frame, so an unrequested frame
    // calls no hook at all - get_item_recorder().get_hook_call_count() is the
    // measurement of that.
    void request_item_recording();
    [[nodiscard]] auto is_item_recording_requested() const -> bool;

    // Draw data handoff (doc/erhe/imgui.md "Threading"). The ImGui phase
    // calls copy_draw_data() for every host after its ImGui::Render() (or
    // its skipped frame), with this host's context current; it fills the
    // slot of the frame the ImGui phase draws (Imgui_renderer::begin_frame).
    // The render thread's host node reads the slot of the frame it records
    // with get_draw_data(), which verifies the slot was filled for that
    // frame.
    void copy_draw_data();
    [[nodiscard]] auto get_draw_data() const -> const Imgui_draw_data_copy&;

    [[nodiscard]] auto get_item_recorder          () -> Imgui_item_recorder&;
    [[nodiscard]] auto get_item_recorder          () const -> const Imgui_item_recorder&;

protected:
    // Rendergraph_node: a released host leaves Imgui_renderer's host list at
    // once, so no ImGui phase draws it while the rendergraph keeps it retired
    // for a frame still to be rendered.
    void on_released() override;

    // Called by the derived host around its ImGui::NewFrame() ..
    // ImGui::Render() pair.
    void begin_item_recording();
    void end_item_recording  ();

    // Called by the derived host (with this host's ImGui context current)
    // right before ImGui::NewFrame(): reads the layout ini once, and writes it
    // when ImGui wants its settings saved (doc/erhe/imgui.md).
    void update_imgui_ini();

    std::function<void(Imgui_host& viewport)> m_begin_callback;
    std::string     m_imgui_ini_path;
    bool            m_imgui_ini_load_pending      {false};
    bool            m_has_cursor                  {false};
    bool            m_request_keyboard            {false}; // hovered window requests keyboard events
    bool            m_request_mouse               {false}; // hovered winodw requests mouse events
    bool            m_request_cursor_relative_hold{false};
    Imgui_renderer& m_imgui_renderer;
    ImGuiContext*   m_imgui_context{nullptr};
    ImGuiID         m_root_dock_id {0};
    float           m_ui_scale     {1.0f};

    std::vector<ImGuiID>              m_finger_window_ids;
    std::vector<Imgui_draw_data_copy> m_draw_data_frames; // one per device frame in flight

    Imgui_item_recorder m_item_recorder;
    bool                m_item_recording_requested{false};
    bool                m_item_recording_active   {false};
    // ImGuiContext::ItemUnclipByLog before a recorded frame set it; restored
    // after the frame (a log capture may have it set already).
    bool                m_item_unclip_saved       {false};

private:
    // Removes the host from Imgui_renderer's list, once (on_released() or
    // the destructor of a host that was never released through the
    // rendergraph deleter).
    void unregister_from_renderer();

    bool m_registered_with_renderer{false};
};

} // namespace erhe::imgui
