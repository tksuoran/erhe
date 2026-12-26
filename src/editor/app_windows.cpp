#include "app_windows.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "app_context.hpp"
#include "app_rendering.hpp"
#include "level/level_kit_create_menu.hpp"
#include "operations/operations_window.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/selection_tool.hpp"
#include "windows/input_bindings_window.hpp"
#include "windows/licenses_window.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#endif
#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_commands/menu_binding.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_window/window.hpp"

namespace editor {

App_windows::App_windows(
    App_context&              context,
    erhe::commands::Commands& commands
)
    : m_context{context}
    , m_renderdoc_capture_command{commands, "RenderDoc.Capture", [this]() -> bool { renderdoc_capture(); return true; } }
{
    commands.register_command(&m_renderdoc_capture_command);

    if (context.renderdoc) {
        commands.bind_command_to_menu(&m_renderdoc_capture_command, "Developer.RenderDoc Capture");
        commands.bind_command_to_key(&m_renderdoc_capture_command, erhe::window::Key_f9); //, true, erhe::window::Key_modifier_bit_ctrl);
    }
}

void App_windows::renderdoc_capture()
{
    if (m_context.renderdoc) {
        m_context.app_rendering->trigger_capture();
    }
}

auto App_windows::get_manual() const -> const Manual&
{
    return m_manual;
}

void App_windows::open_tool_window(erhe::imgui::Imgui_host& imgui_host, erhe::imgui::Imgui_window& window)
{
    window.set_imgui_host(&imgui_host);
    window.show_window();
    window.request_window_focus();
}

void App_windows::help_menu(erhe::imgui::Imgui_host& imgui_host)
{
    if (!ImGui::BeginMenu("Help")) {
        return;
    }
    if (ImGui::MenuItem("Manual", nullptr, false, m_manual.is_there())) {
        m_manual.open(*m_context.context_window);
    }
    ImGui::SetItemTooltip("%s", m_manual.get_tooltip());
    Input_bindings_window* input_bindings_window = m_context.input_bindings_window;
    if ((input_bindings_window != nullptr) && ImGui::MenuItem("Input Bindings")) {
        open_tool_window(imgui_host, *input_bindings_window);
    }
    Licenses_window* licenses_window = m_context.licenses_window;
    if ((licenses_window != nullptr) && ImGui::MenuItem("Open Source Licenses")) {
        open_tool_window(imgui_host, *licenses_window);
    }
    ImGui::EndMenu();
}

void App_windows::builtin_imgui_window_menu()
{
    if (ImGui::BeginMenu("ImGui")) {
        ImGui::MenuItem("Demo",             "", &m_imgui_builtin_windows.demo);
        ImGui::MenuItem("Metrics/Debugger", "", &m_imgui_builtin_windows.metrics);
        ImGui::MenuItem("Debug Log",        "", &m_imgui_builtin_windows.debug_log);
        ImGui::MenuItem("ID Stack Tool",    "", &m_imgui_builtin_windows.id_stack_tool);
        ImGui::MenuItem("About",            "", &m_imgui_builtin_windows.about);
        ImGui::MenuItem("Style Editor",     "", &m_imgui_builtin_windows.style_editor);
        ImGui::MenuItem("User Guide",       "", &m_imgui_builtin_windows.user_guide);
        ImGui::EndMenu();
    }
}

namespace {

// Whether a Commands menu entry changes a scene or an asset, which a play refuses (doc/editor/operations.md "While a scene plays").
[[nodiscard]] auto is_edit_menu_path(const std::string& menu_path) -> bool
{
    const std::size_t dot = menu_path.find('.');
    const std::string top = menu_path.substr(0, dot);
    if (top == "Edit") {
        return (menu_path != "Edit.Clear Selection") && (menu_path != "Edit.Restore Last Selection") && (menu_path != "Edit.Copy");
    }
    return (top == "Create") || (top == "Geometry") || (top == "Mesh") || (top == "File");
}

} // anonymous namespace

void App_windows::viewport_menu(erhe::imgui::Imgui_host& imgui_host)
{
    const Play_hold play_hold = m_context.operation_stack->get_play_hold(); // asked once per frame
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{10.0f, 10.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{10.0f, 2.0f});

    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Exit")) {
                int64_t timestamp_ns = 0; // TODO
                m_context.context_window->handle_window_close_event(timestamp_ns);
            }
            ImGui::EndMenu();
        }
        if (m_context.developer_mode) {
            if (ImGui::BeginMenu("Developer")) {
                m_context.imgui_windows->window_menu_entries(imgui_host, true);
                ImGui::Separator();

                if (m_context.renderdoc) {
#if defined(ERHE_XR_LIBRARY_OPENXR)
                    if (m_context.OpenXR && m_context.headset_view->is_active()) {
                        if (ImGui::MenuItem("Make OpenXR RenderDoc Capture")) {
                            m_context.app_rendering->request_renderdoc_capture();
                        }
                    }
#endif
                }
                // Logs a warning for every transform write to a node carrying
                // Item_flags::no_transform_update. Nodes driven by awake
                // physics bodies carry the flag and are written every step,
                // so expect those to be reported while this is enabled.
                ImGui::MenuItem("Warn On No-Transform-Update Writes", nullptr, &erhe::scene::Node::s_check_no_transform_update_writes);
                ImGui::EndMenu();
            }
        }

        if (ImGui::BeginMenu("Commands")) {
        const auto& menu_bindings = m_context.commands->get_menu_bindings();
        for (const erhe::commands::Menu_binding& menu_binding : menu_bindings) {
            const std::string& menu_path = menu_binding.get_menu_path();
            std::size_t path_end = menu_path.length();
            std::size_t offset = 0;
                std::vector<std::string> menu_path_entries;
                while (true) {
                    std::size_t separator_position = menu_path.find_first_of('.', offset);
                    if (separator_position == std::string::npos) {
                        separator_position = path_end;
                    }
                    std::size_t span_length = separator_position - offset;
                    if (span_length > 1) {
                        const std::string menu_label = menu_path.substr(offset, span_length);
                        menu_path_entries.emplace_back(menu_label);
                    }
                    offset = separator_position + 1;
                    if (offset >= path_end) {
                        break;
                    }
                }
                bool activate = false;
                size_t begin_menu_count = 0;
                const bool edit_entry = (play_hold == Play_hold::playing) && is_edit_menu_path(menu_path);
                for (size_t i = 0, end = menu_path_entries.size(); i < end; ++i) {
                    const std::string& label = menu_path_entries[i];
                    if (i == end - 1) {
                        const std::string& shortcut = menu_binding.get_shortcut_label();
                        activate = ImGui::MenuItem(label.c_str(), shortcut.empty() ? nullptr : shortcut.c_str(), false, !edit_entry);
                        if (edit_entry) {
                            play_gate_tooltip(*m_context.operation_stack, play_hold, label);
                        }
                    } else {
                        if (!ImGui::BeginMenu(label.c_str())) {
                            break;
                        }
                        ++begin_menu_count;
                    }
                }
                for (size_t i = 0; i < begin_menu_count; ++i) {
                    ImGui::EndMenu();
                }
                if (activate) {
                    erhe::commands::Command* command = menu_binding.get_command();
                    if (command != nullptr) {
                        if (command->is_enabled()) {
                            // Deferred out of the ImGui iteration: a command
                            // may create windows, nodes or GPU work.
                            m_context.imgui_windows->queue(
                                [command]() {
                                    static_cast<void>(command->try_call());
                                }
                            );
                        }
                    }
                }
            }
            // U47: the Level Kit submenu appends to Create, in the active scene under its root.
            if (ImGui::BeginMenu("Create")) {
                ImGui::Separator();
                const std::shared_ptr<Scene_root> scene_root = (m_context.selection != nullptr) ? m_context.selection->get_active_scene_root() : std::shared_ptr<Scene_root>{};
                const Play_gate_scope play_gate{*m_context.operation_stack, play_hold, "Create", Play_gate_extent::group};
                static_cast<void>(level_kit_create_menu(m_context, scene_root, {}, std::nullopt));
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }

        if (ImGui::BeginMenu("Window")) {
            m_context.imgui_windows->window_menu_entries(imgui_host, false);

            ImGui::Separator();

            builtin_imgui_window_menu();

            ImGui::Separator();

            if (ImGui::MenuItem("Open Four View")) {
                // Deferred out of ImGui iteration: creates windows.
                m_context.imgui_windows->queue(
                    [this]() {
                        m_context.scene_views->open_four_view();
                    }
                );
            }

            ImGui::Separator();

            const auto& windows = m_context.imgui_windows->get_windows();
            if (ImGui::MenuItem("Close All")) {
                for (const auto& window : windows) {
                    window->hide_window();
                }
            }
            if (ImGui::MenuItem("Open All")) {
                for (const auto& window : windows) {
                    window->show_window();
                }
            }
            ImGui::EndMenu();
        }
        help_menu(imgui_host);
        ImGui::EndMainMenuBar();
    }

    ImGui::PopStyleVar(2);

    // Pending modal confirmation dialogs (e.g. File > Save Scene overwrite),
    // rendered from this per-frame host begin callback so they show regardless
    // of any editor window's visibility.
    m_context.operations->imgui_modal_dialogs();

    if (m_imgui_builtin_windows.demo) {
        ImGui::ShowDemoWindow(&m_imgui_builtin_windows.demo);
    }

    if (m_imgui_builtin_windows.metrics) {
        ImGui::ShowMetricsWindow(&m_imgui_builtin_windows.metrics);
    }

    if (m_imgui_builtin_windows.debug_log) {
        ImGui::ShowDebugLogWindow(&m_imgui_builtin_windows.debug_log);
    }

    if (m_imgui_builtin_windows.id_stack_tool) {
        ImGui::ShowIDStackToolWindow(&m_imgui_builtin_windows.id_stack_tool);
    }

    if (m_imgui_builtin_windows.about) {
        ImGui::ShowAboutWindow(&m_imgui_builtin_windows.about);
    }

    if (m_imgui_builtin_windows.style_editor) {
        ImGui::Begin("Dear ImGui Style Editor", &m_imgui_builtin_windows.style_editor);
        ImGui::ShowStyleEditor();
        ImGui::End();
    }
}

}
