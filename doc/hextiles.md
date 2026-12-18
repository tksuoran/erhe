# Hextiles

Stability: experimental

`src/hextiles` is a turn based strategy game for 2 - 4 players on a hex map, each on their own computer. Its rules and
design are in [plans/hextiles_mvp.md](plans/hextiles_mvp.md).

## Sources

| Directory | Holds |
| --- | --- |
| `core/` | `hextiles_core`: the game state, the rules, the view of a player |
| `net/` | `hextiles_net`: the protocol, `Host_session` and `Client_session` |
| `play/` | `hextiles_play`: how one player plays through a `Session` (`Player_control`): selection, commands, move-to orders, reports |
| `game/` | the windows to host, join and play, and what the map shows of the view (`Map_presenter`) |
| `script/` | `--script` |
| `map_editor/`, `map_generator/`, `type_editors/` | the editors |

The three libraries link no graphics, window or ImGui library and have their tests beside them. The windows read a
`Player_control`, which knows only the `Player_view` of its session, also on the computer of the host. `Game::update()`
polls the session once per frame. `Player_control` answers "what can this unit do" with the rules of `core/` on a
`Known_state`, a game state made of the view.

## Playing

Host Game opens a lobby at a port (34567 unless changed); the others use Join Game with the address of that computer.
The host chooses the parameters and the map, which is the map of the map editor, and starts the game when two or more
players are there. The seed stays on the computer of the host.

| Input | Does |
| --- | --- |
| Left click | Selects the hex; again: the next own unit in it, the city first |
| Right click on a neighbor hex | Moves, attacks (red marker) or unloads a carried unit |
| Right click on another hex | Move-to: goes there step by step, also in the next rounds |
| Right click on the hex of the unit, X | Cancels the move-to, wakes the unit |
| Keypad 7 8 9 1 2 3, or Insert Home Page Up Delete End Page Down | Moves in that direction |
| Left, Right | Previous and next unit that can act |
| Space, F | Skip for this round, sentry until it wakes up |
| Right drag, W A S D | Scrolls the map |
| Wheel, comma, period | Zooms |
| G | Grid |

A move-to goes over explored terrain around other units and never attacks. It stops when an enemy comes next to the
unit, when the way is blocked, and before an aircraft uses its last fuel. Giving the unit another command cancels it.

Reports marked New came during the turns of the others; End Round marks them as read.

## Script

`hextiles --script <file>` plays a JSON list of steps and exits, with 0 when all succeed. With `--headless` it needs no
display. Mouse and keyboard steps go through the window events like the input of a user; the real input is ignored. A
step waits until no command is on its way and until what it needs is there, at most `timeout_s` seconds (30 unless the
step has another value). The log names each step and the reason when one fails.

| Step | Does |
| --- | --- |
| `{"host": {"name", "port", "player_limit", "parameters"}}` | Fills in Host Game and opens the lobby; `parameters` has fields of `Game_parameters`, `seed` too |
| `{"join": {"name", "address", "port"}}` | Fills in Join Game and connects |
| `{"wait": {...}}` | Waits for all of: `state` (`connecting`, `lobby`, `playing`, `closed`, `none`), `lobby_players`, `own_turn`, `min_turn`, `min_round`, `min_own_units`, `min_enemy_units`, `min_new_reports`, `game_over`, `item` (as in `click`) |
| `{"click": {"item", "window", "index"}}`, `{"click": "<item>"}` | Left click on an ImGui item by the label it shows |
| `{"enter": {"item", "window", "index", "text"}}` | Replaces the text of a field |
| `{"click_hex": {"x", "y", "button"}}` | `left` (default) or `right` click on a hex of the map, scrolled into view |
| `{"key": "<name>"}` | A key by the name of `erhe::window::c_str(Keycode)`, for example `space`, `keypad 8` |
| `{"screenshot": "<path>"}` | The window as a PNG file; needs `--headless` |
| `{"view": "<path>"}` | What the player sees, as JSON (`script/view_summary.cpp`) |
| `{"run": "<path>"}` | Waits for the file and plays its steps next |
| `{"quit": true}` | Ends the script |

With `view` and `run` another program plays step by step: `scripts/hextiles_verify.py` hosts and joins with two
processes and plays the beginning of a game and a short whole one.
