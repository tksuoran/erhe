#include "erhe_commands/binding_desc.hpp"
#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"
#include "erhe_commands/state.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using erhe::commands::Binding_desc;
using erhe::commands::Binding_kind;
using erhe::commands::Binding_override;
using erhe::commands::Button_trigger;
using erhe::commands::Commands;
using erhe::commands::Input_kind;

class Counting_command : public erhe::commands::Command
{
public:
    Counting_command(Commands& commands, const std::string_view name)
        : Command{commands, name}
    {
    }

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override
    {
        ++call_count;
        last_pressed = input.variant.button_pressed;
        return true;
    }

    int  call_count  {0};
    bool last_pressed{false};
};

class Fallback_command : public Counting_command
{
public:
    using Counting_command::Counting_command;
    auto is_key_fallback() const -> bool override { return true; }
};

class Drag_command : public erhe::commands::Command
{
public:
    Drag_command(Commands& commands, const std::string_view name)
        : Command{commands, name}
    {
    }

    auto try_call_with_input(erhe::commands::Input_arguments&) -> bool override
    {
        return true;
    }
};

// Calls back into Commands from within dispatch, as a tool switch does
// (Tools::set_priority_tool() -> Commands::sort_bindings()).
class Resorting_command : public erhe::commands::Command
{
public:
    Resorting_command(Commands& commands, const std::string_view name)
        : Command{commands, name}
        , m_commands{commands}
    {
    }

    auto try_call_with_input(erhe::commands::Input_arguments&) -> bool override
    {
        ++call_count;
        m_commands.sort_bindings();
        return true;
    }

    int call_count{0};

private:
    Commands& m_commands;
};

// Takes keys only, as a command whose binding must report a held state does.
class Keys_only_command : public erhe::commands::Command
{
public:
    Keys_only_command(Commands& commands, const std::string_view name)
        : Command{commands, name}
    {
    }

    auto accepts_binding(const Binding_desc& binding, std::string& out_reason) const -> bool override
    {
        if (binding.kind == Binding_kind::key) {
            return true;
        }
        out_reason = "keys only";
        return false;
    }
};

auto key_event(const erhe::window::Keycode keycode, const bool pressed, const uint32_t modifier_mask = 0) -> erhe::window::Input_event
{
    erhe::window::Input_event event{};
    event.type = erhe::window::Input_event_type::key_event;
    event.u.key_event = erhe::window::Key_event{.keycode = keycode, .modifier_mask = modifier_mask, .pressed = pressed};
    return event;
}

auto mouse_button_event(const erhe::window::Mouse_button button, const bool pressed) -> erhe::window::Input_event
{
    erhe::window::Input_event event{};
    event.type = erhe::window::Input_event_type::mouse_button_event;
    event.u.mouse_button_event = erhe::window::Mouse_button_event{.button = button, .pressed = pressed, .modifier_mask = 0};
    return event;
}

auto mouse_move_event(const float x, const float y, const float dx, const float dy) -> erhe::window::Input_event
{
    erhe::window::Input_event event{};
    event.type = erhe::window::Input_event_type::mouse_move_event;
    event.u.mouse_move_event = erhe::window::Mouse_move_event{.x = x, .y = y, .dx = dx, .dy = dy, .modifier_mask = 0};
    return event;
}

void send(Commands& commands, const erhe::window::Input_event& event)
{
    std::vector<erhe::window::Input_event> events{event};
    commands.tick(0, events);
}

void press_and_release(Commands& commands, const erhe::window::Keycode keycode, const uint32_t modifier_mask = 0)
{
    send(commands, key_event(keycode, true, modifier_mask));
    send(commands, key_event(keycode, false, modifier_mask));
}

auto key(const erhe::window::Keycode keycode, const std::optional<uint32_t> modifier_mask = 0u) -> Binding_desc
{
    return Binding_desc{.kind = Binding_kind::key, .code = keycode, .modifier_mask = modifier_mask};
}

} // anonymous namespace

