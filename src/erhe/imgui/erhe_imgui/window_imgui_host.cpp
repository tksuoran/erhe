// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_graphics/surface.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_window/window.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <utility>

namespace erhe::imgui {

using erhe::graphics::Render_pass;
using erhe::graphics::Texture;

Window_imgui_host::Window_imgui_host(
    Imgui_renderer&                 imgui_renderer,
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    erhe::window::Context_window&   context_window,
    erhe::utility::Debug_label      debug_label
)
    : Imgui_host       {rendergraph, imgui_renderer, debug_label, true, imgui_renderer.get_font_atlas()}
    , m_context_window {context_window}
    , m_graphics_device{graphics_device}
    , m_finger_mouse   {*m_imgui_context, m_item_recorder}
{
    // Viewport rendering nodes connect their viewport_texture output to this
    // input to ensure they execute before ImGui compositing samples their textures
    register_input("viewport texture", erhe::rendergraph::Rendergraph_node_key::viewport_texture);

    imgui_renderer.use_as_backend_renderer_on_context(m_imgui_context);
    add_layout_font_size_handler();

    ImGuiIO& io     = m_imgui_context->IO;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    io.BackendPlatformUserData = this;
    io.BackendPlatformName = "imgui_impl_erhe";
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors; // Backend Platform supports honoring GetMouseCursor() value to change the OS cursor shape.

    // NOTE: Imgui_renderer::use_as_backend_renderer_on_context() adds more BackendFlags,
    // ImGuiBackendFlags_RendererHasTextures and ImGuiBackendFlags_RendererHasVtxOffset

    // TODO Update monitors

    // Our mouse update function expect PlatformHandle to be filled for the main viewport
    ImGuiViewport* main_viewport = ImGui::GetMainViewport();
    main_viewport->PlatformHandle = this;

    ImGui::SetCurrentContext(nullptr);

    const int width  = m_context_window.get_width();
    const int height = m_context_window.get_height();
    update_render_pass(width, height);
}

void Window_imgui_host::update_render_pass(int width, int height)
{
    // The swapchain render pass bakes the color format; it changes with the
    // window's dynamic range (Surface::request_dynamic_range).
    const erhe::dataformat::Format color_format = m_graphics_device.get_surface_color_format();
    if (
        m_render_pass &&
        (m_render_pass->get_render_target_width () == width) &&
        (m_render_pass->get_render_target_height() == height) &&
        (m_render_pass_color_format == color_format)
    )
    {
        return;
    }
    m_render_pass_color_format = color_format;

    // Tear down the timer before its render pass.
    m_gpu_timer.reset();
    m_render_pass.reset();
    erhe::graphics::Render_pass_descriptor render_pass_descriptor;
    render_pass_descriptor.swapchain = m_graphics_device.get_surface()->get_swapchain();
    // Headless (surfaceless) builds have no public Swapchain; the Vulkan
    // backend resolves the emulated swapchain from this surface instead. The
    // real WSI path keeps using the non-null swapchain above and ignores this.
    render_pass_descriptor.surface   = m_graphics_device.get_surface();
    render_pass_descriptor.color_attachments[0].load_action    = erhe::graphics::Load_action::Clear;
    render_pass_descriptor.color_attachments[0].clear_value[0] = 0.0;
    render_pass_descriptor.color_attachments[0].clear_value[1] = 0.0;
    render_pass_descriptor.color_attachments[0].clear_value[2] = 0.0;
    render_pass_descriptor.color_attachments[0].clear_value[3] = 0.0;
    render_pass_descriptor.color_attachments[0].usage_before   = erhe::graphics::Image_usage_flag_bit_mask::present;
    render_pass_descriptor.color_attachments[0].layout_before  = erhe::graphics::Image_layout::present_src;
    render_pass_descriptor.color_attachments[0].usage_after    = erhe::graphics::Image_usage_flag_bit_mask::present;
    render_pass_descriptor.color_attachments[0].layout_after   = erhe::graphics::Image_layout::present_src;
    render_pass_descriptor.depth_attachment    .load_action    = erhe::graphics::Load_action::Dont_care;
    // Swapchain depth has no user-controlled stencil aspect: the Vulkan and
    // Metal backends both gate stencil routing on stencil_attachment.is_defined(),
    // and we never set stencil_attachment.texture for an imgui swapchain pass.
    // Setting load_action here would be silently dropped, so leave it at the
    // default and rely on the backend's DONT_CARE fallback.
    render_pass_descriptor.render_target_width  = width;
    render_pass_descriptor.render_target_height = height;
    render_pass_descriptor.debug_label          = erhe::utility::Debug_label{"Window_imgui_host Render_pass"};
    m_render_pass = std::make_unique<erhe::graphics::Render_pass>(m_graphics_device, render_pass_descriptor);
    m_gpu_timer   = std::make_unique<erhe::graphics::Gpu_timer>(*m_render_pass.get(), "Window ImGui");
}

Window_imgui_host::~Window_imgui_host() noexcept
{
}

void Window_imgui_host::process_events(const float dt_s, const int64_t time_ns)
{
    ERHE_PROFILE_FUNCTION();

    if (m_is_frame_missing) {
        m_finger_mouse.on_frame_missed(); // of the last call
    }
    m_is_frame_missing = true;
    m_this_frame_dt_s += dt_s;
    m_finger_mouse.set_pending_time(m_this_frame_dt_s);
    static_cast<void>(time_ns); // TODO filter event processing based on time

    // Process input events from the context window
    std::vector<erhe::window::Input_event>& input_events = m_context_window.get_input_events();
    if (input_events.empty()) {
        SPDLOG_LOGGER_TRACE(log_frame, "Window_imgui_host - no input events");
    }
    for (erhe::window::Input_event& input_event : input_events) {
        //// if (input_event.timestamp_ns > time_ns) {
        ////     break;
        //// }
        if (!input_event.handled) {
            dispatch_input_event(input_event);
            SPDLOG_LOGGER_TRACE(log_frame, "Window_imgui_host handled {}", input_event.describe());
            SPDLOG_LOGGER_TRACE(log_input_events, "Window_imgui_host handled {}", input_event.describe());
        } else {
            SPDLOG_LOGGER_TRACE(log_input_events, "Window_imgui_host skipped already handled {}", input_event.describe());
        }
    }
}

auto Window_imgui_host::on_finger_event(const erhe::window::Input_event& input_event) -> bool
{
    return m_finger_mouse.on_finger_event(input_event.u.finger_event, m_finger_window_ids) == Finger_owner::imgui;
}

void Window_imgui_host::begin_imgui_frame()
{
    ERHE_PROFILE_FUNCTION();

    /// auto* glfw_window    = m_context_window.get_glfw_window();

    const int  width     = m_context_window.get_width();
    const int  height    = m_context_window.get_height();
    const bool visible   = true;  //// TODO glfwGetWindowAttrib(glfw_window, GLFW_VISIBLE  ) == GLFW_TRUE;
    const bool iconified = false; ////      glfwGetWindowAttrib(glfw_window, GLFW_ICONIFIED) == GLFW_TRUE;

    if ((width < 1) || (height < 1) || !visible || iconified) {
        m_is_visible = false;
        return;
    }
    m_is_visible       = true;
    m_is_frame_missing = false;
    // The swapchain render pass follows the window size in the render
    // phase (update_render_pass from execute_rendergraph_node's caller).

    ImGuiIO& io = m_imgui_context->IO;
    io.DisplaySize = ImVec2{static_cast<float>(width), static_cast<float>(height)};
    io.DeltaTime   = m_this_frame_dt_s > 0.0f ? m_this_frame_dt_s : static_cast<float>(1.0 / 60.0);

    // ImGui_ImplGlfw_UpdateMouseCursor
    const auto cursor = static_cast<erhe::window::Mouse_cursor>(ImGui::GetMouseCursor());
    m_context_window.set_cursor(cursor);

    if (m_is_style_pending) {
        m_is_style_pending = false;
        apply_style();
    }
    update_imgui_ini();
    update_input_trickling(*m_imgui_context);
    m_finger_mouse.update(m_context_window.get_scale_factor());
    begin_item_recording();

    SPDLOG_LOGGER_TRACE(log_frame, "ImGui::NewFrame()");
    ImGui::NewFrame();

    ImFont* font = m_imgui_renderer.primary_font();
    ImGui::PushFont(
        font,
        m_imgui_renderer.get_imgui_settings().scale_factor *
        m_imgui_renderer.get_imgui_settings().font_size
    );

    if (m_root_window == Root_window::dock_space) {
        draw_root_window();
    }

    m_request_cursor_relative_hold = false;
}

void Window_imgui_host::draw_root_window()
{
    const int   width             = m_context_window.get_width();
    const int   height            = m_context_window.get_height();
    const float status_bar_height = ImGui::GetFrameHeight();

    // Root window
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGuiWindowFlags window_flags =
        ImGuiWindowFlags_NoDocking             |
        ImGuiWindowFlags_NoTitleBar            |
        ImGuiWindowFlags_NoCollapse            |
        ImGuiWindowFlags_NoScrollbar           |
        ImGuiWindowFlags_NoResize              |
        ImGuiWindowFlags_NoMove                |
        ImGuiWindowFlags_NoBringToFrontOnFocus | 
        ImGuiWindowFlags_NoNavFocus            |
        ImGuiWindowFlags_MenuBar;
    // With a transparent window the desktop shows wherever no window or viewport covers it.
    const bool transparent_window = m_context_window.get_window_configuration().framebuffer_transparency;
    if (transparent_window) {
        window_flags |= ImGuiWindowFlags_NoBackground;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    // Zero padding so content (dockspace + status bar) fits the window exactly;
    // with non-zero padding the root window overflows by the padding amount and
    // becomes scrollable with the mouse wheel.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});
    ImGui::Begin("erhe root window", nullptr, window_flags);
    ImGui::PopStyleVar(3);

    // Menu
    if (m_begin_callback) {
        m_begin_callback(*this);
    }

    // Dockspace
    m_root_dock_id = ImGui::GetID(0);
    if (m_dock_layout_callback) {
        const ImVec2 available_size{static_cast<float>(width), static_cast<float>(height) - status_bar_height};
        m_dock_layout_callback(*this, available_size);
    }
    if (!m_dock_operations.empty()) {
        // Swapped out first: an operation may queue a follow-up operation.
        m_running_dock_operations.swap(m_dock_operations);
        for (Dock_operation& operation : m_running_dock_operations) {
            operation(*this);
        }
        m_running_dock_operations.clear();
    }
    if (m_loaded_font_size > 0.0f) {
        const float loaded_font_size = std::exchange(m_loaded_font_size, 0.0f);
        if ((m_style_font_size > 0.0f) && (loaded_font_size != m_imgui_renderer.get_ui_font_size())) {
            m_layout_scaler.capture_loaded(m_root_dock_id);
            m_captured_font_size = loaded_font_size;
            m_is_layout_pending  = true;
        }
    }
    if (m_is_layout_pending) {
        m_is_layout_pending = false;
        const ImVec2 available = ImGui::GetContentRegionAvail();
        m_layout_scaler.apply(ImVec2{available.x, available.y - status_bar_height}, m_imgui_renderer.get_ui_font_size() / m_captured_font_size);
    }
    // PassthruCentralNode fills the dockspace under docked windows with WindowBg; transparent when the window is.
    if (transparent_window) {
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.0f, 0.0f, 0.0f, 0.0f});
    }
    ImGui::DockSpace(m_root_dock_id, ImVec2{0.0f, -status_bar_height}, ImGuiDockNodeFlags_PassthruCentralNode);
    if (transparent_window) {
        ImGui::PopStyleColor();
    }

