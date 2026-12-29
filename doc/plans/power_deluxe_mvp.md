# Power Deluxe MVP: PowerBattle over the network

Status: in progress

`src/power_deluxe` is a re-implementation of PowerBattle 0.8037 (Amiga, 1995; `8037.txt` in
<https://github.com/tksuoran/PowerBattle>). PowerBattle is played in turns on one computer. The MVP lets 2 - 4
players, each on their own computer, play a full game by its rules: produce, move, fight, capture cities, win.

## Harness

`doc/agents/orchestration_harness.md`. The session orchestrates on Opus; one coder at a time; the model of each
step is named in "Steps". Reviews: Fable at medium effort after step 4 (the rules against `8037.txt`) and after
step 7 (protocol, sessions, UI).

## Rulings

- Scope: fuel, repair and cargo are in the MVP (sea maps need transports). Ranged attack is not, so artillery
  fights as any other unit.
- Turns are sequential, as in PowerBattle.
- Network: plain text on a trusted LAN. TLS and play over the internet come later.
- A rejoin token replaces the per-turn password.
- Ships load anywhere, also from a neighbor hex on the shore (user, 2026-12-18). The data of PowerBattle
  limits every carrier to cities, its manual only the air transport; aircraft keep the limit.
- Parachutes are in the MVP (user, 2026-12-18): R11.
- A city gets no terrain bonus in combat, as in the code of 0.8037. Balance is tuned later with simulations.

## Rules

Names in `code` are fields of `Unit_type` and `Terrain_type`. Division truncates unless stated otherwise.

R1. Map: a torus (`Map::wrap()`). Distance is `Map::distance()`.

R2. Setup: each player gets the N cities nearest to its start city (default 1) and the start unit of the unit types in each (R27 of `power_deluxe_features.md`). The terrain of
these cities becomes the largest city size, so the starts are equal. A new unit
has experience 10, full `hit_points`, `fuel`, `terrain_defense`, `ranged_attack_ammo`. Cities nobody owns are terrain only. Defaults:
protection 4 turns, technology 33, technology factor 10, production factor 10.

R3. A city is a unit: its type follows the city size of the terrain (`Tiles::get_city_unit_type()`). It never
moves, and it defends.

R4. Turn order: player after player; the turn number increases after the last. A player's turn begins with
R5 and ends when the player ends it; technology then increases by 1. Eliminated players are skipped. The original
gives a player several rounds in the turns before the protection ends; here every turn has one (user, 2026-12-21).

R5. Start of a turn, for each unit of the player:

- In a city of the player, carried by a unit, or itself a city that does not produce: terrain defense +2 up to the maximum, fuel
  + `refuel_per_turn` and hit points + `repair_per_turn`, both up to the maximum; the ammunition (R15) is full again.
- Otherwise, an aircraft (movement type air or advanced air) that did not move in the last turn loses 1 fuel and
  is destroyed at 0.
- Move points, the loading count and the shots (R15) are reset. A unit with hit points below `hit_points * 3 / 4` gets +1 with probability 1/2.
- A city that produces adds 1 to its progress. At `production_time * 10 / S * factor / 10`, with
  `S = 8 + 2 * city_size` (the original stored 10, 12, 14, 16), the product appears in the city and the progress
  is reduced by that time. With the stack (R7) or the player's unit list (240) full, it waits.

R6. Production choice: a unit type with `production_time > 0` that is not a city, with
`tech_level <= technology * factor / 10`, that can enter the terrain of at least one neighbor hex of the city, so
that it can move out. A city that changes its product keeps half of its progress, rounded down, when the
old and the new type move in the same way (air, ground, sea, underwater; light and heavy are the same), and else nothing. "None" moves in no way
(user, 2026-12-20).

R7. A move goes to a neighbor hex. All of these hold:

- `move_type_allow_mask` of the terrain and `move_type_bits` of the unit have a common bit.
- The unit has at least `move_cost` move points; an aircraft needs 1. A unit type with a fuel tank has fuel left.
- Stacking: outside a city owned by the player, the hex holds no unit of the same battle type. In such a city it
  holds fewer than 8 units (R27 of `power_deluxe_features.md`).
- An enemy in the hex makes the move an attack (R8), also when the player did not see it.

Effects: the move points drop by `move_cost` (aircraft: 1). A unit type with a tank uses 1 fuel, except into a
city with own units; an aircraft at 0 is destroyed, a ship is stuck. If it is no aircraft and the `threat` of the
terrain is above its current terrain defense, damage is a uniform integer in [0, threat - defense); when it is
above 0, hit points drop by it and the terrain defense by 1, not below 0. At 0 hit points the unit is destroyed.

R8. Attack: refused while `turn <= protection`. It needs the move points and the fuel of the move but
no terrain the unit can enter, so ships attack units on the shore. It costs the move points, and the attacker stays
in its hex. Up to 6 rounds; in each, every unit in the attacker's hex strikes every unit in the target hex, then
the reverse, until one side is gone. Carried units do not fight. A unit without the `city_defense` flag does not
strike while it stands in a city that has an owner, but can be struck; on city terrain that nobody owns it strikes
(user, 2026-12-22). One strike:

- `A = attack[battle type of the target] * experience / 10`, `D = defense[battle type of the striker] *
  experience / 10`; a city counts as ground.
- Target movement type is light ground: `A * city_light_ground_modifier / 10`.
- Target stands on city terrain: `A * city_attack_modifier / 10`.
- Target is a ground or sea unit, not an aircraft and not a city: `D * defence_bonus / 10` of the terrain of the target.
- Each side rolls uniformly between 1/4 of its value and its value. Damage is the integer part of A's roll minus
  the integer part of D's, when positive. A and D keep their fractions until the roll.

A striker that destroys a unit whose `hit_points` maximum is not below its own gains 1 experience, up to 15.

R9. Destruction: cargo is destroyed with its carrier. A city is destroyed only when no other unit of its owner is
left in the hex, also when that unit moves away; until then it stays and strikes. A destroyed city leaves city terrain that nobody owns.

R10. Capture: a unit with `city_attack_modifier > 0`, on city terrain without a city unit, becomes the city: hit
points 8, terrain defense 0, no move points, same experience. Its cargo is set down in the city. The player can name the city.

R11. Cargo: a carrier takes a unit of the same player in its hex or a neighbor hex when `cargo_types` has the
movement type of the unit, the cargo used plus `hit_points / 4` of the unit's type fits in `cargo_space`, and
fewer than `cargo_load_count_per_turn` units were loaded or unloaded this turn. A carrier with the `city_load`
flag loads only on city terrain. Unloading is a move (R7, without attack) of the carried unit from the hex of the
carrier; an aircraft that is not on city terrain unloads only units with the `has_parachute` flag. Carried units
move with the carrier and are not in the hex for R7 and R8.

R12. Vision: a player sees the hexes within `vision_range[0]` of its units and cities that are not carried.
Terrain stays known after it was seen. An enemy unit is seen when one of these units has it within both its own
`vision_range[0]` and the `visible_from_range[0]` of the enemy.

R13. A player without units and cities is out, and a turn it was playing ends at once. The last player left wins.

R14. A living player can resign, also outside its own turn; the host can do it for a player who is away. Its units and
cities are removed with their cargo, the cities leave city terrain that nobody owns, and R13 does the rest.

R15. Ranged attack (from `_RangedAttack`, `BatRut` and `BValueCalc` of `8037.txt`). A unit fires at a hex at a distance above 1 and up to its
`range[0]` (`range[1]` is for the submerged mode). It is refused for a carried unit, under protection (R8), without a shot left in the turn
(`ranged_attack_count_per_turn`), without ammunition when the type has any (`ranged_attack_ammo`), and at a hex where the player sees no
enemy, also when a hidden one is there. A shot costs one of each and no move points, so an aircraft that only fired loses fuel as one that
did not move (R5). The unit alone strikes once at every unit in the target hex, cities and hidden units too, with A of R8 multiplied by
`ranged_attack_modifier / 10` as the last factor before the roll; nobody strikes back. Destruction, experience and the last defender of a
city are as in R8 and R9. A unit without the `city_defense` flag does not fire from a city that has an owner. Ammunition is filled up where R5 repairs; the
shots come back each turn. The original differs: it takes a shot and ammunition also when the protection stops the shot or when a unit
without `city_defense` fires from a city, and a shot at a hex without units damages the terrain, which rule R21 has ([power_deluxe_features.md](power_deluxe_features.md)).

## Design

D1. `power_deluxe_core` is a static library with the state, the rules and the player views; `power_deluxe_net` adds the
protocol and the sessions on `erhe::net`. Neither links a graphics, window or ImGui library, and each has its tests.

D2. The state changes only through commands (move, set production, capture, load, unload, rename city, end
turn, resign). A command is checked completely before it changes anything, and a refused command returns its reason.

D3. Units have ids that are never used again. Randomness comes from one seeded generator in the state, with its
own integer mapping, so a seed and a command list give the same game on every platform.

D4. The host holds the only full state. A client holds the view of its player: known terrain, visible units, own
units in full, events it may know. The host's own player uses the same view and the same commands.

D5. Messages are JSON over `erhe::net`, with a protocol version in the first one. The host treats every message
as untrusted input.

## Steps

All steps are built and checked. What is left is the user's game on two computers
(`doc/plans/open_items/power_deluxe.md`).

## After the MVP

[power_deluxe_features.md](power_deluxe_features.md) has the features that are left.