TEST(Binding_overrides, defaults_dispatch_until_overridden)
{
    Commands commands;
    Counting_command command{commands, "Test.command"};
    commands.register_command(&command);
    commands.bind_command_to_key(&command, erhe::window::Key_a);

    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(command.call_count, 1);
    EXPECT_FALSE(commands.has_binding_override(command));

    const std::vector<Binding_desc> replacement{key(erhe::window::Key_b, erhe::window::Key_modifier_bit_ctrl)};
    ASSERT_TRUE(commands.set_binding_override(command, replacement));
    EXPECT_TRUE(commands.has_binding_override(command));

    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(command.call_count, 1); // default replaced
    press_and_release(commands, erhe::window::Key_b);
    EXPECT_EQ(command.call_count, 1); // modifiers must match exactly
    press_and_release(commands, erhe::window::Key_b, erhe::window::Key_modifier_bit_ctrl);
    EXPECT_EQ(command.call_count, 2);

    std::vector<Binding_desc> defaults;
    commands.get_default_bindings(command, defaults);
    ASSERT_EQ(defaults.size(), 1u);
    EXPECT_EQ(defaults[0].code, erhe::window::Key_a);
    std::vector<Binding_desc> effective;
    commands.get_effective_bindings(command, effective);
    ASSERT_EQ(effective.size(), 1u);
    EXPECT_EQ(effective[0], replacement[0]);

    commands.clear_binding_override(command);
    EXPECT_FALSE(commands.has_binding_override(command));
    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(command.call_count, 3);
}

TEST(Binding_overrides, empty_override_unbinds)
{
    Commands commands;
    Counting_command command{commands, "Test.command"};
    commands.register_command(&command);
    commands.bind_command_to_key(&command, erhe::window::Key_a);

    ASSERT_TRUE(commands.set_binding_override(command, std::span<const Binding_desc>{}));
    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(command.call_count, 0);

    std::vector<Binding_override> overrides;
    commands.get_binding_overrides(overrides);
    ASSERT_EQ(overrides.size(), 1u);
    EXPECT_EQ(overrides[0].command_name, "Test.command");
    EXPECT_TRUE(overrides[0].bindings.empty());

    commands.clear_all_binding_overrides();
    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(command.call_count, 1);
}

TEST(Binding_overrides, any_trigger_sees_press_and_release)
{
    Commands commands;
    Counting_command command{commands, "Test.hold"};
    commands.register_command(&command);
    commands.bind_command_to_key(&command, erhe::window::Key_w, Button_trigger::Any);

    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(command.call_count, 1);
    EXPECT_TRUE(command.last_pressed);
    send(commands, key_event(erhe::window::Key_w, false));
    EXPECT_EQ(command.call_count, 2);
    EXPECT_FALSE(command.last_pressed);
}

