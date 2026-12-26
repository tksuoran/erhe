#pragma once

#include "manual.hpp"

#include "erhe_commands/command.hpp"

namespace erhe::imgui { class Imgui_host; class Imgui_window; };

namespace editor {

class App_context;

class Imgui_builtin_windows
{
public:
    bool demo         {false};
    bool metrics      {false};
    bool debug_log    {false};
    bool id_stack_tool{false};
    bool about        {false};
    bool style_editor {false};
    bool user_guide   {false};
};

class App_windows
{
public:
    App_windows(App_context& context, erhe::commands::Commands& commands);

    void viewport_menu(erhe::imgui::Imgui_host& imgui_host);

    [[nodiscard]] auto get_manual() const -> const Manual&;

private:
    void builtin_imgui_window_menu();
    void help_menu                (erhe::imgui::Imgui_host& imgui_host);
    void open_tool_window         (erhe::imgui::Imgui_host& imgui_host, erhe::imgui::Imgui_window& window);

    void renderdoc_capture();

    App_context&                   m_context;
    Imgui_builtin_windows          m_imgui_builtin_windows;
    Manual                         m_manual;
    erhe::commands::Lambda_command m_renderdoc_capture_command;
};

}
