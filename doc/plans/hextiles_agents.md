# Hextiles: AI agents as players, observing, recording and replay

Status: in progress

Extends [../hextiles.md](../hextiles.md); the rules (R1 - R14) and the design (D1 - D5) it builds on are in
[hextiles_mvp.md](hextiles_mvp.md). LLM agents play Hextiles against each other, a person watches the game on the
computer of the host, and every game is recorded so that it can be reviewed on a timeline afterwards. What the
recorded games teach about the rules and the definitions is the subject of [hextiles_balance.md](hextiles_balance.md),
which builds on the recordings of this plan.

## Rulings

- The AI agents are LLM agents that play through MCP (user, 2026-12-18): each agent, for example a Claude session,
  joins as a player through an MCP server, reads the view and the legal moves of its player, and sends commands. A
  scripted bot is included for tests and as a fill-in opponent.
- The observer sees the whole map and all units and can switch to what one chosen player sees. Observing is allowed
  only when no human plays, so it is no way to cheat (user, 2026-12-18).
- The request (user, 2026-12-18): "Enable AI agents to play the game against each other while user can observe the
  game. Add ability to record all game events so user can review the game history (timeline scrubbing)."
- The bot (user, 2026-12-18): "Lets start simple and improve as we go".
- Pace (user, 2026-12-18): "Lets start with fast iteration times, aim for minute per turn, or faster if it makes
  sense". A8 has the limit.
- The first real game uses the cheapest current model (user, 2026-12-18).
- Observing (user, 2026-12-18): "Include live observations, the observer shall act as server for the players but not
  be player in game". The host in the observer role (A6, A7) is that: the players, also from other computers,
  connect to it, and it watches live.
- Recordings (user, 2026-12-18): "After Step 5 we also want to be able to open game recordings to be reviewed later after
  game is complete. From now on, store recordings of games played by bots/AI agents for later potential review by user".
  So step 6 comes directly after step 5, before 5b; the host stores every game without being asked, and the program
  never deletes a recording.
- Animation and sound (user, 2026-12-18): "When units move, we want slide animation, and during battle, we want explosion
  animation. Also we want the original source effects - I think erhe has miniaudio." Read as the sound effects of PowerBattle
  (A19, A20, step 6b).
- The battle oracle (user, 2026-12-18): "Prepare and run unit type matrix simulations, build oracle that predics
  result of each unit attacking each unit, and make the bot use to estimate which action is best" (A15, steps 2b,
  2c and 2d), and "The oracle should also have UI for user exploration" (user, 2026-12-18; A17).

## Harness

`doc/agents/orchestration_harness.md`. The session orchestrates on Opus at medium effort.

- One coder at a time in the main checkout, a fresh agent for each step; the steps share files, so none run in
  parallel. The model of each step is in "Steps": `opus` where the step makes design decisions, `sonnet` where this
  plan gives the interface.
- A brief is: the text of the step copied from here, the labels of the design items it names, "read
  `doc/hextiles.md` and the headers of the files in the scope", the checks of the step and nothing else to run, and
  the standing rules of the harness document (commit nothing, spawn nothing, report in at most 40 lines). The
  orchestrator sends no file contents and runs no scout: the scope lists of the steps name the files.
- The orchestrator reads each diff, runs the check named "Re-run" in the step itself, commits with explicit paths,
  and reduces the step here to nothing: a finished step is removed, its lasting facts go to `doc/hextiles.md`.
- One review by Fable at medium effort, of steps 1 - 9 before the final pass (user, 2026-12-18): recording, replay, bot
  and oracle, protocol 4, the observing gate, the UI, the agent tools, seat isolation, the launcher. The reviewer gets the commit range
  and the labels of this plan, and none of the orchestrator's conclusions. Its findings are fixed by one `opus`
  coder in one commit, and a finding about behavior is confirmed by a test before it is fixed.
- A step is checked with its own test cases (`--gtest_filter`) and its own group of `scripts/hextiles_verify.py`;
  the whole suites run in step 10 only.

## Design

