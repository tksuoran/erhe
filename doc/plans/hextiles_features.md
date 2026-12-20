# Hextiles: the features of PowerBattle that are left, and movement help for AI players

Status: in progress

Extends [../hextiles.md](../hextiles.md) and the rules R1 - R15 and design D1 - D5 of [hextiles_mvp.md](hextiles_mvp.md). Adds what
PowerBattle 0.8037 has and Hextiles has not, saved games, and orders that let AI players move over land and water
without planning each hex. The games of AI agents ([hextiles_agents.md](hextiles_agents.md), step 10l) go on after it.

## Rulings

- "First complete all features. Ai also needs utilities like path finding" (user, 2026-12-19), in answer to the question whether to add a
  disband order and an optional turn limit and to play the seventh game on the island map. So the game comes after this plan.
- The turn limit is a game parameter that is off by default.
- "Stop before AI route planning and other AI additions. Document those as future work. Then I test the game against bot myself." (user, 2026-12-19)
- "I test after 1-5 is implemented" (user, 2026-12-19): the hold is lifted for F6, B1, B2, F8 and F9, in this order. F7 and the game of AI agents stay held.
- "We can defer AI/llm support from the features to later time, for now only C++ bots are needed" (user, 2026-12-19): the steps build what the bot needs. What only
  LLM agents use (tools, orders, texts) is future work; what is built for them stays and keeps working.
- Showing health bars for all units, also of enemies, is a rule that is set when a new game starts and is stored with the game (user, 2026-12-19). The distance from the
  active unit to the hex under the pointer is always shown.
- "City should only allow production of units that can move out of the city - to prevent production of sea units in land city, for example" (user, 2026-12-19): R6 of `hextiles_mvp.md`
  has it, for people, bots and agents. Being carried out does not count.
- Games over the Internet: encryption and access control first, then the port that Hextiles opens in the router (user, 2026-12-20: "Proceed"). A port is never opened for a
  game without a key.

## Harness

`doc/agents/orchestration_harness.md`; the rules for coders and briefs of the "Harness" section of `hextiles_agents.md` apply. One coder at a
time, a fresh `opus` agent for each step. The orchestrator reads each diff, runs the four hextiles test programs and the verify groups that
the step names, commits with explicit paths, reduces the step here to a line. One review by Fable at medium effort in F10, before the final pass.

After B1 the rest runs in lanes (user, 2026-12-19: "When 2 lands, coordinate remaining steps in parallel, to the extent it is possible"), by "Parallel coders" of the
harness document:

| Lane | Where | Steps | Files |
| --- | --- | --- | --- |
| 1 | main checkout | B2 | `bot_building.*` (new), few lines in `bot.*`, `production_planner.*` |
| 2 | worktree `../erhe-hextiles-transport` | F8, then F9 | `transport_planner.*` (new), `bot_transport.*` (new), few lines in `bot.*`, `production_planner.*` |
| 3 | reads only | the review of F10, for F1 - F6 and B1 | none; its fixes are one unit after lanes 1 and 2 |

F9 waits for F8, since it calls its planner. Each of B2 and F9 has its own settings and is measured against the bot of B1. The orchestrator integrates B2 first, then
F8 and F9, and measures the bot with everything once more: 80 games on land, 20 seeds on the island map. Comparisons of the lanes count games, not time, so they can
overlap; each lane uses at most 8 processes. Times per command are measured at the end, with nothing else running.

## Rules

R16. Low mode (`Level` of `8037.txt`): diving and hiding. A unit whose type has the `has_stealth_mode` flag, that is not carried, can change
between normal and low mode in its own round, for no move points, on terrain whose `move_type_level_mask` has its movement type. In low mode
the second value of `move_points`, `vision_range`, `visible_from_range` and `range` counts; its attack is multiplied by `stealth_attack / 10` and its
defense by `stealth_defense / 10`, after the factors of R8 and R15 in the order of `BValueCalc`. Going low cuts the move points that are left to the
second value; coming up gives none back. A unit that enters terrain where it can not be low, is loaded or captures a city is in normal mode again.

R17. Building. A unit builds in its own hex, when not carried, by the flag of its type and of the terrain:

