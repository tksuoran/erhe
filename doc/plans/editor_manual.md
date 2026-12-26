# Editor manual

Status: in progress

A user manual for the erhe editor and a short readme in each downloaded archive. The plan extends
[../editor/editor.md](../editor/editor.md) (the program) and [releases.md](releases.md) (packages, package test,
workflow). The precedent is the manual of hextiles: [../hextiles.md](../hextiles.md) "The manual",
[../hextiles_manual.md](../hextiles_manual.md), `scripts/hextiles_manual.py`.

## Rulings

U1. The user on 2026-12-26: "The manual will be added into next release". Release v0.1.0 stays as it is: its packages,
tag and draft are not changed for this work. Everything below is for the release after v0.1.0.
U2. The user on 2026-12-26, on D1 - D7: "proceed as recommended". Each recommendation under "Decisions for the user" is
the decision.

## Present state

Read from the source of the commit of this plan; no build and no editor run was made for it.

P1. The editor has no text for its user. The menu bar is File (only Exit), Developer (developer mode only), Commands
(every command with a menu path: File, Edit, Create, Geometry, Mesh, Physics, Game, View), Window and Help
(`src/editor/app_windows.cpp`). Help holds one item, Open Source Licenses. Window > ImGui > About and User Guide are
Dear ImGui's own windows.
P2. An editor archive holds the program, its libraries, `res/`, `config/editor/`, `LICENSE.txt`,
`THIRD_PARTY_NOTICES.txt` and `erhe_package.txt` ([releases.md](releases.md) R8). No file in it says how to start or
use the program; the same is true of the bfxr archive, and the hextiles archive has only `doc/manual.html`.
P3. What exists for a reader: the "Editor" feature list of `Readme.md` and the documents under `doc/editor/`. Both
are written for who changes the source and name classes and files.
P4. A packaged editor starts with one light and the grid (`config/editor/commands.json`); Add Default Scene in the
Operations window adds lights, a floor and solids. The windows open at the first start are Viewport, Scene Hierarchy,
Asset Browser, Operations, Physics, Properties and Transform (`config/editor/desktop_default_windows.json`), placed by
`config/editor/default_layout.json`.
P5. Default bindings are declared in code (`Commands::bind_command_to_*`, about 100 keys and 60 mouse bindings in
`src/editor/`), are editable in the Input Bindings window and are reported by the MCP tool `list_input_bindings`
([../editor/input_bindings.md](../editor/input_bindings.md)). Those a first manual needs:

| Input | Command | Declared in |
| --- | --- | --- |
| Right drag | turn the camera | `tools/fly_camera_tool.cpp` |
| W A S D, Q E | move the camera; up and down | same |
| Alt + right drag, Alt + middle drag, wheel | tumble, track, zoom | same |
| F | frame the selection | same |
| Left click | select; Esc clears, Shift+Esc restores | `tools/selection_tool.cpp` |
| Ctrl+X, Ctrl+C, Ctrl+V, Ctrl+D, Delete | cut, copy, paste, duplicate, delete | same, `tools/clipboard.cpp` |
| Ctrl+Z, Ctrl+Y | undo, redo | `operations/operation_stack.cpp` |
| Space, 1 - 9 and 0 | show the hotbar, choose its slot | `tools/hotbar.cpp` |
| Right click | context menu of the viewport | `windows/viewport_context_menu.cpp` |
| Ctrl+F6, Ctrl+Shift+F6 | physics play or stop, revert | `scene/scene_play_controls.cpp` |
| F1 | open another viewport | `scene/viewport_scene_views.cpp` |

