# Hextiles bot: experiments for a smarter bot, and bot styles

Status: in progress

Extends [../hextiles.md](../hextiles.md) "Bot" and "Bot series". Two goals of the user (2026-12-22), kept apart: (A) see whether
the bot can be made smarter, (B) give bots a style, so that the bots of a game differ: slower or faster expansion and other
leanings. The work is on the local branch `local/hextiles-bots`, in a worktree of its own, and is not pushed.

## Report

The report of the session (2026-12-22). All numbers are from after the merge of `4642251f2` (fields rule R24) unless a line
says "before the merge", and all are without rule R28 (city sites need land beside them), which is not merged here.

Goal A, a smarter bot:

- Kept: one change in two parts, in how capturers share the cities without an owner. The capturer nearest to such a city
  takes it over from one that is farther away or gone (`Claim_policy::nearest`), and a goal that its unit no longer follows
  holds nothing (`Goal_policy::pursued`).
- Confirmation on fresh seeds against the bot before both: games of four on two maps of games of the user (seeds 101 to
  116, 64 games) 25 wins to 8, with 31 games without a winner in 300 turns; games of two (seeds 1001 to 1100) 99 of 200 on
  the continent and 111 of 200 on generated maps, together 210 of 400, which is chance.
- Tuning (seeds 1 to 80, map of the user 1 to 16): claims alone 92 and 85 of 160, games of four 9 wins to 3; goals alone
  78 and 79 of 160, games of four 9 wins to 4.
- So the bot is no stronger in a game of two. In games of four it takes cities sooner (4.3 against 3.8 at turn 10 on the
  continent) and turns a lead into a win far more often. About half of the games of four still have no winner.
- Dropped, code removed: a steady target for units that go to an enemy (71 to 87 of 160, and it loses games of four 5 to
  10), remembered cities of an enemy, more siege groups for a large army. Dropped as defaults: 42 single values of
  `Bot_settings` (66 to 94 of 160 before the merge; the two best are chance on fresh seeds), far fields, outward exploring.
  About 12 changes of behaviour and 42 values were tried in all.
- Found at the end and not done: the expansion of the pioneer style beats the default bot on generated maps (129 of 200 on
  fresh seeds, z 4.1), is even on the continent (103 of 200) and has 12 wins to 8 in games of four. It qualifies as the
  default; see "Open: the expansion of pioneer as the default" for why it waits for a decision.
- Command time, Release, map of the user, four bots, 300 turns, one process: longest command 9 ms, mean 0.3 ms; the bot
  before 116 ms and 0.5 ms in the same games. Not measured in Debug.

Goal B, styles (`Bot_style`, nine, by the seed of the bot; table with numbers in "Goal B: styles"):

- `balanced`: the default bot. `pioneer`: explorers and cheap capturers, 5.6 cities at turn 10 on generated maps against
  4.9. `builder`: a defender in each city first, then fields; 4.4 cities at turn 10 and 18 fields a game against 11.
  `raider`: 10 sieges begun a game against 6.5. `guardian`: a defender in each city once it has met an enemy, attacks with
  more. `air_marshal`: aircraft 25 % of its units against 17 %. `tank_general`: heavy land units 31 % against 12 %.
  `bombardier`: siege guns 16 % against 6 %. `admiral`: ships 11 % against 6 %, on the sea map 32 % against 21 %.
- Strength on fresh seeds (3001 to 3020, games of two, 320 games a style, continent / generated): pioneer 60 / 69 %,
  balanced 56 / 58, raider 52 / 58, bombardier 56 / 54, tank_general 48 / 51, admiral 56 / 46, air_marshal 52 / 44,
  guardian 42 / 40, builder 28 / 29. Games of four with four different styles on the map of the user (54 games, each style
  in 24): 1 to 6 wins each; builder 1, pioneer 2, balanced and admiral 6.
- builder is the weak one by design (3 of 10 games of two); no style loses nearly always, and none breaks on a map that does
  not suit it (the sea map: 48 to 53 %).
- The turn of the first attack does not differ by style; it follows the distance between the players.
- Proposal for showing and choosing: the style beside the name of the bot in the lobby, a list at Add Bot ("By seed" and
  the nine styles), the style stored with the seat in the recording. Today only `logs/log.txt` names it.

Commits on `local/hextiles-bots`, on top of `4642251f2`, in order:

