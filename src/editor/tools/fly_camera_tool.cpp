
#include "tools/fly_camera_tool.hpp"

#include "animation/animation_player.hpp"
#include "scene/scene_save_service.hpp"
#include "app_context.hpp"
#include "editor_log.hpp"
#include "app_message_bus.hpp"
#include "renderers/render_context.hpp"
#include "scene/four_view.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_view.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/tools.hpp"
#include "windows/item_tree_window.hpp"

#include "erhe_commands/input_arguments.hpp"
#include "erhe_commands/commands.hpp"
#include "config/generated/camera_controls_config.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "scene/scene_settings_resolve.hpp"
#include "config/generated/fly_camera_config.hpp"
#include "config/generated/fly_camera_config_serialization.hpp"
#include "erhe_codegen/config_io.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_renderer/debug_renderer.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_time/sleep.hpp"
#include "erhe_window/window.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtx/euler_angles.hpp>

#include <imgui/imgui.h>

#include <cmath>
#include <numeric>
#include <string>

namespace editor {

Jitter::Jitter() 
    : m_random_engine{m_random_device()}
    , m_distribution{0, 0}
{
}

void Jitter::imgui()
{
    ImGui::Checkbox("Enable Jitter", &m_enabled);
    if (m_enabled) {
        ImGui::BeginDisabled();
    }

    ImGui::DragIntRange2("Jitter x 100ns", &m_min, &m_max, 1.0, 0, 1000000, "%d x 100ns", nullptr, ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemEdited()) {
        if (m_max < m_min) {
            std::swap(m_min, m_max);
        }
        m_distribution = std::uniform_int_distribution<int>{m_min, m_max};
    }

    if (m_enabled) {
        ImGui::EndDisabled();
    }
}

void Jitter::sleep()
{
    if (!m_enabled) {
        return;
    }
    if (m_max == 0) {
        return;
    }
    std::uniform_int_distribution<int> distribution{m_min, m_max};
    int time_to_sleep = m_distribution(m_random_engine);
    if (time_to_sleep == 0) {
        return;
    }
    erhe::time::sleep_for_100ns(time_to_sleep);
}

#if 0
void Fly_camera_tool::tool_render(const Render_context& render_context)
{
    const erhe::scene::Node* node = render_context.get_camera_node();
    if (node == nullptr) {
        return;
    }

    const erhe::scene::Trs_transform transform = node->world_from_node_transform();
    const glm::vec3 position                 = transform.get_translation();
    const glm::mat4 node_from_world          = node->node_from_world();
    const glm::quat world_from_node_rotation = transform.get_rotation();
    const glm::quat node_from_world_rotation = glm::conjugate(world_from_node_rotation);
    const glm::mat4 gizmo_view_matrix_b      = glm::mat4_cast(node_from_world_rotation);
    const glm::mat4 gizmo_view_matrix_a      = glm::mat4{glm::mat3{node_from_world}};

    using namespace glm;
    vec3 cameraPos       = position;
    quat cameraRot       = world_from_node_rotation;
    mat4 worldMatrix     = translate(mat4(1.0f), cameraPos) * mat4_cast(cameraRot);
    mat4 viewMatrix      = inverse(worldMatrix);
    mat4 gizmoViewMatrix = mat4{mat3{viewMatrix}};

    //mat4 worldMatrix = node->world_from_node();
    //mat4 viewMatrix = node->node_from_world();
    //mat4 gizmoViewMatrix = mat4{mat3{node_from_world}};

    const glm::mat4 gizmo_view_matrix_c = gizmoViewMatrix;

    constexpr glm::vec3 C    {0.0f, 0.0f, 0.0f};
    constexpr glm::vec3 C_ta {0.3f, 0.0f, 0.0f};
    constexpr glm::vec3 C_ba {0.0f, 0.3f, 0.0f};
    constexpr glm::vec3 C_na {0.0f, 0.0f, 0.3f};
    constexpr glm::vec3 C_tb {0.6f, 0.0f, 0.0f};
    constexpr glm::vec3 C_bb {0.0f, 0.6f, 0.0f};
    constexpr glm::vec3 C_nb {0.0f, 0.0f, 0.6f};
    constexpr glm::vec3 C_tc {0.9f, 0.0f, 0.0f};
    constexpr glm::vec3 C_bc {0.0f, 0.9f, 0.0f};
    constexpr glm::vec3 C_nc {0.0f, 0.0f, 0.9f};
    constexpr glm::vec4 red  {1.0f, 0.0f, 0.0f, 1.0f};
    constexpr glm::vec4 green{0.0f, 1.0f, 0.0f, 1.0f};
    constexpr glm::vec4 blue {0.0f, 0.0f, 1.0f, 1.0f};
    erhe::renderer::Debug_renderer& debug_renderer = *render_context.app_context.debug_renderer;
    {
        erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
        line_renderer.set_thickness(-2.0f);
        line_renderer.add_lines( red,   { { C, 100.0f * C_ta }});
        line_renderer.add_lines( green, { { C, 100.0f * C_ba }});
        line_renderer.add_lines( blue,  { { C, 100.0f * C_na }});
    }

    erhe::renderer::View view = debug_renderer.get_view();
    view.clip_from_world = glm::mat4{1.0f};
    view.fov_sides = glm::vec4{-1.0f, 1.0f,  1.0f, 1.0f};
    debug_renderer.push_view(view);
    erhe::renderer::Primitive_renderer line_renderer = render_context.get({erhe::graphics::Primitive_type::line, 2, true, true});
    line_renderer.set_thickness(10.0f);
    line_renderer.add_lines( gizmo_view_matrix_a, red,   { { C, C_ta }});
    line_renderer.add_lines( gizmo_view_matrix_a, green, { { C, C_ba }});
    line_renderer.add_lines( gizmo_view_matrix_a, blue,  { { C, C_na }});
    line_renderer.set_thickness(5.0f);
    line_renderer.add_lines( gizmo_view_matrix_b, red,   { { C, C_tb }});
    line_renderer.add_lines( gizmo_view_matrix_b, green, { { C, C_bb }});
    line_renderer.add_lines( gizmo_view_matrix_b, blue,  { { C, C_nb }});
    line_renderer.set_thickness(2.5f);
    line_renderer.add_lines( gizmo_view_matrix_c, red,   { { C, C_tc }});
    line_renderer.add_lines( gizmo_view_matrix_c, green, { { C, C_bc }});
    line_renderer.add_lines( gizmo_view_matrix_c, blue,  { { C, C_nc }});
    debug_renderer.pop_view();
}
#endif

auto Fly_camera_tool::try_ready() -> bool
{
    const Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        log_fly_camera->trace("Fly camera has no scene view");
        return false;
    }

    if (
        scene_view->get_hover(Hover_entry::tool_slot        ).valid ||
        scene_view->get_hover(Hover_entry::rendertarget_slot).valid
    ) {
        log_fly_camera->trace("Fly camera is hovering over tool or rendertarget");
        return false;
    }

    const Viewport_scene_view* viewport_scene_view = scene_view->as_viewport_scene_view();
    if (viewport_scene_view != nullptr) {
        // Exclude safe border near viewport edges from mouse interaction
        // to filter out viewport window resizing for example.
        const auto position_opt = viewport_scene_view->get_position_in_viewport();
        if (!position_opt.has_value()) {
            log_fly_camera->trace("Fly camera has no pointer position in viewport");
            return false;
        }
        constexpr float border   = 32.0f;
        const glm::vec2 position = position_opt.value();
        const erhe::math::Viewport viewport = viewport_scene_view->get_projection_viewport();
        if (
            (position.x <  border) ||
            (position.y <  border) ||
            (position.x >= viewport.width  - border) ||
            (position.y >= viewport.height - border)
        ) {
            log_fly_camera->trace("Fly camera has pointer position in border area that is ignored");
            return false;
        }
    }

    return true;
}

#pragma region Fly_camera_turn_command
Fly_camera_turn_command::Fly_camera_turn_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Fly_camera.turn_camera"}
    , m_context{context}
{
}

void Fly_camera_turn_command::try_ready()
{
    if (m_context.fly_camera_tool->try_ready()) {
        log_fly_camera->trace("Fly camera setting ready");
        set_ready();
        m_context.fly_camera_tool->set_cursor_relative_mode(true);
    }
}

void Fly_camera_turn_command::on_inactive()
{
    m_context.fly_camera_tool->set_cursor_relative_mode(false);
}