| What | Unit flag | Terrain flag | Rounds |
| --- | --- | --- | --- |
| plain | `can_build_plain` | `can_place_plain` | 0 |
| road | `can_build_road` | `can_place_plain` (the original has one range for both; no terrain has `can_place_road`) | 0 |
| field | `can_build_field` | `can_place_field` | 1; 3 on terrain without `can_place_fortress` |
| fortress | `can_build_fortress` | `can_place_fortress` | 2 |
| bridge | `can_build_bridge` | `can_place_bridge`, and a neighbor hex with `connects_to_bridge`, which gives its direction | 3 |

0 rounds is at once; otherwise each start of an own round counts one down, and the last one changes the terrain. Building costs no move points.
Moving, attacking, firing, being loaded, capturing and another build order end it; the terrain is checked again when it is done. Terrain
that has shapes (roads) is fitted to its neighbors. Building what is already there is refused.

R18. Disband (`Suicide Kill`): a player removes an own unit in its own round, with its cargo. A city can not be disbanded. R13 applies.

R19. Turn limit: a game parameter, 0 for none. When the last player has ended that turn, the living player with the most cities wins; with
equal cities the one with the most units. While both are equal the game goes on and is looked at again after each turn.

R20. Messages: a player writes to one player or to all, at most 200 characters, at any time. It is no part of the state; the host
passes it on and keeps it with the recording.

R21. Terrain damage (`_RangedAttack`): a ranged attack may be aimed at any explored hex in range without a visible enemy and without units of the own side. It costs a shot and
ammunition as in R15 and is refused under protection. Units that the player does not see are struck by R15. A hex without any unit is damaged
when `strength` is not 0 and a roll of 0 to below `attack[ground] * (experience + 10) / 10` reaches it: it becomes `damaged_version`, with its shape fitted as in R17.

R22. Health of enemies: a game parameter, hidden by default. When it is shown, the view of a player has the current hit points of each enemy unit that it sees; nothing else of an enemy is told.

## Design

F-D1. Recordings made before this plan still replay: the new commands and parameters are additions, so `rules_version` stays 2 and means "an
older recording gives another game". New state (mode, build order, turn limit) changes the state hash only when it is not at its default, a missing
field in a file has its default, and the definition files stay as they are. Each step replays the recordings of `state/hextiles/recordings/`,
read only, to the end with their hashes. `protocol_version` goes up with each change of the messages.

F-D2. A step that adds a command carries it through: `core/` (command, results, events, view, hash, tests), `net/` (protocol, recording file),
`play/` (`Player_control`, reports, texts, advice and orders of agents), `game/` (Selection window, key, drawing, reports, replay), the script
format and one check in `scripts/hextiles_verify.py`. What an enemy does not see it is not told: a hidden unit is in no event, view, text or sound.

F-D3. The limit of `get_rules` is 14000 bytes from this plan on.

F-D4. The help for AI players is orders of `Unit_orders` and queries in `play/`, which use only what the player knows. Rules and host know
nothing of it. Agents get it as `command` strings, the bot calls it directly, and people get it where a key makes sense.

F-D5. A saved game is a recording: `state/hextiles/recordings/` has every game up to its last command, so continuing one is a replay to its
end and a lobby for its seats. The continued game writes a new file that starts with the commands of the old one; the old file does not change.

## Steps

Step F1 (disband and low mode) is built: `doc/hextiles.md` "Playing", "Texts for agents". An enemy that sees a low unit sees its mode too. A shot that destroys a
hidden unit gives experience, so the shooter can guess that something was there; R15 leaves it so.

Step F2 (building) is built: `doc/hextiles.md` "Playing", "Texts for agents".

Steps F2b (terrain damage) and F3 (turn limit, `Game_parameters::max_turn_count`) are built: `doc/hextiles.md` "Playing", "Texts for agents", "Running a game of AI
agents". The seconds of a turn are `--turn-seconds` of `scripts/hextiles_host.py` since then, and `--turn-limit` is the number of turns.

Steps F4 (messages) and F5 (continue a game) are built: `doc/hextiles.md` "Connections", "Reviewing a game", "Texts for agents", "Running a game of AI agents".