1. `62c7aa990` goal A: claims and goals, with tests. Can be taken alone.
2. `bc5fae8f1` goal B: the values of `Bot_settings` for styles and `Bot_style`, with tests. Changes no default; needs 1.
3. `03dc2edf3` tests: bots by name against each other (`Bot_match`), the tool of all series. Needs 1 and 2.
4. `da4517c89` each bot of a hosted game plays the style of its seed. The only change that the user sees (bots differ, one in
   nine is the weak builder); leave it out to keep all bots balanced. Needs 2.
5. This document, with its line in `doc/README.md`.

Not checked, or uncertain:

- Rule R28 and whatever came after `4642251f2`: no series ran with them.
- A continued game chooses the styles anew from the seed in the host window, so a bot can come back with another style.
- Games against a human, and `hextiles_verify.py`: not run. The hextiles programs build and their tests pass in Debug.
- builder could be lifted by a garrison only from the third city on; not tried.
- `m_goals` of the bot before kept goals of lost units for good; with `Goal_policy::kept` it still does.

## Method

- `Maps/Bot_match.DISABLED_series/<map>` of `hextiles_play_tests` ([../hextiles.md](../hextiles.md) "Bot series") plays bots
  by name against each other, each seed once for each rotation of the seats, and writes one JSON line per game: winner, last
  turn, cities and units at the end, cities of each player at every 10th turn, the turn of the first attack, attacks, what
  was built and lost, sieges, scouts, fields, the longest command. A name is `default`, a style, or `without_...`, followed by
  `;key=value` for single values of `Bot_settings`.
- The unit types are the shipped ones (`HEXTILES_TEST_UNIT_TYPES=shipped`), a Release build, at most 8 processes.
- Maps: `Continent` (36 x 30, 14 cities, 3 at the start), `Generated` (a map for each 8 seeds), and for games of four a map
  of a game of the user (96 x 54, free form, 70 cities, 5 at the start; read with `HEXTILES_MAP`, 300 turns). On that map a
  game takes about 75 s, on the others well under a second.
- In games of two each seed is played with both seats, since the seat decides much: the first seat wins 98 of 160 games on
  the continent, and the same seat wins both games of a seed in 52 of 80 seeds.
- In games of four two seats have the new bot and two the bot before, and both rotations are played. "Score" is wins plus
  the games without a winner in 300 turns in which the bot has the most cities (shared when equal).
- Tuning seeds are 1 to 80 (1 to 16 on the map of the user). The confirmation uses seeds that no tuning run has seen.
- With 160 games one standard deviation is 6.3 wins, so 80 +- 13 is chance; with 32 games of four it is about 3 of the
  score.

## What the games show

Before the merge of the fields rule (commit `4642251f2`; rule R24 counts fields up to 2 hexes, at most 5):

- On the continent the player with more cities at turn 20 wins 84 of 115 games. The bots have 3.8 cities at turn 10 and 4.6
  to 4.8 at turn 20 to 50, of 7 that an even share would be.
- On a map of the user nearly all land is one land mass (2725 of 5184 hexes). Four default bots: 6 of 8 games have no winner
  in 300 turns. The leader is slow to end the game: at turn 150 it has 30 cities and 181 land units, of which 117 are more
  than 12 hexes from every enemy; 9 to 12 cities without an owner stay untaken on the same land.
- Two causes were found by tracing the decisions of the leader:
  - Units far from the enemies change their target from turn to turn, since `plan_approach()` takes the best of the 12
    nearest remembered enemies anew each turn and most of these are single units that move on or vanish. A unit goes west in
    one turn and east in the next. Making this steady did not help, see "Dropped".
  - A city without an owner is claimed by the unit that chooses first, which is the oldest unit, also when it is 30 hexes
    away and another capturer stands 2 hexes from the city; and the claim of a unit that is gone stayed for good. These are
    `Claim_policy` and `Goal_policy` below.
- "A city without an owner" includes every city of an enemy that is out of sight, since the known state has only what is in
  sight. Treating these as cities of the enemy did not help, see "Dropped".

## Goal A: kept

`Claim_policy::nearest` and `Goal_policy::pursued`, measured after the merge. "Both" is the default bot against
`without_claims` (`default;goals=0;claims=0`), the bot before both.

