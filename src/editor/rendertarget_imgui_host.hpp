#pragma once

#include "erhe_imgui/imgui_host.hpp"
#include "renderers/prepared_frame_values.hpp"

#include <memory>
#include <string>

namespace erhe::graphics {
    class Command_buffer;
    class Gpu_timer;
}
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_window;
    class Imgui_windows;
}
namespace erhe::rendergraph {
    class Rendergraph;
}

namespace editor {

class App_context;
class Headset_view;
class Rendertarget_mesh;
class Rendertarget_view;

class Rendertarget_imgui_host : public erhe::imgui::Imgui_host
{
public:
    Rendertarget_imgui_host(
        erhe::imgui::Imgui_renderer&    imgui_renderer,
        erhe::rendergraph::Rendergraph& rendergraph,
        App_context&                    context,
        Rendertarget_view&              view,
        erhe::utility::Debug_label      debug_label,
        bool                            imgui_ini = true
    );
    virtual ~Rendertarget_imgui_host() noexcept;

    // Implements Imgui_host
    auto get_scale_value    () const -> float             override;
    auto is_visible         () const -> bool              override;
    void begin_imgui_frame  ()                            override;
    void process_events     (float dt_s, int64_t time_ns) override;
    void end_imgui_frame    ()                            override;
    void set_text_input_area(int x, int y, int w, int h)  override;
    void start_text_input   ()                            override;
    void stop_text_input    ()                            override;

    // Implements Rendergraph_node
    void prepare_rendergraph_node(uint64_t frame_index) override;
    void execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer) override;

    // Implements Input_event_handler
#if defined(ERHE_XR_LIBRARY_OPENXR)
    auto on_xr_boolean_event (const erhe::window::Input_event&) -> bool override;
    auto on_xr_float_event   (const erhe::window::Input_event&) -> bool override;
    auto on_xr_vector2f_event(const erhe::window::Input_event&) -> bool override;
#endif

    [[nodiscard]] auto get_mutable_style() -> ImGuiStyle&; // style = imgui_context->Style;
    [[nodiscard]] auto get_style        () const -> const ImGuiStyle&; // style = imgui_context->Style;

    auto get_consumer_input_texture (int key, int depth = 0) const -> std::shared_ptr<erhe::graphics::Texture> override;
    auto get_producer_output_texture(int key, int depth = 0) const -> std::shared_ptr<erhe::graphics::Texture> override;

private:
    // What the render phase of one frame draws into: the view's scene
    // rendertarget mesh (its render pass and texture), copied by the prepare
    // phase of the frame. The copy keeps the mesh alive through the render
    // phase when the view is destroyed meanwhile (the main thread closes
    // the scene while the frame renders; the node itself is retired until
    // the frame rendered, doc/erhe/rendergraph.md "Node lifetime"). Null in
    // the OpenXR quad composition layer path, which draws through m_view.
    class Frame_target
    {
    public:
        std::shared_ptr<Rendertarget_mesh> mesh;
    };

    App_context&                        m_app_context;
    Rendertarget_view*                  m_view{nullptr};
    Prepared_frame_values<Frame_target> m_frame_target;
    float              m_last_mouse_x{0.0f};
    float              m_last_mouse_y{0.0f};
    // Right trigger analog value > 0 acts as the ImGui right mouse button
    // on this quad (see on_xr_float_event); tracks the press edge so the
    // release is delivered even after the cursor leaves the quad.
    bool               m_trigger_right_button_down{false};
    bool               m_trigger_pressed{false}; // at the previous poll
    bool               m_is_visible{false};
    float              m_this_frame_dt_s{0.0};
    int64_t            m_time_ns{};
    // GPU time of execute_rendergraph_node(): texture updates, the ImGui
    // pass and the rendertarget mesh mipmaps / quad layer release.
    std::string                                m_gpu_timer_label;
    std::unique_ptr<erhe::graphics::Gpu_timer> m_gpu_timer;
};

}