One key has several commands by context (E is "camera down" and "toggle Hud"; F is "frame" and "fill"; Delete deletes
items and mesh components), so each row of the manual's table says where it applies.
P6. The command line of the editor is in `src/editor/main.cpp`: `--help`, `--version`, `--scene`, `--commands`,
`--no-scene`, `--mcp`, `--headless` and options for developers.
P7. What a script can ask a running editor over MCP: `get_imgui_windows` (names and rectangles), `get_imgui_items`
(labels and rectangles of one recorded frame), `list_input_bindings`, `capture_screenshot` (also headless),
`set_window_visibility`, `set_window_layout`, `imgui_click`, `mouse_click`, `mouse_drag`, `key_press`
([../agents/mcp_server_usage.md](../agents/mcp_server_usage.md)). A packaged editor serves them only with `--mcp`,
which `scripts/editor_build.py` `launch_editor()` adds.
P8. The machinery of the hextiles manual, by how much of it is of hextiles alone:
- General: the conversion of the Markdown to one HTML file with pandoc (`convert()`, `move_contents()`, the template
  and style), the embedding of pictures (`make_figure()`, the color reduction), the markers `<!-- picture: -->`,
  `<!-- table: -->`, `<!-- keys: -->` and their check (`check_markers()`), the check of bold names (`check_names()`)
  and of `<kbd>` keys (`check_keys()`).
- Of hextiles: how the facts are collected (`Program` on `hextiles --script` and its `view` step), the picture
  functions, the tables from `res/hextiles/*.json`.
- In C++: `hextiles::Manual` and `editor::Manual`, each around `erhe::window::open_file_in_browser()`.
P9. Packaging of the hextiles manual: `scripts/package.py` `add_manual()` writes one file,
`<build>/package_source/doc/manual.html`; `erhe_install_program(... MANUAL)` (`cmake/package.cmake`) installs it as
`doc/manual.html` of the program that asks; `scripts/package_verify.py` `check_manual()` reads the version from
`<meta name="generator" content="hextiles <version>">`; the job "Manual" of `.github/workflows/release.yml` builds
hextiles on Linux, makes the manual once and gives it to the three package jobs (`package.py --manual <file>`).

## Reader and scope

The reader has downloaded an archive, has used some 3D program before, has not seen the source, and wants to know
within ten minutes whether the editor is of use to them. The manual names what is on the screen; it names no class,
source file or script.

M1. The first manual covers what a first session meets, in full:
- starting, the first start, where the files go;
- the screen: the menu bar and the seven windows of P4, the hotbar, how to open, dock and close windows, the default
  layout and how to get it back;
- moving the camera, several viewports;
- scenes and items: the Scene Hierarchy, selecting, Properties, moving, turning and scaling, cut / copy / paste,
  undo and redo;
- making content: Add Default Scene, the Create menu, brushes from the Asset Browser;
- the whole-mesh operations of the Operations window (subdivision, Conway operators, Booleans) on one example each;
- physics play, stop and revert;
- opening and saving a scene, the two glTF forms, where saved scenes are;
- settings: text size, graphics presets, the Input Bindings window;
- when something fails: the log, what to send with a report.
M2. One chapter, "What else is in the editor", gives each of these a paragraph (what it is, which window opens it,
that the manual does not cover it yet): editing vertices, edges and faces; normals; geometry node graphs; texture and
material graphs and Material Maker import; the Level Kit; terrain and foliage; curves; animation and the timeline;
USD; control by other programs (`--mcp`).
M3. Left out of the first manual and of M2: OpenXR and Quest, developer mode and its windows, the mothballed features,
lightmaps, DDGI, radiance cascades, ray tracing, rigging, navigation meshes, the game mode, benchmark and shader
analysis options.
M4. Later versions add one chapter per subject of M2, in this order unless the user names another: mesh component
editing, Level Kit, geometry graphs, texture graphs, terrain, animation. Each is a unit like step 4.

## Outline

1. What the editor is; that it is experimental and files may stop loading in a later version (keep copies).
2. Starting: unpacking, the first start (shaders compile, it takes longer), the system needs of the release text,
   `--help`.
3. A first session, step by step with a picture per step. The steps, each to be confirmed by the picture script:
   1. Start; what the empty scene shows.
   2. **Add Default Scene** in **Operations**.
   3. Look around: right drag, W A S D, the wheel, F.
   4. Select a solid with a click; find it in **Scene Hierarchy** and **Properties**.
   5. Show the hotbar, choose Move, drag a handle; the values in **Transform**.
   6. Undo and redo.
   7. Subdivide the selected solid in **Operations**.
   8. Add a shape from the Create menu and place a brush from the **Asset Browser**.
   9. Physics: play, watch, revert.
   10. Save the scene, open it again.
