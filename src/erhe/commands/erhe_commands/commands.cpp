// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_commands/commands.hpp"
#include "erhe_commands/command.hpp"
#include "erhe_commands/commands_log.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_commands/mouse_button_binding.hpp"
#include "erhe_commands/mouse_drag_binding.hpp"
#include "erhe_commands/mouse_motion_binding.hpp"
#include "erhe_commands/mouse_wheel_binding.hpp"
#include "erhe_commands/update_binding.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "erhe_commands/xr_boolean_binding.hpp"
#   include "erhe_commands/xr_float_binding.hpp"
#   include "erhe_commands/xr_vector2f_binding.hpp"
#   include "erhe_xr/xr_action.hpp"
#endif

#include <fmt/format.h>

#include <algorithm>

namespace erhe::commands {

Commands::~Commands() noexcept
{
}

void Commands::register_command(Command* const command)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};

    const std::string_view name{command->get_name()};
    ERHE_VERIFY(!name.empty());
    for (const Command* const existing : m_commands) {
        if (name == existing->get_name()) {
            ERHE_FATAL("Command name '%s' is already registered", command->get_name());
        }
    }
    m_commands.push_back(command);
}

auto Commands::get_commands() const -> const std::vector<Command*>&
{
    return m_commands;
}

auto Commands::find_command(std::string_view name) const -> Command*
{
    // Matches get_commands(): read-only access without locking. All commands
    // are registered during init before any caller of find_command runs.
    for (Command* const command : m_commands) {
        if (name == command->get_name()) {
            return command;
        }
    }
    return nullptr;
}

auto Commands::get_key_bindings() const -> const std::vector<Key_binding>&
{
    return m_key_bindings;
}

auto Commands::get_menu_bindings() const -> const std::vector<Menu_binding>&
{
    return m_menu_bindings;
}

auto Commands::get_mouse_bindings() const -> const std::vector<std::unique_ptr<Mouse_binding>>&
{
    return m_mouse_bindings;
}

auto Commands::get_mouse_wheel_bindings() const -> const std::vector<std::unique_ptr<Mouse_wheel_binding>>&
{
    return m_mouse_wheel_bindings;
}

auto Commands::get_controller_axis_bindings() const -> const std::vector<Controller_axis_binding>&
{
    return m_controller_axis_bindings;
}

auto Commands::get_controller_button_bindings() const -> const std::vector<Controller_button_binding>&
{
    return m_controller_button_bindings;
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
auto Commands::get_xr_boolean_bindings() const -> const std::vector<Xr_boolean_binding>&
{
    return m_xr_boolean_bindings;
}

auto Commands::get_xr_float_bindings() const -> const std::vector<Xr_float_binding>&
{
    return m_xr_float_bindings;
}

auto Commands::get_xr_vector2f_bindings() const -> const std::vector<Xr_vector2f_binding>&
{
    return m_xr_vector2f_bindings;
}
#endif

auto Commands::get_update_bindings() const -> const std::vector<Update_binding>&
{
    return m_update_bindings;
}

void Commands::bind_command_to_menu(Command* command, std::string_view menu_path, std::function<bool()> enabled_callback)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_menu_bindings.emplace_back(command, menu_path, enabled_callback);
    m_bindings_dirty = true; // shortcut label
}

void Commands::bind_command_to_key(
    Command* const                command,
    const erhe::window::Keycode   code,
    const Button_trigger          trigger,
    const std::optional<uint32_t> modifier_mask
)
{
    record_default_binding(
        command,
        Binding_desc{.kind = Binding_kind::key, .code = code, .modifier_mask = modifier_mask, .trigger = trigger}
    );
}

void Commands::bind_command_to_mouse_button(
    Command* const                   command,
    const erhe::window::Mouse_button button,
    const Button_trigger             trigger,
    const std::optional<uint32_t>    modifier_mask
)
{
    record_default_binding(
        command,
        Binding_desc{.kind = Binding_kind::mouse_button, .code = static_cast<int>(button), .modifier_mask = modifier_mask, .trigger = trigger}
    );
}

void Commands::bind_command_to_mouse_wheel(Command* const command, const std::optional<uint32_t> modifier_mask)
{
    record_default_binding(command, Binding_desc{.kind = Binding_kind::mouse_wheel, .modifier_mask = modifier_mask});
}

void Commands::bind_command_to_mouse_motion(Command* const command, const std::optional<uint32_t> modifier_mask)
{
    record_default_binding(command, Binding_desc{.kind = Binding_kind::mouse_motion, .modifier_mask = modifier_mask});
}

void Commands::bind_command_to_mouse_drag(
    Command* const                   command,
    const erhe::window::Mouse_button button,
    const bool                       call_on_button_down_without_motion,
    const std::optional<uint32_t>    modifier_mask,
    const Drag_modifier_match        modifier_match
)
{
    record_default_binding(
        command,
        Binding_desc{
            .kind                                    = Binding_kind::mouse_drag,
            .code                                    = static_cast<int>(button),
            .modifier_mask                           = modifier_mask,
            .drag_call_on_button_down_without_motion = call_on_button_down_without_motion,
            .drag_modifier_match                     = modifier_match
        }
    );
}

void Commands::bind_command_to_controller_axis(Command* command, const int axis, std::optional<uint32_t> modifier_mask)
{
    record_default_binding(command, Binding_desc{.kind = Binding_kind::controller_axis, .code = axis, .modifier_mask = modifier_mask});
}