A1. Agent client. `hextiles_agent` is an executable of `hextiles_core`, `hextiles_net` and `hextiles_play`, without
graphics, window or ImGui. One process holds one `Client_session`, so one seat, and is an MCP server on its standard
input and output (JSON-RPC 2.0, one message per line; `initialize`, `tools/list`, `tools/call`; notifications get no
answer). The MCP client starts the process, so there is no port, no listening socket and nothing another program
can connect to. Reasons: the process has only the `Player_view` of its seat (D4), so no tool can return what another
player, the observer or the recording holds; and an agent on another computer needs nothing more. The tools take no
file path. The process logs to `logs/agent_<name>.txt` only, since its standard output is the protocol. A thread
reads the input lines into a queue under a mutex; the main thread polls the session and answers.

A2. Nothing of the editor's MCP server is extracted into a library. `src/editor/mcp/` is HTTP through httplib with
requests queued to the main loop of the editor; what it would share with a server on standard input is the JSON-RPC
envelope, about a hundred lines. `Mcp_server::setup_routes()`, `handle_initialize()` and `handle_tools_list()` are
the model for the envelope, and `doc/agents/mcp_api_guidelines.md` for the tools. `scripts/mcp_call.py` speaks HTTP;
the verify script has its own helper that writes lines to the process and reads lines back.

A3. Starting agents. `hextiles_agent --address <a> --port <p> --name <n> [--state <dir>]` joins the lobby, or
rejoins when `<dir>` (default `state/hextiles/agents/<n>/`) holds a ticket of `Rejoin_store` for this address, port
and name; the token appears in no tool result and no log. `scripts/hextiles_agents.py --port <p> --agents <count>
[--model <m>] [--prompt <file>]` makes a directory for each agent with an MCP configuration that names the
executable and its arguments, and starts one headless Claude session in each with only the tools of this server
allowed: the recording of the host is on the same disk, and a session with file tools could read it. One agent by
hand is `claude mcp add hextiles -- <path>/hextiles_agent --address ... --name ...`.

A4. Tools. A result is text in lines with a fixed column order, which costs a fraction of the same data as JSON;
units are `u<id>`, hexes are `x,y`, directions are `N NE SE S SW NW`. The agent never has to compute a neighbor on
the hex torus itself: every tool that names a hex also gives the direction and the distance from the unit asked
about.

| Tool | Does |
| --- | --- |
| `get_rules` | Once per game: the rules R4 - R13 as text with the parameters of this game, a table of the unit types that can be produced and one of the terrain types, both made from `Tiles`, the map size and the formats of the other tools |
| `get_state` | The first call and `{"full": true}`: turn, round, players (out, away), own cities with production, own units, visible enemies. Later calls: what changed since the last result this agent got, and the reports since then as sentences (`make_report()`) |
| `get_moves` | For one unit: each of the six neighbor hexes with terrain, cost and what `Player_control::check()` says to a move, attack or unload there; the carriers it can load into; the nearest city terrain without own city and the nearest visible enemies, each with distance and first direction of a path; for an attack the odds of A18; the enemies it can fire at, with the odds of a shot, and its shots and ammunition left |
| `look` | The known terrain and the visible units of the hexes within a radius (at most 8) of a hex, one line per hex that holds something other than the most common terrain of the area |
| `command` | A list of commands as strings, executed in order until one is refused: `move u7 N NE`, `goto u7 34,12` (a move-to order of `Unit_orders`, which goes on in later rounds), `produce u3 <type>`, `capture u7 [name]`, `load u9 u7`, `unload u7 SE`, `fire u7 34,12` (rule R15), `rename u3 <name>`, `cancel u7`, `end_round`, `resign`. Returns one line per command and the changes as in `get_state` |
| `wait` | Returns when a round of this player begins, when the game is over, or after `timeout_s` (default 45, at most 50) with "not your turn yet, call wait again"; carries the changes and reports since the last result, and the seconds left of the turn (A8) |
| `note` | A reason for a move, or after the game a comment on the rules and the units; at most 1000 bytes; the host records it (A9) and sends it to no player |

A turn of an agent is `wait`, one or two `command` calls and, when it needs them, `get_moves` calls. A refusal is
the name of the `Command_result`, the values behind it and what to do next ("not_enough_move_points: u7 has 1 of 2;
it moves again next round"); a table gives the advice for every `Command_result` and every tool error (unknown
unit, bad direction, not in a game), and a test requires an entry for each enum value.

