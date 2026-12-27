# Open items: Hextiles

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/plans/hextiles_mvp.md` (rulings, rules, design, the steps that are left) and `doc/hextiles.md`
(how to play, the parts of the program, the script format).

## An agent can close

- The steps of `doc/plans/hextiles_android.md` (Android tablets), lanes K, P and T first, then U; lane E after the first version.
- The steps of `doc/plans/hextiles_features.md` (missing features), in order, before anything else here. Its "Future work" (standing orders, the
  seventh game of AI agents) waits for the user's word.
- The steps of `doc/plans/hextiles_agents.md` (LLM agents as players, observing, recording, replay), in order; a step that is
  done is removed from the plan. From its step 6 on `doc/plans/hextiles_balance.md` (what the games teach about rules and definitions).
- The steps of `doc/plans/hextiles_bot_fleet.md` (production planned for all cities, ship types, carriers, fleets), in order.
- The next steps of `doc/plans/hextiles_bot_styles.md`: whether the default bot expands as pioneer does, a short series with rule R28, and why half of the games of
  four have no winner in 300 turns (the leader keeps most of its army far from every enemy).
- Unit ids are one global sequence, so gaps in a player's own ids hint at how many units others made. Accepted
  for the MVP.
- Events sent into a connection that was already dead (up to 30 s) are lost as reports; the view has their effects.
  Keeping them needs acknowledgements. Reports that arrive with a rejoin show the current turn, not their own.
- From the last review of the touch interface: the widths of the lists in `units_window.cpp` and `cities_window.cpp` and the "1/3" of
  `find_stack_place()` are computed in each drawn frame; `update_preview()` can end an armed Fire At without a message; five new functions take
  a `bool` (`form_imgui`, `switch_row`, `touch_list_row`, `report_shown`, `row_selectable`).
- `Lan_beacon` answers each question of a local address with a text four times as long, without a limit per sender, and 16 invented lobbies fill the
  list of `Lan_search`.
- Android: a window that is lost between `has_native_window()` and `create_vulkan_surface()` still makes the game wait for the next one; the
  editor needs that wait, since it asks for a new surface only once.
- From review 5 of the touch interface: `Draw_texture_parameters::debug_label` of `erhe::imgui` allocates for each image drawn (a `std::string_view`
  would not); the page Host Game with an open lobby and `Game_window::away_imgui()` format strings each frame; with `--draw-on-demand` on a
  desktop the state of the router in Host Game shows only after the next input.
- From the review of the interface before main (2026-12-27): `Game::save_orders()` writes and syncs the order file on the main thread at each
  change, and fills a list only to compare it (a flag set by the changes of `Unit_orders` would not); `HextilesActivity.getTopEdge()` reads the
  window insets on the thread of the game, not on the UI thread.
- Android: any app can start the game with command-line options, since the launcher activity takes them from the intent extra `args`
  (`ErheActivity.getArguments()`); decide before a published package whether a release build ignores it.
- `send_by_touch()` of `scripts/hextiles_verify.py` waits 10 updates for the answer of the host, so "the eleventh message of a turn"
  can fail on a busy machine (once in 5 runs of `--only-touch`); it needs a wait for the reported state.
- `get_local_addresses()` of `erhe::net` is not compiled on Windows and Android yet.
- The map of hextiles (`zoom_renderer.cpp`, `zoom.frag`) has not run on OpenGL since it is drawn in two passes.
- The file and lock code for Windows in `src/hextiles/net/recording_file.cpp` is not compiled yet.
- The sound of hextiles and `hextiles_agent` are not compiled on Windows yet.
- Terrain art made with Stable Diffusion is worked on the branch `hextile-tileset-upgrade`, which has its scripts and its plan (`hextiles_tilesets.md`);
  this branch has the renderer, the setting Tile Set and the set `classic`.

## Needs the user

- Play against the bot and say what to change (user, 2026-12-19: "I test after 1-5 is implemented"), after the steps F6, B1, B2, F8 and F9.

- Rule on the open decisions of `hextiles_agents.md` (MCP over HTTP, a second person who watches from another
  computer) and `hextiles_balance.md` (target numbers); the work uses the recommendations.

- The key `.` halves the zoom and `,` doubles it, while their commands are named zoom_in and zoom_out: swap them?

- Look at the animations in motion: slides, explosions, the pulse, the dragged map, a replay at each speed. The lengths are constants of
  `play/map_animation.hpp` (0.12 s per hex for own units, 0.24 s for others, 0.28 s for an explosion).

- Try what came on 2026-12-20: the question of End Turn, the windows Units and Cities, and the progress that a change of the product loses (R6). Say whether
  None may keep progress, and whether the first zoom of the map should follow the scale of the display.

- Try the names of cities (free ones have names, the owner renames, the others see a new name when they see the hex) and the power saving: say whether bots of this
  computer are too slow while the window has no focus, where each gives at most 30 commands a second (`doc/hextiles.md` "Frame rate and power saving").

- Run hextiles on Vulkan and look for `Selected present mode VK_PRESENT_MODE_FIFO_KHR` in `logs/log.txt`: the vsync setting was measured on Metal only.

- Listen to the sounds on a real device (on macOS the device opens since 2026-12-20): the loops of units and cities, the loop that pauses during an
  explosion, the default volume of 70 %, the units that move in a replay (`doc/hextiles.md` "Sound").

- Try the UI in a window: typing, right drag, wheel, the close button of the window, 3 - 4 players. Only headless
  runs with injected input were made.

- Play a game on two computers, after the last step; pull the cable of one and let it rejoin (the tests only use
  peers that stay connected and silent).

## How a step is checked

- Targets `hextiles`, `hextiles_core_tests`, `hextiles_net_tests`, `hextiles_play_tests`; the tests run in seconds.
- `scripts/hextiles_verify.py --hextiles <executable>` plays games of two and of four headless processes and saves
  screenshots; `--only-<group>` runs one group.
- A rule question is settled by `8037.txt`, then by the manual of the Amiga release (`QuickManual`). The unit and
  terrain definitions of both are identical.
- The random game tests need every event type to occur and a winner: after a rule change they may need another seed.
- `hextiles --headless --frames 10 --screenshot <file>` shows the menu without a display.