void Commands::bind_command_to_controller_button(
    Command* const                   command,
    const erhe::window::Mouse_button button,
    const Button_trigger             button_trigger,
    const std::optional<uint32_t>    modifier_mask
)
{
    record_default_binding(
        command,
        Binding_desc{.kind = Binding_kind::controller_button, .code = static_cast<int>(button), .modifier_mask = modifier_mask, .trigger = button_trigger}
    );
}

void Commands::record_default_binding(Command* const command, const Binding_desc& desc)
{
    ERHE_VERIFY(command != nullptr);
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};

    // A command consumes one kind of input; its editable bindings (default
    // and user) are all of that kind (doc/erhe/commands.md).
    for (const Binding_entry& existing : m_default_bindings) {
        if ((existing.command == command) && (existing.desc.get_input_kind() != desc.get_input_kind())) {
            ERHE_FATAL(
                "Command '%s' bound to both %s and %s input",
                command->get_name(), c_str(existing.desc.get_input_kind()), c_str(desc.get_input_kind())
            );
        }
    }
    m_default_bindings.push_back(Binding_entry{.command = command, .desc = desc});
    m_bindings_dirty = true;
}

void Commands::mark_bindings_changed(Command* const command)
{
    if (std::find(m_changed_commands.begin(), m_changed_commands.end(), command) == m_changed_commands.end()) {
        m_changed_commands.push_back(command);
    }
    m_bindings_dirty = true;
}

auto Commands::find_override(const Command* const command) const -> const Command_override*
{
    for (const Command_override& entry : m_overrides) {
        if (entry.command == command) {
            return &entry;
        }
    }
    return nullptr;
}

auto Commands::get_input_kind_nolock(const Command& command) const -> Input_kind
{
    for (const Binding_entry& entry : m_default_bindings) {
        if (entry.command == &command) {
            return entry.desc.get_input_kind();
        }
    }
    // A command offered only in a menu is a button command: any key or
    // button can call it.
    for (const Menu_binding& menu_binding : m_menu_bindings) {
        if (menu_binding.get_command() == &command) {
            return Input_kind::button;
        }
    }
    return Input_kind::internal;
}

auto Commands::get_input_kind(const Command& command) const -> Input_kind
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    return get_input_kind_nolock(command);
}

auto Commands::has_binding_override(const Command& command) const -> bool
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    return find_override(&command) != nullptr;
}

void Commands::get_default_bindings(const Command& command, std::vector<Binding_desc>& out) const
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    out.clear();
    for (const Binding_entry& entry : m_default_bindings) {
        if (entry.command == &command) {
            out.push_back(entry.desc);
        }
    }
}

void Commands::get_effective_bindings_nolock(const Command& command, std::vector<Binding_desc>& out) const
{
    out.clear();
    const Command_override* const override_entry = find_override(&command);
    if (override_entry != nullptr) {
        out.insert(out.end(), override_entry->bindings.begin(), override_entry->bindings.end());
        return;
    }
    for (const Binding_entry& entry : m_default_bindings) {
        if (entry.command == &command) {
            out.push_back(entry.desc);
        }
    }
}

void Commands::get_effective_bindings(const Command& command, std::vector<Binding_desc>& out) const
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    get_effective_bindings_nolock(command, out);
}

auto Commands::set_binding_override_nolock(Command& command, const std::span<const Binding_desc> bindings, std::string* const error) -> bool
{
    const Input_kind input_kind = get_input_kind_nolock(command);
    if (input_kind == Input_kind::internal) {
        if (error != nullptr) {
            *error = fmt::format("command '{}' is not user-bindable", command.get_name());
        }
        return false;
    }

    // Command-owned drag semantics come from the command's default drag
    // binding (Binding_desc::drag_call_on_button_down_without_motion).
    bool                drag_call_on_button_down_without_motion = false;
    Drag_modifier_match drag_modifier_match                     = Drag_modifier_match::subset;
    for (const Binding_entry& entry : m_default_bindings) {
        if ((entry.command == &command) && (entry.desc.kind == Binding_kind::mouse_drag)) {
            drag_call_on_button_down_without_motion = entry.desc.drag_call_on_button_down_without_motion;
            drag_modifier_match                     = entry.desc.drag_modifier_match;
            break;
        }
    }

    Command_override new_override{.command = &command, .bindings = {}};
    for (const Binding_desc& desc : bindings) {
        if (desc.get_input_kind() != input_kind) {
            if (error != nullptr) {
                *error = fmt::format(
                    "binding '{}' is {} input, command '{}' takes {} input",
                    desc.to_string(), c_str(desc.get_input_kind()), command.get_name(), c_str(input_kind)
                );
            }
            return false;
        }
        if ((desc.kind == Binding_kind::mouse_button) && (desc.trigger == Button_trigger::Any)) {
            if (error != nullptr) {
                *error = fmt::format("binding '{}': a mouse button click cannot trigger on any", desc.to_string());
            }
            return false;
        }
        std::string reason;
        if (!command.accepts_binding(desc, reason)) {
            if (error != nullptr) {
                *error = fmt::format("binding '{}': {}", desc.to_string(), reason);
            }
            return false;
        }
        Binding_desc stored = desc;
        stored.drag_call_on_button_down_without_motion = drag_call_on_button_down_without_motion;
        stored.drag_modifier_match                     = drag_modifier_match;
        new_override.bindings.push_back(stored);
    }

    for (Command_override& entry : m_overrides) {
        if (entry.command == &command) {
            entry.bindings = std::move(new_override.bindings);
            mark_bindings_changed(&command);
            return true;
        }
    }
    m_overrides.push_back(std::move(new_override));
    mark_bindings_changed(&command);
    return true;
}