auto Fly_camera_turn_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    const auto value = input.variant.vector2.relative_value;
    if (get_command_state() == erhe::commands::State::Ready) {
        if (m_context.fly_camera_tool->get_hover_scene_view() == nullptr) {
            log_fly_camera->trace("Fly camera setting inactive due to nullptr hover scene view");
            set_inactive();
            return false;
        }
        if ((value.x != 0.0f) || (value.y != 0.0f)) {
            log_fly_camera->trace("Fly camera setting active due to pointer motion");
            set_active();
        }
    }

    if (get_command_state() != erhe::commands::State::Active) {
        log_fly_camera->trace("Fly camera is not active");
        return false;
    }

    m_context.fly_camera_tool->turn_relative(input.timestamp_ns, -value.x, -value.y);
    return true;
}
#pragma endregion Fly_camera_turn_command

#pragma region Fly_camera_tumble_command
Fly_camera_tumble_command::Fly_camera_tumble_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Fly_camera.tumble"}
    , m_context{context}
{
}

void Fly_camera_tumble_command::try_ready()
{
    if (m_context.fly_camera_tool->try_start_tumble()) {
        set_ready();
        m_context.fly_camera_tool->set_cursor_relative_mode(true);
    }
}

auto Fly_camera_tumble_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    const auto value = input.variant.vector2.relative_value;
    if (get_command_state() == erhe::commands::State::Ready) {
        if (m_context.fly_camera_tool->get_hover_scene_view() == nullptr) {
            set_inactive();
            return false;
        }
        if ((value.x != 0.0f) || (value.y != 0.0f)) {
            set_active();
        }
    }

    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }

    m_context.fly_camera_tool->tumble_relative(input.timestamp_ns, -value.x, -value.y);
    return true;
}
void Fly_camera_tumble_command::on_inactive()
{
        m_context.fly_camera_tool->set_cursor_relative_mode(false);
}

#pragma endregion Fly_camera_tumble_command

#pragma region Fly_camera_track_command
Fly_camera_track_command::Fly_camera_track_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Fly_camera.track"}
    , m_context{context}
{
}

void Fly_camera_track_command::try_ready()
{
    if (m_context.fly_camera_tool->try_start_track()) {
        set_ready();
    }
}

auto Fly_camera_track_command::try_call() -> bool
{
    if (get_command_state() == erhe::commands::State::Ready) {
        if (m_context.fly_camera_tool->get_hover_scene_view() == nullptr) {
            set_inactive();
            return false;
        }
    }

    if (get_command_state() != erhe::commands::State::Active) {
        return false;
    }

    m_context.fly_camera_tool->track();
    return true;
}
#pragma endregion Fly_camera_turn_command

#pragma region Fly_camera_active_axis_float_command
Fly_camera_active_axis_float_command::Fly_camera_active_axis_float_command(
    erhe::commands::Commands& commands,
    App_context&              context,
    const std::string_view    name,
    Variable                  variable,
    float                     scale
)
    : Command   {commands, name}
    , m_context {context}
    , m_variable{variable}
    , m_scale   {scale}
{
}

auto Fly_camera_active_axis_float_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_context.fly_camera_tool->set_active_control_value(input.timestamp_ns, m_variable, input.variant.float_value * m_scale);
}
#pragma endregion Fly_camera_variable_float_command

#pragma region Fly_camera_zoom_command
Fly_camera_zoom_command::Fly_camera_zoom_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Fly_camera.zoom_camera"}
    , m_context{context}
{
}

void Fly_camera_zoom_command::try_ready()
{
    if (m_context.fly_camera_tool->try_ready()) {
        set_ready();
    }
}

auto Fly_camera_zoom_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    set_ready();

    const auto value = input.variant.vector2.relative_value;
    //const auto state = get_command_state();
    //if (state == erhe::commands::State::Ready) {
    //    if (g_fly_camera_tool->get_hover_scene_view() == nullptr) {
    //        set_inactive();
    //        return false;
    //    }
    //    if (value.y != 0.0f) {
    //        set_active();
    //    }
    //}

    //if (get_command_state() != erhe::commands::State::Active) {
    //    return false;
    //}

    m_context.fly_camera_tool->zoom(input.timestamp_ns, value.y);
    return true;
}
#pragma endregion Fly_camera_zoom_command

#pragma region Fly_camera_frame_command
Fly_camera_frame_command::Fly_camera_frame_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Fly_camera.frame"}
    , m_context{context}
{
}

auto Fly_camera_frame_command::try_call() -> bool
{
    Scene_view* scene_view = m_context.fly_camera_tool->get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }
    erhe::scene::Camera* camera = m_context.fly_camera_tool->get_camera();
    if (camera == nullptr) {
        return false;
    }
    erhe::scene::Node* camera_node = camera;

    Viewport_scene_view* viewport_scene_view = scene_view->as_viewport_scene_view();
    if (viewport_scene_view == nullptr) {
        return false;
    }
    const erhe::math::Viewport viewport = viewport_scene_view->get_projection_viewport();

    erhe::math::Aabb bbox{};
    // Frame only this viewport's scene's selection: nodes selected in other
    // scenes live in unrelated world spaces and must not stretch the box.
    const std::shared_ptr<Scene_root> view_scene_root = scene_view->get_scene_root();
    if (!view_scene_root) {
        return false;
    }
    const std::vector<std::shared_ptr<erhe::Item_base>>& selection =
        m_context.selection->get_hosted_selection(static_cast<erhe::Item_host*>(view_scene_root.get()));
    std::shared_ptr<erhe::scene::Node> last_framed_node;
    for (const std::shared_ptr<erhe::Item_base>& item : selection) {
        const auto& node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node) {
            continue;
        }
        std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            continue;
        }
        last_framed_node = node;
        const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
        for (const erhe::scene::Mesh_primitive& mesh_primitive : mesh_primitives) {
            const erhe::primitive::Primitive& primitive = *mesh_primitive.primitive.get();
            const auto bounding_box = primitive.get_bounding_box();
            if (!bounding_box.is_valid_3d()) {
                continue;
            }
            erhe::math::Aabb world_bounding_box = bounding_box.transformed_by(node->world_from_node());
            bbox.include(world_bounding_box);
        }
    }
    m_context.fly_camera_tool->set_framed_aabb(bbox);
    if (!bbox.is_valid_3d()) {
        return false;
    }

    // Bring the selection into view in the scene's hierarchy window too: open
    // the paths to every selected item, then scroll to the framed node
    // selected last (the selection keeps items in the order they were added).
    Item_tree_window* browser_window = view_scene_root->get_browser_window();
    if (browser_window != nullptr) {
        browser_window->request_reveal(selection, last_framed_node);
    }

    glm::vec3 camera_position = glm::vec3{camera_node->position_in_world()};
    glm::vec3 target_position = bbox.center();
    glm::vec3 direction = target_position - camera_position;
    glm::vec3 direction_normalized = glm::normalize(target_position - camera_position);
    float size = glm::length(bbox.diagonal());
    erhe::scene::Projection::Fov_sides fov_sides = camera->projection()->get_fov_sides(viewport);
    float min_fov_side = std::numeric_limits<float>::max();
    for (float fov_side : { fov_sides.left, fov_sides.right, fov_sides.up, fov_sides.down }) {
        min_fov_side = std::min(std::abs(fov_side), min_fov_side);
    }
    ////float tan_fov_side = std::tanf(min_fov_side);
    float tan_fov_side = tanf(min_fov_side);
    float fit_distance = size / (2.0f * tan_fov_side);
    glm::vec3 new_position = target_position - fit_distance * direction_normalized;
#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    // create_look_at() derives right = cross(up, back); when the view direction is
    // (near) parallel to world up that cross product degenerates and the resulting
    // basis picks an essentially arbitrary roll. Framing a selection from directly
    // above or below is therefore a candidate source of unwanted camera roll.
    const float up_dot_direction = glm::dot(direction_normalized, glm::vec3{0.0f, 1.0f, 0.0f});
    if (std::abs(up_dot_direction) > 0.999f) {
        log_camera_roll->warn(
            "Fly_camera.frame: view direction ({}, {}, {}) is (near) parallel to world up (dot {:.6f}) - "
            "create_look_at() roll is ill conditioned here",
            direction_normalized.x, direction_normalized.y, direction_normalized.z, up_dot_direction
        );
    }
#endif
    glm::mat4 new_world_from_node = erhe::math::create_look_at(new_position, target_position, glm::vec3{0.0f, 1.0f, 0.0});
    m_context.fly_camera_tool->hint_next_camera_write("Fly_camera.frame (create_look_at)");
    camera_node->set_world_from_node(new_world_from_node);
    return true;
}
#pragma endregion Fly_camera_frame_command

#pragma region Fly_camera_move_command
Fly_camera_move_command::Fly_camera_move_command(
    erhe::commands::Commands&            commands,
    App_context&                         context,
    const std::string_view               name,
    const Variable                       variable,
    const erhe::math::Input_axis_control control
)
    : Command   {commands, name}
    , m_context {context}
    , m_variable{variable}
    , m_control {control }
{
}