TEST(Binding_overrides, input_kind_is_enforced)
{
    Commands commands;
    Counting_command key_command {commands, "Test.key"};
    Drag_command     drag_command{commands, "Test.drag"};
    Counting_command menu_command{commands, "Test.menu"};
    Counting_command internal    {commands, "Test.internal"};
    commands.register_command(&key_command);
    commands.register_command(&drag_command);
    commands.register_command(&menu_command);
    commands.register_command(&internal);
    commands.bind_command_to_key(&key_command, erhe::window::Key_a);
    commands.bind_command_to_mouse_drag(&drag_command, erhe::window::Mouse_button_right, true);
    commands.bind_command_to_menu(&menu_command, "Test.Menu");

    EXPECT_EQ(commands.get_input_kind(key_command),  Input_kind::button);
    EXPECT_EQ(commands.get_input_kind(drag_command), Input_kind::drag);
    EXPECT_EQ(commands.get_input_kind(menu_command), Input_kind::button);
    EXPECT_EQ(commands.get_input_kind(internal),     Input_kind::internal);

    const Binding_desc drag{.kind = Binding_kind::mouse_drag, .code = static_cast<int>(erhe::window::Mouse_button_left), .modifier_mask = 0u};
    std::string error;
    EXPECT_FALSE(commands.set_binding_override(key_command, std::span<const Binding_desc>{&drag, 1}, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(commands.has_binding_override(key_command));

    const Binding_desc key_f2 = key(erhe::window::Key_f2);
    EXPECT_FALSE(commands.set_binding_override(internal, std::span<const Binding_desc>{&key_f2, 1}));

    // Menu-only commands can be given keys.
    ASSERT_TRUE(commands.set_binding_override(menu_command, std::span<const Binding_desc>{&key_f2, 1}));
    press_and_release(commands, erhe::window::Key_f2);
    EXPECT_EQ(menu_command.call_count, 1);
    ASSERT_EQ(commands.get_menu_bindings().size(), 1u);
    EXPECT_EQ(commands.get_menu_bindings()[0].get_shortcut_label(), "F2");

    // A user drag binding takes the command's drag semantics from its default.
    ASSERT_TRUE(commands.set_binding_override(drag_command, std::span<const Binding_desc>{&drag, 1}));
    std::vector<Binding_desc> effective;
    commands.get_effective_bindings(drag_command, effective);
    ASSERT_EQ(effective.size(), 1u);
    EXPECT_TRUE(effective[0].drag_call_on_button_down_without_motion);
}

TEST(Binding_overrides, command_refuses_bindings_it_does_not_accept)
{
    Commands commands;
    Keys_only_command command{commands, "Test.keys_only"};
    commands.register_command(&command);
    commands.bind_command_to_key(&command, erhe::window::Key_a, Button_trigger::Any);

    std::string error;
    const std::vector<Binding_desc> button{Binding_desc{.kind = Binding_kind::mouse_button, .code = erhe::window::Mouse_button_x1}};
    EXPECT_FALSE(commands.set_binding_override(command, button, &error));
    EXPECT_NE(error.find("keys only"), std::string::npos) << error;
    EXPECT_FALSE(commands.has_binding_override(command));

    const std::vector<Binding_desc> other_key{key(erhe::window::Key_b, std::nullopt)};
    EXPECT_TRUE(commands.set_binding_override(command, other_key, &error)) << error;
    EXPECT_TRUE(commands.has_binding_override(command));
}

TEST(Binding_overrides, unknown_commands_round_trip)
{
    Commands commands;
    Counting_command command{commands, "Test.command"};
    commands.register_command(&command);
    commands.bind_command_to_key(&command, erhe::window::Key_a);

    const std::vector<Binding_override> loaded{
        Binding_override{.command_name = "Test.command", .bindings = {key(erhe::window::Key_c)}},
        Binding_override{.command_name = "Other.build_only", .bindings = {key(erhe::window::Key_d)}},
        Binding_override{.command_name = "Other.unbound", .bindings = {}}
    };
    commands.apply_binding_overrides(loaded);

    std::vector<Binding_override> saved;
    commands.get_binding_overrides(saved);
    ASSERT_EQ(saved.size(), 3u);
    EXPECT_EQ(saved[0].command_name, "Test.command");
    EXPECT_EQ(saved[1].command_name, "Other.build_only");
    EXPECT_EQ(saved[1].bindings[0], key(erhe::window::Key_d));

    press_and_release(commands, erhe::window::Key_c);
    EXPECT_EQ(command.call_count, 1);
}

TEST(Binding_overrides, conflicts_are_reported)
{
    Commands commands;
    Counting_command first {commands, "Test.first"};
    Counting_command second{commands, "Test.second"};
    commands.register_command(&first);
    commands.register_command(&second);
    commands.bind_command_to_key(&first,  erhe::window::Key_a);
    commands.bind_command_to_key(&second, erhe::window::Key_b, Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.sort_bindings();
    EXPECT_TRUE(commands.get_binding_conflicts().empty());

    // Default modifier mask is "any", so Ctrl+A also fires the first command.
    const Binding_desc ctrl_a = key(erhe::window::Key_a, erhe::window::Key_modifier_bit_ctrl);
    ASSERT_TRUE(commands.set_binding_override(second, std::span<const Binding_desc>{&ctrl_a, 1}));
    commands.sort_bindings();
    ASSERT_EQ(commands.get_binding_conflicts().size(), 2u);
    EXPECT_EQ(commands.get_binding_conflicts()[0].command,       &first);
    EXPECT_EQ(commands.get_binding_conflicts()[0].other_command, &second);
}

TEST(Binding_overrides, sort_bindings_from_dispatched_command)
{
    Commands commands;
    Resorting_command command{commands, "Test.resort"};
    commands.register_command(&command);
    commands.bind_command_to_mouse_button(&command, erhe::window::Mouse_button_left, Button_trigger::Button_pressed);

    // Two presses in one tick: the re-entrant sort_bindings() must neither
    // throw (recursive lock) nor disturb the dispatch of the second event.
    std::vector<erhe::window::Input_event> events{
        mouse_button_event(erhe::window::Mouse_button_left, true),
        mouse_button_event(erhe::window::Mouse_button_left, false),
        mouse_button_event(erhe::window::Mouse_button_left, true),
        mouse_button_event(erhe::window::Mouse_button_left, false)
    };
    commands.tick(0, events);
    EXPECT_EQ(command.call_count, 2);
}

TEST(Binding_overrides, rebind_mid_drag_inactivates_command)
{
    Commands commands;
    Drag_command command{commands, "Test.drag"};
    commands.register_command(&command);
    commands.bind_command_to_mouse_drag(&command, erhe::window::Mouse_button_left, false);

    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    EXPECT_EQ(command.get_command_state(), erhe::commands::State::Ready);
    send(commands, mouse_move_event(10.0f, 10.0f, 5.0f, 0.0f));
    EXPECT_EQ(command.get_command_state(), erhe::commands::State::Active);
    EXPECT_EQ(commands.get_active_mouse_command(), &command);

    const Binding_desc right_drag{.kind = Binding_kind::mouse_drag, .code = static_cast<int>(erhe::window::Mouse_button_right), .modifier_mask = 0u};
    ASSERT_TRUE(commands.set_binding_override(command, std::span<const Binding_desc>{&right_drag, 1}));
    send(commands, mouse_move_event(12.0f, 10.0f, 2.0f, 0.0f));
    EXPECT_EQ(command.get_command_state(), erhe::commands::State::Inactive);
    EXPECT_EQ(commands.get_active_mouse_command(), nullptr);
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));
}

TEST(Binding_overrides, active_gesture_host_takes_its_keys_first)
{
    Commands commands;
    erhe::commands::Command_host other_host;
    erhe::commands::Command_host gesture_host;
    Counting_command earlier{commands, "Test.earlier"};
    Counting_command cancel {commands, "Test.cancel"};
    Drag_command     drag   {commands, "Test.drag"};
    earlier.set_host(&other_host);
    cancel .set_host(&gesture_host);
    drag   .set_host(&gesture_host);
    commands.register_command(&earlier);
    commands.register_command(&cancel);
    commands.register_command(&drag);
    // Both mask-less; the other host's binding is declared first.
    commands.bind_command_to_key(&earlier, erhe::window::Key_escape);
    commands.bind_command_to_key(&cancel,  erhe::window::Key_escape);
    commands.bind_command_to_mouse_drag(&drag, erhe::window::Mouse_button_left, false);

    send(commands, key_event(erhe::window::Key_escape, true, erhe::window::Key_modifier_bit_shift | erhe::window::Key_modifier_bit_ctrl));
    EXPECT_EQ(earlier.call_count, 1);
    EXPECT_EQ(cancel.call_count,  0);

    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    send(commands, mouse_move_event(10.0f, 10.0f, 5.0f, 0.0f));
    ASSERT_EQ(commands.get_active_mouse_command(), &drag);
    send(commands, key_event(erhe::window::Key_escape, true, erhe::window::Key_modifier_bit_shift | erhe::window::Key_modifier_bit_ctrl));
    EXPECT_EQ(earlier.call_count, 1);
    EXPECT_EQ(cancel.call_count,  1);
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));
}

