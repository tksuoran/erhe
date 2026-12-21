# Hextiles bot: production planned for all cities, ships of every kind, carriers and fleets

Status: in progress

Improves the bot of [../hextiles.md](../hextiles.md) "Bot", as the bot series of
[hextiles_balance.md](hextiles_balance.md) showed it: one type takes a third of the production, the cities change
their products often, few ship types are built, and ships and aircraft act alone.

## Rulings

- The user, 2026-12-21: "bots should plan production as whole considering all cities".
- The user, 2026-12-21: "The production planning should produce good variety of ship types, all / most are needed.
  Ships movement is good to plan together - some ships are good to be escorted. Does bot know how to use carrier? It
  can launch aircraft that do attacks and return the same turn, while repairing and refueling those aircraft."
- The user, 2026-12-21: "By good mix I meant spread production of different unit types across cities".
- A step is kept when the bot with it wins more than half of the games against the bot without it
  (`Maps/Bot_feature_comparison.*`, shipped unit types, both seats), and loses on no map by more than chance. A step
  that does not win stays a `Bot_settings` value that is off by default.

## Harness

`doc/agents/orchestration_harness.md`. The orchestrator writes each step itself (Opus); no separate review, since
each step is gated by measured games. Logs of the comparisons live under `logs/hextiles_balance/` and are not
committed.

## Measured

- 2026-12-21, Continent, 40 seeds both seats: a bot changes the products of its cities about 80 times in a game and
  loses about 200 rounds of progress by it (rule R6).
- 2026-12-21, 150 seeds both seats per map: counting what the other cities make as own units
  (`Production_plan::all_cities`) wins 137 of 300 games on Continent, 134 on River, 149 on Sea, 148 on Small_map
  against `per_city`. The mix stays about the same: AntiTank is still about 30 % of the production.

- 2026-12-21, step 1 (`Product_change_policy::clearly_better` against `any_better`, 150 seeds both seats per map):
  wins 236 of 300 on Continent, 248 on River, 263 on Sea, 153 on Small_map (where no change loses progress); the
  progress lost by changes falls from about 290 to about 80 rounds a game. The cause: when a unit is finished it
  counts against the enemies, so its type scores less, and the city changed its product a round or two into the next
  unit.
- 2026-12-21, `product_spread` 2 with `all_cities` against `per_city`, both keeping products, 150 seeds both seats per
  map: wins 182 of 300 on Continent, 154 on River, 158 on Sea, 147 on Small_map. Panzer, H. Panzer, Light AA, Heavy AA,
  Destroyer, Cruiser and BattleShip are built more; AntiTank stays first (about 30 %), since it comes from the need for
  capturers.

## Steps

1. Done (product changes).
2. Spreading the types among the cities is done (`all_cities`). Left: one plan for all cities: from the enemies seen and the needs (defenders, capturers, carriers), a wanted mix of
   types for the whole army, also of the ship types (T.Boat, Destroyer, Cruiser, BattleShip, Submarine, Carrier);
   each city then makes what the mix lacks most among what it can make, by its production time.
3. Carriers as air bases: the way home of an aircraft may end at an own carrier with room, where it repairs and
   refuels (rule R5); a carrier follows the fleet within the reach of its aircraft; cities build a carrier while
   aircraft fight farther from the own cities than their fuel brings them back.
4. Fleets: ships go together; a transport and a carrier have an escort of warships, which stays with them; a fleet
   attacks together.