auto Fly_camera_move_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    return m_context.fly_camera_tool->try_move(input.timestamp_ns, m_variable, m_control, input.variant.button_pressed);
}
#pragma endregion Fly_camera_move_command

Fly_camera_serialization_command::Fly_camera_serialization_command(erhe::commands::Commands& commands, App_context& context, const std::string_view name, const bool store)
    : Command  {commands, name}
    , m_context{context}
    , m_store  {store}
{
}

auto Fly_camera_serialization_command::try_call() -> bool
{
    //// TODO 
    //// m_context.fly_camera_tool->synthesize_input();
    m_context.fly_camera_tool->serialize_transform(m_store);
    return true;
}

void Fly_camera_tool::synthesize_input()
{
    std::random_device                    random_device;
    std::mt19937                          random_engine{random_device()};
    std::uniform_real_distribution<float> distribution(0.1f, 20.0f);

    int64_t timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();

    m_before_position    = m_camera_controller->get_position();
    m_before_orientation = m_camera_controller->get_orientation();

    float mouse_x{0.0f};
    float mouse_y{0.0f};
    m_context.context_window->get_cursor_position(mouse_x, mouse_y);

    m_synthetic_input_events.clear();

    timestamp_ns = timestamp_ns + int64_t{20'000'000}; // 20 ms
    m_synthetic_input_events.push_back(
        erhe::window::Input_event{
            .type = erhe::window::Input_event_type::key_event,
            .timestamp_ns = timestamp_ns,
            .u = {
                .key_event = {
                    .keycode       = erhe::window::Key_d,
                    .modifier_mask = 0,
                    .pressed       = true
                }
            }
        }
    );

    timestamp_ns = timestamp_ns + int64_t{5'000'000}; // 5ms
    m_synthetic_input_events.push_back(
        erhe::window::Input_event{
            .type = erhe::window::Input_event_type::key_event,
            .timestamp_ns = timestamp_ns,
            .u = {
                .key_event = {
                    .keycode       = erhe::window::Key_d,
                    .modifier_mask = 0,
                    .pressed       = false
                }
            }
        }
    );

    timestamp_ns = timestamp_ns + int64_t{300'000'000}; // 300 ms
    m_synthetic_input_events.push_back(
        erhe::window::Input_event{
            .type = erhe::window::Input_event_type::no_event,
            .timestamp_ns = timestamp_ns,
            .u = { .dummy = false }
        }
    );

#if 0
    // Press left mouse button down
    timestamp = timestamp + std::chrono::milliseconds(20);
    m_synthetic_input_events.push_back(
        erhe::window::Input_event{
            .type = erhe::window::Input_event_type::mouse_button_event,
            .timestamp = timestamp,
            .u = {
                .mouse_button_event = {
                    .button        = erhe::window::Mouse_button_left,
                    .pressed       = true,
                    .modifier_mask = 0
                }
            }
        }
    );

    // Move mouse
    float end_x = mouse_x + m_synth_distance;
    while (mouse_x < end_x) {
        //float dx = distribution(random_engine);
        float dx = m_synth_distance / 100.0f;
        mouse_x += dx;
        if (mouse_x > end_x) {
            dx = end_x - mouse_x;
            mouse_x = end_x;
        }

        timestamp = timestamp + std::chrono::milliseconds(4);
        m_synthetic_input_events.push_back(
            erhe::window::Input_event{
                .type = erhe::window::Input_event_type::mouse_move_event,
                .timestamp = timestamp,
                .u = {
                    .mouse_move_event = {
                        .x             = static_cast<float>(mouse_x),
                        .y             = static_cast<float>(mouse_y),
                        .dx            = static_cast<float>(dx),
                        .dy            = static_cast<float>(0.0f),
                        .modifier_mask = 0
                    }
                }
            }
        );
    }

    // Release mouse button
    timestamp = timestamp + std::chrono::milliseconds(10);
    m_synthetic_input_events.push_back(
        erhe::window::Input_event{
            .type = erhe::window::Input_event_type::mouse_button_event,
            .timestamp = timestamp,
            .u = {
                .mouse_button_event = {
                    .button        = erhe::window::Mouse_button_left,
                    .pressed       = false,
                    .modifier_mask = 0
                }
            }
        }
    );
#endif

    log_input->info("Synthesizing {} input events", m_synthetic_input_events.size());

    m_context.context_window->set_input_event_synthesizer_callback(
        [this](erhe::window::Context_window& context_window) {
            const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            while (!m_synthetic_input_events.empty()) {
                erhe::window::Input_event event = m_synthetic_input_events.front();
                if (event.timestamp_ns > now) {
                    return;
                }
                event.timestamp_ns = now;
                context_window.inject_input_event(event);
                m_synthetic_input_events.pop_front();
            }
            if (m_synthetic_input_events.empty()) {
                log_input->info("Removing input event synthesizer");
                context_window.set_input_event_synthesizer_callback({});
            }

            m_after_position    = m_camera_controller->get_position();
            m_after_orientation = m_camera_controller->get_orientation();

            const glm::quat orientation_delta = m_after_orientation * glm::inverse(m_before_orientation);
            const float     yaw_delta         = glm::yaw(orientation_delta);
            const float     yaw_degrees       = glm::degrees(yaw_delta);
            const float     distance          = glm::distance(m_before_position, m_after_position);
            log_input->info("Synthetic distance = {}, rotation = {} degrees", distance, yaw_degrees);

            //const glm::mat4 heading            = m_camera_controller->get_orientation();
            //const glm::quat before_orientation = glm::quat_cast(heading);
        }
    );
}

void Fly_camera_tool::serialize_transform(bool store)
{
    if (m_node == nullptr) {
        return;
    }
    if (store) {
        const erhe::scene::Trs_transform& world_from_node = m_node->node_data.transforms.world_from_node;
        glm::vec3 translation = world_from_node.get_translation();
        glm::quat rotation    = world_from_node.get_rotation();

        Fly_camera_config fly_camera_config;
        fly_camera_config.translation = translation;
        fly_camera_config.rotation    = glm::vec4{rotation.x, rotation.y, rotation.z, rotation.w};
        erhe::codegen::save_config(fly_camera_config, "config/editor/fly_camera.json");
    } else {
        Fly_camera_config fly_camera_config = erhe::codegen::load_config<Fly_camera_config>("config/editor/fly_camera.json");
        glm::vec3 translation = fly_camera_config.translation;
        glm::quat rotation{fly_camera_config.rotation.w, fly_camera_config.rotation.x, fly_camera_config.rotation.y, fly_camera_config.rotation.z};
        const erhe::scene::Trs_transform& world_from_node{translation, rotation};
        hint_next_camera_write("Fly_camera deserialize_transform (config/editor/fly_camera.json)");
        m_node->set_world_from_node(world_from_node);
    }
}