TEST(Binding_overrides, fallback_command_gets_a_key_last)
{
    Commands commands;
    Fallback_command toggle{commands, "Test.toggle"};
    Fallback_command clear {commands, "Test.clear"};
    Counting_command cancel{commands, "Test.cancel"};
    commands.register_command(&toggle);
    commands.register_command(&clear);
    commands.register_command(&cancel);
    // The fallbacks are declared first, and one has the mask that matches the event.
    commands.bind_command_to_key(&toggle, erhe::window::Key_escape);
    commands.bind_command_to_key(&clear,  erhe::window::Key_escape, Button_trigger::Button_pressed, 0u);
    commands.bind_command_to_key(&cancel, erhe::window::Key_escape);

    press_and_release(commands, erhe::window::Key_escape);
    EXPECT_EQ(cancel.call_count, 1);
    EXPECT_EQ(clear.call_count,  0);

    ASSERT_TRUE(commands.set_binding_override(cancel, {}));
    press_and_release(commands, erhe::window::Key_escape);
    EXPECT_EQ(clear.call_count,  1) << "among fallbacks the masked binding is first";
    EXPECT_EQ(toggle.call_count, 0);
    send(commands, key_event(erhe::window::Key_escape, true, erhe::window::Key_modifier_bit_shift));
    EXPECT_EQ(clear.call_count,  1) << "Shift+Escape is not Escape";
    EXPECT_EQ(toggle.call_count, 1);
}

