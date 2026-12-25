// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "rendertarget_imgui_host.hpp"

#include "ai_driver.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"
#include "rendertarget_mesh.hpp"
#include "rendertarget_view.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/headset.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/render_command_encoder.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

namespace editor {

Rendertarget_imgui_host::Rendertarget_imgui_host(
    erhe::imgui::Imgui_renderer&    imgui_renderer,
    erhe::rendergraph::Rendergraph& rendergraph,
    App_context&                    app_context,
    Rendertarget_view&              view,
    erhe::utility::Debug_label      debug_label,
    const bool                      imgui_ini
)
    : erhe::imgui::Imgui_host{
        rendergraph,
        imgui_renderer,
        debug_label,
        imgui_ini && !is_default_layout(),
        imgui_renderer.get_font_atlas()
    }
    , m_app_context{app_context}
    , m_view       {&view}
{
    register_output("rendertarget texture", erhe::rendergraph::Rendergraph_node_key::rendertarget_texture);

    m_frame_target.resize(rendergraph.get_graphics_device().get_number_of_frames_in_flight());
    m_gpu_timer_label = fmt::format("ImGui {}", get_debug_label().string_view());
    m_gpu_timer       = std::make_unique<erhe::graphics::Gpu_timer>(rendergraph.get_graphics_device(), m_gpu_timer_label.c_str());

    imgui_renderer.use_as_backend_renderer_on_context(m_imgui_context);

    ImGuiIO& io = m_imgui_context->IO;
    IM_ASSERT(io.BackendPlatformUserData == NULL && "Already initialized a platform backend!");
    io.ConfigFlags             = io.ConfigFlags & ~ImGuiConfigFlags_DockingEnable;
    io.DisplaySize             = ImVec2{m_view->get_width(), m_view->get_height()};
    io.FontDefault             = imgui_renderer.vr_primary_font();
    io.DisplayFramebufferScale = ImVec2{1.0f, 1.0f};
    io.MouseDrawCursor         = app_context.OpenXR;
    io.BackendPlatformUserData = this;
    io.BackendPlatformName     = "erhe rendertarget";
    io.MousePos                = ImVec2{-FLT_MAX, -FLT_MAX};
    io.MouseHoveredViewport    = 0;

    m_last_mouse_x = -FLT_MAX;
    m_last_mouse_y = -FLT_MAX;
}

Rendertarget_imgui_host::~Rendertarget_imgui_host() noexcept
{
}

template <typename T>
[[nodiscard]] inline auto as_span(const T& value) -> std::span<const T>
{
    return std::span<const T>(&value, 1);
}

auto Rendertarget_imgui_host::get_mutable_style() -> ImGuiStyle&
{
    return m_imgui_context->Style;
}

auto Rendertarget_imgui_host::get_style() const -> const ImGuiStyle&
{
    return m_imgui_context->Style;
}

auto Rendertarget_imgui_host::get_scale_value() const -> float
{
    return 2.0f;
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
auto Rendertarget_imgui_host::on_xr_boolean_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Xr_boolean_event& xr_boolean_event = input_event.u.xr_boolean_event;
    log_input->debug(
        "Rendertarget_imgui_host({}): on_xr_boolean_event action '{}' value {} has_cursor {}",
        get_debug_label().data(),
        (xr_boolean_event.action != nullptr) ? xr_boolean_event.action->name : "<null>",
        xr_boolean_event.value,
        m_has_cursor
    );
    if (!m_has_cursor) {
        return false; // TODO Is this needed? Should not be.
    }
    Headset_view* headset_view = m_app_context.headset_view;
    ERHE_VERIFY(headset_view != nullptr);
    erhe::xr::Headset* headset = headset_view->get_headset();
    ERHE_VERIFY(headset != nullptr);

    ImGuiIO& io = m_imgui_context->IO;

    const erhe::xr::Xr_actions* actions_right = headset->get_actions_right();
    const erhe::xr::Xr_actions* actions_left  = headset->get_actions_left();
    if ((actions_right== nullptr) && (actions_left == nullptr)) {
        return false;
    }

    // Right-click sources. The right trigger is the right button here (see
    // on_xr_float_event, trigger_value > 0) - it only acts on this quad
    // while the ray cursor is on it, so it does not collide with the
    // trigger's scene roles. thumbrest_touch and thumbstick_click were
    // right-click sources before, but a resting thumb toggles the thumbrest
    // touch sensor (opening context menus by itself - logcat-verified) and
    // the thumbstick click doubles as the ray-mode toggle, so both are gone.
    if (actions_right != nullptr) {
        erhe::xr::Xr_action_boolean* a_click = actions_right->a_click;
        if ((a_click != nullptr) && (xr_boolean_event.action == a_click)) {
            log_input->debug("Rendertarget_imgui_host({}): right a_click -> ImGui LEFT button {}", get_debug_label().data(), xr_boolean_event.value);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, xr_boolean_event.value);
            return true;
        }
    }