Fly_camera_tool::Fly_camera_tool(
    const Camera_controls_config& camera_controls_config,
    erhe::commands::Commands&     commands,
    erhe::imgui::Imgui_renderer&  imgui_renderer,
    erhe::imgui::Imgui_windows&   imgui_windows,
    App_context&                  app_context,
    App_message_bus&              app_message_bus,
    Tools&                        tools
)
    : Tool                            {app_context, tools, Tool_flags::background}
    , m_window                        {imgui_renderer, imgui_windows, "Fly Camera", "fly_camera", [this]() { window_imgui(); }}
    , m_headlamp                      {app_context}
    , m_scene_settings_edit           {app_context}
    , m_turn_command                  {commands, app_context}
    , m_tumble_command                {commands, app_context}
    , m_track_command                 {commands, app_context}
    , m_zoom_command                  {commands, app_context}
    , m_frame_command                 {commands, app_context}
    , m_move_up_command               {commands, app_context, "Fly_camera.move_up",       Variable::translate_y, erhe::math::Input_axis_control::more}
    , m_move_down_command             {commands, app_context, "Fly_camera.move_down",     Variable::translate_y, erhe::math::Input_axis_control::less}
    , m_move_left_command             {commands, app_context, "Fly_camera.move_left",     Variable::translate_x, erhe::math::Input_axis_control::less}
    , m_move_right_command            {commands, app_context, "Fly_camera.move_right",    Variable::translate_x, erhe::math::Input_axis_control::more}
    , m_move_forward_command          {commands, app_context, "Fly_camera.move_forward",  Variable::translate_z, erhe::math::Input_axis_control::less}
    , m_move_backward_command         {commands, app_context, "Fly_camera.move_backward", Variable::translate_z, erhe::math::Input_axis_control::more}
    , m_active_translate_x_command    {commands, app_context, "Fly_camera.axis_translate_x", Variable::translate_x,  1.0 / 32.0f}
    , m_active_translate_y_command    {commands, app_context, "Fly_camera.axis_translate_y", Variable::translate_y, -1.0 / 32.0f}
    , m_active_translate_z_command    {commands, app_context, "Fly_camera.axis_translate_z", Variable::translate_z,  1.0 / 32.0f}
    , m_active_rotate_x_command       {commands, app_context, "Fly_camera.axis_rotate_x",    Variable::rotate_x,     1.0 / 128.0f}
    , m_active_rotate_y_command       {commands, app_context, "Fly_camera.axis_rotate_y",    Variable::rotate_y,    -1.0 / 128.0f}
    , m_active_rotate_z_command       {commands, app_context, "Fly_camera.axis_rotate_z",    Variable::rotate_z,     1.0 / 128.0f}
    , m_serialize_transform_command   {commands, app_context, "Fly_camera.store_transform",   true}
    , m_deserialize_transform_command {commands, app_context, "Fly_camera.restore_transform", false}

    , m_tx_graph       {"Tx",      "time", "ms", "Tx",      ""}
    , m_ty_graph       {"Ty",      "time", "ms", "Ty",      ""}
    , m_tz_graph       {"Tz",      "time", "ms", "Tz",      ""}
    , m_px_graph       {"Px",      "time", "ms", "Px",      ""}
    , m_py_graph       {"Py",      "time", "ms", "Py",      ""}
    , m_pz_graph       {"Pz",      "time", "ms", "Pz",      ""}
    , m_heading_graph  {"Heading", "time", "ms", "heading", ""}
{
    ERHE_PROFILE_FUNCTION();

    m_tx_graph.path_color  = 0xffcc4444;
    m_ty_graph.path_color  = 0xff44cc44;
    m_tz_graph.path_color  = 0xff4444cc;
    m_px_graph.path_color  = 0xffcc4444;
    m_py_graph.path_color  = 0xff44cc44;
    m_pz_graph.path_color  = 0xff4444cc;
    m_tx_graph.key_color   = 0xffff0000;
    m_ty_graph.key_color   = 0xff00ff00;
    m_tz_graph.key_color   = 0xff0000ff;
    m_px_graph.key_color   = 0xffff0000;
    m_py_graph.key_color   = 0xff00ff00;
    m_pz_graph.key_color   = 0xff0000ff;
    m_tx_graph.hover_color = 0xffff8888;
    m_ty_graph.hover_color = 0xff88ff88;
    m_tz_graph.hover_color = 0xff8888ff;
    m_px_graph.hover_color = 0xffff8888;
    m_py_graph.hover_color = 0xff88ff88;
    m_pz_graph.hover_color = 0xff8888ff;

    if (app_context.OpenXR) {
        return;
    }

    m_camera_controller = std::make_unique<Frame_controller>();
    m_camera_controller->set_animation_playing_query(
        [this]() -> bool {
            const Animation_player* player = m_context.animation_player;
            return (player != nullptr) && player->is_playing();
        }
    );

    m_camera_controller->get_variable(Variable::translate_x).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
    m_camera_controller->get_variable(Variable::translate_y).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
    m_camera_controller->get_variable(Variable::translate_z).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
    m_camera_controller->zoom                               .set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);

    config.invert_x           = camera_controls_config.invert_x;
    config.invert_y           = camera_controls_config.invert_y;
    config.velocity_damp      = camera_controls_config.velocity_damp;
    config.velocity_max_delta = camera_controls_config.velocity_max_delta;
    m_sensitivity             = camera_controls_config.sensitivity;

    set_base_priority(c_priority);
    set_description  ("Fly Camera");

    commands.register_command(&m_move_up_command);
    commands.register_command(&m_move_down_command);
    commands.register_command(&m_move_left_command);
    commands.register_command(&m_move_right_command);
    commands.register_command(&m_move_forward_command);
    commands.register_command(&m_move_backward_command);
    commands.register_command(&m_active_translate_x_command);
    commands.register_command(&m_active_translate_y_command);
    commands.register_command(&m_active_translate_z_command);
    commands.register_command(&m_active_rotate_x_command);
    commands.register_command(&m_active_rotate_y_command);
    commands.register_command(&m_active_rotate_z_command);
    commands.register_command(&m_serialize_transform_command);
    commands.register_command(&m_deserialize_transform_command);

    using Button_trigger = erhe::commands::Button_trigger;
    commands.bind_command_to_key(&m_move_up_command,               erhe::window::Key_q, Button_trigger::Any);
    commands.bind_command_to_key(&m_move_down_command,             erhe::window::Key_e, Button_trigger::Any);
    commands.bind_command_to_key(&m_move_left_command,             erhe::window::Key_a, Button_trigger::Any);
    commands.bind_command_to_key(&m_move_right_command,            erhe::window::Key_d, Button_trigger::Any);
    commands.bind_command_to_key(&m_move_forward_command,          erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&m_move_backward_command,         erhe::window::Key_s, Button_trigger::Any);
    commands.bind_command_to_key(&m_serialize_transform_command,   erhe::window::Key_page_up);
    commands.bind_command_to_key(&m_deserialize_transform_command, erhe::window::Key_page_down);

    commands.register_command(&m_turn_command);
    // Turn (look around) is on RIGHT mouse drag so plain LEFT drag is free for the
    // mesh-component box / paint region-selection gestures. Left+menu (tumble) and
    // middle+menu (track) are unchanged.
    commands.bind_command_to_mouse_drag(&m_turn_command, erhe::window::Mouse_button_right, false, 0);

    commands.register_command(&m_tumble_command);
    // Tumble (orbit) on Alt + RIGHT mouse drag, matching turn on the right button so
    // the entire left-drag space (plain / Shift / Ctrl) stays free for the
    // mesh-component box / paint region-selection gestures.
    commands.bind_command_to_mouse_drag(&m_tumble_command, erhe::window::Mouse_button_right, true, erhe::window::Key_modifier_bit_menu);

    commands.register_command(&m_track_command);
    commands.bind_command_to_mouse_drag(&m_track_command, erhe::window::Mouse_button_middle, true, erhe::window::Key_modifier_bit_menu);

    commands.register_command(&m_zoom_command);
    commands.bind_command_to_mouse_wheel(&m_zoom_command);

    commands.register_command(&m_frame_command);
    commands.bind_command_to_key(&m_frame_command, erhe::window::Key_f);

    m_rotate_scale_x = config.invert_x ? -1.0f / 512.0f : 1.0f / 512.f;
    m_rotate_scale_y = config.invert_y ? -1.0f / 512.0f : 1.0f / 512.f;

    commands.bind_command_to_controller_axis(&m_active_translate_x_command, 0);
    commands.bind_command_to_controller_axis(&m_active_translate_y_command, 2);
    commands.bind_command_to_controller_axis(&m_active_translate_z_command, 1);
    commands.bind_command_to_controller_axis(&m_active_rotate_x_command, 3);
    commands.bind_command_to_controller_axis(&m_active_rotate_y_command, 5);
    commands.bind_command_to_controller_axis(&m_active_rotate_z_command, 4);

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [&](Hover_scene_view_message& message) {
            Tool::on_message(message);
            on_hover_viewport_change();
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [&](Close_scene_message& message) {
            if (message.scene_root) {
                m_headlamp.on_close_scene(*message.scene_root);
            }
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [&](Items_removed_message& message) {
            m_headlamp.on_items_removed(*message.removed);
        }
    );

    m_turn_command                  .set_host(this);
    m_tumble_command                .set_host(this);
    m_zoom_command                  .set_host(this);
    m_frame_command                 .set_host(this);
    m_move_up_command               .set_host(this);
    m_move_down_command             .set_host(this);
    m_move_left_command             .set_host(this);
    m_move_right_command            .set_host(this);
    m_move_forward_command          .set_host(this);
    m_move_backward_command         .set_host(this);
}

void Fly_camera_tool::update_camera()
{
    if (m_context.OpenXR) {
        return;
    }
    if (!m_use_viewport_camera) {
        return;
    }

    const auto viewport_scene_view = m_context.scene_views->hover_scene_view();
    const auto camera = (viewport_scene_view)
        ? viewport_scene_view->get_camera()
        : std::shared_ptr<erhe::scene::Camera>{};
    const auto* camera_node = camera ? camera.get() : nullptr;

    // TODO This is messy

    if (m_camera_controller->get_node() != camera_node) {
        set_camera(camera.get());
    }
}