    // Status bar
    ImGui::SetCursorPos(ImVec2{0.0f, viewport->Size.y - status_bar_height});
    // Inset the content horizontally by one bar height: the bottom corners
    // of a macOS window are rounded and clip glyphs placed at the edges.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{status_bar_height, 0.0f});
    ImGui::BeginChild(
        "StatusBar",
        ImVec2{viewport->Size.x, status_bar_height},
        ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
    );
    ImGui::PopStyleVar();
    if (m_status_bar_callback) {
        m_status_bar_callback(*this);
    }
    ImGui::EndChild();

    ImGui::End();
}

void Window_imgui_host::end_imgui_frame()
{
    SPDLOG_LOGGER_TRACE(log_frame, "Window_imgui_host::end_imgui_frame()");

    m_context_window.set_cursor_relative_hold(m_request_cursor_relative_hold);

    ImGui::PopFont();
    ImGui::EndFrame();
    ImGui::Render();
    end_item_recording();
    m_this_frame_dt_s = 0.0f;
    m_finger_mouse.set_pending_time(0.0);
}

auto Window_imgui_host::get_time_to_next_frame() const -> std::optional<float>
{
    if (m_finger_mouse.is_busy() || is_item_recording_requested() || !m_imgui_context->InputEventsQueue.empty()) {
        return 0.0f;
    }
    return get_time_to_cursor_blink(*m_imgui_context);
}

