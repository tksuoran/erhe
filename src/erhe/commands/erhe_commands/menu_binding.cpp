#include "erhe_commands/menu_binding.hpp"
#include "erhe_commands/command.hpp"

namespace erhe::commands {

Menu_binding::Menu_binding(Command* const command, std::string_view menu_path)
    : Command_binding{command}
    , m_menu_path{menu_path}
{
}

Menu_binding::Menu_binding() = default;

auto Menu_binding::get_menu_path() const -> const std::string&
{
    return m_menu_path;
}

auto Menu_binding::get_shortcut_label() const -> const std::string&
{
    return m_shortcut_label;
}

void Menu_binding::set_shortcut_label(const std::string_view label)
{
    m_shortcut_label = label;
}

} // namespace erhe::commands