TEST(Binding_overrides, modifier_key_binding_dispatches_before_mask_less_binding)
{
    Commands commands;
    Counting_command plain{commands, "Test.plain"};
    Counting_command ctrl {commands, "Test.ctrl"};
    commands.register_command(&plain);
    commands.register_command(&ctrl);
    // The mask-less binding is declared first and matches any modifiers.
    commands.bind_command_to_key(&plain, erhe::window::Key_a, Button_trigger::Any);
    commands.bind_command_to_key(&ctrl,  erhe::window::Key_a, Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);

    send(commands, key_event(erhe::window::Key_a, true, erhe::window::Key_modifier_bit_ctrl));
    EXPECT_EQ(ctrl.call_count,  1);
    EXPECT_EQ(plain.call_count, 0) << "Ctrl+A is consumed by the Ctrl+A binding";
    send(commands, key_event(erhe::window::Key_a, false, erhe::window::Key_modifier_bit_ctrl));
    EXPECT_EQ(plain.call_count, 1) << "a release reaches every binding";

    press_and_release(commands, erhe::window::Key_a);
    EXPECT_EQ(ctrl.call_count,  1);
    EXPECT_EQ(plain.call_count, 3);
}

namespace {

auto mouse_button_event_with(const erhe::window::Mouse_button button, const bool pressed, const uint32_t modifier_mask) -> erhe::window::Input_event
{
    erhe::window::Input_event event{};
    event.type = erhe::window::Input_event_type::mouse_button_event;
    event.u.mouse_button_event = erhe::window::Mouse_button_event{.button = button, .pressed = pressed, .modifier_mask = modifier_mask};
    return event;
}

auto mouse_move_event_with(const float dx, const uint32_t modifier_mask) -> erhe::window::Input_event
{
    erhe::window::Input_event event{};
    event.type = erhe::window::Input_event_type::mouse_move_event;
    event.u.mouse_move_event = erhe::window::Mouse_move_event{.x = 10.0f, .y = 10.0f, .dx = dx, .dy = 0.0f, .modifier_mask = modifier_mask};
    return event;
}

} // anonymous namespace