void Fly_camera_tool::set_camera(erhe::scene::Camera* const camera, erhe::scene::Node* node)
{
    // attach() below requires world from node matrix, which
    // might not be valid due to transform hierarchy.
    if ((node == nullptr) && (camera != nullptr)) {
        node = camera;
    }

    if (node != nullptr) {
        auto* scene_root = static_cast<Scene_root*>(node->node_data.host);
        if (scene_root != nullptr) {
            scene_root->get_scene().update_node_transforms();
        } else {
            log_fly_camera->warn("node does not have scene root");
        }
    }

    m_camera_controller->set_node(node);
    m_camera = camera;
    m_node = node;

    // The headlamp stays with the last camera when the pointer leaves the viewports.
    if (camera != nullptr) {
        m_headlamp.attach(
            std::static_pointer_cast<erhe::scene::Node>(camera->shared_from_this()),
            glm::translate(glm::mat4{1.0f}, glm::vec3{0.0f, 0.15f, 0.0f})
        );
    }
}

auto Fly_camera_tool::get_camera() const -> erhe::scene::Camera*
{
    return m_camera;
}

void Fly_camera_tool::translation(int64_t timestamp_ns, const int tx, const int ty, const int tz)
{
    static_cast<void>(timestamp_ns);
    if (!m_camera_controller) {
        return;
    }

    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    float x = static_cast<float>(tx) * m_camera_controller->translate_x.max_delta() / 256.0f;
    float y = static_cast<float>(ty) * m_camera_controller->translate_y.max_delta() / 256.0f;
    float z = static_cast<float>(tz) * m_camera_controller->translate_z.max_delta() / 256.0f;

    m_camera_controller->translate_x.adjust(x);
    m_camera_controller->translate_y.adjust(y);
    m_camera_controller->translate_z.adjust(z);
}

void Fly_camera_tool::rotation(int64_t timestamp_ns, const int rx, const int ry, const int rz)
{
    static_cast<void>(timestamp_ns);
    if (!m_camera_controller) {
        return;
    }

    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    if (is_rotation_locked()) {
        return;
    }

    constexpr float scale = 65536.0f;
    m_camera_controller->rotate_x.adjust(m_sensitivity * static_cast<float>(rx) / scale);
    m_camera_controller->rotate_y.adjust(m_sensitivity * static_cast<float>(ry) / scale);
    m_camera_controller->rotate_z.adjust(m_sensitivity * static_cast<float>(rz) / scale);
}

void Fly_camera_tool::set_framed_aabb(erhe::math::Aabb& aabb)
{
    m_framed_aabb = aabb;
}

[[nodiscard]] auto Fly_camera_tool::get_framed_aabb() const -> const erhe::math::Aabb&
{
    return m_framed_aabb;
}

void Fly_camera_tool::apply_camera_controls_from_scene()
{
    if (m_context.editor_settings == nullptr) {
        return;
    }
    const Scene_view* scene_view = get_hover_scene_view();
    const std::shared_ptr<Scene_root> scene_root = (scene_view != nullptr)
        ? scene_view->get_scene_root()
        : std::shared_ptr<Scene_root>{};
    const Camera_controls_config& camera_controls = (scene_root != nullptr)
        ? get_effective_camera_controls(*m_context.editor_settings, *scene_root)
        : m_context.editor_settings->camera_controls;

    config.invert_x           = camera_controls.invert_x;
    config.invert_y           = camera_controls.invert_y;
    config.velocity_damp      = camera_controls.velocity_damp;
    config.velocity_max_delta = camera_controls.velocity_max_delta;
    m_sensitivity             = camera_controls.sensitivity;
    m_rotate_scale_x = config.invert_x ? -1.0f / 512.0f : 1.0f / 512.f;
    m_rotate_scale_y = config.invert_y ? -1.0f / 512.0f : 1.0f / 512.f;
    if (m_camera_controller) {
        m_camera_controller->get_variable(Variable::translate_x).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
        m_camera_controller->get_variable(Variable::translate_y).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
        m_camera_controller->get_variable(Variable::translate_z).set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
        m_camera_controller->zoom                               .set_damp_and_max_delta(config.velocity_damp, config.velocity_max_delta);
    }
}

auto Fly_camera_tool::get_writable_camera_controls() -> Camera_controls_config*
{
    if (m_context.editor_settings == nullptr) {
        return nullptr;
    }
    const std::shared_ptr<Scene_root> scene_root = get_scene_root();
    if (scene_root) {
        Scene_settings& overrides = scene_root->get_scene_settings();
        if (overrides.camera_controls.has_value()) {
            return &overrides.camera_controls.value();
        }
    }
    return &m_context.editor_settings->camera_controls;
}

void Fly_camera_tool::on_camera_controls_changed()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
    // Without a hovered view, the next hover adopts them.
    if (get_hover_scene_view() != nullptr) {
        apply_camera_controls_from_scene();
    }
}

void Fly_camera_tool::on_hover_viewport_change()
{
    // Adopt the newly-hovered scene's effective camera controls (#239).
    apply_camera_controls_from_scene();

    m_camera_controller->translate_x.reset();
    m_camera_controller->translate_y.reset();
    m_camera_controller->translate_z.reset();
    m_camera_controller->zoom.reset();
}

auto Fly_camera_tool::adjust(int64_t timestamp_ns, Variable variable, float value) -> bool
{
    static_cast<void>(timestamp_ns);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    if ((get_hover_scene_view() == nullptr)) {
        m_camera_controller->translate_x.reset();
        m_camera_controller->translate_y.reset();
        m_camera_controller->translate_z.reset();
        m_camera_controller->zoom.reset();
        m_camera_controller->rotate_x.reset();
        m_camera_controller->rotate_y.reset();
        m_camera_controller->rotate_z.reset();
        return false;
    }

    auto& controller = m_camera_controller->get_variable(variable);
    controller.adjust(value);
    return true;
}

auto Fly_camera_tool::set_active_control_value(int64_t timestamp_ns, Variable variable, float value) -> bool
{
    static_cast<void>(timestamp_ns);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
    m_camera_controller->set_active_control_value(variable, value);
    return true;
}

auto Fly_camera_tool::try_move(int64_t timestamp_ns, const Variable variable, const erhe::math::Input_axis_control control, const bool active) -> bool
{
    static_cast<void>(timestamp_ns);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    if ((get_hover_scene_view() == nullptr) && active) {
        m_camera_controller->translate_x.reset();
        m_camera_controller->translate_y.reset();
        m_camera_controller->translate_z.reset();
        m_camera_controller->zoom.reset();
        return false;
    }

    auto& controller = m_camera_controller->get_variable(variable);
    controller.set(control, active);
    if (m_recording) {
        record_translation_sample(timestamp_ns);
    }
    return true;
}