auto Commands::set_binding_override(Command& command, const std::span<const Binding_desc> bindings, std::string* const error) -> bool
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    return set_binding_override_nolock(command, bindings, error);
}

void Commands::clear_binding_override(Command& command)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    const auto i = std::find_if(
        m_overrides.begin(),
        m_overrides.end(),
        [&command](const Command_override& entry) { return entry.command == &command; }
    );
    if (i == m_overrides.end()) {
        return;
    }
    m_overrides.erase(i);
    mark_bindings_changed(&command);
}

void Commands::clear_all_binding_overrides()
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    for (const Command_override& entry : m_overrides) {
        mark_bindings_changed(entry.command);
    }
    m_overrides.clear();
    m_unresolved_overrides.clear();
}

void Commands::get_binding_overrides(std::vector<Binding_override>& out) const
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    out.clear();
    for (const Command_override& entry : m_overrides) {
        out.push_back(Binding_override{.command_name = entry.command->get_name(), .bindings = entry.bindings});
    }
    out.insert(out.end(), m_unresolved_overrides.begin(), m_unresolved_overrides.end());
}

void Commands::apply_binding_overrides(const std::span<const Binding_override> overrides)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    for (const Command_override& entry : m_overrides) {
        mark_bindings_changed(entry.command);
    }
    m_overrides.clear();
    m_unresolved_overrides.clear();

    for (const Binding_override& entry : overrides) {
        Command* command = nullptr;
        for (Command* const candidate : m_commands) {
            if (entry.command_name == candidate->get_name()) {
                command = candidate;
                break;
            }
        }
        if (command == nullptr) {
            log_input->info("Binding override for unknown command '{}' kept as is", entry.command_name);
            m_unresolved_overrides.push_back(entry);
            continue;
        }
        std::string error;
        if (!set_binding_override_nolock(*command, entry.bindings, &error)) {
            log_input->warn("Binding override for '{}' dropped: {}", entry.command_name, error);
        }
    }
}

auto Commands::get_binding_conflicts() const -> const std::vector<Binding_conflict>&
{
    return m_binding_conflicts;
}

void Commands::add_bindings_changed_callback(std::function<void()> callback)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_bindings_changed_callbacks.push_back(std::move(callback));
}

void Commands::add_dispatch_binding(Command* const command, const Binding_desc& desc)
{
    switch (desc.kind) {
        case Binding_kind::key: {
            m_key_bindings.emplace_back(command, desc.code, desc.trigger, desc.modifier_mask);
            break;
        }
        case Binding_kind::mouse_button: {
            m_mouse_bindings.push_back(
                std::make_unique<Mouse_button_binding>(
                    command, static_cast<erhe::window::Mouse_button>(desc.code), desc.trigger, desc.modifier_mask
                )
            );
            break;
        }
        case Binding_kind::mouse_drag: {
            m_mouse_bindings.push_back(
                std::make_unique<Mouse_drag_binding>(
                    command, static_cast<erhe::window::Mouse_button>(desc.code), desc.drag_call_on_button_down_without_motion, desc.modifier_mask,
                    desc.drag_modifier_match
                )
            );
            break;
        }
        case Binding_kind::mouse_motion: {
            m_mouse_bindings.push_back(std::make_unique<Mouse_motion_binding>(command, desc.modifier_mask));
            break;
        }
        case Binding_kind::mouse_wheel: {
            m_mouse_wheel_bindings.push_back(std::make_unique<Mouse_wheel_binding>(command, desc.modifier_mask));
            break;
        }
        case Binding_kind::controller_axis: {
            m_controller_axis_bindings.emplace_back(command, desc.code, desc.modifier_mask);
            break;
        }
        case Binding_kind::controller_button: {
            m_controller_button_bindings.emplace_back(command, desc.code, desc.trigger, desc.modifier_mask);
            break;
        }
        default: {
            ERHE_FATAL("bad Binding_kind");
        }
    }
}

