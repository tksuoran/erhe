# erhe_commands

Stability: stable

## Purpose
Input command system that maps physical input events (keyboard, mouse, controller, XR actions,
menus) to application commands. Commands have a state machine (Disabled -> Inactive -> Ready -> Active)
and bindings are priority-sorted so only the highest-priority eligible command consumes an event.
Key, mouse and controller bindings are user-editable: code declares each command's default
bindings, and a per-command override replaces them.

## Key Types
- `Command` -- Base class for an action; override `try_call()` / `try_call_with_input()`.
  Its name is its identity: `Commands::register_command()` aborts on an empty or duplicate name.
  Editor names follow `Group.action` (`Fly_camera.move_forward`); the group prefix is used by the
  editor's Input Bindings window.
- `Command_host` -- Provides enable/disable context for groups of commands (e.g. a tool window).
- `Commands` -- Central registry. Implements `Input_event_handler`, dispatches events to bindings,
  owns default bindings and user overrides.
- `Command_binding` -- Base for all binding types (Key, Mouse_button, Mouse_drag, Mouse_motion, Mouse_wheel, Menu, Controller_axis, Controller_button, Xr_boolean, Xr_float, Xr_vector2f, Update).
- `Button_trigger` -- `Button_pressed`, `Button_released` or `Any` (both). Key, mouse button,
  controller button and XR boolean bindings take one. A key binding on `Any` calls its command on
  press and release; the command reads the state from `Input_arguments::variant::button_pressed`
  (the fly camera's movement keys work this way). A mouse button binding is a click: the press
  readies the command, which is called on the press or on the release, so it takes no `Any`.
- `Command::accepts_binding(binding, out_reason)` -- A command can refuse user bindings it
  cannot serve (default: accepts all); `set_binding_override()` fails with its reason.
- `Binding_desc` (`binding_desc.hpp`) -- One editable binding as a value: `Binding_kind` (key,
  mouse_button, mouse_drag, mouse_wheel, mouse_motion, controller_axis, controller_button), code
  (keycode, mouse button, axis or button index), optional modifier mask (empty matches any
  modifiers, a value matches exactly), trigger. Text form via `to_string()` / `parse()`, label via
  `to_display_string()`, `overlaps()` for conflicts.
- `Input_kind` -- What a command consumes: `button` (key, mouse_button, controller_button),
  `drag`, `wheel`, `motion`, `axis`, or `internal` (not user-bindable).
- `Input_arguments` -- Union-based payload carrying button, float, vec2, or pose data plus modifiers/timestamp.
- `State` -- Enum: Disabled, Inactive, Ready, Active.
- `Helper_command` / `Drag_enable_command` / `Lambda_command` / `Redirect_command` -- Utility command subclasses.

## Public API
- `commands.register_command(cmd)` -- Register a command instance (unique name).
- `commands.bind_command_to_key(cmd, keycode, trigger, modifier_mask)`,
  `bind_command_to_mouse_button / _mouse_drag / _mouse_wheel / _mouse_motion / _controller_axis /
  _controller_button(...)` -- Declare a default binding.
- `commands.bind_command_to_menu(cmd, menu_path)` -- Offer the command in the ImGui menu; not
  editable. `Menu_binding::get_shortcut_label()` holds the command's first button binding for
  display (`Ctrl+X`).
- `commands.bind_command_to_xr_*_action(...)`, `bind_command_to_update(cmd)` -- XR and per-frame
  bindings; not editable.
- `commands.tick(timestamp_ns, input_events)` -- Process a frame's input events.
- User-editable bindings: `get_input_kind()`, `get_default_bindings()`,
  `get_effective_bindings()`, `has_binding_override()`, `set_binding_override()`,
  `clear_binding_override()`, `clear_all_binding_overrides()`, `get_binding_conflicts()`,
  `add_bindings_changed_callback()`; persistence form `get_binding_overrides()` /
  `apply_binding_overrides()` with `Binding_override {command_name, bindings}`.
- Only one mouse command can be active at a time (`accept_mouse_command` gating).
- `commands.is_drag_open()` -- True from the press of a drag to its release: a drag command that is
  Ready (pressed, no motion yet) or Active, driven by the mouse or by a controller.
- `commands.set_input_focus_host(host)` / `get_input_focus_host()` -- While a host is set, input
  events (key, mouse button, drag, motion, wheel, controller and XR) reach only the bindings of the
  commands that host holds; update and menu bindings are not input events and run as before.
  `nullptr` gives the input back to every host. A command whose `Command::is_focus_only()` is true
  takes input only while its host holds the focus. At each change of the focus, the commands that
  lose the input are left as if their input had ended: each of their key bindings that triggers on
  both edges (`Button_trigger::Any`, a held state) gets the release of every key held at that
  moment, and of those commands, a Ready one (a press waiting for its gesture) and the active mouse
  gesture go inactive. A command that rests active (a hover preview) keeps its state and takes no
  input until the focus returns. The editor's game play takes the input this way
  (`doc/editor/game.md` "Player input").
- `Command_host::set_enabled(false)` / `disable_command_host()` ends the gestures of the host's
  commands the same way: a Ready one and the active mouse gesture go inactive (their
  `on_inactive()` runs), since the button release does not reach a command of a disabled host. A
  command is of the host `Command::set_host()` named last.
- `commands.sort_bindings()` -- Re-sort the dispatch tables by command priority after a priority
  change (e.g. a tool switch), rebuilding them first if bindings changed. `tick()` runs commands
  with the command mutex held, and the mutex is recursive, so a command may call back into
  `Commands`. When `sort_bindings()` is called from a command during `tick()`, it only records the
  request; `tick()` applies it before the next event and after the last one, so no dispatch table
  is reordered while a loop iterates it.

## Binding model

- A command's editable bindings are all of one input kind, taken from its default bindings;
  a command with only a menu binding is a `button` command (any key can be given to it). Declaring
  defaults of two kinds for one command aborts. Update and XR bindings do not make a command
  bindable.
- `set_binding_override(command, bindings)` replaces all editable bindings of the command; an
  empty list unbinds it. Every binding must match the command's input kind, and a mouse button
  click cannot trigger on `Any`; otherwise nothing changes and the error names the reason. A user
  drag binding takes `drag_call_on_button_down_without_motion` and `drag_modifier_match` from the
  command's default drag binding, since they are the command's behavior rather than the user's
  choice of input.
- A drag binding's modifier mask matches a press by `Drag_modifier_match` (the last argument of
  `bind_command_to_mouse_drag()`): `subset` (the default) when the press holds at least the mask's
  modifiers, a motion with others ending the drag; `exact` when the press holds exactly them, all
  four modifier bits compared, with motion and release not filtered, so a modifier pressed during
  the drag does not end it.