| Series | Seeds | Continent | Generated | Map of the user, 4 players, 32 games each |
| --- | --- | --- | --- | --- |
| goals alone (claims of the first unit) | tuning | 78 of 160 | 79 of 160 | wins 9 to 4, score 15 to 17 |
| claims alone (goals pruned) | tuning | 92 of 160 | 85 of 160 | wins 9 to 3, score 14 to 18 |
| claims alone (goals pruned) | fresh, 1001 to 1100 | 103 of 200 | 113 of 200 | |
| goals alone (nearest claims) | fresh, 1001 to 1100 | 99 of 200 | 92 of 200 | |
| both | fresh, 1001 to 1100; 101 to 116 | 99 of 200 | 111 of 200 | wins 11 to 5, score 18 to 14; second map wins 14 to 3, score 21 to 11 |

- Games of four, both, fresh seeds, two maps of games of the user: 25 wins to 8 in 64 games, 31 without a winner in 300
  turns (z 3.0 of the 33 games with a winner). With the games in which a bot has the most cities at the end the score is 39
  to 25. On the tuning seeds each change alone showed the same: more games won outright, 9 to 4 and 9 to 3.
- Games of two, both, fresh seeds: 210 of 400, which is chance. The claims alone: 177 of 320 on the tuning seeds, 216 of 400
  on fresh seeds (z 1.6), the best of about 12 changes tried. The goals alone: 157 of 320 and 191 of 400.
- Cities at turn 10 / 20, both against the bot before: 4.3 / 5.2 against 3.8 / 5.0 on the continent, 4.8 / 7.9 against 4.4 /
  7.2 on generated maps (fresh seeds); claims alone on the map of the user 6.4 / 9.1 against 5.8 / 8.5.
- With the goals pruned more sieges end with the city taken and fewer are given up (claims of the first unit, tuning seeds):
  taken / given up 269 / 204 against 230 / 240 on the continent, 368 / 185 against 265 / 278 on generated maps, 282 / 273
  against 214 / 325 on the map of the user.
- So the two together are no stronger in a game of two, and in games of four they turn a lead into a win far more often.
  About half of the games of four still have no winner after 300 turns.

## Dropped

Before the merge:

- 42 single values of `Bot_settings`, each against the default bot, continent, 160 games each (`city_worth` 20 and 80,
  `least_value` 0.1 and 2, `product_spread`, `gather_distance`, `gather_turns`, `wait_distance`, `threat_distance`, siege
  off and 2 or 3 groups, fighters, guns and force ratio of a group, scouts off, 1 or 5, builders, fields, roads and digging
  off, `remembered_turns`, `product_keep_ratio`, `last_unit_worth`, `delay_worth`, `staging_distance`): 66 to 94 wins. Beyond
  two standard deviations are scouts off (94), `gather_distance` 6 (93, with 2 it is 91), `threat_distance` 9 (66); two of
  42 are expected there by chance. None was taken; scouts off, `gather_distance` 6 and explorers 6 (89) are checked once on
  fresh seeds with the confirmation.
- Explorers (cities make cheap capturers while land in reach is unexplored), the cheapest capturer for a city without an
  owner: 62 to 64 of 120, and with 10 explorers of the cheapest type 36 of 120, since the army is too weak when the first
  fights come at turn 12. They stay as values of `Bot_settings` for the styles, off by default.
- A steady target for units that go to an enemy (enemy units only within 8 hexes, cities at any distance, and the target of
  the last turn kept unless another scores 1.5 times as much): 74 of 160 on the continent, 71 of 160 on generated maps; games
  of four on the map of the user: wins 5 to 9, score 7 to 17 of 24. The code is removed.

After the merge:

- The same in parts (160 games each, continent / generated): only the kept target 72 / 74; only the limit for enemy units
  (4 turns of the unit) 87 / 85, but in games of four wins 5 to 10, score 11.5 to 20.5 of 32. Bots that send their units
  to far cities lose games of four against bots that keep them at home. The code is removed.
- A remembered city of an enemy counts as its city while it is out of sight (the bot no longer takes it for one without an
  owner): 75 / 74 of 160, games of four 16 to 16. Walking to such a city is how the bot comes to the cities of its enemies.
  The code is removed.
- One more siege group for each 20 units that can be fighters, up to 6: games of four wins 7 to 8, score 18 to 14. The code
  is removed.
- Builders that go up to 12 hexes to a city with room for fields (`field_distance`): 78 / 75 of 160; with a builder for each
  2 cities 82 / 78; games of four wins 7 to 5, score 14 to 18, with 33 fields a game against 21. It stays as a value for the
  styles, off by default.