4. The screen (M1), one paragraph per window, a picture of the whole default layout.
5. Moving the camera. 6. Scenes, items and selection. 7. Moving, turning, scaling; snapping in brief.
8. Making content. 9. Operations on meshes. 10. Physics. 11. Files. 12. Settings.
13. Keys and mouse: the table of P5's commands and the others the chapters use, grouped by context, and how to change
    a binding.
14. What else is in the editor (M2).
15. When something goes wrong; where your files are; reporting a problem.

## Design

### Text and format

E1. The source is `editor_manual.md` in `doc/`, beside the manual of hextiles, with `Stability: experimental`. It
follows the source rules of [../hextiles.md](../hextiles.md) "The manual": bold only for a name on the screen, `>`
for a way through a menu, `<kbd>` for a key, comments for pictures, tables and key rows. GitHub renders the file
without its pictures.
E2. `scripts/editor_manual.py --editor <program> --output <file>` makes `manual.html`, one HTML file with the pictures
inside, from the source and a running editor of the same commit. The page's generator line is
`<meta name="generator" content="...">` with the line that `--version` prints.
E3. A package has it as `doc/manual.html` beside `res/` and `config/` (the place of the hextiles manual), so it can be
read before the program is started.
E4. Each archive of the three programs also has `README.txt` in its top directory: plain text of at most 40 lines, one
source file per program in the repository, `src/<program>/README.txt` (`res/hextiles/` is installed whole, so a file
there would be packed twice). It says what the program is, how to start it on this system, that the manual is
`doc/manual.html` (editor, hextiles) or that there is none yet (bfxr), where the user's files and the log are, and
where to report a problem. The readme repeats nothing else of the manual. The top directory of the
macOS archive holds the bundle, and the readme is beside it.
E5. Inside the editor, Help > Manual opens the file in the browser of the system, as hextiles does. Help also gets
Input Bindings, which opens that window. Without the file (a clone) the item is disabled and its tooltip says that a
download has the manual.
E6. On the web, the release text and the "Editor" section of `Readme.md` link to the Markdown source at the tag. A
rendered copy with pictures on the web (GitHub Pages) is later work (D4).

### Shared with hextiles

E7. The general part of P8 moves to `scripts/manual_common.py`; `hextiles_manual.py` and `editor_manual.py` keep the
collection of facts, the pictures and the tables of their program. The hextiles manual built before and after the
move is the same file, byte for byte.
E8. `erhe::window` gets one function that opens a file in the browser of the system (the `SDL_OpenURL()` call and the
file URL); both programs' manual items call it. This is a public API change of a library and has its line in
`CHANGELOG.md`. With the `glfw` and `none` window libraries it reports that it cannot open.
E9. An automated editor run (headless, `ERHE_AI_DRIVER`, `ERHE_AUTOMATED_TEST`) counts the request and logs the URL
and starts no browser; the reply of `get_server_info` carries `manual`: whether the file is there, the URL and the
count, as the `manual` entry of the hextiles view does.

### Kept true to the program