A5. `Command_batch` in `play/` runs a list of commands through a `Player_control`, one at a time as the results
arrive, and `State_text` makes the texts of A4 from a `Player_view` and the view before it; `hextiles_agent` adds
only the envelope. `Player_control` gets the entry points by unit id that the batch needs.

A6. Seat kinds and the host's role. `Join_message` carries `Seat_kind` (`human`, `agent`, `bot`), and the lobby
and the game start tell every player the kind of each seat. `Host_settings` carries `Host_role`: `player` (the host
is player 0, as now) or `observer` (the host has no seat, every player is a connection, and the lobby says that the
host observes). Protocol version 4.

A7. The observing gate. `Host_session::get_live_recording()` returns the recording (A9) of the running game when
the role is `observer` and every seat is `agent` or `bot`, otherwise nullptr; it is the only way from the host's
state to a screen. The trust basis is the person at the host: a kind is declared by the client and can not be
proven, the host has the seed in any game, and the program can only make sure that its own process holds no seat
while it observes and that every player sees in the lobby that the host observes. A player who declares `human`
closes the gate for that game.

A8. Slow and dead agents. An agent process that ends leaves its seat away, as any lost connection; started again
it rejoins (A3). `Host_settings` gets a time limit per turn for seats that are not `human`: 60 seconds unless
changed, 0 is none. It covers all rounds of the turn. When it runs out, the host ends what is left of the turn in
place of the player; move-to orders that an agent gave go on in its next round. A seat that sent no command at all
in three such turns in a row is resigned by the host (R14); one that is only slow plays on. Both are commands in the
recording, marked as the host's. A human seat has no limit; the host's button to resign a player who is away stays.
A host in the observer role offers a protection of 2 turns as the default, so every turn has one round (R4); the
usual 4 gives 12 rounds in turn 1 and 8 in turn 2. To keep to the minute, an agent gets what it needs with the
result of `wait` (A4), gives a whole turn in one `command`, and thinks with a fast model.

A9. Recording. `Game_recording` in `core/` is the header (map, `Game_parameters` with the seed, player names and
kinds, `get_definition_hash()`, `rules_version`: a constant of `game_rules.hpp` that every change of a rule
increases) and the accepted commands in order, each with its player, whether the host issued it, and the events
`execute()` gave. By D3 the header and the commands are the game; the events are in the recording so that a program
without the rules can read what happened (`hextiles_balance.md`), and so that a replay notices rules that differ.
`Host_session` keeps the recording of every game in memory.

A10. Recording file. `Recording_file` in `net/` (it uses the command encoding of `protocol.cpp`) writes JSON
Lines to `state/hextiles/recordings/<date>_<time>_<player names>.jsonl` in the working directory of the host,
readable only by the user: line 1 the header with a format version and the texts of the definition files; then one
line per command, per note (player, text), per end of a turn (a hash of the state made with `Content_hash`, and
for each player the cities and the units by type) and one for the end of the game. Each line is flushed when
written, and a reader drops a last line that is not complete, so a killed host loses nothing before it. The writer
holds an operating system lock on the file; `Recording_file` opens only a file it can lock, so the recording of a
running game, with humans or without, can not be opened by the replay of this or another process. Games with humans
are recorded too; while they run, A7 and the lock keep the recording from the screen. Reading refuses a file whose
format version, `rules_version` or definition hash differs from the program, and names both values; a file of an
older version is not converted.

A11. Replay. `Replay` in `core/` holds a `Game_state` that it moves to any position (a count of commands) of a
recording by executing commands from the nearest keyframe before it. Keyframes are copies of the state made while
it first passes, every 256 commands, at most 256 of them (the spacing doubles when the game is longer). The first
pass also makes the index the timeline draws: for each command its turn, round, player and a mask of its event
types. A command that is refused in a replay, events that differ from the recorded ones or a state hash that
differs end the replay at that position with a message. `make_full_view()` in `core/` makes a `Player_view` with
every hex known and visible and every unit in full; `make_player_view()` makes the view of a chosen player. A
recording that grows is followed: the position of the end moves, nothing else changes.

A12. One mechanism for watching. `Replay_control` in `play/` is what the observer and the replay window both use:
a `Replay`, the position, the view mode (whole map, or player n), playing or paused, a speed (1, 4, 16, 64 commands
per second, or as fast as they come) and whether it follows the end. Live observing is a `Replay_control` on
`get_live_recording()` that follows the end at 4 commands per second unless changed, so a burst of an agent stays
visible; "Live" jumps to the end. Review is the same object on a `Recording_file`. It steps by command, round and
turn in both directions and jumps to the next and the previous battle, capture and elimination by the index.
Playback advances with the time of `Game::update()`; the map and the windows update from its change handler.