The bot and the other features (asked by the user, 2026-12-19: "Can we improve bots so they can use all game features?"). The way queries of F6 are one class in
`play/` that the bot calls directly and agents get as text ("The path finding previously planned for AI would be useful for bots", user, 2026-12-19). The bot takes its targets, and where to build, by rounds and danger of the way instead of by distance. Each
is kept only when the new bot wins more than half of 80 games against the bot before it, with sides and seeds swapped, or, where the feature is rare, when it is
not weaker and a test shows the use.

Step F6 (`Route_planner`, `Carrier_ways`; the bot goes by them) is built: `doc/hextiles.md` "Ways", "Bot". The bot loses no unit to terrain any more (31 in 80 games before), and wins 42
of 80 games against the bot before it, 165 of 320 on other seeds: not stronger beyond chance. Nothing calls `Carrier_ways` before F8.

Step B1 (hide and dive, disband, shell bridges) is built: `doc/hextiles.md` "Bot"; `make_plain_settings()` is the bot without it. Against that bot: 84 of 160 on the two usual maps, which is chance;
65 of 80 at the unit limit, by disbanding; 114 of 160 with submarines, by diving. On One Land Mass 64 x 36 it is even (62 to 57), and 41 of 160 games had no winner after 200 turns.
Open: the bot almost never builds submarines, and it takes an enemy city that is out of sight for a free one and walks to it.

Step B2 (dig in, roads, bridges) is built: `doc/hextiles.md` "Bot"; `make_settings_without_building()` is the bot without it. It is not stronger: 265 of 560 games over five maps, 109 of 240 on
the continent, each setting alone within chance. It stays on, against the rule above, since the user wants a bot that uses all features and none of it is weaker beyond chance.
Open: most fortresses of the bot are left before they are done, and its engineers seldom reach a bridge at the front.

Messages stay unused by the bot.

Step F8 (`Transport_planner`, `Transport`) is built: `doc/hextiles.md` "Transport". By the definitions no tank fits into a helicopter (size 6, space 5).

Step F9 (the bot crosses water) is built: `doc/hextiles.md` "Bot"; `make_settings_without_crossing()` is the bot that stays on its land. It wins 75 of 80 island games against that bot and is even with it on land.
Its check is not met: on the shipped island map 5 of 20 games of the bot against itself have a winner within 300 turns, on generated maps of 6 islands 17 of 20. Next causes: on a shared
island a hundred units stand for many turns before a few cities with 20 to 50 defenders, since single attacks do not pay and the production has no measure for such stacks; and a ship without fuel for the way
back does not go. The longest command takes 71 ms in Debug, 7 of 83883 more than 50 ms.

The bot with everything (B1, B2, F9 merged) against `make_plain_settings()`, 2026-12-19: 18 to 19 on the small map (3 without a winner) and 15 to 25 on the continent. With the 109 of 240 of B2 that is 124 of 280
on the continent, which looked weaker; 600 new games there do not
confirm it: with everything 103 of 200, with building alone 104 of 200, with crossing alone 97 of 200. So it is as strong on land as before, and nothing is switched off. On the shipped island map 7 of 20 games of the bot against itself have a winner within 300 turns.

Steps F11 (a game keeps its definitions, Menu > Continue Game) and F12 (the map centers on the next unit and points to the selected one; move marks, health bars, fuel range) are built: `doc/hextiles.md`
"Definitions", "Reviewing a game", "Drawing the map". The definition hash does not cover all fields of the terrain groups and the replacement rules, so a client that joins is not told of a difference only there.

Step F13 (Show Enemy Health, rule R22; the distance to the hex under the pointer) is built: `doc/hextiles.md` "Playing", "Attack odds".

Step F14 (a city produces only types that can move out of it, `Production_rule`) is built: `doc/hextiles.md` "Playing". Games recorded before it keep the old rule.

Step F15 (the map shows the product of a city in half size with a completion bar, and the names of the cities; user, 2026-12-19) is built: `doc/hextiles.md` "Playing", "Drawing the map".

Step F16 (View > Use SVG Icons; user, 2026-12-19) is built: `doc/hextiles.md` "Playing", "Drawing the map".