auto Fly_camera_tool::zoom(int64_t timestamp_ns, const float delta) -> bool
{
    static_cast<void>(timestamp_ns);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    if (delta == 0.0f) {
        return true;
    }

    // Moving an orthographic camera along its view axis changes nothing it
    // shows: zoom is the size of the view volume. The cameras of a four view
    // share one zoom.
    if ((m_camera != nullptr) && m_camera->projection()->is_orthographic()) {
        // Ortho_zoom_mode::size_and_pan: all pointer rays of an orthographic
        // camera are parallel, so the offset between the pointer ray origins
        // before and after the size change is the pan that puts the point
        // that was under the pointer back under it.
        const Camera_controls_config* const camera_controls = get_writable_camera_controls();
        const bool pan =
            (camera_controls != nullptr) &&
            (camera_controls->ortho_zoom_mode == Ortho_zoom_mode::size_and_pan);
        Scene_view* const          scene_view          = pan ? get_hover_scene_view() : nullptr;
        Viewport_scene_view* const viewport_scene_view = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
        std::optional<glm::vec3>   ray_origin_before;
        if (viewport_scene_view != nullptr) {
            viewport_scene_view->update_hover(true);
            ray_origin_before = scene_view->get_control_ray_origin_in_world();
        }

        const float       scale     = std::pow(0.9f, delta);
        Four_view* const  four_view = m_context.scene_views->find_four_view(m_camera);
        if (four_view != nullptr) {
            four_view->set_view_height(four_view->get_view_height() * scale);
        } else {
            m_camera->set_ortho_width (m_camera->projection()->ortho_width  * scale);
            m_camera->set_ortho_height(m_camera->projection()->ortho_height * scale);
        }

        if (ray_origin_before.has_value()) {
            viewport_scene_view->update_hover(true);
            const std::optional<glm::vec3> ray_origin_after = scene_view->get_control_ray_origin_in_world();
            if (ray_origin_after.has_value()) {
                const glm::vec3 translation = ray_origin_after.value() - ray_origin_before.value();
                m_camera_controller->set_position(m_camera_controller->get_position() - translation);
                m_camera_controller->get_node()->update_world_from_node();
                viewport_scene_view->update_hover(true);
            }
        }
        return true;
    }

    // Perspective camera. The wheel drives the zoom channel of the controller,
    // which is separate from translate_z: the keys and the controller axis keep
    // moving the camera along the view axis while a wheel glide runs, and the
    // two contributions sum.
    const Camera_controls_config* const camera_controls = get_writable_camera_controls();
    const bool hover_point_mode =
        (camera_controls != nullptr) &&
        (camera_controls->perspective_zoom_mode == Perspective_zoom_mode::hover_point);
    const Zoom_direction_space direction_space =
        ((camera_controls != nullptr) && (camera_controls->zoom_glide_direction == Zoom_glide_direction::keep_world))
            ? Zoom_direction_space::world
            : Zoom_direction_space::view;

    const glm::vec3 position  = m_camera_controller->get_position();
    glm::vec3       direction = -m_camera_controller->get_axis_z();
    float           l         = glm::length(position);

    if (hover_point_mode) {
        // For a perspective camera the ray from the camera position through the
        // pointer is the axis towards the hovered point at any hit distance, and
        // it exists even when the pointer is over empty space. When there is no
        // viewport scene view or no ray - a headset view, a pointer outside a
        // viewport - the view axis is used instead.
        Scene_view* const          scene_view          = get_hover_scene_view();
        Viewport_scene_view* const viewport_scene_view = (scene_view != nullptr) ? scene_view->as_viewport_scene_view() : nullptr;
        if (viewport_scene_view != nullptr) {
            viewport_scene_view->update_hover(true);
            const std::optional<glm::vec3> ray_direction = scene_view->get_control_ray_direction_in_world();
            if (ray_direction.has_value()) {
                direction = ray_direction.value();
                // A step is proportional to the distance of what is being
                // approached, so that the approach slows down near a surface.
                const Hover_entry* const hover = scene_view->get_nearest_hover(
                    scene_view->get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::grid_bit)
                );
                if ((hover != nullptr) && hover->position.has_value()) {
                    l = glm::distance(position, hover->position.value());
                }
            }
        }
    }

    // Right at a surface the hit distance goes to zero, which would make the
    // wheel stop responding: the near clip distance is the lower bound.
    // (Orthographic cameras zoom by size above and never reach this.)
    const float min_distance = (m_camera != nullptr) ? m_camera->projection()->perspective_z_near : 0.03f;
    if (l < min_distance) {
        l = min_distance;
    }

    const float k = (1.0f / 32.0f) * l * delta;
    m_camera_controller->set_zoom_direction(direction, direction_space);
    m_camera_controller->zoom.adjust(k);
    return true;
}

auto Fly_camera_tool::is_rotation_locked() const -> bool
{
    return (m_camera != nullptr) && (m_context.scene_views->find_four_view(m_camera) != nullptr);
}

auto Fly_camera_tool::turn_relative(int64_t timestamp_ns, const float dx, const float dy) -> bool
{
    static_cast<void>(timestamp_ns);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    if (is_rotation_locked()) {
        return false;
    }

    const float rx = m_sensitivity * dy * m_rotate_scale_y;
    const float ry = m_sensitivity * dx * m_rotate_scale_x;
    if (false) {
        m_camera_controller->apply_rotation(rx, ry, 0.0f);
    } else {
        m_camera_controller->get_variable(Variable::rotate_x).adjust(rx / 2.0f);
        m_camera_controller->get_variable(Variable::rotate_y).adjust(ry / 2.0f);
    }

    if (m_recording) {
        record_heading_sample(timestamp_ns);
    }

    return true;
}

void Fly_camera_tool::set_cursor_relative_mode(bool relative_mode_enabled)
{
    if (!m_context.OpenXR) {
        Scene_view* scene_view = get_hover_scene_view();
        if (scene_view == nullptr) {
            return;
        }

        Viewport_scene_view* viewport_scene_view = scene_view->as_viewport_scene_view();
        if (viewport_scene_view == nullptr) {
            return;
        }
        viewport_scene_view->request_cursor_relative_hold(relative_mode_enabled);
    }
}

void Fly_camera_tool::suspend_camera_control()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
    m_camera_control_suspended = true;
    if (m_camera_controller) {
        m_camera_controller->reset();
    }
}

void Fly_camera_tool::resume_camera_control()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
    m_camera_control_suspended = false;
}

auto Fly_camera_tool::try_start_tumble() -> bool
{
    const Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }

    const Hover_entry* hover = scene_view->get_nearest_hover(
        scene_view->get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::grid_bit)
    );
    if (hover == nullptr) {
        return false;
    }

    if (!hover->position.has_value()) {
        return false;
    }

    m_tumble_pivot = hover->position;
    return true;
}

auto Fly_camera_tool::tumble_relative(int64_t timestamp_ns, float dx, float dy) -> bool
{
    static_cast<void>(timestamp_ns); // TODO consider how to correctly the time into account here
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    const auto viewport_scene_view = m_context.scene_views->hover_scene_view();
    if (!viewport_scene_view) {
        return false;
    }

    if (!m_tumble_pivot.has_value() || is_rotation_locked()) {
        return false;
    }

    const float rx = m_sensitivity * dy * m_rotate_scale_y;
    const float ry = m_sensitivity * dx * m_rotate_scale_x;
    m_camera_controller->apply_tumble(m_tumble_pivot.value(), rx, ry, 0.0f);
    return true;
}

auto Fly_camera_tool::try_start_track() -> bool
{
    const Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }

    // The track anchor is the world space point under the pointer when the
    // drag starts. The track plane goes through the anchor, facing the camera.
    // Both stay fixed for the whole drag: track() moves the camera so that
    // the pointer ray keeps going through the anchor.
    const glm::vec3 plane_normal = m_camera_controller->get_axis_z();

    const Hover_entry* hover = scene_view->get_nearest_hover(
        scene_view->get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::grid_bit)
    );
    if ((hover != nullptr) && hover->position.has_value()) {
        m_track_plane_point  = hover->position;
        m_track_plane_normal = plane_normal;
        return true;
    }

    // Nothing under the pointer: anchor to the point of the pointer ray
    // at the depth of the world origin, or a fixed distance ahead when
    // the world origin is not in front of the camera.
    const std::optional<glm::vec3> ray_origin    = scene_view->get_control_ray_origin_in_world();
    const std::optional<glm::vec3> ray_direction = scene_view->get_control_ray_direction_in_world();
    if (!ray_origin.has_value() || !ray_direction.has_value()) {
        return false;
    }
    constexpr float fallback_distance = 10.0f;
    const std::optional<float> t = erhe::math::intersect_plane<float>(
        plane_normal, glm::vec3{0.0f, 0.0f, 0.0f}, ray_origin.value(), ray_direction.value()
    );
    const float distance = (t.has_value() && (t.value() > 0.0f)) ? t.value() : fallback_distance;
    m_track_plane_point  = ray_origin.value() + (distance * ray_direction.value());
    m_track_plane_normal = plane_normal;
    return true;
}

auto Fly_camera_tool::track() -> bool
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    Scene_view* scene_view = get_hover_scene_view();
    if (scene_view == nullptr) {
        return false;
    }

    Viewport_scene_view* viewport_scene_view = scene_view->as_viewport_scene_view();
    if (viewport_scene_view == nullptr) {
        return false;
    }

    if (!m_track_plane_point.has_value() || !m_track_plane_normal.has_value()) {
        return false;
    }

    auto get_track_position = [&]() -> std::optional<glm::vec3>
    {
        const std::optional<glm::vec3> ray_origin_opt    = scene_view->get_control_ray_origin_in_world();
        const std::optional<glm::vec3> ray_direction_opt = scene_view->get_control_ray_direction_in_world();
        if (!ray_origin_opt.has_value() || !ray_direction_opt.has_value()) {
            return {};
        }
        const glm::vec3 ray_origin    = ray_origin_opt   .value();
        const glm::vec3 ray_direction = ray_direction_opt.value();
        std::optional<float> t = erhe::math::intersect_plane<float>(m_track_plane_normal.value(), m_track_plane_point.value(), ray_origin, ray_direction);
        if (!t.has_value()) {
            return {};
        }
        return ray_origin + t.value() * ray_direction;
    };

    // Pointer ray from the current camera pose: the camera may have been
    // moved by others (linked four view cameras) since the last hover update.
    viewport_scene_view->update_hover(true);

    const std::optional<glm::vec3> pointer_position = get_track_position();
    if (!pointer_position.has_value()) {
        return false;
    }

    // The translation is parallel to the track plane, so it keeps the anchor
    // depth; moving the camera by its opposite puts the anchor exactly under
    // the pointer, for perspective and orthographic projections alike.
    const glm::vec3 translation = pointer_position.value() - m_track_plane_point.value();
    if (translation == glm::vec3{0.0f, 0.0f, 0.0f}) {
        return true;
    }

    const glm::vec3 old_position = m_camera_controller->get_position();
    const glm::vec3 new_position = old_position - translation;
    m_camera_controller->set_position(new_position);
    m_camera_controller->get_node()->update_world_from_node();
    viewport_scene_view->update_hover(true);
    return true;
}

