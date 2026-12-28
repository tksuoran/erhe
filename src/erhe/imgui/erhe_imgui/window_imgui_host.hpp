#pragma once

#include "erhe_imgui/finger_mouse.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/ui_layout_scaler.hpp"
#include "erhe_rendergraph/rendergraph_node.hpp"
#include "erhe_dataformat/dataformat.hpp"
#include "erhe_math/viewport.hpp"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace erhe::graphics {
    class Device;
    class Gpu_timer;
    class Render_pass;
    class Swapchain;
}
namespace erhe::window { class Context_window; }

namespace erhe::imgui {

class Imgui_renderer;

// What the host puts under the windows
enum class Root_window : unsigned int {
    dock_space = 0, // a menu bar, the dock space and a status bar
    none            // no docking either: each window has its own place
};

// Imgui_host which displays Imgui_window instance into (glfw) Window.
class Window_imgui_host : public Imgui_host
{
public:
    Window_imgui_host(
        Imgui_renderer&                 imgui_renderer,
        erhe::graphics::Device&         graphics_device,
        erhe::rendergraph::Rendergraph& rendergraph,
        erhe::window::Context_window&   context_window,
        erhe::utility::Debug_label      debug_label
    );
    ~Window_imgui_host() noexcept override;

    // Implements Rendergraph_node
    void execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer) override;

    // Called each frame before ImGui::DockSpace(). The callback is responsible for
    // deciding whether the layout needs to be (re)built, for any multi-frame
    // measurement passes, and for the actual DockBuilder operations. The host only
    // provides the root dock id and the available size.
    using Dock_layout_callback = std::function<void(Window_imgui_host& host, ImVec2 available_size)>;

    [[nodiscard]] auto get_viewport() const -> erhe::math::Viewport;
    void set_root_window            (Root_window root_window);
    void set_status_bar_callback    (const std::function<void(Window_imgui_host& host)>& callback);
    void set_dock_layout_callback   (Dock_layout_callback callback);

    // Queues a one-shot DockBuilder operation. It runs on the next frame just
    // before ImGui::DockSpace(), after the dock layout callback - the point of
    // the frame where the dock tree may be rebuilt - and is then discarded.
    using Dock_operation = std::function<void(Window_imgui_host& host)>;
    void queue_dock_operation       (Dock_operation operation);

    // The style of the context, as it is now, is for a UI font of this many pixels: from here on its sizes and the
    // layout follow the font size (doc/erhe/imgui.md "UI scale").
    void enable_ui_scaling          (float style_font_size);

    // Implements Imgui_host
    void on_ui_font_size_changed(float old_font_size, float new_font_size, Layout_scaling layout_scaling) override;
    void begin_layout_scaling() override;
    void end_layout_scaling  () override;
    void begin_imgui_frame  ()                            override;

    // Render phase, before the rendergraph executes: (re)creates the
    // swapchain render pass this host renders into when the window size
    // changed (the application passes the size its prepare phase saw; the
    // swapchain itself follows the same size through begin_swapchain).
    void update_render_pass(int width, int height);
    void process_events     (float dt_s, int64_t time_ns) override;
    void end_imgui_frame    ()                            override;
    auto is_visible         () const -> bool              override;

    // For a program that draws on demand: when ImGui needs a frame without an event, 0 for at once: a finger that is
    // down or has steps left, input or a recording that waits, the text cursor. Empty when there is nothing; after process_events().
    [[nodiscard]] auto get_time_to_next_frame() const -> std::optional<float>;
    void set_text_input_area(int x, int y, int w, int h)  override;
    void start_text_input   ()                            override;
    void stop_text_input    ()                            override;

    // Implements Input_event_handler: handled when ImGui has the finger, from its down event to its last
    auto on_finger_event    (const erhe::window::Input_event& input_event) -> bool override;

private:
    void draw_root_window   ();
    void capture_layout();
    void apply_style   ();
    void add_layout_font_size_handler();

    erhe::window::Context_window&                m_context_window;
    erhe::graphics::Device&                      m_graphics_device;
    std::unique_ptr<erhe::graphics::Render_pass> m_render_pass;
    erhe::dataformat::Format                     m_render_pass_color_format{erhe::dataformat::Format::format_undefined};
    std::unique_ptr<erhe::graphics::Gpu_timer>   m_gpu_timer;
    Finger_mouse                                 m_finger_mouse;
    Root_window                                  m_root_window        {Root_window::dock_space};
    bool                                         m_is_visible         {false};
    bool                                         m_is_frame_missing   {false}; // since the last process_events()
    float                                        m_this_frame_dt_s    {0.0f};
    std::function<void(Window_imgui_host& host)> m_status_bar_callback{};
    Dock_layout_callback                         m_dock_layout_callback{};
    std::vector<Dock_operation>                  m_dock_operations;
    std::vector<Dock_operation>                  m_running_dock_operations;

    float            m_style_font_size         {0.0f}; // 0: no UI scaling
    ImGuiStyle       m_base_style;
    bool             m_is_style_pending        {false};
    Ui_layout_scaler m_layout_scaler;
    float            m_captured_font_size      {0.0f};
    bool             m_is_layout_scaling_open  {false}; // between begin_layout_scaling() and end_layout_scaling()
    bool             m_is_layout_pending       {false};
    float            m_loaded_font_size        {0.0f}; // of a layout that was read and not compared with the font yet
};

} // namespace erhe::imgui