E10. Pictures. The script launches the editor with `launch_editor()` (`--headless`, `ERHE_DETERMINISTIC_CLOCK=1`,
`ERHE_DEFAULT_LAYOUT=1`, a scratch working directory and user directory), drives each step of the first session
through MCP and takes each picture with `capture_screenshot`, cut to a window's rectangle from `get_imgui_windows`
where the picture shows one window. Every wait is on a reply. A step that fails (an item that is not there, a refused
call) fails the script.
E11. Names. Every bold name of the text is a window title of `get_imgui_windows` or an item label of
`get_imgui_items` that was recorded during the script's runs; the script opens each menu and window whose names the
text uses. A name that was never shown fails the script with the nearest known name. The entries of an
open menu and of the Commands menu are among the items (windows `<menu>###Menu_<depth>`). The script compares
`display_label`, takes the `.x` and `.<role>` endings off property labels, asks for the hotbar's own host, and asks with
`visible_only` and `limit` set for what it needs. Not recorded: plain text, headings, tooltips, the row names of a
property whose value is not a widget, and the names of the hotbar's slots, which are icons; the text writes those
without bold.
E12. Keys. A row of the key table names its commands in a comment (`<!-- keys: Fly_camera.move_forward -->`); the
script compares the `<kbd>` names of the row with the default bindings of `list_input_bindings`, and every `<kbd>` in
the text with the set of bound inputs. The script runs with the default bindings (`ERHE_AI_DRIVER=1` reads no user
file). The table lists the commands the chapters use; the Input Bindings window is the complete list, and the text
says so. The reply carries the display labels of the bindings (`Ctrl+X`), so that the
script holds no key name table of its own.
E13. Sizes. The editor's pictures are rendered scenes, which 256 colors show with bands. The script reduces each
picture to the smallest of the forms that shows no bands at reading size, and fails when `manual.html` is over 8 MiB.
Unverified: the size of the hextiles manual, for comparison, and which image form the step chooses.
E14. What the script cannot check is the sentences. A change of the editor that renames a window or an item fails the
script; a change of behavior needs the manual's author. [../editor/coding_rules.md](../editor/coding_rules.md) gets
the rule that a change of something the manual describes changes the manual in the same commit, with the script as
its check.

### Package, test, workflow

E15. `scripts/package.py` stages one manual per program, `<build>/package_source/doc/<program>/manual.html`, and
`erhe_install_program(... MANUAL)` installs that file as `doc/manual.html`. `--manual <program>=<file>` names a
finished file, once per program; without it the script makes the manual with the program it has built. `README.txt` is
installed by the same function for every program.
E16. `scripts/package_verify.py`: `check_manual()` runs for the editor too and compares the generator line with the
version line of the package; a new check compares `README.txt` in the top directory of each archive with the repository. The files nothing opens during the traced runs are named in
`scripts/package_unopened.txt` with their reason, as far as the trace reports them.
E17. `.github/workflows/release.yml`: the job "Manual" builds the editor as well as hextiles on Linux, makes both
manuals on lavapipe and uploads both; the three package jobs pass both to `package.py`. The release text names the
manual in the editor's section. The Linux build of the editor in that job delays the start of the three package jobs
by its build time; the compiler cache it uploads serves the Linux package job as today. Unverified: that build time
on a hosted runner, and that every picture step passes on lavapipe (the package test of the editor does run there).
E18. `ctest` and the per-push CI do not build the manual: it needs pandoc, a built editor and minutes. The nightly
workflow runs `editor_manual.py` once, so a renamed window is found the next day and not at the release (D5).

## Steps

Each step ends with its own checks only; the whole suites run in step 8.

1. Done: `scripts/manual_common.py` (E7). The hextiles manual is the same file before and after; one run of several
   differs in a few hundred pixels of the Help window's picture, which no eye sees: no check may ask for equal bytes.
   `check_keys()` wants a row for every command outside `unlisted`; step 4 passes what the editor's table leaves out.
2. Done: `binding_labels` and `default_labels` of `list_input_bindings` (E12); menu entries are recorded items (E11).
3. Done: Help > Manual and Help > Input Bindings (E5, E9), `erhe::window::open_file_in_browser()` (E8), which hextiles
   uses too; `manual` of `get_server_info`. Not tried: a real browser start from the editor (step 8).