//void Fly_camera_tool::update_fixed_step(const Time_context&)
//{
//    if (!m_camera_controller) { // TODO
//        return; 
//    }
//
//    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
//
//    m_camera_controller->update_fixed_step();
//}

void Fly_camera_tool::record_translation_sample(int64_t time_ns)
{
    if (!m_recording) {
        return;
    }
    if (m_sample_count >= m_max_samples) {
        m_recording = false;
    }
    erhe::scene::Node* node = m_camera_controller->get_node();
    if (node == nullptr) {
        return;
    }

    int64_t      time_ns_ = time_ns - m_recording_start_time_ns;
    const double time_ms_ = static_cast<double>(time_ns_) / 1'000'000.0;
    const float  time_ms  = static_cast<float>(time_ms_);

    const glm::vec3 p = glm::vec3{node->position_in_world()};
    float tx = m_camera_controller->translate_x.current_value();
    float ty = m_camera_controller->translate_y.current_value();
    float tz = m_camera_controller->translate_z.current_value();
    m_tx_graph.samples.push_back(ImVec2{time_ms, tx});
    m_ty_graph.samples.push_back(ImVec2{time_ms, ty});
    m_tz_graph.samples.push_back(ImVec2{time_ms, tz});
    m_px_graph.samples.push_back(ImVec2{time_ms, p.x});
    m_py_graph.samples.push_back(ImVec2{time_ms, p.y});
    m_pz_graph.samples.push_back(ImVec2{time_ms, p.z});
}

void Fly_camera_tool::record_heading_sample(int64_t timestamp_ns)
{
    int64_t      time_ns_ = timestamp_ns - m_recording_start_time_ns;
    const double time_ms_ = static_cast<double>(time_ns_) / 1'000'000.0;
    const float  time_ms  = static_cast<float>(time_ms_);

    // record_sample(timestamp_ns);
    const glm::quat orientation_quat = m_camera_controller->get_orientation();
    const float     heading          = glm::yaw(orientation_quat);
    m_heading_graph.samples.push_back(ImVec2{time_ms, heading});
    m_sample_count += 1;
}

#if ERHE_CAMERA_ROLL_DIAGNOSTICS
void Fly_camera_tool::hint_next_camera_write(const char* source)
{
    if (!m_camera_controller) {
        return;
    }
    m_camera_controller->get_roll_monitor().set_next_write_hint(source);
}

void Fly_camera_tool::check_camera_node_roll()
{
    m_node_roll = Roll_measurement{};
    if (!m_camera_controller) {
        return;
    }
    Camera_roll_monitor& monitor = m_camera_controller->get_roll_monitor();
    if (!monitor.enabled) {
        return;
    }
    if (m_context.time != nullptr) {
        monitor.set_frame_number(m_context.time->get_frame_number());
    }

    erhe::scene::Node* node = m_camera_controller->get_node();
    if (node == nullptr) {
        return;
    }

    // The controller tracks its own orientation; what actually gets rendered is
    // the node's world transform. They can disagree - a rotated or scaled parent,
    // or a write that has not been read back yet - and in that case the roll the
    // user sees comes from the node, not from the controller.
    m_node_roll = measure_camera_orientation(node->world_from_node());
    const Roll_measurement controller_roll = measure_camera_orientation(m_camera_controller->get_orientation());
    if (!m_node_roll.roll_valid || !controller_roll.roll_valid) {
        return;
    }

    const float difference_degrees = glm::degrees(m_node_roll.roll_radians - controller_roll.roll_radians);
    if (std::abs(difference_degrees) < 0.001f) {
        return;
    }
    if (std::abs(difference_degrees - m_last_reported_node_roll_difference_degrees) < 0.001f) {
        return; // Steady state already reported - only report changes.
    }
    m_last_reported_node_roll_difference_degrees = difference_degrees;

    const erhe::scene::Node* parent = node->get_parent_node().get();
    log_camera_roll->warn(
        "Camera node world roll {:.6f} deg differs from Frame_controller roll {:.6f} deg by {:.6f} deg - "
        "node '{}', parent '{}', frame {}",
        glm::degrees(m_node_roll.roll_radians),
        glm::degrees(controller_roll.roll_radians),
        difference_degrees,
        node->get_name(),
        (parent != nullptr) ? parent->get_name() : std::string{"(none)"},
        (m_context.time != nullptr) ? m_context.time->get_frame_number() : uint64_t{0}
    );
}
#endif // ERHE_CAMERA_ROLL_DIAGNOSTICS

auto Fly_camera_tool::is_camera_read_only() const -> bool
{
    // A camera node of the scene is content: frozen while its scene is
    // saved; the editor's session-only viewport camera is not saved and moves (R9.6).
    if ((m_context.scene_save_service == nullptr) || !m_context.scene_save_service->is_active() || !m_camera_controller) {
        return false;
    }
    const erhe::scene::Node* const node = m_camera_controller->get_node();
    if ((node == nullptr) || ((node->get_flag_bits() & erhe::Item_flags::session_only) != 0)) {
        return false;
    }
    return m_context.scene_save_service->is_read_only(node->get_item_host());
}

void Fly_camera_tool::on_frame_begin()
{
    if (is_camera_read_only()) {
        return;
    }
    update_camera();
#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    check_camera_node_roll();
#endif
}

void Fly_camera_tool::on_frame_end()
{
    m_jitter.sleep();
}

void Fly_camera_tool::update_fixed_step(const Time_context& time_context)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};

    static_cast<void>(time_context);
    if (!m_camera_controller || is_camera_read_only()) {
        return;
    }
    if (m_camera_control_suspended) {
        return;
    }
    m_camera_controller->update_fixed_step();
}

//    record_sample(timestamp_ns);

auto simple_degrees(const float radians_value) -> float
{
    const auto degrees_value   = glm::degrees(radians_value);
    const auto degrees_mod_360 = std::fmod(degrees_value, 360.0f);
    return (degrees_mod_360 <= 180.0f)
        ? degrees_mod_360
        : degrees_mod_360 - 360.0f;
}

void Fly_camera_tool::show_input_axis_ui(const char* label, erhe::math::Input_axis& input_axis) const
{
    ImGui::PushID(label);

    bool  less  = input_axis.less();
    bool  more  = input_axis.more();
    float damp  = input_axis.damp();
    float value = input_axis.current_value();

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(label);
    if (less) { ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted("<"); }
    if (more) { ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(">"); }

    ImGui::TableSetColumnIndex(3); 
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(3);
    ImGui::SliderFloat("##Fly_camera_tool::show_input_axis_ui() damp", &damp, 0.0f, 1.0, "%.3f", ImGuiSliderFlags_NoRoundToFormat);
    if (ImGui::IsItemEdited()) {
        input_axis.set_damp(damp);
    }
    ImGui::PopID();

    ImGui::TableSetColumnIndex(4); ImGui::SetNextItemWidth(-FLT_MIN); ImGui::Text("%.7f", value);

    ImGui::PopID();
}