auto Window_imgui_host::is_visible() const -> bool
{
    return m_is_visible;
}

void Window_imgui_host::set_text_input_area(int x, int y, int w, int h)
{
    m_context_window.set_text_input_area(x, y, w, h);
}

void Window_imgui_host::start_text_input()
{
    m_context_window.start_text_input();
}

void Window_imgui_host::stop_text_input()
{
    m_context_window.stop_text_input();
}

void Window_imgui_host::execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();

    // The frame's draw data copy: made by the main thread's ImGui phase,
    // which may run while this frame renders. No ImGui context is touched
    // here: the copy and the texture requests are all this node reads.
    m_imgui_renderer.wait_for_draw_data();

    if (!m_render_pass) {
        return;
    }

    // Process pending ImGui texture create/update/destroy BEFORE opening
    // the render pass -- Blit_command_encoder (used for texture uploads)
    // cannot record inside a Vulkan render pass.
    m_imgui_renderer.update_draw_data_textures(command_buffer);

    erhe::graphics::Render_command_encoder render_encoder = m_graphics_device.make_render_command_encoder(command_buffer);
    erhe::graphics::Scoped_render_pass scoped_render_pass{*m_render_pass.get(), command_buffer};
    // This host renders directly into the swapchain image, so it must apply the
    // presentation pre-rotation (Android landscape on a portrait-native panel)
    // and the swapchain's output transfer.
    const Imgui_output_transfer output = make_imgui_output_transfer(
        m_graphics_device.get_surface_output_transfer(),
        m_context_window.get_hdr_state().sdr_white_level
    );
    m_imgui_renderer.render_draw_data(render_encoder, *m_render_pass, get_draw_data(), m_graphics_device.get_surface_transform(), output);
}