A13. Presenter and windows. `Map_presenter`, `Reports_window` and `Selection_window` read a `Map_view_source` (the
view, the selected hex and unit, the neighbor hints, the path, the reports) that `Player_control` and
`Replay_control` both implement; with a `Replay_control` the selection shows a unit and commands nothing. The
`Replay_window` has the timeline (turns as ticks, a band in the color of the player whose round it is, markers for
battles, captures and eliminations; a drag scrubs), the transport buttons, the speed and the view mode. The reports
window lists the events up to the position, made for the chosen view, and a click on one moves the position to it.
Notes of agents (A4) appear there in the whole map mode. The menu gets "Replays", the list of the recordings
directory.

A14. Bot. `Bot` in `play/` chooses the commands of a round from the `Known_state` and the view of its player with
its own `Random`, seeded from its seed and its player, so a game of bots is the same on every run. It plays to a
winner on land: every city produces (a unit that can capture while unowned city terrain is known, otherwise the
type with the most attack per production time that the technology allows); a unit that can capture goes to the
nearest city terrain without own city and captures; other units go to the nearest known enemy and attack it when
next to it after the protection, or toward the nearest unknown hex; an aircraft turns back to an own city while
its fuel still covers the way. It uses no cargo. What more it needs for balance work is in `hextiles_balance.md`.
`Bot_player` is a `Client_session` and a `Bot`: the host window's "Add bot" makes one in the
host's process that joins through the loopback address like any player, and `hextiles_agent --bot <seed>` is one
as a process.

A15. Battle oracle. `core/battle_oracle` predicts an attack (R8): for both sides the probability that the unit is
destroyed, the distribution of the hit points it keeps, and the expected loss in production time. One unit against
one is exact, not sampled: a strike is the difference of two uniform rolls, so its damage has a known distribution,
and six battle rounds carry the joint distribution of the two hit points forward. It takes the values from
`get_strike_values()` and the round count and the rounding of `combat.cpp`, so there is one place that knows the
rule. Its input is the state of the two units (type, hit points, experience) and the two terrains, so it also
answers for damaged and experienced units. Hexes with several units are estimated by running the rule itself on a
small state, with a given number of samples and a given `Random`. The simulated matrix (`hextiles_balance.md` B2) is the independent check of
the oracle. A player does not know everything about an enemy: the caller states what it assumes, and the bot assumes
only what its view tells and the values of a new unit for the rest.

A16. How the bot uses it. An attack is worth the expected production time it destroys minus the one it loses, with a
city and the last unit of a player valued above their production time; the bot compares the attacks a unit can make with
each other and with not attacking, takes the best one above zero, and keeps a badly damaged unit away from enemies
that would win against it. A city builds the type with the best result per production time against the enemy types
the bot has seen, or against all types while it has seen none.

A17. Oracle window, opened from the menu without a game ("Battle Oracle") and as a window during one. The matrix: attackers
as rows, defenders as columns, with the unit images, a cell colored by the chosen measure (chance to destroy, chance
to be destroyed, production time destroyed minus lost, per cost), sorted and filtered by battle type and technology; the
terrain, the experience and the hit points of both sides are chosen above it. A click on a cell opens the pair: both
ways round, the distribution of the hit points each side keeps as bars, the outcome after each battle round, and the
strike values with every modifier that makes them, so that a person sees why. For one type it lists what it beats, what beats it and the best
counters per cost. The matrix is computed when an input changes, not every frame.

A18. Attack odds during play (user, 2026-12-18: "Yes add that"). With an own unit selected, pointing at a visible enemy shows
what an attack from where the unit stands would do: the chance to destroy, the chance to be destroyed, the expected hit points
left on both sides, and a button to the pair in the oracle window. It uses the view of the player only; what the view does
not tell of an enemy is assumed as for the bot (A15) and shown as an assumption, and an enemy stack says that it is an
estimate. The odds are computed when the pointed hex, the selection or the view changes. Every human player has them, and an agent gets the same numbers
from `get_moves` (A4), so nobody has an advantage.

