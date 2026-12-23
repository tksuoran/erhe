# Bfxr: port of bfxr2 to C++, ImGui and erhe

Status: in progress

Ports bfxr2 (https://github.com/increpare/bfxr2, MIT, a JavaScript sound
effect generator) into this repository as the executable `bfxr`. The source
is a local clone, named `<bfxr2 clone>` here; its commit is recorded by U1.
The program's own document (`bfxr.md` under `doc/`) is created by U2 and
holds what is built; this plan holds what is left.

## Summary

- Goal: a `bfxr` executable in which every audio creation feature and
  every input of bfxr2 can be used (R1, R3), whose sounds match the
  JavaScript ones (B5) and whose `.bfxr`, `.bcol` and WAV files are
  interchangeable with bfxr2 (B7).
- Scope: all 23 synths and the editor UI. Excluded by ruling R2: share
  links, browser storage, the Electron shell. "Outside the port" lists
  what is not editor UI; "Lower priority" lists page features that do not
  shape, save, load or export sound, with a recommendation each.
- Code: `src/bfxr/core/` is the library `bfxr_core` (synths, parameters,
  files; no graphics, window or ImGui) with `bfxr_core_tests` beside it;
  `src/bfxr/` is the executable. Model: `src/hextiles/` ("Design").
- Units, each one commit:
  - U1 reference tool and golden data. U2 core model, definition check
    and parity test. U3 Birdr, the pattern synth. Review C1.
  - U4 Bfxr. U5 Footsteppr. U6 Transfxr. U7 Jinglr. U8 - U11 the other 17
    preset synths in four groups. U12 Mixr. U13 file formats. U14
    collection model. Review C2.
  - U15 ImGui input script in `erhe::imgui`. U16 file drop event. U17 file
    dialogs with filters. U18 audio output. U19 application shell. U20
    parameter panel and the input check. U21 sound list. U22 commands,
    menus, shortcuts, dialogs. U23 waveform display. U24 transition and
    morph editors. U25 phrase and mix editors. Review C3.
  - U26 notices and documents. U27 final pass.