    if (actions_left != nullptr) {
        erhe::xr::Xr_action_boolean* menu_click = actions_left->menu_click;
        if ((menu_click != nullptr) && (xr_boolean_event.action == menu_click)) {
            log_input->debug("Rendertarget_imgui_host({}): left menu_click -> ImGui RIGHT button {}", get_debug_label().data(), xr_boolean_event.value);
            io.AddMouseButtonEvent(ImGuiMouseButton_Right, xr_boolean_event.value);
            return true;
        }
    }

    log_input->debug("Rendertarget_imgui_host({}): action not mapped to any ImGui mouse button", get_debug_label().data());
    return false;
}

auto Rendertarget_imgui_host::on_xr_float_event(const erhe::window::Input_event&) -> bool
{
    // The right trigger's right-mouse-button role is driven by polling the
    // trigger_value action state in begin_imgui_frame(), not by these
    // events: commands (e.g. Physics_tool.drag) also bind trigger_value and
    // can consume the event before this host sees it, which made the
    // event-driven right button fire only intermittently.
    return false;
}

auto Rendertarget_imgui_host::on_xr_vector2f_event(const erhe::window::Input_event& input_event) -> bool
{
    if (!m_has_cursor) {
        return false; // TODO Is this needed? Should not be.
    }

    Headset_view* headset_view = m_app_context.headset_view;
    ERHE_VERIFY(headset_view != nullptr);
    erhe::xr::Headset* headset = headset_view->get_headset();
    ERHE_VERIFY(headset != nullptr);

    erhe::xr::Xr_actions* actions_right = headset->get_actions_right();
    if (actions_right == nullptr) {
        return false;
    }

    erhe::xr::Xr_action_vector2f* r_thumbstick = actions_right->thumbstick;
    if (r_thumbstick == nullptr) {
        return false;
    }

    const erhe::window::Xr_vector2f_event& xr_vector2f_event = input_event.u.xr_vector2f_event;
    if (xr_vector2f_event.action != r_thumbstick) {
        return false;
    }

    if (xr_vector2f_event.x != 0.0f || xr_vector2f_event.y != 0.0f) {
        erhe::window::Input_event mouse_wheel_event{
            .type = erhe::window::Input_event_type::mouse_wheel_event,
            .timestamp_ns = input_event.timestamp_ns,
            .u = {
                .mouse_wheel_event = {
                    .x             = xr_vector2f_event.x * -0.25f,
                    .y             = xr_vector2f_event.y *  0.25f,
                    .modifier_mask = 0
                }
            }
        };
        on_mouse_wheel_event(mouse_wheel_event);
    }
    return true;
}
#endif

void Rendertarget_imgui_host::process_events(const float dt_s, const int64_t time_ns)
{
    m_this_frame_dt_s += dt_s;
    m_time_ns = time_ns;
}

auto Rendertarget_imgui_host::is_visible() const -> bool
{
    return m_is_visible;
}

