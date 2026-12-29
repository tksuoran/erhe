# Power Deluxe: learning from recorded games how to improve rules and definitions

Status: proposed

Extends [../power_deluxe.md](../power_deluxe.md) and builds on the recordings, the bot and the agents of
[power_deluxe_agents.md](power_deluxe_agents.md) (its labels A1 - A14); the rules R1 - R15 are in
[power_deluxe_mvp.md](power_deluxe_mvp.md). Its steps start after step 6 of that plan; the steps that use LLM games start
after its step 10.

## Rulings

- The goal (user, 2026-12-18): "we also want to learn for games that AI agents play how to improve game rule /
  unit / terrain definitions to make game interesting - ideally we find some sort of rock-paper-scissors like
  balanced interesting game."
- The user approves every change of the shipped rules and definitions (`res/power_deluxe/`, the constants of the
  rules). A session proposes; it changes variants only (B5).
- The rules and definitions of PowerBattle 0.8037 are the baseline (MVP rulings: combat as in 0.8037, "balance is
  tuned later with simulations"). The first approved change ("Shipped
  proposal" below) keeps the original unit types as `src/power_deluxe/core/test/unit_types_powerbattle_8037.json`, which
  the tests of the rules use (`doc/power_deluxe.md` "Unit types of the tests"); it becomes the variant `powerbattle_8037`
  when variants exist (B5).
- The QuickManual of PowerBattle no longer binds (user, 2026-12-21): "QuickManual can now be disregarded - we'll write new manual eventually." Rules and unit
  types may leave what PowerBattle 0.8037 does; `doc/power_deluxe.md` and the rules R1 - R27 of the plans say what holds. The tests of the rules keep the original unit
  types (`unit_types_powerbattle_8037.json`).
- The city package (user, 2026-12-21): "prepare balanced combination of C1, C4, C2, C7, C9. The benefit of Settler is that it can build roads - remove Settler, merge it
  to engineer, so engineer can build everything settler and engineer could build, and also apply the engineer changes. Make proposed parachute changes. Make fields
  around cities improve production. Make helichop able to load/unload units outside cities." It is built: "City package" below.
- The bot (user, 2026-12-18): "Lets start simple and improve as we go". The baseline is made with the bot of A14; the
  policies of B6 follow when its report shows what the bot can not answer.

## Harness

`doc/agents/orchestration_harness.md`; the orchestrator and the briefs as in `power_deluxe_agents.md` "Harness". One
coder at a time; the model of each step is in "Steps". One review by Fable at medium effort, of the first baseline
report (step 4): it reads the report, the analysis script and a sample of recordings, and checks that each
conclusion follows from its source and sample size (B2 - B4). Generated recordings and reports live under
`logs/power_deluxe_balance/` and are not committed.

## Design

B1. Targets. "Interesting" and "rock-paper-scissors like" mean these measures; the numbers are proposals (O1).

| Measure | Computed from | Target |
| --- | --- | --- |
| T1 Counters | The matchup matrix (B2): for attacker type a and defender type b, the production time destroyed per production time lost | No type beats every other type of its battle type per cost, none loses to all; among the types of each technology band a cycle of three or more exists (a beats b beats c beats a); every type is the best answer per cost to at least one other type |
| T2 Use | Production events of the recordings | Every type that can be produced is built by a winner in at least 5 % of the games where the technology allows it; the build mix of winners has at least 4 types with 10 % or more of the production time |
| T3 Lead changes | The turn lines of the recordings: strength of a player = production time of its units plus that of its cities' sizes | The median game has 2 or more changes of the leader after the protection ends; the leader at one third of the game wins less than 75 % of the games |
| T4 Length | End lines | 90 % of the games have a winner before the turn limit; the middle half of the games lasts between half and twice the median |
| T5 Fairness | Winner by seat and by start city | With equal players each seat wins 1 / n of the games within the 95 % interval of the sample |
| T6 Terrain | Attack events with the terrain of both hexes | The share of defenders that survive rises with `defence_bonus`; no terrain type that units can enter holds less than 1 % of the fights and the moves |

B2. Without playing. `power_deluxe_sim --matchups` fights every pair of unit types with the code of the rules itself
(`execute()` on a state of two units, 2000 fights per cell and side, on each class of terrain: open, defensive,
city), so the matrix follows any rule change by itself. It settles T1 for single fights, and what terrain and the
city modifiers do. It says nothing of speed, fuel, vision, cargo, the technology a type needs, or stacks of mixed
types; a conclusion about those needs B3 or B4.

B3. Mass games of the bot. `power_deluxe_sim --games <n>` plays bots on a `Game_state` without a network and writes a
recording per game (A10); a turn limit ends a game without a winner. It settles T3 - T5 and the part of T6 that
movement shows: 400 games give a 95 % interval of about 5 points on a rate near one half, so a comparison of two
variants uses 1000 games each on the same seeds, and a difference inside the interval is no finding. A weak bot
misleads in known ways: its T2 shows its own production rule and not the worth of a type; it uses no cargo, so sea
maps and transports are outside of what it can show; it fights without a plan, so a type that needs support looks
worse than it is. A finding counts when it holds on at least three maps, with the seats
exchanged and for every bot policy there is (B6); with the single bot of A14 it is provisional.

B4. LLM games. They are few and cost tokens: at most 10 per question until `power_deluxe_agents.md` step 10 has
measured the cost. They show what the others can not: whether the rules text is understood, which plans a
reasoning player finds (transports, combined types, fuel), which types it never considers and why, by its notes
(A4 `note`) and its comment after the game. From fewer than 30 games no rate is quoted; a finding is an observation
with the recording and the position it was seen at, and it becomes a proposal only when B2 or B3 supports it or
the user decides so.

B5. Variants as data. `Rule_parameters` in `core/` holds what the rules now have as constants (the battle rounds,
the lower bound of a roll, the hit points of a captured city, the stack limit of a city, the experience limit, the
production speed of the city sizes, the repair and defense gains of R5) and is read from `rules_v1.json` beside
the other definition files; `get_definition_hash()` includes it. A variant is one file
`res/power_deluxe/variants/<name>.json`: the reason for it, and the values it changes by type name and field, applied
over the shipped definitions when `Tiles` loads. `power_deluxe`, `power_deluxe_agent` and `power_deluxe_sim` take `--variant
<name>`; players join only with the same hash, and a recording opens only with the variant it was made with, whose
name its header holds. The shipped files change only by an approved proposal.

B6. Bot policies. The bot of A14 gets a policy: weights for what a city produces by battle type and cost, how
strong a unit must be by the matchup matrix before it attacks, how many units defend cities. Three policies are
named (`rush`, `expand`, `mixed`), and a game of the sim names the policy of each seat. It stays without cargo and
without plans over several units.

B7. The analysis. `scripts/power_deluxe_balance.py report <dir>` reads the recordings of a directory, which hold
everything it needs without the rules (the definitions, the events of each command, the turn lines, the notes),
and writes the measures of B1 with their sample sizes and intervals, the types nobody builds, and the notes
grouped by unit type. `compare <baseline dir> <variant dir>` states for each measure whether the variant differs
beyond the interval.

B8. The loop. A baseline report of the shipped definitions comes first. Then, one change at a time: a finding
with its source (B2, B3 or B4) and sample; a variant with its reason; the matchup matrix and the mass games of the
variant on the seeds of the baseline; a comparison; a second run on seeds and a map that the proposal was not made
with; the proposal to the user with the comparison. An approved variant is merged into the shipped files, and the
baseline report is made again.

## Observations

From the first bot games (2026-12-18), to be confirmed by B2 and B3 before a proposal is made of them:

- A city with a full stack can not be taken by ground units. Units of one battle type do not stack outside a city (R7), so
  attackers come one by one against up to 13 defenders that all strike back, and a city stands while any defender
  does (R9). Bots that built ground units only were in a stalemate; bombers ended it.
- Production by attack per production time gives armies of one type (AntiTank, later bombers).
- The shipped map is islands, so a player without transports, ships or aircraft meets nobody.

From the matchup matrix (`power_deluxe_sim --matchups`, 2026-12-18; single fights of new units, per production time). Close attacks:

- The cycle exists: Infantry beats AntiTank beats Panzer beats Infantry, from technology 22. Mech Inf, available from
  the start and cheap (9), beats all three and breaks it.
- No ground type beats a combat aircraft next to it.
- Large ships (Cruiser, then BattleShip, then Carrier) beat everything they can reach; without ships AtFighter beats all.
- Forest lowers the chance to destroy Infantry from 40 to 24 %.

Ranged attacks, by the production time that the shots of one round destroy, as a share of what the shooter costs. The shooter loses
nothing, and how long it can fire before it is attacked is not in these numbers:

- The AA guns are the best shooters against everything on land and in the air, also against what they are not made for. Light AA
  (technology 40, time 8, range 7) destroys 74 % of its cost in Infantry and 65 % in AntiTank in each round. Heavy AA (time 14, range 9)
  destroys Infantry, AntiTank and Mech Inf for certain or nearly so in one round, and 38 to 59 % of its cost in Panzer, H. Panzer and Buggy.
- They are also the answer of the ground to aircraft that close attacks lack: 20 to 57 % for Heavy AA, 15 to 52 % for Light AA.
- Artillery is nobody's best shooter: 20 % against Infantry and 25 % against Panzer, for 17, less than Heavy AA on every target but ships. Its
  ranged modifier of 3 does not make up for its attack of 4; Heavy AA has 8 and a modifier of 2.
- Coast Gun is the best against everything at sea (38 to 129 %), more than any ship.
- The shots of Panzer, H. Panzer, Buggy and AtFighter add a little to their close attacks. Those of the Submarine do nothing to most types.
- A full city loses at most 10 of 33 hit points to a round of one shooter (Heavy AA).
- 10 of 27 types are neither the best counter nor the best shooter against any type: Settler, Parachute, Engineers, Fighter, AtBomber, Air
  Transport, Transport, Submarine, Artillery, Heavy Gun. Some have another use (capture, cargo).

From games of the bot that fires against the same bot that does not (2026-12-18; 40 games on each of two land maps):

- It wins 31 of 40 on the larger map and 20 of 40 on the small one, where few units with a range are built before the game is decided.
- On the larger map it builds Light AA (59 against 0) and more Heavy AA (150 against 87). Artillery and the guns are still never built.

From games of the bot with the oracle (2026-12-18; 80 games against the simple bot on two land maps, 20 against itself):

- No game ended in a stalemate, so a stacked city falls to attacks that are massed and to aircraft.
- Mech Inf and AntiTank carry the ground war, AtBomber and AtFighter the late game. Panzer was not built in any of the games, and
  Settler, Parachute, Light AA and the guns never.
- The second player won most games of the bot against itself (8 of 10 on the small map, 4 of 10 on the continent): too few to tell.

## First proposal

Made on 2026-12-19 at the user's request ("Evaluate the battle oracle data. Suggest balancing improvements."), for the user to approve; nothing of it is shipped. Sources: the matchup matrix, and 20
games of the bot on the continent with each set of values on the same seeds. 20 games are provisional (B3).

What is wrong, by the matrix of the shipped values:

- Carrier beats all 26 others, also BattleShip, and BattleShip all but Carrier. Cruiser beats everything that the start technology (33) gives, and is there from the first turn.
- Mech Inf, there from the start for 9, beats Infantry, AntiTank and Panzer, so it breaks their cycle. Panzer can not hurt it: its modifier against light ground halves its attack.
- Heavy AA is the best gun against the ground too, since its modifier against light ground is 20. One of them destroys every Infantry, AntiTank and Mech Inf in a packed city in a single round (97 to 100 % for
  each unit, since a shot strikes everyone in the hex). Artillery does it with 4 % for Infantry and 0 % for the others.
- Submarine has no use: dived it takes 14 to 16 % of its own cost from a Carrier or BattleShip in a round, and up it takes 2 %.
- AtFighter beats every type that is no large ship. Bombers do not stop large ships.

| Type | Change |
| --- | --- |
| Mech Inf | time 9 to 11, attack on ground 8 to 7, defense against ground 8 to 6 |
| AntiTank | time 7 to 9 |
| Panzer, H. Panzer | time 16 to 13, 18 to 15 |
| Light AA, Heavy AA | light ground modifier 20 to 10; attack on air 4 to 5, 5 to 6; Heavy AA attack on ground 8 to 4 |
| Artillery, Heavy Gun | attack on ground 4 to 6, 5 to 7; Artillery time 17 to 15 |
| Submarine | attack on sea 4 to 6, time 27 to 20 |
| Carrier | attack on ground 12 to 6, on sea 24 to 8 |
| Cruiser, BattleShip | technology 30 to 42, 40 to 52 |
| Bomber, AtBomber | attack on sea 7 to 11, 9 to 18 |
| AtFighter | attack on ground 8 to 5, on sea 8 to 5 |

What it gives in the matrix: no type beats all others in any technology band; Infantry, AntiTank, Panzer and Mech Inf are in one web of cycles; Carrier is beaten by 7 types; Cruiser by AtBomber; a dived Submarine
takes 41 to 46 % of its cost from a Carrier or BattleShip in a round and 8 % from a Destroyer; Artillery destroys Infantry in a packed city with 49 % each and is the best gun against Panzer. Left: no type beats
BattleShip in a close attack (Submarine and Coast Gun wear it down), and Cruiser still beats all others from technology 42 to 48.

In the games of the bot, share of the production time (shipped, proposed; the proposed run also had Buggy at 18 instead of 20, which is left out of the table because Buggy then beats every ground type):
AntiTank 29, 26 %; AtBomber 19, 23 %; AtFighter 18, 8 %; Mech Inf 15, 14 %; Heavy AA 5, 7 %; H. Panzer 0, 5 %; Buggy 0, 4 %. Raising the attack of AntiTank to 12 instead made it
36 %, so that is not proposed. The bot still builds no Artillery and no Submarine. The first seat won about 27 of 40 and 26 of 40, to be looked at with more games.

Recordings and stopped games keep the definitions that they were made with (`doc/power_deluxe.md` "Definitions"), so a change reaches new games only.

## Shipped proposal

Approved by the user on 2026-12-21 ("Run bot games with updates"), made at the user's request of 2026-12-20: an agent (Fable)
first estimated every matchup and the production times without seeing the definitions, then saw them and proposed values
that make the battles that players expect to matter do so. Its finding: damage falls steeply when A is below D, so a
light ground modifier of 5 that drops A just under D switches a fight off. Cruiser attack[ground] 13 x 5/10 = 6.5 against
Mech Inf defense[sea] 8 did 21 % of Mech Inf in a close attack and 7 % in a round of fire; with 7/10 it is 56 % and 19 %.

What changed, by type (63 values of `res/power_deluxe/unit_types_v2.json`):

- Light ground modifier 5 to 7 for Destroyer, Cruiser, BattleShip, H. Panzer, Buggy, Artillery, Fighter; 8 for Panzer; 6 for Bomber and Heavy Gun; HeliChop 9 to 7; AntiTank 2 to 5.
- AA shoots aircraft, not ground: Light AA, Heavy AA light ground modifier 20 to 10, ranged modifier 20 to 15, attack[air] 4 / 5 to 7 / 9, defense[air] 4 / 6 to 7 / 9,
  Heavy AA attack[ground] 8 to 4, Light AA technology 40 to 38.
- Aircraft against ships: Bomber attack[sea] 7 to 12 and defense[sea] 5 to 8, AtBomber attack[sea] 9 to 14; ship attack[air] lowered (Destroyer 6, Cruiser 7, BattleShip 8).
- Submarine attack[sea] 4 to 6, defense[sea] 4 to 8, time 27 to 20; attack[underwater] lowered for the guns, T.Boat, Cruiser, BattleShip, Carrier; Destroyer 25 to 20; Cruiser defense[underwater] 20 to 16.
- Carrier alone: attack[ground] 12 to 6, attack[sea] 24 to 10, defense[sea] 24 to 18. Destroyer attack[ground] 6 to 8, defense[sea] 10 to 16. T.Boat attack[sea] 10 to 14.
- Coast Gun is a ship gun only: attack[ground] 4 to 2, defense[sea] 6 to 12, two shots, time 18 to 15, technology 42 to 30.
- Foot: Infantry 5 to 7 hp (cargo size kept), defense[sea] 8 for Parachute, AntiTank, Engineers (was 2), AntiTank defense[ground] 8 to 9; tanks defense[sea] +2.
- Production times: Parachute 7, AntiTank 8, Mech Inf 10, Panzer 14, H. Panzer 20, Buggy 26, Artillery 14, Fighter 14, AtFighter 24, AtBomber 26, Air Transport 14,
  Transport 12, BattleShip 38.

In single fights (`power_deluxe_sim --matchups`): close attacks where the winner takes 80 % or more of a defender that the estimate gave 40 % or less went from 36 to 10,
rounds of fire with 70 % or more where it gave 30 % or less from 21 to 0. Kept: Mech Inf beats Infantry 14 : 1 in the open, successors beat their predecessors per
production time, and aircraft take nothing from ground types without AA.

### Bot series of the shipped proposal

2026-12-21, 100 minutes, `Balance_series.DISABLED_bot_against_itself` (Release, default `Bot_settings` both seats, 200 turns),
the same seeds with the original values (`unit_types_powerbattle_8037.json`) and with the proposal: 27 800 - 27 850 games per
land map and set, 648 on the island map. Data and `analysis.txt` in the gitignored `logs/power_deluxe_balance/series/run2`.

- Decided games are unchanged (99.2 - 99.9 % on the land maps); the island map ends in the turn limit with both sets (6 and 4 of 648 decided).
- Games last longer (median turn Continent 53 to 59, Sea 60 to 67, Small_map 35 to 42) with fewer battles a game (Continent 223 to 190).
- The first seat wins more on Continent (59.3 to 65.4 %) and River (57.2 to 62.9 %), less on Sea (56.9 to 54.5 %); Small_map stays near even (51.4 to 52.0 %).
- Close attacks with little effect (both sides lose under 5 %) fall from 35 to 27 % on Continent; outside cities they stay at 14 - 15 %. Most of the rest are
  AtFighter attacks on cities (5 % defender loss, 76 - 84 % little effect, with both sets).
- Rounds of fire with little effect rise from 57 to 69 %: the bot still fires AA at ground. Heavy AA > AntiTank went from 91 % to 3 % a round, and the bot
  fires it about twice as often. AA against aircraft now does 12 - 14 % a round (was 4 - 5 %).
- Production: AntiTank stays first (about 31 %); AtFighter falls (Continent 10.6 to 6.6 %, Sea 16.6 to 8.3 %); Panzer and H. Panzer appear (2 - 3 %);
  on Sea Destroyer rises 1.6 to 5.6 % and T.Boat falls 16.7 to 5.1 %.
- Ships against light ground: Cruiser close 38 to 71 % defender loss; Destroyer close 47 to 23 % and T.Boat 39 to 25 %, since AntiTank, Parachute and Engineers
  now have defense[sea] 8.

### Second bot series, half the games on the island map

2026-12-21, stopped after 500 jobs, the bot of 383b00b7d (shots under 5 % left out, a city below 0 known as down; not yet
the production changes of `power_deluxe_bot_fleet.md`), 2000 turns, the island map with the parameters of a new game. 331 island
games and 84 - 88 per land map for each set; data and `analysis.txt` in `logs/power_deluxe_balance/series/run3`.

- The island games end: 97 % with a winner, median turn 379 with the original values and 363 with the proposal. The first seat
  wins 49 % and 46 % there, so the island map is fair to the seats; on the land maps it still wins about 60 %.
- Without the AA shots at ground the rounds of fire with little effect fall to 42 - 52 % on the land maps (57 - 69 % before).
- On the island map the proposal builds twice the Destroyers (5 to 12 %) and a third of the BattleShips (10 to 4 %); AntiTank stays
  first (33 - 34 %). Destroyer > AntiTank takes 25 % of the defender instead of 55 %, and close attacks with little effect outside
  cities rise from 13 to 19 %, which comes from defense[sea] 8 of the foot types.

### The first seat

2026-12-21, 1000 games per land map with the bot of `power_deluxe_bot_fleet.md` step 2 and the proposal; data in the gitignored
`logs/power_deluxe_balance/contact`. On Continent and River the players see each other during the turns of several rounds (R4) in
every game. The first seat plays its 12 rounds of turn 1 before the second plays any, and ends those turns with more cities in
683 (Continent) and 655 (River) of 1000 games, 5.3 against 4.2 on average on Continent; it then wins 74 % of them. The first seat
wins 654 and 629 of 1000 there. Small_map, where they meet in turn 8 or later, is near even (530 of 999), as is Sea (531 of 998)
and the island map. The four land maps are fixed; the seed places the cities.

With one round in every turn (`power_deluxe.md`), 2026-12-21, data in `logs/power_deluxe_balance/gen1`: the first seat wins 421 of
799 decided games on generated maps (100 maps, 8 games each), 254 of 500 on Continent and 285 of 500 on River. At the
first turn with attacks both seats have about 3.1 cities on every map. Generated maps and Continent are within chance;
River still leans to the first seat, which is a property of that one map.

## City package

Built on 2026-12-21 at the user's word (see "Rulings"), from an analysis of why cities fall to bombers only: the garrison repaired a third to a half of its hit
points every turn and the besiegers nothing, the terrain bonus of 1.5 and the light ground modifiers put ground attackers at 0.5 - 0.7 of the defense, every
defender struck back, and up to 13 units stood in a city. C1 - C9 are the names of the proposals of that analysis.

| Part | Change | Where |
| --- | --- | --- |
| C1 siege | No repair in a city with an enemy ground unit or ship next to it (rule R23) | `is_besieged()`, `game_rules.cpp` |
| C2 city terrain | `defence_bonus` of the city terrains 15 / 14 / 13 / 12 -> 13 / 13 / 12 / 12 (size 4 .. 1) | `terrain_types_v5.json` |
| C4 siege guns | City attack modifier of Artillery 10 -> 13, of Heavy Gun 10 -> 12 | `unit_types_v2.json` |
| C7 stack | A city holds 8 units with itself, was 14 (rule R27) | `own_city_stack_limit` |
| C9 bombers | City attack modifier of Bomber and AtBomber 20 -> 17 | `unit_types_v2.json` |
| Engineers | The Settler is gone; Engineers are the start unit and build roads, fields, plain, fortresses and bridges, a fortress in 1 turn, and demolish (rule R25); city attack modifier 12 -> 20; no parachute | `unit_types_v2.json`, `building.cpp`, `Unit_flags::bit_start_unit` |
| Parachute | The only type with a parachute (Mech Inf, AntiTank and Engineers lost theirs); attack on ground 5 -> 6, city attack modifier 12 -> 16, vision 2 -> 3 | `unit_types_v2.json` |
| Fields | Each field next to a city, up to 4, adds 1 to the divisor of its production time (rule R24) | `count_city_fields()`, `get_production_time()` |
| HeliChop | Loads and unloads in any hex (rule R26) | `unloads_anywhere()`, the `city_load` flag of the type |

How the values were chosen. The parts add up, so each is milder than the analysis had it alone: with C1 in, a step of 1 in the city bonus moves the cost of a siege by
about a fifth, and the guns need less since what they take is no longer repaired. In a model of one city hex (the rules R5, R8, R9, R15 and R23 in Python, 80 sieges a
cell: a size 4 city that produces, attackers that are replaced when they fall, sorties of the garrison) the attacker loses this many times the production time of the garrison:

| Garrison | 3 Mech Inf | 2 Mech Inf | 3 Panzer | 3 AntiTank | 3 Mech Inf and 1 Artillery |
| --- | --- | --- | --- | --- | --- |
| 2 Mech Inf | 1.4 | 1.4 | 0.4 | 5.6 | 0.8 |
| 4 Mech Inf | 1.2 | 1.4 | 0.9 | 5.6 | 0.8 |
| 2 Mech Inf, 2 AntiTank, 2 Panzer | 1.6 | 1.7 | 1.6 | 2.5 | 0.9 |
| 7 Mech Inf | 1.2 | 1.3 | 0.9 | 5.8 | 0.8 |

With the shipped values before the package the same sieges cost 2.2 - 9.3 times the garrison for Mech Inf, and AntiTank never took the city. The model favors
the attacker (its ring is closed from the first turn and its reserve has no end), so the defender keeps more of an edge in a game than these numbers say. AntiTank
stays the wrong type against foot units in a city, by its light ground modifier.

Single fights with the package (`power_deluxe_sim --matchups`, model for the garrison): a round of 3 shots of an Artillery takes 6.3 from a size 4 city (was 2.8) and
4.6 from each Mech Inf in it (was 1.4), a Heavy Gun 9.4 and 4.4; an attack of a Bomber takes 3.4 from the city (was 6.0) and 4.4 from each of 2 Mech Inf in it (was
5.5), an AtBomber 8.2 (13.4) and 13.8 (14.4); Engineers take 2.8 from the city in an attack (0.2), and are lost in an attack on a garrison.

Bot series (`Balance_series.DISABLED_bot_against_itself`, Debug, 96 seeds a map, the same seeds before and after; the bot of this commit, which knows R23 and
builds fields). Before is the shipped state of 2026-12-21 without the package.

| Measure | Continent before, after | Small_map before, after | River before, after |
| --- | --- | --- | --- |
| Games with a winner | 96, 96 | 96, 96 | 96, 96 |
| Turn of the end: quartile, median, quartile | 63 / 71 / 86, 59 / 67 / 85 | 40 / 46 / 54, 37 / 43 / 51 | 61 / 71 / 85, 56 / 65 / 77 |
| Games over by turn 25 | 0, 0 | 0, 2 | 0, 0 |
| Wins of the first seat | 54 %, 54 % | 51 %, 58 % | 53 %, 51 % |
| A bomber attack on a city hex takes of the defenders | 63 %, 51 % | 68 %, 61 % | 67 %, 51 % |
| A ground attack on a city hex takes of the defenders | 23 %, 24 % | 26 %, 22 % | 22 %, 24 % |
| Share of the damage in city hexes: ground attacks, bombers | 38 / 42 %, 38 / 35 % | 28 / 33 %, 36 / 29 % | 38 / 40 %, 40 / 34 % |

- C9 was measured with the rest of the package in place: with the bomber modifiers at 20 the bombers did 41 - 42 % of the damage in city hexes on Continent and
  River with a third of the attacks, with 17 they do 34 - 35 % and the ground 38 - 40 %, with 15 they do 29 - 31 %. 17 was taken: bombers stay the best single
  attack on a city and no longer do most of the work.
- Games are 4 - 6 turns shorter. A part of that is production: a new size 4 city has 4 fields beside it and makes units a fifth faster than before (rule R24).
- 96 games give about 10 points of interval on the share of a seat; no seat effect is shown.
- What the series can not show: the bot builds no Artillery, Heavy Gun or HeliChop, since its production rule values single fights in the open, and it does not
  besiege on purpose. C1, C4 and the HeliChop are measured by the model and the tests of the rules only, until the bot gets rules for them or people play.

Open: the guns at 13 / 12 with R23 let one Artillery and one unit beside the city wear a garrison down in 3 - 4 turns unless the defender comes out; lower them to 12 / 11
if that becomes the usual way to take a city. A bridge can not be demolished from its own hex (rule R25); a demolition of a neighbor hex would need a command with a target.

### Vision for scouting (2026-12-21)

At the user's word ("Maybe helichop and mech inf could be balanced for scouting?"), for the scouts of the bot (B5): vision range in normal mode Mech Inf 2 -> 3, HeliChop 3 -> 4
(`unit_types_v2.json`). Bot series, Debug, shipped types, seeds 1 - 32, both parts of B5 off, before and after the change: Mech Inf is 11 % and 10 % of the units built on the Continent,
6 % and 6 % on Small_map; median end turn 62 and 69, 44 and 44. The change does not make the bot build more Mech Inf.

## Steps

Each step is one commit; checks are the step's own test cases and script runs.

1. Rule parameters and variants (`opus`). B5: `core/rule_parameters`, the variant loader in `Tiles`, `--variant`
   in `power_deluxe`. Checks: core cases: the shipped `rules_v1.json` gives the same games as before (the recordings
   of the random games are equal), a variant changes the hash and the outcome of a fight, an unknown type or field
   in a variant is an error that names it. Re-run: the equal recordings case.
2. Games in `power_deluxe_sim` (`sonnet`). B3; the matchups (B2) and the executable come from step 2b of
   `power_deluxe_agents.md`. `src/power_deluxe/sim/` also links `power_deluxe_core`,
   `power_deluxe_net` (for `Recording_file`) and `power_deluxe_play`. Checks: 20 games by one command, each file replays (A11) to its end; the same
   seed gives the same file. Re-run: the replay of the 20 games.
3. Analysis script (`sonnet`). B7. Checks: `scripts/power_deluxe_balance.py --self-test` on three small recordings
   kept under `scripts/test_data/power_deluxe_balance/`, with every measure computed by hand in the test; `report`
   on the 20 games of step 2.
4. Baseline report (orchestrator). The matchup matrix, 1000 games of the bot against itself on each of three maps (the
   shipped one and two saved from the map generator), the report; then the LLM games of B4 when their cost is
   known. Review (Fable, medium) of the report and its conclusions. The report and the first proposals go to the
   user.
5. Bot policies (`opus`). B6, as far as the baseline report asks for them; the report is made again with them. Checks: play cases: each policy plays to a winner on the test map for several
   seeds; the policies differ in what they build; games are deterministic by seed and policy. Re-run: the winner
   case.
6. The loop of B8, one proposal per round (orchestrator; an `opus` coder when a proposal needs a rule that is not
   a parameter yet).

## Open decisions

- O1. The target numbers of B1. Recommendation: take them as written for the baseline report and set them again
  with the user when it shows where the original stands.
- O3. A population of bot policies that play each other and keep the winners, so that "no dominant type" is
  measured against the best policy found and not against three written by hand. Recommendation: after the first
  round of B8, when a proposal fails its second run for the reason that a policy exploits it.
- O4. The number of LLM games per round of the loop. Recommendation: 4 (each pairing of two models or prompts,
  seats exchanged), set when the cost is known.

## After

The other parts of PowerBattle that the MVP leaves out change the matchups: each gets its
baseline report before it ships. New unit and terrain types, maps made for balance, and a rating of agents and
bots by their games.