- The user is handed looks, feel and sound only, at C3 and U27 ("User
  checks"). Everything else is checked by tests and a headless script.

## Rulings

R1. Complete port (user, 2026-12-23: "We want complete port"). The units
are ordered so that a usable program exists after U22; the plan is done
when "Inventory" has no open line.

R2. Share links, browser storage and the Electron shell are out of scope
(user, 2026-12-23). No unit ports the `?sfx=` link formats, Copy Link,
`localStorage` or anything of `desktop/` that is the shell. Consequence:
the program does not restore the sounds, locks and active tab of the last
run; each start has one generated sound per synth, and a collection is
kept by Save .bcol and Open Data.

R3. Acceptance (user, 2026-12-23: "we should be able to use all the same
audio creation features - all inputs"). Every input that shapes a sound in
bfxr2 exists in `bfxr` with the same range, default, step, choices and
effect. Two checks enforce it and fail on a missing or differing input:
the definition check (B2, owned by U2) and the input check (B10, owned by
U20). Inputs that exist only in UI code are in "Inventory" by hand.

R4. Math parity (user, 2026-12-23: "We accept small deviations - proceed
as recommended"; was D2). The C library is behind `js_math`, and samples
are held to the 1e-5 bound (B5). U3 measures the differences; a synth that
cannot hold the bound gets the functions it needs from a vendored FreeBSD
msun (BSD licence) behind the same header.

R5. The remaining recommendations of the plan are accepted (user,
2026-12-23: "start", after being told that it means going with them):

- Look: erhe's ImGui style and font with the source's layout (templates
  and sound list left, parameters in the middle, waveform and commands
  right).
- Input script: the generic steps of hextiles move into `erhe::imgui`
  (U15), since a copy of about 500 lines would drift.
- Rendering runs on the main thread (B8). If U18 logs a preset above
  100 ms in a Debug build, the plan gains a unit for a worker thread with a
  mutex and a condition variable.
- `scripts/bfxr_reference.py` has a JavaScript helper file beside it that
  loads the source in node and dumps values; it is the one exception to
  "scripts are Python".
- The five footstep patches (`js/audio/puredata_modules.js`, by Andy
  Farnell, obiwannabe) are bundled with the credit the source gives. The
  source states no licence for them beyond its own MIT file, and the
  notice says so.
- "Lower priority" follows its recommendations.

## Outside the port

These are not the editor UI and are not ported. The editor UI uses none of
them at run time; a part that it turns out to use is in scope.

- `tools/` (inversion, matching, catalogue, surveys, `fit_bfxr_out`,
  `refine_hurt`, `targets_from_bfxr`): offline research tooling.
  `tools/bfxr_native/` is used as a source for U4 only.
- `lib/` (bfxrlib, the embedding library for web pages), `examples/` (web
  listening pages), `compile.js`, `gzipper`, `upload`, `insert_templates.js`
  (the web build and deployment; its template step has a native
  equivalent, I40).
- `js/third_party/` (bootstrap-slider, input-knobs, jszip) and
  `css/third_party/`: ImGui widgets and miniz take their place.

## Design

B1. Layout. `src/bfxr/CMakeLists.txt` is added from `src/CMakeLists.txt`
under the condition of hextiles (desktop, `ERHE_GUI_LIBRARY` imgui), which
also provides `miniaudio`. `bfxr_core` links `erhe::log`, `erhe::file`,
`erhe::verify`, `nlohmann_json` and `miniz`. `bfxr` links `bfxr_core` and
what `hextiles` links for window, graphics and ImGui. Tests need
`-DERHE_BUILD_TESTS=ON`; `bfxr_core_tests` registers with `erhe_tests`.
Config is `config/bfxr/`, resources are `res/bfxr/`. No new CMake option.

B2. Definitions are data, and the definition check. U1 dumps from the
JavaScript, per synth, to `res/bfxr/definitions/<Synth>.json`: name,
display name, tooltip, version, the parameter list in order (range, button
select, text, transition; label, tooltip, default, minimum, maximum,
choices with their values, columns, header flag, transition curves and
default curve), hidden, header and permanently locked parameters, the
preset recipes in key order, the template list, and the Transfxr families
and examples. `res/bfxr/templates/` holds the `.bcol` templates and
`res/bfxr/puredata/` the five terrain patches, copied. C++ reads these
files and holds behavior only: the DSPs and the methods a synth overrides.
Key order is kept everywhere (`nlohmann::ordered_json`), because
generation consumes random numbers in that order. The definition check is
a test of `bfxr_core_tests`: with `ERHE_BFXR2_CLONE` set it runs the dump
again and compares it with the committed files value by value, and it
compares `default_params()` of every C++ synth with the JavaScript one. A
parameter added, removed or changed in either place fails it.

B3. JavaScript number semantics live in one header, `core/js_math.hpp`,
and every port uses it and nothing from `<cmath>` directly:

- Arithmetic is `double`. A `Float32Array` store is a `float` store; a read
  widens it again. Buffers are `std::vector<float>`.
- `js::round` is `floor(x + 0.5)`. `js::to_int32` and `js::to_uint32`
  implement `|0` and `>>>0` (modulo 2^32). `js::imul`. `js::max` and
  `js::min` return NaN when an argument is NaN. `js::mod` is `fmod`.
  `js::is_finite`. A read outside an array is `undefined`, so each such
  site is ported as the JavaScript evaluates it (NaN, or the `||` default).
- `js::sin`, `cos`, `tan`, `tanh`, `exp`, `log`, `log2`, `pow`, `sqrt`,
  `hypot` are the only transcendental calls (R4 says what is behind
  them). The build has no fast-math flag.

B4. Random numbers. `core/random.hpp` has `Random`, the mulberry32 of
`js/audio/SoundDSP.js` (`rng(seed)` from a number in 0 - 1). Every function
that calls `Math.random` in the JavaScript takes a `Random&`, in the same
call order. The seeded DSPs make their own `Random` from the `seed`
parameter, as the JavaScript does. The program seeds its `Random` from the
clock; tests and the verify script give the seed (`--seed`).

B5. Parity has three levels:

- Exact: parameters produced by presets, Randomize, Mutate, templates and
  Mixr generators from a seed (only `+ - * /`, floor and comparisons are
  involved); buffer lengths; the random stream; WAV bytes for given
  samples.
- Within a tolerance: samples. `max |c++ - js| <= 1e-5` on the float32
  buffers (the bound `tools/tests/test_native_parity.py` holds for the
  existing C++ Bfxr; R4).
- Parsed, not bytes: `.bfxr` and `.bcol` JSON. Number text may differ; the
  values read back are equal, in both directions.

B6. Golden data. `scripts/bfxr_reference.py` runs node on the clone (the
loader follows `tests/helpers/synth-context.js`, with `Math.random`
replaced by mulberry32 as `tools/render/bfxr_context.js` does). Cases per
synth: defaults; every preset with seeds 1 - 3; Randomize and Mutate with
seeds 1 - 5; each parameter alone at its minimum and at its maximum, each
choice of each selector, each curve of each transition. A case is its
seed, the resulting parameters as hexadecimal floats, the buffer length
and a fingerprint (64 evenly spaced samples and 32 segment RMS values,
hexadecimal floats). Committed under `src/bfxr/core/test/golden/`. With
`ERHE_BFXR2_CLONE` set, the test also asks the tool for the full buffer of
every case and compares all samples; without it that part reports as
skipped. The registry marks each synth ported or not; a case of an
unported synth is skipped, and U27 requires zero skips.

B7. Files:

- `.bfxr`: `{synth_type, version, file_name, params}` as
  `Tab.serialize_params()` writes; read by `SaveLoad.load_serialized_synth`.
  The same text is what Copy and Paste put on the clipboard.
- `.bcol`: `SaveLoad.serialize_collection()`: per synth `files` (name,
  current state, saved state), `selected_file_index`, `create_new_sound`,
  `play_on_change`, `locked_params`; `active_tab_name`, `active_tab_index`
  with `legacy_tabs` and the tab aliases. Records of retired synths are
  kept and written back. Parameters of older files pass through each
  synth's `apply_params` migration.
- WAV: 44100 Hz, mono, 16 bit, as `RealizedSound.getDataUri()` with
  `js/audio/riffwave.js`.

B8. Playback and threads. Sounds are rendered on the main thread, at the
edit (slider release, button, preset), as the JavaScript does (R5).
`Audio_output` follows `src/hextiles/game/sound_player.cpp`: a miniaudio
engine whose device thread reads under a mutex; the main thread hands it a
`std::shared_ptr<const std::vector<float>>` (44100 Hz mono) under the same
mutex, with play, loop and stop. `--sound standard|none|silent|missing` as
hextiles has; `standard` is `none` with `--headless`.

B9. Running without a person. `bfxr` takes `--headless`, `--frames`,
`--screenshot` and `--script` as hextiles does (a non-editor executable
already runs headless and writes screenshots this way), plus `--seed <n>`
and `--open <file>`. `scripts/bfxr_verify.py` launches it headless with
`--sound silent`, `ERHE_DETERMINISTIC_CLOCK=1` and `ERHE_DEFAULT_LAYOUT=1`,
plays one script per group (`--only-<group>`) and checks the files the
script made (a WAV, a `.bfxr`, a `.bcol`, a screenshot) against what
`bfxr_core` gives for the same seed. Waits are script `wait` steps on
reported state.

B10. The input check, group `inputs` of the verify script. For every
synth it opens the tab and, from the definition files, requires: a control
for every parameter that is not hidden (found by its label through the
ImGui item recorder), a lock for each, a button for every preset and
template, and for the hand-listed inputs I12 - I16 and I28 - I31 their
items. It then drives one control of each kind per synth (slider to
minimum and maximum, each choice, a transition handle and curve) and
requires the exported parameters to hold the value. A parameter without a
control fails it.

## Inventory

Each line is a feature of the JavaScript and the unit that ports it. The
parameters of the synths are not listed: B2 and B10 cover each one. U27
checks every line against the source.

Synths (DSP, parameters, presets, overrides):

- I1 Bfxr: U4. I2 Footsteppr with the PureData runtime: U5. I3 Transfxr
  with PresetFamily, BfxrWaveforms and AKWF use: U6. I4 Jinglr: U7.
- I5 Pluckr, Choirr, Crittr, Swarmr: U8 (Birdr: U3).
- I6 Clonkr, Bouncr, Fractr, Boomr: U9.
- I7 Rustlr, Squishr, Machinr, Breathr: U10.
- I8 Whooshr, Signlr, Riftr, Zappr, Glitchr: U11.
- I9 Mixr (sources, generators, sanitize, regenerate, mutate): U12.
- I10 SynthBase and PresetSynth (defaults, clamping setter, locks,
  Randomize, Mutate, variety weights, template bounds, recipes, lerp,
  silhouette data): U2.

Inputs that exist only in UI code (`js/Tab.js`, the editors):

- I12 Preset and template buttons (each makes a new sound or changes the
  selected one, by "Create new sound"); Randomize and Mutate among them;
  keys R and M: U20.
- I13 Sliders: step 0.01, eleven ticks with snapping within 0.005, the
  default tick marked, two-decimal value, sound made at release, disabled
  state from `param_is_disabled`, hidden parameters; button grids
  (columns, header row): U20.
- I14 Lock per parameter, permanent locks, key L toggles all: U20.
- I15 Sound volume slider (`masterVolume`) in the right panel: U20.
- I16 "Create new sound" and "Play on change" checkboxes: U20.
- I28 Transition editor, for every transition parameter: A and B handles,
  middle drag moves both, arrow keys, Shift for fine steps, curve choice,
  readouts by `format_transition_value`; the sound is made at release:
  U24.
- I29 Morph editor of Transfxr: "Morph to" choice, the morph curve shown
  when a target is chosen: U24.
- I30 Phrase editor of Jinglr: ten digit seed field (melody, instrument),
  Reseed melody, one reseed button per instrument, edits pass locks,
  Ctrl+Enter plays: U25.
- I31 Mix editor of Mixr: generator choice for A and B with "empty",
  Regen per slot, Regen Both, disabled states: U25.
- I20 Mix this sound (copies the selected sound into a free Mixr slot or
  a new mix): U22 (logic U12).

Main window:

- I11 23 tabs in the order and display names of `index.js` and
  `globals.js`; a tab switch plays its sound; state is built for the
  visible tab only: U19.
- I17 Sound list: select, rename in place, delete, modified mark, unique
  names, scroll to selected; Apply Sfx, Revert Sfx, Duplicate Sfx; Clear
  All with confirmation: U21 (logic U14).
- I18 Waveform display: U23.
- I19 Play, Play loop and Stop (`loop_preview`), keys Space and Enter:
  U22 (audio U18).
- I21 Export WAV (Ctrl+E); Export All with the progress dialog (a zip
  with one folder per synth, through miniz): U22 (logic U13).
- I22 Save .bfxr (Ctrl+S), Save .bcol, Open Data (Ctrl+O): U22 (dialogs
  U17, logic U13).
- I23 Copy and Paste of a sound (Ctrl+C, Ctrl+V): U22.
- I24 Drop of one `.bcol` or several `.bfxr` files on the window: U22
  (event U16).
- I25 Menu bar File, Edit, Sound, Help with the commands of
  `desktop/renderer.js`; keys ignored while a text field has focus: U22.
- I26 About with the Shortcuts list, credits and notices: U22 (texts U26).

Files:

- I33 `.bfxr` read and write. I34 `.bcol` read and write, partial and old
  collections, retired synths kept. I36 WAV bytes. I37 zip of all sounds:
  U13.
- I38 Tab state (files, selection, locks, flags), unique file names, new
  sound from parameters, delete, rename: U14.
- I40 Templates from `.bcol` files: read from `res/bfxr/templates/` at
  start, which replaces `insert_templates.js` and `js/synths/templates.js`:
  U2.

## Lower priority

Page features that do not shape, save, load or export sound. The units
follow the recommendation of each line (R5).

- The parchment or Windows 95 styling, fonts and icons: leave out; erhe's
  ImGui style and font, with the three-panel layout of the source (R5).
- Synth logo behind the waveform (`img/logo_*.svg`): leave out.
- Toolbar and status bar of the desktop edition: leave out the toolbar
  (the menu and the panel buttons have every command); keep one status
  line, since it reports failed file commands.
- Keyboard navigation of tabs, menus and locks (arrows, Home, End, F10,
  Alt keys): what ImGui gives by itself.
- Drop zone overlay while dragging, page background fade, the audio
  unlock on first gesture, download links: none needed.
- Narrow-window layout and the 100 - 200 percent scale factors of the
  desktop smoke test: what erhe's UI scale gives; U19 screenshots at 100
  and 200 percent.

## Units

Every unit reads the JavaScript files it names in `<bfxr2 clone>` and
ports them statement by statement under B3 and B4; a port keeps the
structure and names of the source so that a reviewer can read both side by
side. A unit's own check is listed; nothing else is run (U27 runs all).
"Core build" is the target `bfxr_core_tests` in a tree with tests on.

- U1 Reference tool and data. `scripts/bfxr_reference.py` with its node
  helper (R5): `definitions`, `cases`, `buffer <case>`, `files` (fixture
  `.bfxr` and `.bcol` texts old and new, WAV bytes of fixed sample arrays,
  silhouette values, taken through the JavaScript). Writes B2 and B6 data
  and the clone's commit id. Check: two runs give identical bytes; the
  dumped parameter names of each synth equal the `default_params()` keys.
- U2 Core model. `src/bfxr/` CMake, `bfxr_core`: `js_math`, `Random`,
  parameter and definition types, `Synth` base with I10, `Sound_dsp::finish`,
  template loading (I40), the registry of 23 synths with one stub source
  pair per synth and every later core file already listed in CMake, the
  definition check (B2), the parity test (B6), the program's document as
  a stub. The headers of this unit are the interface of U3 - U14. Check:
  core build; the definition check passes, and fails with one default
  edited in a definition file; `Random` matches; a parity case with a
  perturbed sample fails.
- U3 Birdr (`js/synths/Birdr.js`, `js/audio/Birdr_DSP.js`). Sets the
  porting pattern and reports the measured sample differences per math
  function (R4). Check: `--gtest_filter=*Birdr*` with
  `ERHE_BFXR2_CLONE` set.
- U4 Bfxr (`Bfxr.js`, `Bfxr_DSP.js`, `AKWF.js`): DSP starting from
  `tools/bfxr_native/src/` (same licence, already held to 1e-5 against
  node), restyled to this repository's rules; the template generators,
  `rectify_params` and `param_is_disabled` from `Bfxr.js`. Check: its
  filter.
- U5 Footsteppr (`Footsteppr.js`, `Footsteppr_DSP.js`, `puredata.js`,
  `puredata_parser.js`, the step functions of `globals.js`): the patch
  parser and the signal operators, patches read from `res/bfxr/puredata/`.
  Check: its filter; one test per operator against values from the tool.
- U6 Transfxr (`Transfxr.js`, `Transfxr_DSP.js`, `BfxrWaveforms.js`,
  `PresetFamily.js`, `TransfxrPresets.js` as data). Depends on U4 (AKWF).
- U7 Jinglr (`Jinglr.js`, `Jinglr_DSP.js`): phrase composition, seeds,
  instrument generation, the setter and `apply_params` overrides.
- U8 - U11 the groups I5 - I8, each synth from its two files.
- U12 Mixr (`Mixr.js`, `Mixr_DSP.js`): after U3 - U11. The swap of
  `Math.random` in `render_source` becomes a `Random` made from the seed.
- U13 File formats (B7; `SaveLoad.js` without the link functions,
  `riffwave.js`, `RealizedSound.js`, `Tab.serialize_params`). Check: its
  filter against the U1 fixtures; with the clone set, files written by
  C++ are read back by the JavaScript through the tool and compare equal.
- U14 Collection model (I38 and the non-DOM logic of `Tab.js`:
  `find_unique_filename`, `create_new_sound_from_params`, `template_clicked`,
  `parameter_changed`, apply, revert, duplicate, delete, rename, lock
  toggling, `mix_sound`). Behavior cases follow
  `tests/sound-deletion.test.js` and `tests/startup-lazy-tabs.test.js`.
  Check: its filter.
- U15 Input script (R5): `Script_input` and the steps `click`, `enter`,
  `drag_item`, `paste`, `save_clipboard`, `load_clipboard`, `wait` on an
  item, `screenshot` move from `src/hextiles/script/` into `erhe::imgui`;
  hextiles keeps its game steps and uses the shared ones. Check: builds of
  `hextiles` and `editor`; one group of `scripts/hextiles_verify.py`.
  `CHANGELOG.md` line.
- U16 File drop event in `erhe::window` (SDL `SDL_EVENT_DROP_FILE`),
  delivered like the other input events. Check: build of `editor`,
  `hextiles`, `example`, `hello_swap`; a script step that injects the
  event. `CHANGELOG.md` line.
- U17 File dialogs: `erhe::file::select_file_for_read` and
  `select_file_for_write` take filters and a default name (existing callers
  pass none). Check: the same builds; `CHANGELOG.md` line. A dialog is
  not driven headless: script steps `open_path` and `save_path` enter the
  code that runs after the dialog.
- U18 Audio output (B8). Check: a test with the `silent` device plays,
  loops, replaces and stops a buffer and reads the frame position; the
  slowest preset render of a Debug build is logged (R5).
- U19 Application shell: `main.cpp` options (B9), window, ImGui host,
  `config/bfxr/`, logging, the tab bar (I11), three empty panels, the
  script hookup with bfxr steps (`wait` on playing, selected sound, sound
  count; `open_path`, `save_path`), `scripts/bfxr_verify.py` with group
  `shell`. Check: `--only-shell` (starts, switches all 23 tabs,
  screenshots at 100 and 200 percent).
- U20 Parameter panel (I12 - I16), driven by the definitions, and the
  input check (B10). An edit calls the collection model at the edit (no
  per-frame compare). Check: `--only-inputs`; it fails with one parameter
  removed from the panel.
- U21 Sound list (I17). Check: `--only-files` (rename, duplicate,
  delete, apply, revert, clear all).
- U22 Commands (I19 - I26). Check: `--only-commands` (exported WAV bytes
  equal the core's; save and open round trip of `.bfxr` and `.bcol`;
  copy and paste through the script clipboard; each key; drop; Export All
  zip contents; Mix this sound).
- U23 Waveform display (I18): `generateSilhouette` and `drawWaveform` on
  an `ImDrawList`. Check: silhouette values against the U1 fixtures;
  `--only-waveform` screenshot.
- U24 Transition and morph editors (I28, I29; `TransitionEditor.js`,
  `MorphEditor` in `Transfxr.js`). Check: `--only-transition`, and the
  `inputs` group for Transfxr.
- U25 Phrase and mix editors (I30, I31; `PhraseEditor.js`,
  `MixEditor.js`). Check: `--only-editors`, and the `inputs` group for
  Jinglr and Mixr.
- U26 Notices and documents: `src/bfxr/LICENSE` and the About texts
  ("Third-party material"), the program's document, the `doc/README.md`
  index, the target list in `AGENTS.md` "Building", `doc/building.md`.
  Check: `scripts/check_doc_links.py`.
- U27 Final pass ("Harness").

## Third-party material

- bfxr2 itself: MIT, Copyright (c) 2021 Stephen Lavelle. The ported
  sources and the copied data (definitions, templates) carry it; the
  licence text is `src/bfxr/LICENSE` and is shown in About.
- Credits kept in About, as the source has them: DrPetter (sfxr), Tom Vian
  (as3sfxr), the pink noise note, obiwannabe (footsteps).
- AKWF waveforms (`js/audio/AKWF.js`): CC0 1.0, Adventure Kid, converted
  by Brad Roy; credited.
- PureData objects in `puredata.js` follow Pure Data's C code (BSD
  3-clause); credited. The terrain patches: R5.
- System95 fonts of `desktop/assets/` (CC BY-SA 3.0), bootstrap-slider,
  input-knobs, jszip: not used, not bundled.
- miniaudio, miniz, nlohmann_json: already dependencies.

## User checks

Handed over with a Debug build, after the orchestrator has passed the
scripted checks:

- At C3: sound through the real device for a few presets of each synth
  group, and the feel of sliders, the transition graph and the sound list.
- At U27: the look of every tab (R5), and a listen beside the web program
  for Bfxr, Footsteppr, Transfxr, Jinglr and Mixr.

## Harness

`doc/agents/orchestration_harness.md`. The session orchestrates on Opus at
medium effort, in the worktree of this branch.

- Briefs: the unit's text from "Units" copied, the labels it names (R, B,
  I), the JavaScript files to read, the unit's check and nothing else
  to run, and the standing rules (commit nothing, spawn nothing, report in
  at most 40 lines). The orchestrator sends no file contents.
- Models. `opus`: U1, U2, U3, U5, U12, U15, U16, U17, U18, U19, U20, U24.
  `sonnet` (the interface is U2's headers and the source is the
  specification): U4, U6, U7, U8, U9, U10, U11, U13, U14, U21, U22, U23,
  U25, U26.
- Order and dependencies: U1, U2, U3, then C1. After C1, U4 - U11, U13,
  U14 depend on U2 only (U6 also on U4, U14 on U13); U12 on U3 - U11.
  U15, U16, U17 depend on nothing here. U18 on U2. U19 on U15 and U18;
  U20 on U19 and U14; U21 on U20; U22 on U12, U13, U16, U17, U21; U23 -
  U25 on U20; U26 on all.
- Parallel: two coders at most. Lane A and lane B are worktrees
  (`local/bfxr-a`, `local/bfxr-b`) that build only `bfxr_core_tests`, so
  a lane's first build is small. U4 - U11, U13, U14 run two at a time in
  the lanes; their files do not overlap, because U2 created and listed
  every file and the parity test takes its cases from the golden files.
  U15 - U17 may take a lane while a synth unit takes the other; they need
  the full tree. U12 and U18 - U26 run one at a time in the orchestrator's
  checkout.
- Files owned: U1 `scripts/bfxr_reference*`, `res/bfxr/`,
  `src/bfxr/core/test/golden/`. U2 `src/bfxr/CMakeLists.txt`,
  `src/bfxr/core/` except `synths/`, one line in `src/CMakeLists.txt`.
  U3 - U12 their `core/synths/<name>.cpp` and `.hpp` (U5 also
  `core/puredata*`, U6 `core/preset_family*` and `core/bfxr_waveforms*`,
  U4 `core/akwf*`). U13 `core/file_formats*`, `core/wav*`, `core/zip*`.
  U14 `core/collection*`. U15 `src/erhe/imgui/`, `src/hextiles/script/`.
  U16 `src/erhe/window/`. U17 `src/erhe/file/`. U18
  `src/bfxr/audio_output*`. U19 - U25 the other files of `src/bfxr/`
  outside `core/`, `config/bfxr/`, `scripts/bfxr_verify.py`.
- The orchestrator reads each diff, re-runs the unit's check when it is
  a parity filter or a verify group, integrates lane work by cherry-pick
  and runs the check again there, commits, removes the finished unit and
  its inventory lines from this plan, and writes lasting facts into the
  program's document.
- Reviews by Fable at medium effort. The reviewer gets the commit range,
  this plan's labels and the clone path, and none of the orchestrator's
  conclusions. Findings are fixed by one `opus` coder in one commit; a
  finding about behavior is confirmed by a failing test first.
  - C1 after U3: `js_math` against B3; whether the definition check and
    the parity test can fail (cases, tolerance, skip logic); whether U3 is
    a pattern safe to copy; R4's measurements.
  - C2 after U14: three synth ports read against their JavaScript for what
    goldens cannot see (branches no case reaches, NaN and out-of-range
    reads, call order of `Random`); Footsteppr's runtime; Mixr's seeding;
    old-file migrations; golden coverage per synth.
  - C3 after U25: R3 against `Tab.js` and the three editor files, input by
    input, and whether B10 would catch each one missing; audio thread and
    mutex use; that every derived value is updated at its edit; the erhe
    API changes of U15 - U17 and their callers. Then "User checks".
- Final pass, U27, in this order, stopping at the first failure: build
  `bfxr`, `editor`, `hextiles`, `example`, `hello_swap` and `erhe_tests`
  in the Vulkan tree and the OpenGL tree; check each binary is newer than
  the head commit; `bfxr_core_tests` whole, with `ERHE_BFXR2_CLONE` set
  and zero skipped; `scripts/bfxr_verify.py` whole; the
  `hextiles_verify.py` group of U15; `scripts/check_doc_links.py`;
  "Inventory" read against the source; then "User checks".