4. Done: [../editor_manual.md](../editor_manual.md) and `scripts/editor_manual.py` (4 MiB, 21 pictures, about 2 minutes),
   reviewed by a first-time reader. The user reads it. USD is tried on Windows: a `.usda` file opens and is
   saved back as USD. Not tried: the start messages of Windows and macOS, the Fetch buttons.
   Waiting for two editor changes that are not on this branch yet: Close asks when a scene has unsaved changes ("Several scenes"),
   and Add Default Scene adds its lights also beside the start light ("Ready-made solids", and three undo steps in "Changing,
   copying, deleting"). The text and the script follow when they are.
5. Done: the three `README.txt` (E4). Step 6 installs them (`DESTINATION "."` beside the licence) and adds them to
   `PACKAGE_SOURCES` of `scripts/package.py`.
6. Done: the packages hold `README.txt` and the manuals (E15, E16): `--manual <program>=<file>` and `--no-manual <program>` of
   `scripts/package.py`, `--no-manual` of `package_verify.py`, the install rules, [../building.md](../building.md). Checked on
   Windows: a whole run of `package.py`, and `package_verify.py` on its three archives (no trace there). To know:
   - `add_manual()` failed once on Linux with "File exists" on `package_source/doc/editor`: that directory was left from before, or a
     second `package.py` ran in the same build tree (not known which). `package.py` now stops with that reason when it cannot
     empty `package_source/`;
   - two editors run at once, with 1.2 - 1.5 GB of GPU memory each: beside other GPU work a run ends with
     `VK_ERROR_OUT_OF_DEVICE_MEMORY` in the log of an editor, which is no fault of the text;
   - left for step 8: the traced package test on Linux, and macOS.
7. Written, not run: `release.yml` makes both manuals (E17), `nightly.yml` has the job "Editor manual" (E18), and the texts point to
   the manual ([../editor/editor.md](../editor/editor.md) "The manual" states E1 - E14 as they are built). The review by Fable
   is done and its findings are fixed. The nightly job uses a Box3D editor (the packages have Jolt):
   the manual script passes on one on Linux, a Debug build. Left: a run of the release workflow by hand and one of the nightly workflow, which the user starts or allows.
8. Final pass: `ctest`, the whole verify scripts and `mcp_server_tests` on the last commit; the package test on
   Windows and macOS from the archives of step 7's run, with a click on Help > Manual in a window on each of the
   three systems.

Order: 1, 2 and 3 touch different files (Python, the MCP server, the menu) and may run side by side in worktrees.
4 needs 1 - 3. 5 can run beside 4. 6 needs 4 and 5; 7 needs 6; 8 is last.

## Risks

- The editor's user interface changes weekly; the first session is the part that breaks. E10 - E12 turn a silent
  mismatch into a failed script, and E18 finds it within a day, at the cost of keeping the picture steps alive.
- The manual describes the menus as they are (P1: File holds only Exit, files are under Commands > File). A later
  tidying of the menus rewrites chapters 3, 4 and 11.
- Pictures differ between graphics drivers. The released pictures are those of lavapipe on the runner; a local build
  shows those of the local driver. No check compares pixels.
- A picture step that needs the hotbar or a drag in the viewport depends on pointer positions; the script takes them
  from item rectangles and from the scene, never from fixed pixel coordinates.
- The job "Manual" becomes the longest dependency of the release run (E17). If its time is not acceptable, the
  editor's manual is made in the Linux package job and the Windows and macOS jobs wait for that job.
- Browsers refuse `file:` pages in some places (the hextiles manual names `/tmp` and hidden folders on Linux); the
  readme and chapter 2 say the same for the editor.

## Decisions for the user

D1. Scope of the first manual. Recommended: M1 - M3 as written, with the order of M4 for later chapters. The other
choice is a shorter first version (chapters 1 - 5, 13 and 15 only), about half the text and pictures.
D2. Where the source lives. Recommended: `editor_manual.md` at the top level of `doc/`, beside the manual of
hextiles; the other choice is a file under `doc/editor/`, which mixes a text for users into the documents for
developers.
D3. `README.txt` in the archives of all three programs (E4). Recommended: yes. It is the only text a user sees before
the first start, and bfxr has no other.
D4. A copy on the web. Recommended for the next release: links to the Markdown source at the tag (no pictures); a
GitHub Pages site with the built manuals of each release is its own later step. The other choice is to attach the two
`manual.html` files to the release as files of their own, which GitHub offers as downloads, not as pages.
D5. The nightly run of the manual script (E18). Recommended: yes, on Linux only.
D6. The place of the file commands (P1). Recommended: leave the menu structure as it is for this plan and describe it as
it is.
D7. Help > Manual opens the browser (E5). Recommended, for the reasons of [releases.md](releases.md) D13; the other
choice, a reader window inside the editor, needs a Markdown renderer and is not planned.

## Feedback of the user on the manual

The user reads the built manual picture by picture and sends feedback, which may ask for changes of the editor. Each round:
change the editor, the text and the script together, build the manual, look at every picture, commit to `editor-manual`.

F1. Picture 1, "The empty scene" (2026-12-26). Done: the rows of the Transform window stay without a selection, its tool groups are
closed at the start, the dock columns have new widths, the default scene has one camera.
F2. The snapping settings leave the Transform window (proposed on F1; the user on 2026-12-26: "we want to proceed as proposed"). Next
to do, not begun:

| Settings | To do |
| --- | --- |
| Snap To Surface, Surface Rest, Surface Max Distance, Orient To Surface, Surface Drag Direction Mode, Connector Snap, Connector Snap On Axis, Connector Snap Orientation | Remove from the Transform window; the viewport toolbar has them (`surface_settings_toolbar_buttons()`, `level/surface_settings_ui.cpp`) |
| Attach To Surface | Add a button to the toolbar, remove from the Transform window |
| Snap Enable, Snap Value and Snap Absolute of Move and of Rotate | Add to the toolbar, remove from the Transform window; the group "Rotate Tool" goes away |
| Surface Drag Direction (the vector) | Remove from the Transform window; the Level Kit window has it |
| Bone IK and the rows below it (Effector Orientation, Mid-Chain Drag, Solve From, Pole Alignment, Pole Ease Distance) | Stay, as the only content of the group "Move tool" |

What F2 touches besides `transform/move_tool.cpp` and `transform/rotate_tool.cpp`:
- the snap values are applied inside the combo's row (`get_shared().settings.translate_snap = snap_values[...]`), so they must be set
  where the value is chosen once the row is gone; `translate_snap_absolute` and `rotate_snap_absolute` are persistent settings (`touch()`);
- unused rows of `windows/property_row_id.hpp`;
- `scripts/level_tools_verify.py`: `surface_sites()` / `sites_agree()` want the three places kit, move and toolbar, `open_window()` opens
  both groups of the Transform window, and several checks click "Snap Enable" there by index (0 is Move, 1 is Rotate). Its groups
  `--only-transform` and `--only-connector-snap` check this; `scripts/ik_interactive_pass_verify.py --launch` checks the Move tool group;
- `scripts/editor_manual.py`, step "transform values", and "Snapping" of the manual;
- [../editor/level_tools.md](../editor/level_tools.md) (the list of the places of the surface settings) and
  [../editor/transform.md](../editor/transform.md);
- the toolbar gets longer and wraps in narrow viewports: look at the picture "four-view".

## Harness

[../agents/orchestration_harness.md](../agents/orchestration_harness.md). The orchestrator reads each diff, re-runs
the step's riskiest check, commits with explicit paths and reduces the step here to a line. Every brief says: the
step's own checks only; no push, no tag, no workflow run; scripts and editors run headless in a scratch working
directory; `config/editor/` stays untouched except `mcp_tools.json`.

| Step | Coder | Why |
| --- | --- | --- |
| 1 | `sonnet` | a move of code with a byte-equal output as its check |
| 2 | `sonnet` | fields of one reply, specified by E12 |
| 3 | `sonnet` | specified by E5, E8, E9 and the hextiles class |
| 4 | `opus` | a text for users and a script that plays a session; what to show is a judgment |
| 5 | `sonnet` | three short texts, specified by E4 |
| 6 | `sonnet` | specified by E15 and E16 |
| 7 | `sonnet` | specified by E17 and E18 |
| 8 | the orchestrator | runs and reads results |

Reviews by Fable at medium effort: after step 4 (the text against the program: every instruction of the first session
tried against the pictures, the scope against M1 - M3, the reader of "Reader and scope"), and after step 7 (package,
test and workflow, before the run by hand). The user reads the manual after step 4 and answered D1 - D7 (U2).

## Unverified

- The points marked unverified in E13 and E17.
- Every step of the first session (outline, chapter 3) is read from the source: the names of the hotbar slots, how a
  brush is placed from the Asset Browser, which entry saves a scene a user can open again, and whether the physics
  revert returns the default scene to its start.
- Whether `SDL_OpenURL()` opens a `file:` URL from inside a macOS bundle and on Windows; [releases.md](releases.md)
  step 10 has the same point open for hextiles.
- Whether a headless editor draws the hotbar and the viewport handles in `capture_screenshot` as a window does.