#if ERHE_CAMERA_ROLL_DIAGNOSTICS
void Fly_camera_tool::camera_roll_imgui()
{
    if (!ImGui::TreeNodeEx("Camera Roll Diagnostics", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }

    Camera_roll_monitor& monitor = m_camera_controller->get_roll_monitor();
    const Roll_measurement& controller_roll = monitor.get_current();

    ImGui::Checkbox("Enable Roll Monitor", &monitor.enabled);
    ImGui::Checkbox("Capture Callstacks",  &monitor.capture_callstack);
    ImGui::SetItemTooltip("Capture a callstack for events that push the roll past the report threshold. Costly, but identifies the writer.");
    ImGui::Checkbox("Break On First Roll", &monitor.break_on_roll);
    ImGui::SetItemTooltip("DebugBreak() on the first event past the report threshold, when a debugger is attached.");
    ImGui::DragFloat("Delta Threshold (deg)",  &monitor.delta_threshold_degrees,  0.0001f, 0.0f, 1.0f,  "%.5f");
    ImGui::DragFloat("Report Threshold (deg)", &monitor.report_threshold_degrees, 0.001f,  0.0f, 90.0f, "%.4f");

    if (controller_roll.roll_valid) {
        ImGui::Text("Controller roll: %.6f deg", glm::degrees(controller_roll.roll_radians));
    } else {
        ImGui::TextUnformatted("Controller roll: not measurable (looking near straight up/down)");
    }
    if (m_node_roll.roll_valid) {
        ImGui::Text("Camera node roll: %.6f deg", glm::degrees(m_node_roll.roll_radians));
    } else {
        ImGui::TextUnformatted("Camera node roll: not measurable (looking near straight up/down)");
    }
    ImGui::Text("Pitch: %.3f deg, up.y %.6f", glm::degrees(controller_roll.pitch_radians), controller_roll.up_dot_world_up);
    ImGui::Text("Max |roll| seen: %.6f deg", monitor.get_max_abs_roll_degrees());
    ImGui::Text("Basis orthonormality error: %.3e, determinant %.6f", controller_roll.orthonormality_error, controller_roll.determinant);

    if (ImGui::Button("Level Roll")) {
        m_camera_controller->level_roll();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Events")) {
        monitor.clear();
        m_last_reported_node_roll_difference_degrees = 0.0f;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Show Callstacks", &m_show_roll_callstacks);

    const std::deque<Camera_roll_event>& events = monitor.get_events();
    ImGui::Text("Events: %zu", events.size());
    if (ImGui::BeginTable("Camera roll events", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2{0.0f, 200.0f})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Frame",  ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Source", ImGuiTableColumnFlags_WidthStretch, 5.0f);
        ImGui::TableSetupColumn("Roll",   ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Delta",  ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Pitch",  ImGuiTableColumnFlags_WidthStretch, 1.5f);
        ImGui::TableSetupColumn("Detail", ImGuiTableColumnFlags_WidthStretch, 6.0f);
        ImGui::TableHeadersRow();
        // Newest first: the interesting event is the one that just happened.
        for (auto i = events.rbegin(), end = events.rend(); i != end; ++i) {
            const Camera_roll_event& event = *i;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::Text("%llu", static_cast<unsigned long long>(event.frame_number));
            ImGui::TableSetColumnIndex(1);
            if (event.first) {
                ImGui::TextColored(ImVec4{1.0f, 0.4f, 0.4f, 1.0f}, "FIRST %s", event.source.c_str());
            } else {
                ImGui::TextUnformatted(event.source.c_str());
            }
            ImGui::TableSetColumnIndex(2); ImGui::Text("%.6f", event.roll_after_degrees);
            ImGui::TableSetColumnIndex(3); ImGui::Text("%.6f", event.delta_degrees);
            ImGui::TableSetColumnIndex(4); ImGui::Text("%.3f", event.pitch_after_degrees);
            ImGui::TableSetColumnIndex(5); ImGui::TextUnformatted(event.detail.c_str());
            if (m_show_roll_callstacks && !event.callstack.empty()) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(event.callstack.c_str());
            }
        }
        ImGui::EndTable();
    }

    ImGui::TreePop();
}
#endif // ERHE_CAMERA_ROLL_DIAGNOSTICS

void Fly_camera_tool::window_imgui()
{
    ERHE_PROFILE_FUNCTION();

    if (!m_camera_controller) {
        return;
    }

    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock_fly_camera{m_mutex};
    // Both Speed and Turn Speed are re-applied from the effective camera controls
    // whenever the hovered scene view changes, so edits must be written back to
    // that settings source - otherwise hovering a viewport reverts them.
    Camera_controls_config* camera_controls = get_writable_camera_controls();
    const std::shared_ptr<Scene_root> scene_root = get_scene_root();
    if (scene_root) {
        m_scene_settings_edit.begin(*scene_root);
    }
    // An edit of the editor's own controls leaves the scene's settings as they are, which records nothing.
    const auto settings_item = [this, &scene_root]() {
        if (scene_root) {
            m_scene_settings_edit.item(*scene_root, ImGui::IsItemEdited());
        }
    };

    float speed = m_camera_controller->translate_z.max_delta();
    ImGui::SliderFloat("Speed",       &speed,         0.001f, 0.1f); //, "%.3f", logarithmic);
    if (ImGui::IsItemEdited()) {
        config.velocity_max_delta = speed;
        if (camera_controls != nullptr) {
            camera_controls->velocity_max_delta = speed;
        }
        m_camera_controller->translate_x.set_max_delta(speed);
        m_camera_controller->translate_y.set_max_delta(speed);
        m_camera_controller->translate_z.set_max_delta(speed);
        m_camera_controller->zoom.set_max_delta(speed);
    }
    settings_item();
    ImGui::SliderFloat("Move Speed", &m_camera_controller->move_speed, 0.001f, 10.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
    ImGui::SliderFloat("Turn Speed", &m_sensitivity, 0.2f, 2.0f);
    if (ImGui::IsItemEdited() && (camera_controls != nullptr)) {
        camera_controls->sensitivity = m_sensitivity;
    }
    settings_item();
    m_scene_settings_edit.end();

#if ERHE_CAMERA_ROLL_DIAGNOSTICS
    camera_roll_imgui();
#endif


    //erhe::math::Input_axis& control = m_camera_controller->translate_x;
    if (ImGui::TreeNodeEx("Debug", ImGuiTreeNodeFlags_None)) {
        ImGui::Text("Input events: %zu", m_sample_count);
        m_jitter.imgui();
        ImGui::Separator();
        ImGui::SliderFloat("Synth Input Distance", &m_synth_distance, 10.0f, 10000.0f);
        ImGui::Separator();

        ImGui::Checkbox   ("Use Viewport Camera", &m_use_viewport_camera);

        if (ImGui::TreeNodeEx("Controls", ImGuiTreeNodeFlags_None)) {
            ImGui::BeginTable("Controls", 8, ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_RowBg);
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name",  ImGuiTableColumnFlags_WidthStretch, 5.0f);
            ImGui::TableSetupColumn("Less",  ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("More",  ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("damp",  ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableHeadersRow();
            show_input_axis_ui("Tx", m_camera_controller->translate_x);
            show_input_axis_ui("Ty", m_camera_controller->translate_y);
            show_input_axis_ui("Tz", m_camera_controller->translate_z);
            show_input_axis_ui("Zoom", m_camera_controller->zoom);
            show_input_axis_ui("Rx", m_camera_controller->rotate_x);
            show_input_axis_ui("Ry", m_camera_controller->rotate_y);
            show_input_axis_ui("Rz", m_camera_controller->rotate_z);
            show_input_axis_ui("sm", m_camera_controller->speed_modifier);
            ImGui::EndTable();
            ImGui::TreePop();
        }

                           ImGui::Checkbox("Tx",      &m_tx_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Ty",      &m_ty_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Tz",      &m_tz_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Px",      &m_px_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Py",      &m_py_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Pz",      &m_pz_graph     .plot);
        ImGui::SameLine(); ImGui::Checkbox("Heading", &m_heading_graph.plot);

        if (m_tx_graph     .plot) ImGui::SliderFloat("Tx Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_ty_graph     .plot) ImGui::SliderFloat("Ty Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_tz_graph     .plot) ImGui::SliderFloat("Tz Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_px_graph     .plot) ImGui::SliderFloat("Px Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_py_graph     .plot) ImGui::SliderFloat("Py Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_pz_graph     .plot) ImGui::SliderFloat("Pz Scale",     &m_tx_graph      .y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);
        if (m_heading_graph.plot) ImGui::SliderFloat("Heading Scale", &m_heading_graph.y_scale, 0.0001f, 1000000.0f, "%.5f", ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_Logarithmic);

        ImGui::TreePop();
    }

    if (!m_recording) {
        if (ImGui::Button("Start Recording")) {
            m_events         .clear();
            m_tx_graph       .clear();
            m_ty_graph       .clear();
            m_tz_graph       .clear();
            m_px_graph       .clear();
            m_py_graph       .clear();
            m_pz_graph       .clear();
            m_heading_graph  .clear();
            m_recording_start_time_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            m_sample_count = 0;
            m_recording = true;
        }
    } else {
        if (ImGui::Button("Stop Recording")) {
            m_recording = false;
        }
    }

    if (m_graph_plotter.begin()) {
        for (const Event& event : m_events) {
            m_graph_plotter.sample_x_line(event.x, 0x88008800);
        }
        m_graph_plotter.plot(m_tx_graph     );
        m_graph_plotter.plot(m_ty_graph     );
        m_graph_plotter.plot(m_tz_graph     );
        m_graph_plotter.plot(m_px_graph     );
        m_graph_plotter.plot(m_py_graph     );
        m_graph_plotter.plot(m_pz_graph     );
        m_graph_plotter.plot(m_heading_graph);
        for (const Event& event : m_events) {
            m_graph_plotter.sample_text(event.x, 0.0f, event.text.c_str(), 0xff00ff00);
        }
        m_graph_plotter.end();
    }
}

}
