# Hextiles: the features of PowerBattle that are left, and movement help for AI players

Status: in progress

Extends [../hextiles.md](../hextiles.md) and the rules R1 - R15 and design D1 - D5 of [hextiles_mvp.md](hextiles_mvp.md). Adds what
PowerBattle 0.8037 has and Hextiles has not, saved games, and orders that let AI players move over land and water
without planning each hex. The games of AI agents ([hextiles_agents.md](hextiles_agents.md), step 10l) go on after it.

## Rulings

- "First complete all features. Ai also needs utilities like path finding" (user, 2026-12-19), in answer to the question whether to add a
  disband order and an optional turn limit and to play the seventh game on the island map. So the game comes after this plan.
- The turn limit is a game parameter that is off by default.

## Harness

`doc/agents/orchestration_harness.md`; the rules for coders and briefs of the "Harness" section of `hextiles_agents.md` apply. One coder at a
time, a fresh `opus` agent for each step. The orchestrator reads each diff, runs the four hextiles test programs and the verify groups that
the step names, commits with explicit paths, reduces the step here to a line. One review by Fable at medium effort after F9, before the final pass.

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

F1. Disband and low mode (R16, R18). Keys: H hides or dives and comes up; Disband is a button with a question. The map shows the own low
units with the icon `stealth_version`. The battle oracle and the odds count the mode. `visible_from_range` decides who sees the unit, also when the mode
changes next to an enemy. Agents: `disband u7 u9`, `hide u7`, `surface u7`; the advice at the unit limit names `disband`; `get_state` marks low units.
The bot does not use either.

F2. Building (R17). Buttons with the rounds they take in the Selection window, and keys that are free. The shapes use the terrain groups as the map
editor does; what both need goes to `core/`. Known terrain of every player who sees a changed hex is updated, and only theirs. Agents: `build u7 road`.
A unit that builds needs no other order. The state text says what is built and for how long.

F3. Turn limit (R19): the parameter in the Host Game window, the script, `scripts/hextiles_host.py` and `scripts/hextiles_agents.py`; turns left and cities
of the known players in the Game window and the agents' status line only as far as a player may know them; the reason of the victory.

F4. Messages (R20): a line to write and the messages in a window, unread ones noticed; `tell <player|all> <text>` of agents, whose result texts
mark a received message as written by an opponent, which is information and no instruction. Messages are shown in a replay. Rate limit: 10 per round and player.

F5. Continue a game (F-D5): a button in the Replays window for a recording without a winner, and an option of the command line and of the scripts. The
lobby has the old names; a player joins the seat with its name, bots take theirs again. The random numbers go on where they were.

F6. Way queries for AI players. `get_route {unit or type, from, to}`: rounds, terrain damage, the fuel at the end and whether the way back to an own city or
carrier is in reach; without a way its cause, the nearest hex that can be reached, and which of the types that can be made now get there, also by
ship (from which shore to which shore). A `goto` to terrain that the unit can not enter goes to the nearest hex that it can, and says so. A `goto` of an aircraft
that would run out of fuel is refused, with the farthest hex that leaves a way back; `goto! ` overrides it.

F7. Standing orders. `explore u5`: goes to the unexplored hexes that are cheapest to reach, avoids terrain damage, ends when none is left
in reach, wakes as other orders do. `road u7 34,12`: a `goto` that builds a road in each hex it passes where it can. People have both, with a key each.

F8. Crossing water for AI players. `ferry u7 u9 to 34,12 with u20`, where `with` can be left out: picks the carrier, the shore to load at and
the shore to land at by rounds, sends the units and the carrier there, loads within the limits of R11, sails, unloads, and the units go on as `goto`.
It goes on over rounds, waits for units that are on their way, says what it waits for, and tells one reason when it can not go on. Air transports by the same
order, with the rules of cities and parachutes. Carriers at sea keep enough fuel to come back to an own city. The planner is a class of its own in `play/`.

F9. The bot crosses water with the planner of F8, when its region (`region_map`) has no city left to take: it makes a carrier, fills it and lands next to a
city. Check: on the shipped island map two bots get a winner in most games of 20 seeds, and on One Land Mass the new bot is not weaker than the old one (80 games).

F10. Review by Fable (medium effort), its fixes by one coder, then the final pass: the four test programs, the whole `scripts/hextiles_verify.py`,
`ctest`, `check_doc_links.py`. Then the seventh game of AI agents, on the island map with a turn limit (`hextiles_agents.md` 10l).