// Cold path: runs once after bindings were declared or edited, never in the
// steady state.
void Commands::rebuild_bindings_if_dirty()
{
    if (!m_bindings_dirty) {
        return;
    }
    m_bindings_dirty = false;

    // A command whose bindings changed must not stay mid-gesture on a binding
    // that no longer exists.
    for (Command* const command : m_changed_commands) {
        if (m_active_mouse_command == command) {
            m_active_mouse_command = nullptr;
        }
        const State state = command->get_command_state();
        if ((state == State::Ready) || (state == State::Active)) {
            command->set_inactive();
        }
    }
    m_changed_commands.clear();

    m_effective_bindings        .clear();
    m_key_bindings              .clear();
    m_mouse_bindings            .clear();
    m_mouse_wheel_bindings      .clear();
    m_controller_axis_bindings  .clear();
    m_controller_button_bindings.clear();

    // Declaration order is kept (key bindings dispatch in that order, those
    // with a modifier mask first and fallback commands last, see below). An overridden command's
    // bindings take the place of its first default.
    std::vector<const Command*> emitted_overrides;
    for (const Binding_entry& entry : m_default_bindings) {
        const Command_override* const override_entry = find_override(entry.command);
        if (override_entry == nullptr) {
            add_dispatch_binding(entry.command, entry.desc);
            m_effective_bindings.push_back(entry);
            continue;
        }
        if (std::find(emitted_overrides.begin(), emitted_overrides.end(), entry.command) != emitted_overrides.end()) {
            continue;
        }
        emitted_overrides.push_back(entry.command);
        for (const Binding_desc& desc : override_entry->bindings) {
            add_dispatch_binding(entry.command, desc);
            m_effective_bindings.push_back(Binding_entry{.command = entry.command, .desc = desc});
        }
    }
    // Overrides of commands without default bindings (menu-only commands).
    for (const Command_override& override_entry : m_overrides) {
        if (std::find(emitted_overrides.begin(), emitted_overrides.end(), override_entry.command) != emitted_overrides.end()) {
            continue;
        }
        for (const Binding_desc& desc : override_entry.bindings) {
            add_dispatch_binding(override_entry.command, desc);
            m_effective_bindings.push_back(Binding_entry{.command = override_entry.command, .desc = desc});
        }
    }

    // A key binding with a modifier mask dispatches before every binding
    // without one; declaration order holds within each group. A mask-less
    // binding matches any modifiers, so without this Ctrl+A would reach a
    // plain A binding (the fly camera's strafe) first whenever that binding
    // was declared earlier, and the Ctrl+A binding would never see the press.
    const auto is_masked = [](const Key_binding& binding) -> bool {
        return binding.get_modifier_mask().has_value();
    };
    const auto fallbacks = std::stable_partition(
        m_key_bindings.begin(),
        m_key_bindings.end(),
        [](const Key_binding& binding) -> bool {
            return !binding.get_command()->is_key_fallback();
        }
    );
    std::stable_partition(m_key_bindings.begin(), fallbacks,            is_masked);
    std::stable_partition(fallbacks,              m_key_bindings.end(), is_masked);

    update_binding_conflicts();
    update_menu_shortcut_labels();

    sort_mouse_bindings();
    sort_mouse_wheel_bindings();
    sort_controller_bindings();

    for (const std::function<void()>& callback : m_bindings_changed_callbacks) {
        callback();
    }
}

void Commands::update_binding_conflicts()
{
    m_binding_conflicts.clear();
    for (std::size_t i = 0, end = m_effective_bindings.size(); i < end; ++i) {
        const Binding_entry& lhs = m_effective_bindings[i];
        for (std::size_t j = i + 1; j < end; ++j) {
            const Binding_entry& rhs = m_effective_bindings[j];
            // A focus-only command takes input only while its host holds the focus, when no other host's command does.
            const bool exclusive =
                (lhs.command->get_host() != rhs.command->get_host()) && (lhs.command->is_focus_only() || rhs.command->is_focus_only());
            if ((lhs.command != rhs.command) && !exclusive && lhs.desc.overlaps(rhs.desc)) {
                m_binding_conflicts.push_back(Binding_conflict{.command = lhs.command, .other_command = rhs.command, .binding = lhs.desc});
                m_binding_conflicts.push_back(Binding_conflict{.command = rhs.command, .other_command = lhs.command, .binding = rhs.desc});
            }
        }
    }
}

void Commands::update_menu_shortcut_labels()
{
    for (Menu_binding& menu_binding : m_menu_bindings) {
        const Command* const command = menu_binding.get_command();
        std::string label;
        for (const Binding_entry& entry : m_effective_bindings) {
            if ((entry.command == command) && (entry.desc.get_input_kind() == Input_kind::button)) {
                label = entry.desc.to_display_string();
                break;
            }
        }
        menu_binding.set_shortcut_label(label);
    }
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
void Commands::bind_command_to_xr_boolean_action(
    Command* const                     command,
    erhe::xr::Xr_action_boolean* const xr_action,
    const Button_trigger               button_trigger
)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_xr_boolean_bindings.emplace_back(command, xr_action, button_trigger);
}

void Commands::bind_command_to_xr_float_action(Command* const command, erhe::xr::Xr_action_float* const xr_action)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_xr_float_bindings.emplace_back(command, xr_action);
}

void Commands::bind_command_to_xr_vector2f_action(Command* const command, erhe::xr::Xr_action_vector2f* const xr_action)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_xr_vector2f_bindings.emplace_back(command, xr_action);
}
#endif

void Commands::bind_command_to_update(Command* const command)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    m_update_bindings.emplace_back(command);
}

void Commands::command_inactivated(Command* const command)
{
    // std::lock_guard<std::mutex> lock{m_command_mutex};

    if (m_active_mouse_command == command) {
        m_active_mouse_command = nullptr;
    }
}

void Commands::tick(int64_t timestamp_ns, std::vector<erhe::window::Input_event>& input_events)
{
    ERHE_PROFILE_FUNCTION();

    // log_input_frame->info("Commands::tick()");

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};

    rebuild_bindings_if_dirty();

    // Commands called below may request sort_bindings(); the request is
    // applied between events, never while a dispatch table is iterated.
    m_dispatching    = true;
    m_sort_requested = false;

    //if (input_events.empty()) {
    //    SPDLOG_LOGGER_TRACE(log_input_frame, "Commands - no input events");
    //}
#if defined(ERHE_XR_LIBRARY_OPENXR)
    sort_xr_bindings();