- Land units that explore away from the own cities (`Explore_policy::outward`): 74 / 79 of 160. It stays for the styles.
- Two of the three best of the 42 single values, on fresh seeds (1001 to 1100, 200 games each, continent / generated):
  scouts off 108 / 98, `gather_distance` 6 91 / 99. Chance. The third, explorers 6, has 99 / 114 there: see "Open: the
  expansion of pioneer as the default".

## Goal B: styles

`play/bot_style.hpp` has `Bot_style`, `make_style_settings()` and `get_bot_style(seed)`; seeds that follow each other get
different styles, and `Game::add_bot()` gives each bot the style of its seed. [../hextiles.md](../hextiles.md) "Bot" has the
table of the styles and of the values of `Bot_settings` that they use.

Tuning (seeds 1 to 20, games of two with both seats, 40 games a pair; games of four on the map of the user, seeds 1 to 36):

- Continent, all nine styles: pioneer 63 %, raider 61 %, balanced 59 %, admiral 59 % (on land it is the balanced bot),
  air_marshal 56 %, bombardier 52 %, tank_general 47 %, builder 28 %, guardian 24 % of their games. Generated maps: pioneer
  69 %, raider 59 %, tank_general 57 %, balanced 55 %, bombardier 52 %, admiral 52 %, air_marshal 47 %, builder 31 %,
  guardian 28 %.
- What they build differs as meant: aircraft 27 % of the units of air_marshal against 17 %, heavy land units 42 % of
  tank_general against 20 %, siege guns 21 % of bombardier against 9 %. raider starts 6.2 sieges a game against 4.8 and
  attacks 3.5 times a turn against 2.7 of guardian. pioneer has 5.8 cities at turn 10 on generated maps against 4.7, builder
  4.2; at turn 20 it is 9.3, 8.1 and 5.6.
- A garrison in every city from the start is what makes builder slow and weak in a game of two: each city makes its
  defender before its first explorer, so the land is taken by the other player. Tried: start units (builders) do not count
  as garrison and stay free; a garrison still takes a city without an owner; a garrison is no capturer for the capture
  demands (no effect, removed). With all of that builder wins 29 to 33 % and guardian 26 to 30 %. Single values against the
  balanced bot on generated maps, 40 games: `garrison` always 12, `siege_force_ratio` 2 alone 23, `least_value` 1 with
  `threat_distance` 8 18.
- guardian therefore keeps garrisons only once it has seen an enemy (`Garrison_policy::after_contact`): it expands like the
  balanced bot (4.7 / 8.1 cities at turn 10 / 20 on generated maps) and wins 35 to 37 % of its games against balanced,
  pioneer and builder. builder keeps `always`, which is its slow expansion.
- Games of four on the map of the user (36 games, each style in 16, 12 without a winner): wins balanced 2, pioneer 3, builder
  3, raider 2, guardian 2, air_marshal 6, tank_general 1, bombardier 2, admiral 3; mean rank by cities 2.1 to 2.75. No style
  is hopeless there, and the defensive ones are at par.
- pioneer beats balanced 24 to 16 on the continent and 26 to 14 on generated maps on the tuning seeds: with nearest claims
  the explorers pay. If the fresh seeds confirm it, its expansion is a candidate for the default bot (goal A).

Final measurement on seeds that no tuning run has seen, with the code as committed:

Games of two, both seats, 40 games a pair, seeds 3001 to 3020; share of the 320 games of a style that it wins:

| Style | Continent | Generated | Cities at turn 10 / 20 / 50 (generated) | What sets it apart (generated maps unless said) |
| --- | --- | --- | --- | --- |
| `pioneer` | 60 % | 69 % | 5.6 / 9.7 / 13.4 | 7.0 scouts a game against 5.5; Infantry 8 % of its units |
| `balanced` | 56 % | 58 % | 4.9 / 8.3 / 11.1 | |
| `raider` | 52 % | 58 % | 4.9 / 8.3 / 11.3 | 10.0 sieges begun a game against 6.5, 4.6 attacks a turn against 4.1 |
| `bombardier` | 56 % | 54 % | 4.9 / 8.3 / 10.9 | siege guns 16 % of its units against 6 % (continent 22 % against 9 %) |
| `tank_general` | 48 % | 51 % | 4.8 / 8.4 / 10.6 | heavy land units 31 % against 12 % (continent 41 % against 19 %) |
| `admiral` | 56 % | 46 % | 4.9 / 8.0 / 10.0 | ships 11 % against 6 %; on the sea map 32 % against 21 % |
| `air_marshal` | 52 % | 44 % | 4.9 / 7.8 / 10.2 | aircraft 25 % against 17 % |
| `guardian` | 42 % | 40 % | 4.9 / 8.3 / 9.4 | 3.9 attacks a turn; a defender in each city once it met an enemy |
| `builder` | 28 % | 29 % | 4.4 / 6.3 / 7.8 | 18.3 fields a game against 10.9; Engineers 18 % of its units; first attack at turn 21 against 19 |