void Rendertarget_imgui_host::begin_imgui_frame()
{
    if (m_view == nullptr) {
        m_is_visible = false;
        return;
    }
    m_is_visible = true;

#if defined(ERHE_XR_LIBRARY_OPENXR)
    m_view->update_headset_hand_tracking();

    auto& headset_view = *m_app_context.headset_view;
#endif
    const auto pointer = m_view->get_pointer();
    ImGuiIO& io = m_imgui_context->IO;

#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (!m_app_context.OpenXR) // TODO Figure out better way to combine different input methods
#endif
    {
        if (pointer.has_value()) {
            if (!has_cursor()) {
                on_cursor_enter_event(
                    erhe::window::Input_event{
                        .type = erhe::window::Input_event_type::cursor_enter_event,
                        .timestamp_ns = m_time_ns,
                        .u = {
                            .cursor_enter_event = {
                                .entered = true
                            }
                        }
                    }
                );
            }
            const auto position = pointer.value();
            if ((m_last_mouse_x != position.x) || (m_last_mouse_y != position.y)) {
                float dx = (m_last_mouse_x == -FLT_MAX) ? 0.0f : position.x - m_last_mouse_x;
                float dy = (m_last_mouse_y == -FLT_MAX) ? 0.0f : position.y - m_last_mouse_y;
                on_mouse_move_event(
                    erhe::window::Input_event{
                        .type = erhe::window::Input_event_type::mouse_move_event,
                        .timestamp_ns = m_time_ns,
                        .u = {
                            .mouse_move_event = {
                                .x = position.x,
                                .y = position.y,
                                .dx = dx,
                                .dy = dy,
                                .modifier_mask = 0
                            }
                        }
                    }
                );
                m_last_mouse_x = position.x;
                m_last_mouse_y = position.y;
            }

            // TODO Is there better way to route mouse button and other events here?
            // Process input events from the context window
            std::vector<erhe::window::Input_event>& input_events = m_app_context.context_window->get_input_events();
            for (erhe::window::Input_event& input_event : input_events) {
                // Do not process these events here
                switch (input_event.type) {
                    case erhe::window::Input_event_type::window_focus_event  :
                    case erhe::window::Input_event_type::cursor_enter_event  :
                    case erhe::window::Input_event_type::mouse_move_event    :
                    case erhe::window::Input_event_type::window_resize_event :
                    case erhe::window::Input_event_type::window_close_event  :
                    case erhe::window::Input_event_type::window_refresh_event:
                        continue;
                    default:
                        break;
                }

                if (!input_event.handled) {
                    dispatch_input_event(input_event);
                }
            }

        } else {
            if (has_cursor()) { // Check if last known mouse state is outdated
                on_cursor_enter_event(
                    erhe::window::Input_event{
                        .type = erhe::window::Input_event_type::cursor_enter_event,
                        .timestamp_ns = m_time_ns,
                        .u = {
                            .cursor_enter_event = {
                                .entered = false
                            }
                        }
                    }
                );
                m_last_mouse_x = -FLT_MAX;
                m_last_mouse_y = -FLT_MAX;
            }
        }
    }

#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (m_app_context.OpenXR) {
        erhe::xr::Headset* headset = headset_view.get_headset();
        ERHE_VERIFY(headset != nullptr);
        erhe::xr::Xr_actions* actions_left  = headset->get_actions_left();
        erhe::xr::Xr_actions* actions_right = headset->get_actions_right();
        erhe::xr::Xr_action_pose* left_aim_pose  = (actions_left  != nullptr) ? actions_left ->aim_pose : nullptr;
        erhe::xr::Xr_action_pose* right_aim_pose = (actions_right != nullptr) ? actions_right->aim_pose : nullptr;
        const bool use_right = (right_aim_pose != nullptr) && (right_aim_pose->location.locationFlags != 0);

        auto* pose = use_right ? right_aim_pose : left_aim_pose;
        // A press that began on the quad keeps its cursor.
        const bool holds_press = has_cursor() && (io.MouseDown[ImGuiMouseButton_Left] || io.MouseDown[ImGuiMouseButton_Right]);
        const bool is_covered  = !holds_press && headset_view.is_quad_view_covered(*m_view);
        if ((pose != nullptr) && m_view->is_quad_visible()) {
            const glm::vec3 controller_direction = headset_view.get_controller_ray_direction(*pose);

            // Mode-aware ray origin (controller aim pose, or the head-lamp
            // point in head-attached ray mode; camera offset applied inside)
            // so the HUD cursor lands where the visible controller ray
            // crosses the quad.
            const glm::vec3 ray_origin = headset_view.get_controller_ray_origin(*pose);
            const auto intersection = erhe::math::intersect_plane<float>(
                m_view->get_plane_world_normal(),
                m_view->get_plane_world_origin(),
                ray_origin,
                controller_direction
            );

            bool mouse_has_position{false};
            // TODO Duplication with Rendertarget_mesh::update_pointer()
            if (!is_covered && intersection.has_value() && (intersection.value() > 0.0f)) {
                const auto world_position      = ray_origin + intersection.value() * controller_direction;
                const auto window_position_opt = m_view->world_to_window(world_position);
                if (window_position_opt.has_value()) {
                    if (!has_cursor()) {
                        on_cursor_enter_event(
                            erhe::window::Input_event{
                                .type = erhe::window::Input_event_type::cursor_enter_event,
                                .timestamp_ns = m_time_ns,
                                .u = {
                                    .cursor_enter_event = {
                                        .entered = true
                                    }
                                }
                            }
                        );
                    }
                    mouse_has_position = true;
                    const auto position = window_position_opt.value();
                    if ((m_last_mouse_x != position.x) || (m_last_mouse_y != position.y)) {
                        float dx = (m_last_mouse_x == -FLT_MAX) ? 0.0f : position.x - m_last_mouse_x;
                        float dy = (m_last_mouse_y == -FLT_MAX) ? 0.0f : position.y - m_last_mouse_y;
                        on_mouse_move_event(
                            erhe::window::Input_event{
                                .type = erhe::window::Input_event_type::mouse_move_event,
                                .timestamp_ns = m_time_ns,
                                .u = {
                                    .mouse_move_event = {
                                        .x = position.x,
                                        .y = position.y,
                                        .dx = dx,
                                        .dy = dy,
                                        .modifier_mask = 0
                                    }
                                }
                            }
                        );
                        m_last_mouse_x = position.x;
                        m_last_mouse_y = position.y;
                    }

                    // Process input events from the context window
                    // Here we are interested in the XR input events
                    std::vector<erhe::window::Input_event>& input_events = m_app_context.context_window->get_input_events();
                    //if (input_events.empty()) {
                    //    SPDLOG_LOGGER_TRACE(log_frame, "Rendertarget_imgui_host - no input events");
                    //}
                    for (erhe::window::Input_event& input_event : input_events) {
                        if (!input_event.handled) {
                            dispatch_input_event(input_event);
                            SPDLOG_LOGGER_TRACE(log_rendertarget_imgui_windows, "Rendertarget_imgui_host processed {} - {}", input_event.describe(), input_event.handled ? "handled" : "stays unhandled");
                            SPDLOG_LOGGER_TRACE(log_input,                      "Rendertarget_imgui_host processed {} - {}", input_event.describe(), input_event.handled ? "handled" : "stays unhandled");
                        } else {
                            SPDLOG_LOGGER_TRACE(log_rendertarget_imgui_windows, "Rendertarget_imgui_host skipped already handled {}", input_event.describe());
                            SPDLOG_LOGGER_TRACE(log_input,                      "Rendertarget_imgui_host skipped already handled {}", input_event.describe());
                        }
                    }

                }
            }
            if (!mouse_has_position) {
                if (has_cursor()) {
                    on_cursor_enter_event(
                        erhe::window::Input_event{
                            .type = erhe::window::Input_event_type::cursor_enter_event,
                            .timestamp_ns = m_time_ns,
                            .u = {
                                .cursor_enter_event = {
                                    .entered = false
                                }
                            }
                        }
                    );
                    m_last_mouse_x = -FLT_MAX;
                    m_last_mouse_y = -FLT_MAX;
                    on_mouse_move_event(
                        erhe::window::Input_event{
                            .type = erhe::window::Input_event_type::mouse_move_event,
                            .timestamp_ns = m_time_ns,
                            .u = {
                                .mouse_move_event = {
                                    .x = -FLT_MAX,
                                    .y = -FLT_MAX,
                                    .dx = 0.0f,
                                    .dy = 0.0f,
                                    .modifier_mask = 0
                                }
                            }
                        }
                    );
                }
            }
        }

        // Right trigger analog value acts as the ImGui right mouse button
        // on this quad: pressed while value > 0, released at 0. The press
        // edge is accepted only while the ray cursor is on the quad, so a
        // trigger held from elsewhere presses nothing here; the
        // release edge is always delivered once this host owns the press,
        // so the button can not stay stuck down after the cursor leaves.
        // Polled from the action state rather than the XR float input
        // events: commands (e.g. Physics_tool.drag) also bind trigger_value
        // and can consume those events before this host sees them, which
        // made the event-driven right button fire only intermittently.
        {
            erhe::xr::Xr_action_float* trigger_value = (actions_right != nullptr) ? actions_right->trigger_value : nullptr;
            const float value =
                ((trigger_value != nullptr) && (trigger_value->state.isActive == XR_TRUE))
                    ? trigger_value->state.currentState
                    : 0.0f;
            const bool pressed = value > 0.0f;
            const bool press_edge = pressed && !m_trigger_pressed;
            m_trigger_pressed = pressed;
            if ((press_edge && m_has_cursor && !m_trigger_right_button_down) || (!pressed && m_trigger_right_button_down)) {
                m_trigger_right_button_down = pressed;
                log_input->debug(
                    "Rendertarget_imgui_host({}): right trigger_value {} -> ImGui RIGHT button {}",
                    get_debug_label().data(),
                    value,
                    pressed
                );
                io.AddMouseButtonEvent(ImGuiMouseButton_Right, pressed);
            }
        }
    }