#endif
    for (erhe::window::Input_event& input_event : input_events) {
        /// TODO
        /// if (input_event.timestamp_ns > timestamp_ns) {
        ///     break;
        /// }
        if (m_sort_requested) {
            m_sort_requested = false;
            sort_dispatch_bindings();
        }
        if (!input_event.handled) {
            dispatch_input_event(input_event);
            SPDLOG_LOGGER_TRACE(log_input_frame, "Commands processed {} - {}", input_event.describe(), input_event.handled ? "handled" : "stays unhandled");
            SPDLOG_LOGGER_TRACE(log_input      , "Commands processed {} - {}", input_event.describe(), input_event.handled ? "handled" : "stays unhandled");
        } else {
            SPDLOG_LOGGER_TRACE(log_input_frame, "Commands skipped already handled {}", input_event.describe());
            SPDLOG_LOGGER_TRACE(log_input      , "Commands skipped already handled {}", input_event.describe());
        }
    }

    for (auto& binding : m_update_bindings) {
        if (!binding.is_command_host_enabled()) {
            continue;
        }
        binding.on_update();
    }

    // Call mouse drag bindings if buttons are being held down
    if (m_last_mouse_button_bits != 0) {
        Input_arguments dummy_input{
            .modifier_mask = m_last_modifier_mask,
            .timestamp_ns = timestamp_ns,
            .variant = {
                .vector2{
                    .absolute_value{0.0f, 0.0f},
                    .relative_value{0.0f, 0.0f}
                }
            }
        };

        for (auto& binding : m_mouse_bindings) {
            if (!accepts_input(*binding)) {
                continue;
            }

            if (binding->get_type() == Command_binding::Type::Mouse_drag) {
                auto*      drag_binding = static_cast<Mouse_drag_binding*>(binding.get());
                Command*   command      = binding->get_command();
                const auto state        = command->get_command_state();
                if ((state == State::Ready) || (state == State::Active)) {
                    const auto     button = drag_binding->get_button();
                    const uint32_t bit    = (1 << button);
                    if ((m_last_mouse_button_bits & bit) == bit) {
                        drag_binding->on_motion(dummy_input);
                    }
                }
            }
        }
    }

    m_dispatching = false;
    if (m_sort_requested) {
        m_sort_requested = false;
        sort_dispatch_bindings();
    }
}

auto Commands::takes_input(const Command& command, const Command_host* const focus_host) -> bool
{
    const Command_host* const host = command.get_host();
    if (command.is_focus_only()) {
        return (focus_host != nullptr) && (host == focus_host);
    }
    return (focus_host == nullptr) || (host == focus_host);
}

auto Commands::accepts_input(const Command_binding& binding) const -> bool
{
    return binding.is_command_host_enabled() && takes_input(*binding.get_command(), m_input_focus_host);
}

void Commands::set_input_focus_host(const Command_host* const host)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    if (host == m_input_focus_host) {
        return;
    }
    const Command_host* const previous = m_input_focus_host;
    // Releases first, while the commands still hold the state the presses gave them.
    Input_arguments release{
        .modifier_mask = m_last_modifier_mask,
        .timestamp_ns  = 0,
        .variant = {
            .button_pressed = false
        }
    };
    for (const erhe::window::Keycode keycode : m_held_keys) {
        for (Key_binding& binding : m_key_bindings) {
            Command* const command = binding.get_command();
            if ((binding.get_trigger() != Button_trigger::Any) || !binding.is_command_host_enabled() || !takes_input(*command, previous) || takes_input(*command, host)) {
                continue;
            }
            static_cast<void>(binding.on_key(release, false, keycode, m_last_modifier_mask));
        }
    }
    for (Command* const command : m_commands) {
        if (takes_input(*command, previous) && !takes_input(*command, host)) {
            end_gesture(*command);
        }
    }
    m_input_focus_host = host;
}

void Commands::end_gesture(Command& command)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    if ((command.get_command_state() == State::Ready) || (&command == m_active_mouse_command)) {
        command.set_inactive();
    }
}

auto Commands::get_input_focus_host() const -> const Command_host*
{
    return m_input_focus_host;
}

auto Commands::get_command_priority(Command* const command) const -> int
{
    auto* host = command->get_host();
    if (host && !host->is_enabled()) {
        return 0; // Disabled command host -> minimum priority for command
    }

    // Active mouse command gets maximum priority so it cannot be preempted mid-drag.
    // Must exceed any value from Command::get_priority() (state * 20 + host_priority).
    constexpr int c_active_mouse_command_priority = 10000;
    if (command == m_active_mouse_command) {
        return c_active_mouse_command_priority;
    }
    return command->get_priority();
}

void Commands::sort_mouse_bindings()
{
    std::sort(
        m_mouse_bindings.begin(),
        m_mouse_bindings.end(),
        [this](
            const std::unique_ptr<Mouse_binding>& lhs,
            const std::unique_ptr<Mouse_binding>& rhs
        ) -> bool {
            auto* const lhs_command = lhs.get()->get_command();
            auto* const rhs_command = rhs.get()->get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            const auto lhs_priority = get_command_priority(lhs_command);
            const auto rhs_priority = get_command_priority(rhs_command);
            // log_input->trace(
            //     "lhs = {} {}, rhs = {} {}, is_higher = {}",
            //     lhs_command->get_name(), lhs_priority,
            //     rhs_command->get_name(), rhs_priority,
            //     is_higher
            // );

            // Sort higher priority first
            if (lhs_priority != rhs_priority) {
                return lhs_priority > rhs_priority;
            }

            const std::optional<uint32_t> lmask = lhs->get_modifier_mask();
            const std::optional<uint32_t> rmask = rhs->get_modifier_mask();
            // Sort one with modifiers set first
            if (lmask.has_value() && !rmask.has_value()) {
                return true;
            }
            if (!lmask.has_value()) {
                return false;
            }
            // Sort one with more bits set first
            const uint32_t lmask_value = lmask.value();
            const uint32_t rmask_value = rmask.value();
            return (lmask_value != rmask_value) && (lmask_value & rmask_value) == rmask_value;
        }
    );
    // log_input->trace("Mouse bindings after sort:");
    // for (const auto& binding : m_mouse_bindings) {
    //     auto* const command = binding->get_command();
    //     const auto priority = get_command_priority(command);
    //     log_input->trace("{} {}", priority, command->get_name());
    // }
}