TEST(Binding_overrides, exact_drag_binding_matches_the_press_modifiers_exactly)
{
    Commands commands;
    Counting_command exact {commands, "Test.exact"};
    Counting_command subset{commands, "Test.subset"};
    commands.register_command(&exact);
    commands.register_command(&subset);
    commands.bind_command_to_mouse_drag(&exact,  erhe::window::Mouse_button_left,  true, 0u, erhe::commands::Drag_modifier_match::exact);
    commands.bind_command_to_mouse_drag(&subset, erhe::window::Mouse_button_right, true, 0u);

    constexpr uint32_t alt = erhe::window::Key_modifier_bit_menu;
    constexpr uint32_t super_bit = erhe::window::Key_modifier_bit_super;
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, true, alt));
    EXPECT_EQ(exact.call_count, 0) << "an exact mask 0 refuses a press with Alt";
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, false, alt));
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, true, super_bit));
    EXPECT_EQ(exact.call_count, 0) << "an exact mask 0 refuses a press with Super";
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, false, super_bit));
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_right, true, alt));
    EXPECT_EQ(subset.call_count, 1) << "a subset mask 0 matches any modifiers";
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_right, false, alt));

    // A plain press is taken; a modifier pressed during the drag does not end it.
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, true, 0u));
    EXPECT_EQ(exact.call_count, 1);
    send(commands, mouse_move_event_with(5.0f, erhe::window::Key_modifier_bit_shift));
    EXPECT_EQ(exact.get_command_state(), erhe::commands::State::Active) << "a modifier pressed during the drag does not end it";
    EXPECT_GT(exact.call_count, 1);
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, false, erhe::window::Key_modifier_bit_shift));
    EXPECT_EQ(exact.get_command_state(), erhe::commands::State::Inactive);
    const int after_drag = exact.call_count;

    // A user binding with Ctrl keeps the exact match of the default binding.
    const Binding_desc ctrl_drag{.kind = Binding_kind::mouse_drag, .code = static_cast<int>(erhe::window::Mouse_button_left), .modifier_mask = erhe::window::Key_modifier_bit_ctrl};
    ASSERT_TRUE(commands.set_binding_override(exact, std::span<const Binding_desc>{&ctrl_drag, 1}));
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, true, erhe::window::Key_modifier_bit_ctrl | alt));
    EXPECT_EQ(exact.call_count, after_drag) << "Ctrl + Alt is not exactly Ctrl";
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, false, erhe::window::Key_modifier_bit_ctrl | alt));
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, true, erhe::window::Key_modifier_bit_ctrl));
    EXPECT_EQ(exact.call_count, after_drag + 1);
    send(commands, mouse_button_event_with(erhe::window::Mouse_button_left, false, erhe::window::Key_modifier_bit_ctrl));
    std::vector<Binding_desc> effective;
    commands.get_effective_bindings(exact, effective);
    ASSERT_EQ(effective.size(), 1u);
    EXPECT_EQ(effective[0].drag_modifier_match, erhe::commands::Drag_modifier_match::exact);
}

TEST(Binding_overrides, disabling_a_host_ends_its_gestures)
{
    Commands commands;
    erhe::commands::Command_host tool;
    erhe::commands::Command_host other_tool;
    Drag_command drag      {commands, "Test.drag"};
    Drag_command turn      {commands, "Test.turn"};
    Drag_command other_drag{commands, "Test.other_drag"};
    Drag_command preview   {commands, "Test.preview"};
    drag      .set_host(&tool);
    turn      .set_host(&tool);
    preview   .set_host(&tool);
    other_drag.set_host(&other_tool);
    commands.register_command(&drag);
    commands.register_command(&turn);
    commands.register_command(&other_drag);
    commands.bind_command_to_mouse_drag(&drag,       erhe::window::Mouse_button_left,  false);
    commands.bind_command_to_mouse_drag(&other_drag, erhe::window::Mouse_button_left,  false);
    commands.bind_command_to_mouse_drag(&turn,       erhe::window::Mouse_button_right, false);
    other_tool.set_enabled(false);
    preview.set_active();

    // The running drag ends with its host; its release goes nowhere.
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    send(commands, mouse_move_event(10.0f, 10.0f, 5.0f, 0.0f));
    ASSERT_EQ(commands.get_active_mouse_command(), &drag);
    tool.disable_command_host();
    EXPECT_EQ(drag.get_command_state(), erhe::commands::State::Inactive);
    EXPECT_EQ(commands.get_active_mouse_command(), nullptr);
    EXPECT_EQ(preview.get_command_state(), erhe::commands::State::Active) << "a command that rests active is no gesture";
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));

    // The next tool's drag is accepted.
    other_tool.enable_command_host();
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    send(commands, mouse_move_event(20.0f, 10.0f, 5.0f, 0.0f));
    EXPECT_EQ(commands.get_active_mouse_command(), &other_drag);
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));
    other_tool.disable_command_host();

    // A press waiting for its first motion does not start a drag once the host is enabled again.
    tool.enable_command_host();
    send(commands, mouse_button_event(erhe::window::Mouse_button_right, true));
    ASSERT_EQ(turn.get_command_state(), erhe::commands::State::Ready);
    tool.disable_command_host();
    send(commands, mouse_button_event(erhe::window::Mouse_button_right, false));
    tool.enable_command_host();
    send(commands, mouse_move_event(30.0f, 10.0f, 5.0f, 0.0f));
    EXPECT_EQ(turn.get_command_state(), erhe::commands::State::Inactive);
}