Step F17 (playing and scrubbing through what the others did, at a chosen speed, when the own turn starts; user, 2026-12-19: "the current playback speed is too fast and user can miss
events") is built: `doc/hextiles.md` "The turn recap".

Open after F13 - F16, for the user:
- A city with only water around it makes no land units, also not for a transport to fetch: rule R6 goes by the neighbor hexes alone.
- The bot was not measured again with R6; it makes ships only in ports anyway.
- With Use SVG Icons the cities, the hexes with several units and the lists in the windows keep the images of the tileset. There is no vector image for the first two.

F18 (game key). A host can require a key, and the connection is then encrypted. F19 comes after it.
- `erhe::net`: `listen()` and `connect()` with a shared key make a TLS 1.3 connection from an external pre-shared key with an ephemeral key exchange (`psk_dhe_ke`), without
  certificates. Both ends prove that they have the key. There is no fallback: a server with a certificate, without the key or in plain text is refused, and so is such a client.
  The number of connections that have not finished the handshake is limited, so that strangers can not use up the host.
- The key is 128 random bits, made by the program for each lobby and never chosen by a person: who records a handshake can try short passwords at leisure.
- Host Game: "Require Invitation", off by default, stored with the other settings. The lobby then has Copy Invitation: one line of text with address, port and key. Join Game takes
  it in one field and fills the others. Coming back to a game uses the stored key.
- The key is a secret like the token of a seat: in no log, no recording and no message, and in files only where and how the token is.
- Checks: `erhe_net_tests` (right key, wrong key, plain against key in both directions, a certificate server against a key client, handshake limit), the session tests with a key, one verify group.

F19 (open to the Internet). Host Game: "Open to Internet", off by default, which turns "Require Invitation" on and keeps it on.
- `erhe::net` asks the router for the port by UPnP IGD (`miniupnpc`) and NAT-PMP (`libnatpmp`), both from vcpkg. The calls block for seconds, so they run on a thread of their own with a mutex.
- The mapping has a lease of an hour that is renewed at half of it, and is removed when the lobby or the game ends; after a crash it runs out.
- The lobby shows what happens: asking, open with the public address (which goes into the invitation), or why not: no router answered, refused, port taken, or the router has no public address itself
  (private and 100.64.0.0/10 addresses). The game works in the local network in each case.
- Checks: tests against a small fake router on loopback; the user's router, and a connection from outside, by the user.

Open for F18 and F19: LLM agents (`hextiles_agent`) join games without a key only; IPv6.

F10. Review by Fable (medium effort) of the steps that are built, its fixes by one coder, then the final pass: the four test programs, the whole
`scripts/hextiles_verify.py`, `ctest`, `check_doc_links.py`. The review runs in lane 3 and its fixes come before the user's own test games against the bot; the final pass comes after them.

F10a (fixes of the review by Fable, 2026-12-19, F1 - F6 and B1) is built; `Route_planner::find_path_to_city()` is fixed in lane 2. Its finding that the bot hides one turn early at the end of
the protection was wrong: an enemy who plays before it in the next turn can attack then.

Left as it is: shots that never break a bridge hint at a hidden unit there (R21 as written).

## Open decisions

- In a continued game a name alone gives the seat, also to an opponent who uses the name of a player who has not come back, and with it that player's view and units.
  Recommendation: the host confirms each person or agent who takes a seat of a continued game; bots of the own computer need no confirmation. Until then: continue games
  with people you trust.

- F7 `road u7 34,12`, a move-to that builds a road on its way: the recording of the user's first test game has over 100 single road orders, so it was offered to take it off hold (key for people first). No
  answer yet. Recommendation: build it.
- The balance proposal of [hextiles_balance.md](hextiles_balance.md) "First proposal": no answer yet. It reaches new games only. Recommendation: approve it, then measure with more games.

## Future work

Held by the user (2026-12-19) until the user says so.

F7. Standing orders. `explore u5`: goes to the unexplored hexes that are cheapest to reach, avoids terrain damage, ends when none is left
in reach, wakes as other orders do. `road u7 34,12`: a `goto` that builds a road in each hex it passes where it can. People have both, with a key each.

For LLM agents, on the classes of F6 and F8: `get_route {unit or type, from, to}` with what F6 and F8 tell;
`transport u7 u9 to 34,12 with u20`, where `with` can be left out, with what it waits for and one reason when it can not go on.

The seventh game of AI agents, on the island map with a turn limit (`hextiles_agents.md` 10l).