void Commands::sort_mouse_wheel_bindings()
{
    std::sort(
        m_mouse_wheel_bindings.begin(),
        m_mouse_wheel_bindings.end(),
        [this](
            const std::unique_ptr<Mouse_wheel_binding>& lhs,
            const std::unique_ptr<Mouse_wheel_binding>& rhs
        ) -> bool {
            auto* const lhs_command = lhs.get()->get_command();
            auto* const rhs_command = rhs.get()->get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            // Higher priority first (mirrors sort_mouse_bindings). A command kept
            // in Ready state (e.g. the brush-radius command while paint-selecting)
            // thereby out-ranks an Inactive wheel command (fly-camera zoom).
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
}

void Commands::sort_controller_bindings()
{
    std::sort(
        m_controller_axis_bindings.begin(),
        m_controller_axis_bindings.end(),
        [this](const Controller_axis_binding& lhs, const Controller_axis_binding& rhs) -> bool {
            auto* const lhs_command = lhs.get_command();
            auto* const rhs_command = rhs.get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
    std::sort(
        m_controller_button_bindings.begin(),
        m_controller_button_bindings.end(),
        [this](const Controller_button_binding& lhs, const Controller_button_binding& rhs) -> bool {
            auto* const lhs_command = lhs.get_command();
            auto* const rhs_command = rhs.get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
void Commands::sort_xr_bindings()
{
    std::sort(
        m_xr_boolean_bindings.begin(),
        m_xr_boolean_bindings.end(),
        [this](const Xr_boolean_binding& lhs, const Xr_boolean_binding& rhs) -> bool {
            auto* const lhs_command = lhs.get_command();
            auto* const rhs_command = rhs.get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
    std::sort(
        m_xr_float_bindings.begin(),
        m_xr_float_bindings.end(),
        [this](const Xr_float_binding& lhs, const Xr_float_binding& rhs) -> bool {
            auto* const lhs_command = lhs.get_command();
            auto* const rhs_command = rhs.get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
    std::sort(
        m_xr_vector2f_bindings.begin(),
        m_xr_vector2f_bindings.end(),
        [this]( const Xr_vector2f_binding& lhs, const Xr_vector2f_binding& rhs) -> bool {
            auto* const lhs_command = lhs.get_command();
            auto* const rhs_command = rhs.get_command();
            ERHE_VERIFY(lhs_command != nullptr);
            ERHE_VERIFY(rhs_command != nullptr);
            return get_command_priority(lhs_command) > get_command_priority(rhs_command);
        }
    );
}
#endif

void Commands::inactivate_ready_commands()
{
    //std::lock_guard<std::mutex> lock{m_command_mutex};

    for (auto* command : m_commands) {
        if (command->get_command_state() == State::Ready) {
            command->set_inactive();
        }
    }
}

auto Commands::last_mouse_button_bits() const -> uint32_t
{
    return m_last_mouse_button_bits;
}

auto Commands::last_mouse_position() const -> glm::vec2
{
    return m_last_mouse_position;
}

auto Commands::last_mouse_position_delta() const -> glm::vec2
{
    return m_last_mouse_position_delta;
}

auto Commands::is_drag_open() const -> bool
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    if (m_active_mouse_command != nullptr) {
        return true;
    }
    return std::any_of(
        m_mouse_bindings.begin(),
        m_mouse_bindings.end(),
        [](const std::unique_ptr<Mouse_binding>& binding) -> bool {
            if (binding->get_type() != Command_binding::Type::Mouse_drag) {
                return false;
            }
            const State state = binding->get_command()->get_command_state();
            return (state == State::Ready) || (state == State::Active);
        }
    );
}

void Commands::update_active_mouse_command(Command* const command)
{
    inactivate_ready_commands();

    if ((command->get_command_state() == State::Active) && (m_active_mouse_command != command)) {
        ERHE_VERIFY(m_active_mouse_command == nullptr);
        log_input->trace("Set active mouse command = {}", command->get_name());
        m_active_mouse_command = command;
    } else if (
        (command->get_command_state() != State::Active) &&
        (m_active_mouse_command == command)
    ) {
        log_input->trace("reset active mouse command");
        m_active_mouse_command = nullptr;
    }
}

auto Commands::on_key_event(const erhe::window::Input_event& input_event) -> bool
{
    m_last_modifier_mask = input_event.u.key_event.modifier_mask;
    const erhe::window::Keycode keycode = input_event.u.key_event.keycode;
    const std::vector<erhe::window::Keycode>::iterator held = std::find(m_held_keys.begin(), m_held_keys.end(), keycode);
    if (input_event.u.key_event.pressed && (held == m_held_keys.end())) {
        m_held_keys.push_back(keycode);
    } else if (!input_event.u.key_event.pressed && (held != m_held_keys.end())) {
        m_held_keys.erase(held);
    }

    Input_arguments context{
        .modifier_mask = input_event.u.key_event.modifier_mask,
        .timestamp_ns  = input_event.timestamp_ns,
        .variant = {
            .button_pressed = input_event.u.key_event.pressed
        }
    };

    // The host of the active mouse gesture takes its keys first (a drag's Escape cancel), then the table order.
    const Command_host* const gesture_host = (m_active_mouse_command != nullptr) ? m_active_mouse_command->get_host() : nullptr;
    if (gesture_host != nullptr) {
        for (auto& binding : m_key_bindings) {
            if ((binding.get_command()->get_host() != gesture_host) || !accepts_input(binding)) {
                continue;
            }
            if (binding.on_key(context, input_event.u.key_event.pressed, input_event.u.key_event.keycode, input_event.u.key_event.modifier_mask)) {
                return true;
            }
        }
    }
    for (auto& binding : m_key_bindings) {
        if (!accepts_input(binding) || ((gesture_host != nullptr) && (binding.get_command()->get_host() == gesture_host))) {
            continue;
        }
        if (binding.on_key(context, input_event.u.key_event.pressed, input_event.u.key_event.keycode, input_event.u.key_event.modifier_mask)) {
            return true;
        }
    }

    log_input_event_filtered->trace("key {} {} not consumed", erhe::window::c_str(input_event.u.key_event.keycode), input_event.u.key_event.pressed ? "press" : "release");
    return false;
}

auto Commands::on_mouse_button_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Mouse_button_event& mouse_button_event = input_event.u.mouse_button_event;
    m_last_modifier_mask = mouse_button_event.modifier_mask;

    sort_mouse_bindings();

    const uint32_t bit_mask = (1 << mouse_button_event.button);
    if (mouse_button_event.pressed) {
        m_last_mouse_button_bits = m_last_mouse_button_bits | bit_mask;
    } else {
        m_last_mouse_button_bits = m_last_mouse_button_bits & ~bit_mask;
    }

    Input_arguments input{
        .modifier_mask = mouse_button_event.modifier_mask,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .button_pressed = mouse_button_event.pressed
        }
    };

    const char* button_name = erhe::window::c_str(mouse_button_event.button);
    log_input->trace("Mouse button {} {}", button_name, mouse_button_event.pressed ? "pressed" : "released");
    for (const auto& binding : m_mouse_bindings) {
        const bool button_match = binding->get_button() == mouse_button_event.button;
        log_input->trace(
            "  {}/{} {} {} {}",
            binding->get_command()->get_priority(),
            get_command_priority(binding->get_command()),
            binding->is_command_host_enabled() ? "host enabled" : "host disabled",
            binding->get_command()->get_name(),
            button_match ? "button match" : "button mismatch"
        );
        if (!button_match) {
            continue;
        }
        auto* const command = binding->get_command();
        ERHE_VERIFY(command != nullptr);
        if (!accepts_input(*binding)) {
            log_input->trace("Mouse button {} {} host not enabled {}", button_name, mouse_button_event.pressed, command->get_name());
            continue;
        }

        const bool consumed = binding->on_button(input);
        if (binding->get_command()->get_command_state() == State::Active) {
            update_active_mouse_command(command);
        }

        if (consumed) {
            log_input->trace("Mouse button {} {} consumed by {}", button_name, mouse_button_event.pressed, command->get_name());
            return true;
        } else {
            log_input->trace("Mouse button {} {} not consumed by {}", button_name, mouse_button_event.pressed, command->get_name());
        }
    }
    log_input->trace("Mouse button {} {} was not consumed", button_name, mouse_button_event.pressed);
    return false;
}

auto Commands::on_mouse_wheel_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Mouse_wheel_event& mouse_wheel_event = input_event.u.mouse_wheel_event;
    m_last_modifier_mask = mouse_wheel_event.modifier_mask;

    sort_mouse_wheel_bindings();

    Input_arguments input{
        .modifier_mask = mouse_wheel_event.modifier_mask,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .vector2 {
                .absolute_value = glm::vec2{mouse_wheel_event.x, mouse_wheel_event.y},
                .relative_value = glm::vec2{mouse_wheel_event.x, mouse_wheel_event.y}
            }
        }
    };
    for (const auto& binding : m_mouse_wheel_bindings) {
        if (!accepts_input(*binding)) {
            continue;
        }

        auto* const command = binding->get_command();
        ERHE_VERIFY(command != nullptr);

        if (binding->on_wheel(input)) { // does not set active mouse command - each wheel event is one shot
            return true;
        }
    }
    return false;
}

auto Commands::on_controller_axis_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Controller_axis_event& controller_axis_event = input_event.u.controller_axis_event;
    m_last_modifier_mask = controller_axis_event.modifier_mask;

    sort_controller_bindings();

    Input_arguments input{
        .modifier_mask = controller_axis_event.modifier_mask,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .float_value = controller_axis_event.value
        }
    };

    for (auto& binding : m_controller_axis_bindings) {
        if (binding.get_axis() != controller_axis_event.axis) {
            continue;
        }
        if (!accepts_input(binding)) {
            continue;
        }

        auto* const command = binding.get_command();
        ERHE_VERIFY(command != nullptr);
        if (binding.on_value_changed(input)) {
            return true;
        }
    }

    log_input->trace("Controller axis input action was not consumed");
    return false;
}

auto Commands::on_controller_button_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Controller_button_event& controller_button_event = input_event.u.controller_button_event;
    m_last_modifier_mask = controller_button_event.modifier_mask;

    Input_arguments input{
        .modifier_mask = 0,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .button_pressed = controller_button_event.value
        }
    };

    log_input->trace("controller_button {}: {}", controller_button_event.button, controller_button_event.value ? "pressed" : "released");
    for (auto& binding : m_controller_button_bindings) {
        if (binding.get_button() != controller_button_event.button) {
            continue;
        }
        //log_input->trace(
        //    "  {} {} {} <- {} {}",
        //    binding.get_command()->get_priority(),
        //    binding.is_command_host_enabled() ? "host enabled" : "host disabled",
        //    binding.get_command()->get_name(),
        //    binding.xr_action->name.c_str(),
        //    Command_binding::c_type_strings[static_cast<int>(binding.get_type())]
        //);
        if (!accepts_input(binding)) {
            continue;
        }

        auto* const command = binding.get_command();
        ERHE_VERIFY(command != nullptr);
        if (binding.on_value_changed(input)) {
            log_input->trace("controller button {} {} consumed by {}", controller_button_event.button, controller_button_event.value, command->get_name());
            return true;
        }
    }

    log_input->trace("controller button {} {} was not consumed", controller_button_event.button, controller_button_event.value);
    return false;
}

auto Commands::on_mouse_move_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Mouse_move_event& mouse_move_event = input_event.u.mouse_move_event;
    m_last_modifier_mask = mouse_move_event.modifier_mask;

    glm::vec2 new_mouse_position{mouse_move_event.x, mouse_move_event.y};
    m_last_mouse_position_delta = glm::vec2{mouse_move_event.dx, mouse_move_event.dy};

    m_last_mouse_position = new_mouse_position;
    Input_arguments input{
        .modifier_mask = mouse_move_event.modifier_mask,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .vector2{
                .absolute_value = new_mouse_position,
                .relative_value = m_last_mouse_position_delta
            }
        }
    };

    for (const auto& binding : m_mouse_bindings) {
        if (!accepts_input(*binding)) {
            continue;
        }

        auto* const command = binding->get_command();
        ERHE_VERIFY(command != nullptr);
        // Mouse motion bindings never return "consumed".
        binding->on_motion(input);

        // However, the commands may transition to "active" state
        if (binding->get_command()->get_command_state() == State::Active) {
            update_active_mouse_command(command);
        }
    }
    return false;
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
auto Commands::on_xr_boolean_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Xr_boolean_event& xr_boolean_event = input_event.u.xr_boolean_event;
    Input_arguments input{
        .modifier_mask = 0,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .button_pressed = xr_boolean_event.value
        }
    };

    for (auto& binding : m_xr_boolean_bindings) {
        if (binding.xr_action != xr_boolean_event.action) {
            continue;
        }
        log_input->trace(
            " XR bool '{}' = {} P: {} C: {} E: {}",
            (xr_boolean_event.action != nullptr) ? xr_boolean_event.action->name : "<null>",
            xr_boolean_event.value,
            binding.get_command()->get_priority(),
            binding.get_command()->get_name(),
            binding.is_command_host_enabled() ? "host enabled" : "host disabled"
        );
        if (!accepts_input(binding)) {
            continue;
        }

        auto* const command = binding.get_command();
        ERHE_VERIFY(command != nullptr);
        if (binding.on_value_changed(input)) {
            log_input->trace(
                " XR bool '{}' = {} CONSUMED by command {}",
                (xr_boolean_event.action != nullptr) ? xr_boolean_event.action->name : "<null>",
                xr_boolean_event.value,
                command->get_name()
            );
            return true;
        }
    }

    return false;
}