#endif

    io.DeltaTime = m_this_frame_dt_s > 0.0f ? m_this_frame_dt_s : static_cast<float>(1.0 / 60.0);

    load_pending_imgui_ini();
    begin_item_recording();

    ImGui::NewFrame();
    ////ImGui::DockSpaceOverViewport(nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
    ImFont* font = m_imgui_renderer.primary_font();
    ImGui::PushFont(
        font,
        m_imgui_renderer.get_imgui_settings().scale_factor *
        m_imgui_renderer.get_imgui_settings().font_size
    );

    if (m_begin_callback) {
        m_begin_callback(*this);
    }
}

void Rendertarget_imgui_host::end_imgui_frame()
{
    //SPDLOG_LOGGER_TRACE(log_rendertarget_imgui_windows, "Rendertarget_imgui_host::end_imgui_frame()");

    // XR hover feedback: a one-pixel green outline over the finished ImGui
    // frame while the controller ray is on this quad. Drawn into the
    // rendertarget texture (foreground draw list, on top of every window),
    // so both presentation paths - scene rendertarget mesh and OpenXR quad
    // composition layer - show it without path-specific code.
    if (m_app_context.OpenXR && m_has_cursor && (m_view != nullptr)) {
        ImDrawList* const draw_list = ImGui::GetForegroundDrawList();
        // Half-pixel inset centers the one-pixel stroke on the edge pixel
        // rows/columns, keeping the outline crisp and fully inside the quad.
        draw_list->AddRect(
            ImVec2{0.5f, 0.5f},
            ImVec2{m_view->get_width() - 0.5f, m_view->get_height() - 0.5f},
            IM_COL32(0, 255, 0, 255),
            0.0f,
            1.0f,
            ImDrawFlags_None
        );
    }

    ImGui::PopFont();
    ImGui::EndFrame();
    ImGui::Render();
    end_item_recording();

    m_this_frame_dt_s = 0.0f;
}