A19. Animation, for a player and for an observer, as `Slide` and `Explo` of `8037.txt` do it. A unit slides from hex to hex, the
short way over the edge of the torus, and an explosion (7 frames of the explosion tiles that `hextiles.png` already has;
`Tile_renderer::m_explosion_shapes`) plays on a unit that takes damage or is destroyed; one that is destroyed stays visible
until its explosion ends. It is made from the events of the view, so it shows nothing that the view does not tell: a move
slides only between hexes the player sees. It is presentation only: no command, no bot and no replay position waits for it. Animations
queue in the order of the events, and a key or click of the player finishes what runs. A replay slides at every speed (user,
2026-12-18: "we want (fast(er)) slides in replays as well"): the faster the commands come, the shorter the slide, down to a
shortest time in which the eye still follows it (about 0.1 s). Below that slides of different units run at the same time, and
moves of one unit that follow each other join into one path; explosions get shorter and overlap in the same way. The same holds when a player gets the moves of
bots in a burst. Only a jump, a drag on the timeline and a step back show the end state at once. The time comes from `Game::update()`. It can be switched off.
The selected unit pulses instead of blinking (user, 2026-12-18: "Add option (default on) to use alpha blend opacity animation
instead"): opacity 1 for 0.7 s, then linear to 1/3 and back to 1 within 0.3 s together (0.15 s each way), a loop of 1 s that starts
at full opacity with each selection. With the option off it blinks as in PowerBattle. A unit that slides has full opacity.
The events stay as they are in this step, since a change of them makes stored recordings unreadable; if a battle needs an
event for each strike, that comes with the new `rules_version` of step 5b.

A20. Sound. The ten effects of PowerBattle are in `res/hextiles/store/*.wav`, and `Unit_type` has `audio_loop` and
`audio_frequency` (`Sfx`, `Frequ`). As in `8037.txt`: the sound of the selected own unit loops while the player can command it
and stops for a battle, and every explosion plays `xpl4`. The numbers of the effects are the `LoadSound` lines (0 deep, 1 march, 2 gnd, 3
air, 5 sea, 7 xpl4, 8 uwd, 10 mechinf, 18 motor0, 19 chop1). The pitch is the Amiga's: period `125 + 20 * Frequ`, 1000 for the
explosion, and the sample rate is 3546895 (PAL) / period, whatever the WAV header says. An observer hears the units that move. The
player has a volume and a mute that are kept. The files move out of `store/` to a place for resources in use. miniaudio
(`src/miniaudio`) is linked to hextiles always; `ERHE_AUDIO_LIBRARY`, default `none`, stays the switch of the editor. A
computer without a sound device and `--headless` play nothing and report no error; tests read what would be played.

A21. Map drawing (user, 2026-12-18: "adjust zoom level smoothly and have tiles join perfectly, with smooth antialiasing instead of
blurry upsampling"; the design below confirmed with "Yes"). The wheel multiplies the zoom by 1.1 or 0.9, and each hex is drawn as a
quad at a fractional position, so texels get different widths and hexes that overlap can disagree by a texel at their edge.
Instead the visible part of the map is drawn at one texel per pixel, at whole positions, into a texture of the size of the window
divided by the zoom plus a margin; a second pass enlarges that texture to the window. Its shader gives each pixel the average of the
texels it covers: for a zoom of 1 and more that is one bilinear sample whose coordinate is moved so that the blend between two texels is
one pixel wide. The blend is in linear light. Zoom and offset stay fractional; the smallest zoom stays 1. Names, odds and markers made of text are drawn
after it at the resolution of the window. A unit that slides (A19) is drawn after it too, with the same filter on
its own tile and with nothing of the neighbor tiles of the tileset in its edge, so that it moves smoothly and not in whole texels.
The hex under the pointer comes from the same numbers as the drawing.

## Steps

Each step is one commit. Targets: `hextiles`, `hextiles_agent`, `hextiles_core_tests`, `hextiles_net_tests`,
`hextiles_play_tests`; the verify script runs from a scratch `--cwd`.

Step 1 (recording and replay in `core/`) is built: `doc/hextiles.md` "Recording and replay".

Step 2 (the bot) is built: `doc/hextiles.md` "Bot". It uses no cargo, and the shipped map is islands: two bots on it never
meet. Until the bot crosses water, a bot game is played on One Land Mass.

Step 2b (oracle and matchups) is built: `doc/hextiles.md` "Battle oracle", "Matchup simulation". For the steps that
follow: a unit in an owned city fights together with the city, so such a hex needs `estimate()`; `predict()` is right
only when nobody else is in the two hexes. A city has no production time, so its worth is set by who asks.

Step 2c (the bot uses the oracle) is built: `doc/hextiles.md` "Bot". It wins 78 of 80 games against the bot without the
oracle.

Step 2d (the oracle window) is built: `doc/hextiles.md` "Battle oracle window". Step 2e opens it with
`Menu_window::show_battle_oracle(duel)`.

Step 2e (attack odds) is built: `doc/hextiles.md` "Attack odds". Step 7 uses `Attack_odds_calculator` for `get_moves`.

Step 3 (protocol 4, the observing host, the gate, notes, `Bot_player`) is built: `doc/hextiles.md` "Connections", "Observing
gate", "Recording and replay", "Bot". For the steps that follow:

- Step 8: the log of the host has the seed of the game, so the launcher keeps agents from its files too (A3).

Step 4 (turn time limit) is built: `doc/hextiles.md` "Turn time limit". Step 8 takes the seconds left for `wait` from
`Client_session::get_turn_seconds_left()`.

Step 5 (the observer UI) is built: `doc/hextiles.md` "Observing a game", "Bots".

Step 6 (recording files, the Replays window, the timeline) is built: `doc/hextiles.md` "Recording files". The program of Windows has
its own file and lock code, which was not compiled yet.

Step 6a (smooth zoom, A21) is built: `doc/hextiles.md` "Drawing the map". It was run on Vulkan only. The user tried it: "Looks ok"
(2026-12-18); whole zooms are sharp, and the softness between 1 and 2 is accepted. Its filter is the one of issue 171
(`texture2DAA()`), which stays open until the work is pushed and the user says so. For step 6b: `Map_window::set_sprites()` draws tiles
at fractional places; it draws each once, while a map smaller than the window shows its hexes more than once.

Step 6b, first commit (A19, animation, the pulse, the inverted drag of the map) is built: `doc/hextiles.md` "Animation".

Step 6b, second commit (A20, sound) is built: `doc/hextiles.md` "Sound". It was run without audible output only; how it sounds needs the
user.

Step 5b, first commit (the rule R15 of `hextiles_mvp.md` with network and tests, every strike in the events) is built: `doc/hextiles.md`
"Connections", "Recording and replay", "Animation". A player fires only at a hex where it sees an enemy (O7).

Step 5b, second commit (firing from the map, odds, oracle, matchups, bot) is built: `doc/hextiles.md` "Playing", "Attack odds", "Battle
oracle", "Bot". For step 7: `check_fire()` and `find_fire_targets()` (`play/unit_orders.hpp`) tell what a unit can fire at.

Step 7 (agent texts and batches) is built: `doc/hextiles.md` "Texts for agents". Step 8 serves `Agent_tools` (`play/agent_tools.hpp`). No
language model has read the texts before step 10; `Agent_samples.DISABLED_write_all_texts` writes them all.

Step 8 (`hextiles_agent`) is built: `doc/hextiles.md` "Agent program". For the review: the check that no result names a unit the player does
not see compares with the views at all positions of the replay together, not at the position of the result.

Step 9 (the launcher, `scripts/hextiles_agents.py`) is built: `doc/hextiles.md` "Running a game of AI agents". It ran with a stand-in for
`claude` only: step 10 checks the isolation in the init message of a real session and the fields of its result.

The review (Fable) of steps 1 - 9 is done and its findings are fixed. Not covered by the review: the bot beyond production, the oracle
window, the map renderer, the timing of animation and sound, code for Windows only. The bot now takes the production progress as kept; that was
compared without ranged attacks only, so step 10 also runs `Bot_comparison.DISABLED_the_new_bot_beats_the_old_one` once (78 of 80 before).

Step 10 (final pass): the hextiles tests and every group of the verify script pass, the new bot wins 76 of 80 games with ranged attacks. The
first game of two LLM agents was played (2026-12-18; `claude-haiku-5-5`, 64 x 36, 10 land cities, 2 each at the start) and ended by the user in
turn 108 without a winner; the isolation holds. Measured: 11 minutes, 3 seconds for a turn of a player, about 360 calls of the model, about
$0.25 for each agent without its output tokens. Seen: 94 refused orders dropped 236 orders behind them; Bob had 40 idle units and seldom
attacked; 62 of 312 `command` calls were only `end_round`; `goto` to unexplored hexes was refused 14 times; the table of the
launcher shows zeros for a session that it stopped; prompts over 100000 tokens cost five times as much per token.

Step 10a (what the first game showed) is built: `doc/hextiles.md` "Texts for agents", "Running a game of AI agents". Rulings behind it (user,
2026-12-18): "Require agents to choose orders for all units"; "Use bigger map for next game"; "It is ok if the game does not end". The map of a
size is the same at every program start; the seed changes cities, starts and battles only.

Step 10b (the second game) was played (2026-12-18, 128 x 72, 40 land and 10 coastal cities, 3 each at the start) and ended by the user in turn 68:
Ann 21 cities and 141 units, Bob 4 and 26. Measured: 10.5 minutes, about 5 seconds for a turn of a player, about $0.08 for each agent
without most of its output tokens. Every unit got its order. Bob did not grow: in turn 24 it gave three of its four cities `produce none` and
skipped them from then on, also after its session was summarized; it found one free city, since a `goto` to an unexplored hex ends at the explored
edge (554 times in the game, for both players) and the agent has to notice and repeat it. All units of both were infantry.

Step 10c (cities of an agent always produce, a `goto` to an unexplored hex keeps its target) is built: `doc/hextiles.md` "Texts for agents".
Ruling behind it (user, 2026-12-18): "Stop the game, fix bob behavior".

Step 10d (the third game) was played (2026-12-18, `claude-sonnet-5-5`, 128 x 72, 40 land and 10 coastal cities, 4 each at the start) and is the
first with a winner: Bob in turn 228, because the budget of Ann's two sessions was used up and the host resigned the seat. Rulings for it (user):
"Also switch to better model" (now the default of the launcher), "Raise to 3" ($3 for each session), "Also start with 4 cities each player".
What it showed:

- Both expanded: 22 and 16 cities in turn 100. Eight cities were lost to attacks, four of them on the same hex, 107,24.
- From turn 130 to 150 on both stood at 240, the limit of units and cities of a player (`max_unit_count`), and the front stood still. No text
  of the tools tells the limit, and a city waits for a place without saying so.
- 118 of 356 units were lost to terrain on the way of a `goto`, as many as a third. All four notes of the agents name it.
- The notes also name: the long lists of `skip` in a late game, since every sentry wakes after 5 rounds; a `goto` that ends because a hex has room
  for one unit of each battle type only; Mech Inf and H. Panzer far stronger than Infantry.
- An agent near its budget ends its session by itself, so the launcher starts it again with a new budget: the limit of a player is
  `--max-budget-usd` times (1 + `--max-restarts`).

Step 10e (the unit limit is told, `goto` of an agent avoids harmful terrain, sentries of an agent sleep until something happens) is built:
`doc/hextiles.md` "Texts for agents". Ruling behind it (user, 2026-12-18, to the three recommendations): "Apply fixes, iterate".

Step 10f (the fourth game) was played (2026-12-19) as the third one, with `--max-restarts 0`. Ann's session used up its budget in turn 106
($2.90). What it showed, up to turn 105 and against the same turns of the third game:

- Terrain destroyed 1 unit instead of 66, and did damage 381 times instead of 725.
- Both were at or near the limit of 240 by turn 100 (217 units and 23 cities, 196 and 14), 30 turns earlier. Knowing the limit did not make them
  attack: most units stood idle, and most cities waited with infantry.
- The agents do not use `sentry`: 3 units of Ann were on sentry, and each player named about 200 units in `skip` in every round. These lists are
  57 and 64 % of all the text that the agents wrote as commands.
- 390 `goto` orders gave up: the target was not reachable in the unexplored (151), an enemy came next to the unit (81), the target was taken by an
  own unit of the same battle type (47), no way (32), a step could destroy the unit (36), an enemy was in the target (19).

Step 10g (a unit that is skipped twice goes on sentry, `goto` with many units, a `goto` to a taken hex ends next to it, what to do at the unit
limit) is built: `doc/hextiles.md` "Texts for agents". Not solved: in a dense block of units those in the middle have no way and are refused, until
the others have left; a command has room for about 170 ids.

Step 10h (the fifth game) was played (2026-12-19) as the fourth one. Ann's session used up its budget in turn 113 ($2.84). What it showed, against
the fourth game:

- The armies are cheap to command: the text of `skip` and `sentry` orders fell from 55000 to 7500 characters for both, and `sentry` is used (194 and 215 units in turn 100).
  The cost of a turn is the same all the same, since most of it is writing the prompt cache.
- No `goto` gave up because an own unit was in its target (48 before). 217 attacks instead of 135, and 98 units lost in combat instead of 56, up to turn 105.
- The front stood still again at the limit, from turn 90 on. The armies are infantry: 180 of 214 units of Ann, 149 of 223 of Bob. Infantry takes 1 to 2 of
  the 33 hit points of a city. A city got `produce Infantry` when it was taken and never another type; no text tells when the technology allows a new one.

Step 10i (news of types that the technology allows, what the units are near the limit, advice on what to make, the prompt cache of 5 minutes) is built:
`doc/hextiles.md` "Texts for agents", "Running a game of AI agents".

Step 10j (the sixth game) was played (2026-12-19) as the fifth one. Bob's session used up its budget in turn 177 ($2.89), 64 turns later than the
first one of the fifth game. What it showed:

- The armies are mixed: in turn 150 Ann had 65 Heavy AA, 11 Buggy, 7 Panzer and 4 H. Panzer, Bob 55 Buggy and 13 AntiTank. Infantry was still 128 and 141
  units. Ranged attacks were used all through the game (none in the fifth), and two city sites changed hands, one of them after turn 140.
- The front stood still from about turn 140: more than 200 units of each player on sentry, and turns of only `end_round`.
- `goto` was refused with `no_way` about 95 times. Bob concluded that there is no way to the enemy by land. The text does not tell whether terrain, unexplored
  hexes or own units are in the way.
- Both reported a city far below 0 hit points (down to -60) that does not fall. The rule is that a city falls when it has no hit points and its last
  defender is gone; the texts do not say it where it is needed.
- Both notes ask for a disband order and for an end of a decided game (a turn limit or a share of the cities).

Step 10k (why a `goto` has no way, waiting for own units that are on their way, cities without hit points) is built: `doc/hextiles.md` "Texts for
agents". Its replay of the sixth game found for the 138 units that were refused with `no_way`: 109 were sent to a hex whose terrain they can not enter, 19 had own units
in the way (15 of them with a running `goto`), 10 needed unexplored hexes. The first cities of both players are connected by land, for light
and heavy ground units, so Bob's conclusion was wrong. The next game shows whether naming the nearest hex is enough, or a `goto` to closed
terrain has to go there by itself.

10l. The seventh game, after the ruling on O8.

## Open decisions

The work goes on with the recommendations until the user rules otherwise.

- O8. A disband order, and an end of a decided game (a turn limit with a tiebreak, or a share of the cities). Both change the rules of the game
  for everyone and `rules_version`. Recommendation: both; agents fill the limit with infantry and can not replace it, and no game has ended by conquest.
- O6. "As they come" on a recording file goes to the end in one frame and animates the last 64 commands only. Recommendation: for a file it
  plays through at about 256 commands per second, since the user wants slides in fast replays too.
- O7. Firing at a hex where nothing is seen. Recommendation, and built: refused, with the same answer for an empty hex and a hidden enemy.
- O1. An MCP endpoint over HTTP as well, for a client that can not start a process: `--mcp-port`, bound to
  127.0.0.1 only, with a bearer token. Recommendation: standard input and output only until such a client exists.
- O3. A second person who only watches, from another computer than the host. It needs the recording sent as it grows
  to a connection that the host accepts as an observer. Recommendation: after this plan; a finished recording is a
  file that can be copied and replayed anywhere with the same definitions.
- O5. A host in the observer role with human players (a host that only serves; the gate is closed). Recommendation:
  allowed, since it costs nothing more.

## After

Live observing over the network (O3), an observer that takes over a seat, agents on other LLM services, spoken or
written commentary of a replay, export of a replay as a video. The balance work: `hextiles_balance.md`.