- The dispatch tables (`get_key_bindings()`, `get_mouse_bindings()`, ...) are derived state,
  rebuilt from "override if present, else defaults" at the start of the next `tick()` or by
  `sort_bindings()` after any declaration or edit, never in the steady state. Declaration order is
  kept, and key bindings dispatch in that order with every binding that has a modifier mask ahead
  of every binding without one, so Ctrl+A reaches a Ctrl+A binding before a mask-less A binding
  (which matches any modifiers) can consume it. The key bindings of a command whose
  `Command::is_key_fallback()` is true come after those of all other commands, in the same order
  among themselves: a command that takes a key others cancel with, or takes it always. An overridden command's bindings take the place
  of its first default. While a mouse command is active, the key bindings of commands with the
  same host dispatch first (in the same order), then the rest, so the tool running a drag gets
  its keys (a cancel) before another host's binding of the same key. A command whose bindings changed is made inactive first, so a rebind during a
  drag leaves no active mouse command behind. The rebuild also recomputes the conflict list, the
  menu shortcut labels, and then calls the bindings-changed callbacks.
- `apply_binding_overrides()` replaces all overrides at once. Entries naming commands this build
  does not register are kept and returned by `get_binding_overrides()` unchanged; entries that fail
  validation are logged and dropped.
- Conflicts are informational: two commands whose bindings some event would fire both
  (`Binding_desc::overlaps()`: same kind and code, modifier masks that can both match, overlapping
  triggers). Host priority still decides which command consumes the event. A focus-only command
  and a command of another host never take input at the same time, so their bindings do not
  conflict.

The editor's Input Bindings window, the `input_bindings.json` file and the MCP binding tools are in
[../editor/input_bindings.md](../editor/input_bindings.md).

## Dependencies
- **erhe libraries:** `erhe::window` (public), `erhe::log` (public), `erhe::xr` (public, only when `ERHE_XR_LIBRARY=openxr`), `erhe::profile`, `erhe::verify` (private)
- **External:** glm, fmt

## Notes
- XR bindings (`Xr_*_binding`, `bind_command_to_xr_*_action()`, `get_xr_*_bindings()`) are compiled only with `ERHE_XR_LIBRARY_OPENXR`; without OpenXR the library does not link `erhe::xr`.
- The state machine prevents conflicting commands from activating simultaneously.
- Tests: `erhe_commands_tests` (`src/erhe/commands/test/`): `Binding_desc` text form round trips,
  overrides, input kind enforcement, conflicts, rebind during a drag, `sort_bindings()` from a
  command dispatched by `tick()`, masked key bindings dispatching before mask-less ones, fallback commands last, the
  active gesture's host taking its keys first, a command refusing a binding, a drag open from press to release, an exact drag modifier
  match, the input focus host taking the input while set (the releases of held keys and the end of
  a running and a Ready gesture at each change), the end of a gesture whose host is disabled, focus-only commands and their conflicts.