void Rendertarget_imgui_host::set_text_input_area(int x, int y, int w, int h)
{
    static_cast<void>(x);
    static_cast<void>(y);
    static_cast<void>(w);
    static_cast<void>(h);
    //// TODO
    //// m_app_context_window.set_text_input_area(x, y, w, h);
}

void Rendertarget_imgui_host::start_text_input()
{
    //// TODO
    //// m_app_context_window.start_text_input();
}

void Rendertarget_imgui_host::stop_text_input()
{
    //// TODO
    //// m_app_context_window.stop_text_input();
}

void Rendertarget_imgui_host::prepare_rendergraph_node(const uint64_t frame_index)
{
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare);
    Frame_target& target = m_frame_target.prepare(frame_index);
    target.mesh = m_view->get_rendertarget_mesh_shared();
}

void Rendertarget_imgui_host::execute_rendergraph_node(erhe::graphics::Command_buffer& command_buffer)
{
    ERHE_PROFILE_FUNCTION();

    SPDLOG_LOGGER_TRACE(log_rendertarget_imgui_windows, "Rendertarget_imgui_host::execute_rendergraph_node()");

    // Runs only in frames whose prepare phase found the host enabled
    // (Rendergraph::execute(), Quad_view::set_visible()).

    // The frame's draw data copy: made by the main thread's ImGui phase,
    // which may run while this frame renders. No ImGui context is touched
    // here (Window_imgui_host::execute_rendergraph_node).
    m_app_context.imgui_renderer->wait_for_draw_data();

    erhe::graphics::Scoped_gpu_timer scoped_gpu_timer{*m_gpu_timer, command_buffer};

    // Process pending ImGui texture create/update/destroy BEFORE opening
    // the render pass -- Blit_command_encoder (used for texture uploads)
    // cannot record inside a Vulkan render pass.
    m_app_context.imgui_renderer->update_draw_data_textures(command_buffer);

    erhe::graphics::Device& graphics_device = m_rendergraph.get_graphics_device();
    const Frame_target&     target          = m_frame_target.get(graphics_device.get_frame_index());
    if (target.mesh) {
        // Path A: the frame's copy of the scene rendertarget mesh, not
        // m_view, whose owner the main thread may have destroyed by now.
        {
            erhe::graphics::Render_pass*           render_pass    = target.mesh->get_render_pass();
            erhe::graphics::Render_command_encoder render_encoder = graphics_device.make_render_command_encoder(command_buffer);
            erhe::graphics::Scoped_render_pass     scoped_render_pass{*render_pass, command_buffer};
            m_app_context.imgui_renderer->render_draw_data(render_encoder, *render_pass, get_draw_data());
        }
        // render_done() issues a blit (generate_mipmaps), which cannot be
        // recorded inside an active Vulkan render pass -- after the scoped
        // render pass ended.
        target.mesh->render_done(command_buffer, m_app_context);
        return;
    }
    // Path B: acquires the quad swapchain image and builds a transient render
    // pass over it; finish_render() marks the quad layer rendered (Xr_session
    // waits on and releases the swapchain image itself). The view lives as
    // long as the headset view: a scene close refuses the scene the headset
    // is homed in (Editor::on_close_scene).
    erhe::graphics::Render_pass* render_pass = m_view->acquire_render_pass(command_buffer);
    if (render_pass != nullptr) {
        erhe::graphics::Render_command_encoder render_encoder = graphics_device.make_render_command_encoder(command_buffer);
        erhe::graphics::Scoped_render_pass scoped_render_pass{*render_pass, command_buffer};
        m_app_context.imgui_renderer->render_draw_data(render_encoder, *render_pass, get_draw_data());
    }
    m_view->finish_render(command_buffer, m_app_context);
}