auto Commands::on_xr_float_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Xr_float_event& xr_float_event = input_event.u.xr_float_event;
    Input_arguments input{
        .modifier_mask = 0,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .float_value = xr_float_event.value
        }
    };

    for (auto& binding : m_xr_float_bindings) {
        if (binding.xr_action != xr_float_event.action) {
            continue;
        }
        if (!accepts_input(binding)) {
            continue;
        }

        auto* const command = binding.get_command();
        ERHE_VERIFY(command != nullptr);
        if (binding.on_value_changed(input)) {
            return true;
        }
    }

    return false;
}

auto Commands::on_xr_vector2f_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Xr_vector2f_event& xr_vector2f_event = input_event.u.xr_vector2f_event;
    Input_arguments context{
        .modifier_mask = 0,
        .timestamp_ns = input_event.timestamp_ns,
        .variant = {
            .vector2{
                .absolute_value = glm::vec2{
                    xr_vector2f_event.x,
                    xr_vector2f_event.y
                },
                .relative_value = glm::vec2{0.0f, 0.0f}
            }
        }
    };

    for (auto& binding : m_xr_vector2f_bindings) {
        if (binding.xr_action != xr_vector2f_event.action) {
            continue;
        }
        if (!accepts_input(binding)) {
            continue;
        }

        auto* const command = binding.get_command();
        ERHE_VERIFY(command != nullptr);
        if (binding.on_value_changed(context)) {
            return true;
        }
    }

    return false;
}
#endif

void Commands::sort_bindings()
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::recursive_mutex)> lock{m_command_mutex};
    if (m_dispatching) {
        // Called by a command from within tick(): a dispatch table is being
        // iterated further up this call stack, so reordering (or rebuilding)
        // it now would move bindings under the loop. tick() applies the
        // request once the current event has been dispatched.
        m_sort_requested = true;
        return;
    }
    rebuild_bindings_if_dirty();
    sort_dispatch_bindings();
}

void Commands::sort_dispatch_bindings()
{
    sort_mouse_bindings();
    sort_mouse_wheel_bindings();
    sort_controller_bindings();
#if defined(ERHE_XR_LIBRARY_OPENXR)
    sort_xr_bindings();
#endif
}

}  // erhe::commands