auto Window_imgui_host::get_viewport() const -> erhe::math::Viewport
{
    return erhe::math::Viewport{
        .x      = 0,
        .y      = 0,
        .width  = m_context_window.get_width(),
        .height = m_context_window.get_height()
    };
}

void Window_imgui_host::set_root_window(const Root_window root_window)
{
    m_root_window = root_window;
    if (root_window == Root_window::dock_space) {
        m_imgui_context->IO.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    } else {
        m_imgui_context->IO.ConfigFlags &= ~ImGuiConfigFlags_DockingEnable;
    }
}

void Window_imgui_host::set_status_bar_callback(const std::function<void(Window_imgui_host& host)>& callback)
{
    m_status_bar_callback = callback;
}

void Window_imgui_host::set_dock_layout_callback(Dock_layout_callback callback)
{
    m_dock_layout_callback = std::move(callback);
}

void Window_imgui_host::enable_ui_scaling(const float style_font_size)
{
    m_style_font_size  = style_font_size;
    m_base_style       = m_imgui_context->Style;
    m_ui_scale         = m_imgui_renderer.get_ui_font_size() / style_font_size;
    m_is_style_pending = true;
}

void Window_imgui_host::on_ui_font_size_changed(const float old_font_size, const float new_font_size, const Layout_scaling layout_scaling)
{
    if (m_style_font_size == 0.0f) {
        return;
    }
    m_ui_scale         = new_font_size / m_style_font_size;
    m_is_style_pending = true;
    if (layout_scaling == Layout_scaling::keep) {
        return;
    }
    // A layout still to be scaled is not captured again: it does not have the old font size yet.
    if (!m_is_layout_scaling_open && !m_is_layout_pending) {
        m_captured_font_size = old_font_size;
        capture_layout();
    }
    m_is_layout_pending = true;
}