TEST(Binding_overrides, a_drag_is_open_from_its_press_to_its_release)
{
    Commands commands;
    erhe::commands::Command_host tool;
    Drag_command drag   {commands, "Test.drag"};
    Drag_command preview{commands, "Test.preview"}; // not bound: it rests active, which is no drag
    drag   .set_host(&tool);
    preview.set_host(&tool);
    commands.register_command(&drag);
    commands.bind_command_to_mouse_drag(&drag, erhe::window::Mouse_button_left, false);
    EXPECT_FALSE(commands.is_drag_open());
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    ASSERT_EQ(drag.get_command_state(), erhe::commands::State::Ready);
    EXPECT_TRUE(commands.is_drag_open()) << "pressed, no motion yet";
    send(commands, mouse_move_event(10.0f, 10.0f, 5.0f, 0.0f));
    ASSERT_EQ(commands.get_active_mouse_command(), &drag);
    EXPECT_TRUE(commands.is_drag_open());
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));
    EXPECT_FALSE(commands.is_drag_open());

    preview.set_active();
    EXPECT_FALSE(commands.is_drag_open());
}

TEST(Binding_overrides, input_focus_host_takes_the_input_while_set)
{
    Commands commands;
    erhe::commands::Command_host editor_host;
    erhe::commands::Command_host game_host;
    Counting_command editor_move  {commands, "Test.editor_move"};
    Counting_command editor_delete{commands, "Test.editor_delete"};
    Drag_command     editor_drag  {commands, "Test.editor_drag"};
    Drag_command     editor_turn  {commands, "Test.editor_turn"};
    Counting_command game_move    {commands, "Test.game_move"};
    editor_move  .set_host(&editor_host);
    editor_delete.set_host(&editor_host);
    editor_drag  .set_host(&editor_host);
    editor_turn  .set_host(&editor_host);
    game_move    .set_host(&game_host);
    commands.register_command(&editor_move);
    commands.register_command(&editor_delete);
    commands.register_command(&editor_drag);
    commands.register_command(&editor_turn);
    commands.register_command(&game_move);
    // Both mask-less; the editor's binding is declared first, so it takes the key without the focus.
    commands.bind_command_to_key(&editor_move,   erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&game_move,     erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&editor_delete, erhe::window::Key_delete);
    commands.bind_command_to_mouse_drag(&editor_drag, erhe::window::Mouse_button_left,  false);
    commands.bind_command_to_mouse_drag(&editor_turn, erhe::window::Mouse_button_right, false);

    // W held by the editor and an editor drag running when the focus is taken: the release, and the drag ends.
    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(editor_move.call_count, 1);
    EXPECT_TRUE(editor_move.last_pressed);
    EXPECT_EQ(game_move.call_count, 0);
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, true));
    send(commands, mouse_move_event(10.0f, 10.0f, 5.0f, 0.0f));
    ASSERT_EQ(commands.get_active_mouse_command(), &editor_drag);

    commands.set_input_focus_host(&game_host);
    EXPECT_EQ(commands.get_input_focus_host(), &game_host);
    EXPECT_EQ(editor_move.call_count, 2) << "the held key's release reaches the binding that loses the input";
    EXPECT_FALSE(editor_move.last_pressed);
    EXPECT_EQ(commands.get_active_mouse_command(), nullptr);
    EXPECT_EQ(editor_drag.get_command_state(), erhe::commands::State::Inactive);
    send(commands, mouse_move_event(20.0f, 10.0f, 5.0f, 0.0f));
    EXPECT_EQ(commands.get_active_mouse_command(), nullptr) << "the editor's drag takes no motion while the game has the focus";
    send(commands, mouse_button_event(erhe::window::Mouse_button_left, false));

    // While the game has the focus, the real release and the next press go to the game only.
    send(commands, key_event(erhe::window::Key_w, false));
    EXPECT_EQ(editor_move.call_count, 2);
    EXPECT_EQ(game_move.call_count,   1);
    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(editor_move.call_count, 2) << "the editor's binding is skipped while the game has the focus";
    EXPECT_EQ(game_move.call_count,   2);
    press_and_release(commands, erhe::window::Key_delete);
    EXPECT_EQ(editor_delete.call_count, 0);

    // The focus given back: game_move takes input without the focus too, so it loses nothing and gets no release.
    commands.set_input_focus_host(nullptr);
    EXPECT_EQ(game_move.call_count, 2);
    send(commands, key_event(erhe::window::Key_w, false));
    EXPECT_EQ(editor_move.call_count, 3);
    EXPECT_EQ(game_move.call_count,   3);

    // A drag pressed and Ready for its first motion when the focus is taken ends; motion after its release does not
    // start it.
    send(commands, mouse_button_event(erhe::window::Mouse_button_right, true));
    ASSERT_EQ(editor_turn.get_command_state(), erhe::commands::State::Ready);
    commands.set_input_focus_host(&game_host);
    EXPECT_EQ(editor_turn.get_command_state(), erhe::commands::State::Inactive);
    send(commands, mouse_button_event(erhe::window::Mouse_button_right, false));
    commands.set_input_focus_host(nullptr);
    send(commands, mouse_move_event(30.0f, 10.0f, 5.0f, 0.0f));
    EXPECT_EQ(editor_turn.get_command_state(), erhe::commands::State::Inactive);
    EXPECT_EQ(commands.get_active_mouse_command(), nullptr);

    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(editor_move.call_count, 4);
    EXPECT_EQ(game_move.call_count,   3);
    press_and_release(commands, erhe::window::Key_delete);
    EXPECT_EQ(editor_delete.call_count, 1);
}