- On the continent `admiral` is the balanced bot: no coast, same games.
- Sea map (two islands), balanced, admiral, air_marshal and pioneer, 120 games each: 53 %, 50 %, 49 %, 48 %. No style breaks
  where its leaning does not suit.
- The first attack comes at the same turn for all but builder (18 to 19 on generated maps, 12 to 13 on the continent): it is
  set by the distance between the players, not by the style. raider differs by the number of sieges, not by their start.
- Games of four on the map of the user, seeds 301 to 354, four different styles in each game, each style in 24 of the 54
  games, 19 without a winner in 300 turns. Wins / most cities at the end / mean rank by cities: balanced 6 / 9 / 2.2,
  admiral 6 / 8 / 2.5, air_marshal 5 / 7 / 2.6, tank_general 5 / 6 / 2.5, guardian 4 / 8 / 2.2, raider 3 / 7 / 2.4,
  bombardier 3 / 5 / 2.5, pioneer 2 / 3 / 2.5, builder 1 / 1 / 3.1. At par a style wins 3.9 of its 24 games.
- So eight styles are within reach of each other, and builder is the weak one: it wins 3 of 10 games of two and was last in
  10 of its 24 games of four. It is weaker by design (a garrison before the first explorer); what would lift it is a
  garrison only from the third city on, which is not tried.
- So eight styles differ in what they do and are near each other in strength, with pioneer ahead on maps with much land.

Proposal for showing and choosing styles, not built: the lobby shows the style of each bot beside its name, and Add Bot
has a list with "By seed" and the nine styles; the style is stored with the seat in the recording, so that a continued game
gets the same bot. Today a continued game takes the seed of the host window as it is then, as it did for the seed of the
bot before, so its bots can come back with another style. Until then `logs/log.txt` has a line for each bot, "<name> plays
the style <style>".

## Open: the expansion of pioneer as the default

The explorers were dropped before the nearest claims existed (62 to 64 of 120, "Dropped"). With nearest claims they pay
where there is much land to take:

| Against the default bot, both seats | Continent | Generated | Map of the user, 4 players, 32 games |
| --- | --- | --- | --- |
| `explorers` 6 alone, seeds 1001 to 1100 | 99 of 200 | 114 of 200 (z 2.0) | |
| pioneer, tuning seeds 1 to 20 | 24 of 40 | 26 of 40 | |
| pioneer, seeds 2001 to 2100; 401 to 416 | 103 of 200 | 129 of 200 (z 4.1) | wins 12 to 8, score 19 to 13 |

In the games of four with four different styles pioneer has 2 wins in 24 games and a mean rank of 2.5, against 6 and 2.2
of balanced; with 3.9 wins expected at par that is within chance, and it is the one number against.

By the rule of goal A (clearly more than half on the maps where it should help, not worse on the others, on fresh seeds)
the four values of pioneer (`explorers` 5, `capturers` cheapest, `exploring` outward, a scout for each 3 cities) qualify as
the default of `Bot_settings`. It is not done: every style is measured against the present default and would start from
the new one, so the round robin and the games of four have to be played again, pioneer needs a new meaning (or goes), and
the tests that play the default bot need a pass. It also makes eight of nine bots expand fast, which is a choice for the
user. Which of the four values carry the gain is not measured apart, beyond `explorers` alone.

## Next steps

1. The decision of "Open: the expansion of pioneer as the default", then the round robin and the games of four again.
2. Merge of rule R28 and a short series of the default bot against `without_claims` with it.
3. The lobby shows and chooses the styles ("Goal B: styles", proposal).

## Tools

The scripts and results of the session are outside the repository, in its scratch directory: `run_match.py` (one pairing in
parallel processes, with a summary), `round_robin.py` (all pairs of a list of bots, wins and behaviour), `ffa.py` (games of
four with four different bots each), `results/*.jsonl`. The series itself needs only the test and the variables of
[../hextiles.md](../hextiles.md) "Bot series".