void Window_imgui_host::begin_layout_scaling()
{
    if (m_style_font_size == 0.0f) {
        return;
    }
    m_is_layout_scaling_open = true;
    if (!m_is_layout_pending) {
        m_captured_font_size = m_imgui_renderer.get_ui_font_size();
        capture_layout();
    }
}

void Window_imgui_host::end_layout_scaling()
{
    m_is_layout_scaling_open = false;
}

// The layout file has the font size that its layout is for
void Window_imgui_host::add_layout_font_size_handler()
{
    ImGuiSettingsHandler handler;
    handler.TypeName   = "UiFont";
    handler.TypeHash   = ImHashStr(handler.TypeName);
    handler.UserData   = this;
    handler.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler* const self, const char*) -> void* { return self->UserData; };
    handler.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* const entry, const char* const line) -> void {
        float size = 0.0f;
        if ((std::sscanf(line, "Size=%f", &size) == 1) && (size >= 1.0f) && (size <= 1000.0f)) {
            static_cast<Window_imgui_host*>(entry)->m_loaded_font_size = size;
        }
    };
    handler.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* const self, ImGuiTextBuffer* const buffer) -> void {
        const Window_imgui_host& host = *static_cast<const Window_imgui_host*>(self->UserData);
        if (host.m_style_font_size > 0.0f) {
            buffer->appendf("[%s][Layout]\nSize=%g\n\n", self->TypeName, host.m_imgui_renderer.get_ui_font_size());
        }
    };
    ImGui::AddSettingsHandler(&handler);
}

void Window_imgui_host::capture_layout()
{
    Scoped_imgui_context imgui_context{*this};
    m_layout_scaler.capture(m_root_dock_id);
}

void Window_imgui_host::apply_style()
{
    ImGuiStyle& current = m_imgui_context->Style;
    ImGuiStyle  scaled  = make_scaled_style(m_base_style, m_ui_scale);
    // Not sizes: ImGui sets the font fields, and the style editor changes colors.
    scaled.FontSizeBase           = current.FontSizeBase;
    scaled.FontScaleMain          = current.FontScaleMain;
    scaled.FontScaleDpi           = current.FontScaleDpi;
    scaled._NextFrameFontSizeBase = current._NextFrameFontSizeBase;
    std::copy(std::begin(current.Colors), std::end(current.Colors), std::begin(scaled.Colors));
    current = scaled;
}

void Window_imgui_host::queue_dock_operation(Dock_operation operation)
{
    m_dock_operations.push_back(std::move(operation));
}

}  // namespace erhe::imgui
