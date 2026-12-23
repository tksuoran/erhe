# Bfxr

Stability: experimental

`src/bfxr` is the sound effect generator bfxr2 (https://github.com/increpare/bfxr2, MIT) as an erhe program: 23 synths,
each on a tab, whose sounds are made from presets, changed with their parameters and kept as `.bfxr` and `.bcol` files.
The synths are in the library `erhe::bfxr` ([erhe/bfxr.md](erhe/bfxr.md)), with which any program plays the files. What
is left to do is in [plans/bfxr.md](plans/bfxr.md).

## Starting

`bfxr` runs from the root of the repository, or below it; started elsewhere it uses the clone that its executable is in
([erhe/file.md](erhe/file.md) "Program directories"). It builds with every desktop configuration that has ImGui.

| Option | Does |
| --- | --- |
| `--open <file>` | Opens a `.bfxr` or `.bcol` file; can be given more than once. The program ends with an error when one can not be opened |
| `--seed <n>` | The random numbers of the presets, Randomize and Mutate; the same seed and actions give the same sounds. The log has the seed of a start without it |
| `--scale <factor>` | The scale of the user interface, 0.5 to 4, in place of that of the display |
| `--sound <device>` | `standard`, `none`, `silent` (played in real time and not heard) or `missing` (as on a computer without a sound device). `standard` is `none` with `--headless` |
| `--headless` | Runs without a window and without a display (Vulkan and Metal); no configuration file is written |
| `--script <file>` | Plays the steps of a JSON file and ends ("Script") |
| `--frames <n>` | Ends after this many frames |
| `--screenshot <file>` | With `--headless`: writes the last frame as a PNG file |
| `--version` | Writes the version line ([erhe/version.md](erhe/version.md) "Version line") and ends; About shows the same line |

The exit code is 0 unless something failed: an option, a file of `--open`, a step, a script that `--frames` cuts short, or
the screenshot. The log (`logs/log.txt`, or `ERHE_LOG_FILE`) has the reason. With the environment variable
`ERHE_DETERMINISTIC_CLOCK=1` each frame advances the time of the user interface by 1/60 s.

`config/bfxr/` has the graphics settings and the log levels.

## Footsteppr

The footstep patches of Footsteppr have no licence ([plans/releases.md](plans/releases.md) D12). The CMake option
`ERHE_BFXR_FOOTSTEPPR` (default `ON`) turned `OFF` makes a program without the synth, its tab and its patches, and without
their rows in the third-party notices; the release packages are built so. Such a program does not open a Footsteppr
sound or a mix that has one, and the status line says why. A collection opens: its Footsteppr sounds are not shown, and
Save Collection writes them back.

## Sources

| Files of `src/bfxr/` | Hold |
| --- | --- |
| `collection`, `sound_tab`, `sound_renderer`, `sound_preview` | `bfxr_model`: the state of the tabs and every action on it, and the render thread; no graphics, window, ImGui or audio device |
| `audio_output`, `sample_player` | `bfxr_audio`: the sound device |
| `main`, `bfxr` | The options, the devices and the main loop |
| `main_window`, `tab_bar`, `menu_bar`, and a pair for each panel and editor | The window ("The window") |
| `commands` | A function for each command, which its button, its menu item and its key call, and whether it can be done now |
| `file_dialog` | The file dialog of the system |
| `file_commands` | Reading and writing the file at a path, drops, and the text of the status line |
| `about_dialog`, `shortcuts` | About, and the name of the Ctrl key |
| `script/` | `--script` |

The main loop calls `Collection_model::take_finished_renders()` once per frame, before it draws. The panels hold no state
of the sounds: they draw what the model has and call it at the click or edit.

## Differences from bfxr2

On purpose, the program does these in another way than the page:

- There is no WAV export, no share link, and no restoring of the sounds at the next start: a `.bcol` file keeps them, and
  `erhe::bfxr` plays the files without WAV.
- `Stop` is on every tab.
- Space and Enter play after a mouse click on a button; on the page they press that button again ("Keys").
- A click with Ctrl on a slider types a value. An arrow key on a slider whose synth rounds goes to the next value it can
  have ("Parameters").
- The first click on a sound only selects it, the next one opens its name. Enter ends a rename and Escape cancels it
  ("Sound list").
- A save never replaces a file that the dialog has not asked about ("File dialogs").

## The window

One window fills that of the system and has a fixed layout, that of the page. `Main_window` gives each panel its place
and calls it; a panel draws the tab it is given and knows no other panel.

- Over all: the menu bar (`Menu_bar`) and the tabs (`Tab_bar`), wrapped into as many rows as the width needs.
- Left: `Templates` (`Template_panel`), as high as its buttons up to about half of the column, less where the sound list needs
  the room, its options under it, and `Sounds` (`Sound_list`).
- Middle: `Header`, on the tabs whose synth has header parameters or an editor of its own (`Morph_editor`,
  `Phrase_editor`, `Mix_editor`), then `Parameters` (`Parameter_panel`, with a `Transition_editor`).
- Right: `Waveform` (`Waveform_panel`), `Volume` (`Volume_panel`) and `Commands` (`Command_panel`).
- At the bottom: the status line, with the result of the last file command.

A panel scrolls when its content is higher than it is, and each tab keeps its scroll positions.

The font is 16 pixels at 100 percent, times the scale of the display, and the sizes of the ImGui style follow it
(`Bfxr::set_ui_scale()`). Sizes in the code of a panel are multiples of `ImGui::GetFontSize()`, never pixels. All tabs
and panels fit into the first size of the window, 1280 x 800, at 200 percent too.

## Parameters

`Templates` has a button for each preset and template of the synth, Randomize and Mutate among them. With
`Create new sound` each click adds a sound, without it the selected sound changes.

`Parameters` has a row for each parameter in the order of the definition: a lock, the name and the control. Parameters with
the `header` flag are in `Header`, those of `hide_params` nowhere. A row with a slider is absent while
`Synth::param_is_hidden()` says so, and the slider is grey while `param_is_disabled()` does; its lock works all the same.
A lock keeps the parameter from Randomize, Mutate and the presets, not from its own control.

A slider (`Parameter_slider`) gives the values of the one of the page:

- Steps of 0.01 from the minimum. Eleven ticks divide the range; a value within 0.005 of a tick becomes that of the tick,
  and so does a click on the tick itself. The tick closest to the default is marked.
- The value follows the mouse, and the sound is made at the release (`Sound_tab::preview_param()`, `commit_params()`). A
  click makes a sound too when it changes nothing. A drag also ends, with its sound, when a key hides the row, or when a
  paste, a drop or a key opens another tab (`finish_hidden_drag()`).
- A slider that was clicked or reached with Tab takes the arrow keys: right and up add a step, left and down subtract one,
  each with a sound. Where a synth rounds a parameter, a key goes to the next value it can have; the page needs up to 50
  presses for that.
- A click with Ctrl opens it for typing, which the page does not have.

A choice with buttons has the columns of the definition, or fewer when the texts need the width.

`Volume` has `Play on change`, without which an edit makes its sound silently, and the volume of the sound, which has no
lock: Randomize and Mutate leave it alone.

### Transitions

A transition parameter, which Transfxr has, goes from A to B along a curve. `Transition_editor` draws its readouts
(`Synth::format_transition_value()`), a graph with the two handles, and a button for each curve. It calculates in the units
of the page, whose graph is 320 x 42, so the same place of the mouse gives the same value.

- A press takes the handle that is closer than 14 units, else A in the left quarter, B in the right one and both between
  them. A handle goes to the pointer at once; the middle moves both and keeps their distance. B is where the curve reaches
  it, for Triangle and Pulse in the middle.
- The value follows the mouse, and the sound is made once at the release, or not at all when nothing has changed. Escape
  undoes nothing. A drag also ends when a key hides the graph or opens another tab (`finish_hidden_drag()`).
- The graph, A and B are three items for the keyboard; the graph stands for both. Up and Down are steps of 0.01, with Shift
  0.001, Home and End go to the limits. Each press makes a sound, and so does each click on a curve, also when it changes
  nothing.
- A lock does not stop an edit, and `param_is_disabled()` is for sliders only.

`Morph_editor` has `Morph to`, the list of the target waveforms, in `Header` and under it the row of `morph` while a target
is chosen. A choice makes a sound, the one that is chosen does nothing.

The keys L (all locks; the first one decides whether on or off), R (Randomize) and M (Mutate) work on the active tab while
no text is being typed and no popup is open.

## Jinglr's phrase editor

`Phrase_editor`, in `Header`, has the inputs of Jinglr that are no parameter rows. Each edit makes its sound, and passes
the locks of what it changes: locks are for Randomize, Mutate and the presets.

- `Seed`: ten digits, five of the melody seed and five of the instrument seed. The text takes effect when the field is left
  (Enter, a click elsewhere); Escape keeps the code. Only ten digits are taken; with any other text the code is shown again,
  and so it is when another sound is selected while a text is typed. A new melody seed composes a new phrase, the
  instrument seed changes the character of the instrument only. Ctrl+Enter in the field plays the sound as it is and
  leaves the typed text.
- `Reseed melody`: another melody seed and phrase.
- `Reseed instrument`: a button for each instrument, the present one marked. It chooses the instrument with a new instrument
  seed, also when it is the present one.

## Mixr's mix editor

`Mix_editor`, in `Header`, has the two sounds of a mix, A and B. A list chooses the synth of a slot: `Choose a synth...`
empties it, another synth makes a sound with one of its generators. The tooltip of a list names the synth and the sound.
`Regen` makes a new sound of the same synth and generator, `Regen Both` one in each slot that can. `Regen` is disabled for
an empty slot, for a sound without a generator (of `Mix this sound` or of a file) and while the parameter `sources` is
locked (the key L); `Regen Both` while both are. The lists are not affected by the lock. Each edit makes its sound.

## Sound list

`Sounds` has a row for each sound of the tab: its name, followed by `*` when the sound is modified (its parameters differ
from the saved ones), and a button that deletes it. A name is shown as it is, whatever it holds.

A click selects a sound. A click on the name of the selected sound opens it for a change: Enter or a click elsewhere gives
the name (`Sound_tab::rename()` makes it unique and keeps letters, digits, `_` and `-`), Escape keeps the old one.

The list scrolls to the selected sound after each action for which the page does. Under it are `Apply Sfx` and
`Revert Sfx`, enabled when the selected sound is modified, `Duplicate Sfx` and `Clear All`, which asks before it deletes
the sounds of the tab.

## Waveform

`Waveform` draws the silhouette of the last finished render: 200 bars, each the maximum and minimum of its part of the
samples, joined by one line that fills the panel. As on the page, the sound starts at the bottom. The panel is empty before
the first render of a tab, and shows `Rendering...` while one is under way.

## Commands

`Commands` has the buttons, `Menu_bar` the menus File, Edit, Sound and Help. `Stop` ends any sound and is enabled while one
plays or the active tab renders. Without a selected sound, `Save .bfxr`, `Copy` and `Mutate` are disabled.
`Play`, `Duplicate Sfx` and `Mix this sound` stay enabled, as on the page: they take the parameters of the tab.

The first sound opens the sound device, on the main thread, so that frame takes as long as the system needs for it.

### Keys

Space and Enter play; Ctrl with C, V, S and O copies, pastes, saves the sound and opens; F1 shows About. ImGui takes Cmd
for Ctrl on macOS. Shift changes nothing, as on the page, and no key is a command with Alt. `Menu_bar::take_keys()` runs
before anything else of the frame is drawn, so it sees the state in which the key was pressed. A key is no command:

- while a text field has the focus (`io.WantTextInput`), also the Enter that ends the text;
- while a dialog, a menu or a list is open (any ImGui popup);
- when it repeats, since it is held;
- for Space and Enter: while the keyboard cursor of ImGui is visible on an item (`io.NavVisible`), which they press
  instead. Arrow keys show the cursor and a mouse click hides it, so Space plays again after a click on a button.

### File dialogs

`File_dialog` shows the dialog of the system with the window as parent, one at a time; a command that needs another tells
so in the status line. SDL answers later, from any thread, and under Linux only while events are polled. The answer goes
into a mailbox under a mutex, and the main loop looks into it once per frame, also while nothing is drawn
(`Commands::take_dialog_answer()`). The open dialog shares the ownership of the mailbox, so it can answer after the program
has let go of it.

- A save writes the sounds as they were when the command was given.
- The proposed name is that of the sound without what a file name can not have, or `collection.bcol`. The first dialog
  starts in the documents folder and the next ones in that of the last file.
- Upper and lower case are the same in an extension, here and for a drop (`has_extension()`).
- A chosen path without the extension gets it. When there is such a file, nothing is written, since the dialog has not
  asked about replacing that one.
- A headless run shows no dialog; the step `answer_dialog` of a script answers in its place.

### Drops

A drop on the window opens one `.bcol`, or each `.bfxr` of several files. The status line tells how many were opened and
the first reason for a refusal; the log has all.

## Frame rate and power saving

The window is drawn at the rate of the display, with vsync, and 30 times a second while it has no focus; any input ends
the wait. While it can not be seen (minimized, covered, or the session is locked) nothing is drawn, but finished renders
are taken 30 times a second, so a sound still starts. Runs with `--headless`, `--script` or `--frames` do not save power.

## Script

`bfxr --script <file>` plays a JSON list of steps and ends. The real input is ignored. The steps are those of
`erhe::imgui::Input_script` ([erhe/imgui.md](erhe/imgui.md) "Input script") and these of `script/input_script.cpp`:

| Step | Does |
| --- | --- |
| `{"open_path": "<path>"}`, `{"save_path": "<path>"}` | What the program does after a file dialog (`File_commands`); the extension, `.bfxr` or `.bcol`, tells what is read or written. The step fails when the file is refused; as `{"path": "<path>", "refused": true}` it fails when the file is not refused |
| `{"answer_dialog": "<path>"}` | Answers the open file dialog; `null` cancels it, and `{"error": "<text>"}` tells that there was none. The step fails without an open dialog |
| `{"wait": {...}}` | Waits for all of: `rendering` (any tab), `playing`, `min_play_count` (sounds started since the start, also without a device), and of the active tab: `tab` (the name of the synth, such as `Birdr`), `sound_count`, `selected_sound` (its name, or null for none), `modified` (the selected sound); `status` (text in the status line); `dialog` (`open`, `save_sound`, `save_collection`, or null for no file dialog); `item` (as in `click`) |
| `{"scroll_to": {"item", "window"}}` | Scrolls the panel until the item is in its middle; also finds a disabled item, but no text |
| `{"hover": {"item", "window", "at"}}` | Moves the pointer to an item; `item` of `wait` with the text of the tooltip then waits for that. `at` is a place in it as parts of its width and height, `[0.5, 0.5]` without it; it can be outside |
| `{"hold_mouse": true}` | Presses the left button where the pointer is and holds it until `false` releases it, for a drag with looks at it on the way |
| `{"view": "<path>"}` | Writes the state as JSON |

A sound starts when its render is finished, so wait for `"rendering": false` before `playing`. A sound can also have ended
by then: `min_play_count` tells that it was played.

A view has:

- `tabs`: per synth `name`, `display_name`, `sounds` (`name`, `is_modified`), `selected_index` (-1 for none),
  `create_new_sound`, `play_on_change`, `is_rendering`, `is_sound_current`, `sample_count` and `silhouette_size` of the
  last finished render, `params` as in a `.bfxr` file, and the names of the `locked`, `disabled` and `hidden` parameters;
- `silhouette`: that of the last finished render of the active tab, the maximum and minimum of each bar;
- `dialog`: the `type` and the proposed `file_name` of the open file dialog, or null;
- `focused_item`: the label of the item that Space and Enter press, or null while they play;
- `active_tab`, `status`, `is_rendering`, `is_playing`, `play_count`, `device` (`closed` until the first sound, `open`,
  `failed`) and `window_size`;
- `panels`: the `name` and the `rect` (left, top, right, bottom) of each panel that is shown;
- `items`: each ImGui item with a label: its `window` (the panel), `label`, `rect`, `is_visible` (false when it is scrolled
  out of view), `is_disabled`, and `is_checked` for a check box, a lock and a button of a choice.

Panels are named `Bfxr/<panel>`, as in `{"click": {"item": "Bird", "window": "Bfxr/Tabs"}}`. The labels are the texts on
the page; `##` and what follows it is not part of a label. The parts of a parameter have the name it has in a `.bfxr` file:
`attackTime.lock`, `attackTime.slider`, and `waveType.Square` for a button of a choice. A transition has `pitch.start` (A),
`pitch.end` (B), `pitch.both` (the graph) and `pitch.Ease In` for a curve. The list of `Morph to` is `waveTo.choice`, with
`waveTo.Triangle` in it. The name beside them is a text with its own label, `Attack Time`.
The other editors have `Seed`, `Reseed melody` and the names of the instruments; `Synth A`, `Synth B`, `Regen A`, `Regen B`,
`Regen Both`, and in an open list `Synth A.<name of the synth>` or `Synth A.empty`, the chosen one checked. A list is a window
without a name: `{"scroll_to": {"item": "Synth A.Glitchr", "window": ""}}`.

`scripts/bfxr_verify.py` plays the program with these steps, a group for each part of it. The group `shell` checks the
options and exit codes, the tabs, the layout at 100 and 200 percent, `open_path` and `save_path`; `inputs`
the presence and effect of every input of every synth against the definition files, with its tooltip, and the looks and
gestures of a slider (it needs Pillow); `files` the sound
list; `waveform` the drawn waveform against the silhouette, from screenshots (it needs Pillow);
`transition` the transition graphs and the morph target, with the drawn curves (it needs Pillow too);
`commands` the buttons, menus, keys, file dialogs, drops and About;
`editors` the phrase and mix editors.