auto Rendertarget_imgui_host::get_consumer_input_texture(int, int) const -> std::shared_ptr<erhe::graphics::Texture>
{
    return m_view->get_output_texture();
}

auto Rendertarget_imgui_host::get_producer_output_texture(int, int) const -> std::shared_ptr<erhe::graphics::Texture>
{
    return m_view->get_output_texture();
}

}  // namespace editor



#if 0
    if (m_hand_tracker) {
        m_rendertarget_node->update_headset(headset_view);
        const auto& pointer_finger_opt = m_rendertarget_node->get_pointer_finger();
        if (pointer_finger_opt.has_value()) {
            const auto& pointer_finger           = pointer_finger_opt.value();
            headset_view.add_finger_input(pointer_finger);
            const auto  finger_world_position    = pointer_finger.finger_point;
            const auto  viewport_world_position  = pointer_finger.point;
            //const float distance                 = glm::distance(finger_world_position, viewport_world_position);
            const auto  window_position_opt      = m_rendertarget_node->world_to_window(viewport_world_position);

            if (window_position_opt.has_value()) {
                if (!has_cursor()) {
                    on_cursor_enter(1);
                }
                const auto position = window_position_opt.value();
                if (
                    (m_last_mouse_x != position.x) ||
                    (m_last_mouse_y != position.y)
                ) {
                    m_last_mouse_x = position.x;
                    m_last_mouse_y = position.y;
                    on_mouse_move(position.x, position.y);
                }
            } else {
                if (has_cursor()) {
                    on_cursor_enter(0);
                    m_last_mouse_x = -FLT_MAX;
                    m_last_mouse_y = -FLT_MAX;
                    on_mouse_move(-FLT_MAX, -FLT_MAX);
                }
            }

            ////const float finger_press_threshold = headset_view.finger_to_viewport_distance_threshold();
            ////if ((distance < finger_press_threshold * 0.98f) && (!m_last_mouse_finger)) {
            ////    m_last_mouse_finger = true;
            ////    ImGuiIO& io = m_imgui_context->IO;
            ////    io.AddMouseButtonEvent(0, true);
            ////}
            ////if ((distance > finger_press_threshold * 1.02f) && (m_last_mouse_finger)) {
            ////    m_last_mouse_finger = false;
            ////    ImGuiIO& io = m_imgui_context->IO;
            ////    io.AddMouseButtonEvent(0, false);
            ////}
        }
        const bool finger_trigger = m_rendertarget_node->get_finger_trigger();

        if (finger_trigger && (!m_last_mouse_finger)) {
            m_last_mouse_finger = true;
            ImGuiIO& io = m_imgui_context->IO;
            io.AddMouseButtonEvent(0, true);
        }
        if (!finger_trigger && (m_last_mouse_finger)) {
            m_last_mouse_finger = false;
            ImGuiIO& io = m_imgui_context->IO;
            io.AddMouseButtonEvent(0, false);
        }
    }
#endif