namespace {

class Focus_only_command : public Counting_command
{
public:
    Focus_only_command(Commands& commands, const std::string_view name)
        : Counting_command{commands, name}
    {
    }

    auto is_focus_only() const -> bool override
    {
        return true;
    }
};

} // anonymous namespace

TEST(Binding_overrides, focus_only_command_takes_input_only_with_the_focus_and_conflicts_with_its_host_only)
{
    Commands commands;
    erhe::commands::Command_host editor_host;
    erhe::commands::Command_host game_host;
    Focus_only_command game_move  {commands, "Test.game_move"};
    Focus_only_command game_jump  {commands, "Test.game_jump"};
    Counting_command   game_toggle{commands, "Test.game_toggle"};
    Counting_command   editor_move{commands, "Test.editor_move"};
    game_move  .set_host(&game_host);
    game_jump  .set_host(&game_host);
    game_toggle.set_host(&game_host);
    editor_move.set_host(&editor_host);
    commands.register_command(&game_move);
    commands.register_command(&game_jump);
    commands.register_command(&game_toggle);
    commands.register_command(&editor_move);
    // The game's binding is declared first; without the focus it is skipped.
    commands.bind_command_to_key(&game_move,   erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&game_jump,   erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&editor_move, erhe::window::Key_w, Button_trigger::Any);
    commands.bind_command_to_key(&game_toggle, erhe::window::Key_f6);

    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(game_move.call_count,   0);
    EXPECT_EQ(editor_move.call_count, 1);
    press_and_release(commands, erhe::window::Key_f6);
    EXPECT_EQ(game_toggle.call_count, 1) << "a command of the game that is not focus-only takes input without the focus";

    // Exclusive by the focus: no conflict with the editor; two commands of the game do conflict.
    const std::vector<erhe::commands::Binding_conflict>& conflicts = commands.get_binding_conflicts();
    for (const erhe::commands::Binding_conflict& conflict : conflicts) {
        EXPECT_TRUE((conflict.command != &editor_move) && (conflict.other_command != &editor_move))
            << conflict.command->get_name() << " / " << conflict.other_command->get_name();
    }
    EXPECT_EQ(conflicts.size(), 2u) << "game_move and game_jump, each way";

    commands.set_input_focus_host(&game_host);
    send(commands, key_event(erhe::window::Key_w, true));
    EXPECT_EQ(game_move.call_count,   1);
    EXPECT_EQ(editor_move.call_count, 2) << "only the release of the key the editor held at the focus take";
    press_and_release(commands, erhe::window::Key_f6);
    EXPECT_EQ(game_toggle.call_count, 2);
}
