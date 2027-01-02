# Power Deluxe: changes from PowerBattle

Stability: experimental

What Power Deluxe does differently from PowerBattle 0.8037 (Amiga, 1995). The rules in full are in [power_deluxe.md](power_deluxe.md) "Playing",
[plans/power_deluxe_mvp.md](plans/power_deluxe_mvp.md) (R1 - R15) and [plans/power_deluxe_features.md](plans/power_deluxe_features.md) (R16 - R29); the manual
for players is [power_deluxe_manual.md](power_deluxe_manual.md). The labels in the column "Rule" are theirs.

What is said here of the original comes from two sources:

- The source text of PowerBattle 0.8037 of 1 October 1995, `8037.txt` in <https://github.com/tksuoran/PowerBattle>. The rules here are those of this code.
- The demo of July 1995, <https://aminet.net/game/strat/PowerBattle.lha>, with the manual `QuickManual`, a map, and the definitions of the unit and terrain types,
  which the source does not have. The values of the types here are those of the demo ("Not certain"). It is older than 0.8037, and its manual differs from the code
  in places: it has five protected turns and 12 units in a city.

## What is the same

- The goal and the course of a game: players take turns one after another, cities make units, units capture cities, the last player left wins.
- The map of hexes without edges, and its terrain with the same costs, threats and protection, but for cities ("Terrain"). The map that comes with Power Deluxe, 96 x 96 hexes, is
  the one of the demo.
- Two to four players (the manual of the demo names eight as the goal).
- How a battle goes: up to six rounds, everybody in both hexes strikes, a strike is a random part of the attack against a random part of the defense. Experience goes from 10 to 15.
- Fuel, repair, terrain damage, technology, cargo, shots from afar, hiding and diving, disbanding, and building roads, fields, plain, fortresses and bridges.
- The first four turns are without attacks, technology starts at 33 unless another number is chosen, and a player has at most 240 units.
- The cities that players start with have size 4, and cities of each size have the same strength.
- The pictures of the terrain and the units, and the ten sounds.

## Changed rules

### Turns and the start of a game

| Rule | PowerBattle | Power Deluxe |
| --- | --- | --- |
| R4 | A player has several rounds in each of the first turns: 12 in turn 1 and 8 in turn 2. In each the units move, the cities work and technology grows by 1 | One round in every turn |
| R2, R27 | Each player starts with a Settler in each city | Each player starts with Engineers in each city |
| R2 | The game suggests 50 coastal and 50 land cities at least 7 hexes apart, and as many for each player as leave 5 free for each, at most 10. The notes of the demo advise 30, 40 and 5 | The defaults follow the size of the map: 11, 22 and 4 at 50x50, the first choice; 9, 13 and 2 at 64x36; 20, 30 and 5 at 96x54; 36, 53 and 9 at 128x72. The map of the map editor has 20, 30 and 5. Cities are at least 5 hexes apart, 7 on the map of the map editor |
| R28 | A coastal city is placed on coast, a land city on rough ground, tundra, desert or forest but not on most plain, whatever is around it | Land cities also on all plain. A city has at least 2 hexes of land beside it, a coastal one also deeper water. A start city has at least 12 hexes of land within 3 hexes, where the map has such places |
| | Up to 6 hexes of plain at most 3 from a new city become fields | As many hexes as the size of the city, at most 4 from it |

### Cities

| Rule | PowerBattle | Power Deluxe |
| --- | --- | --- |
| R6 | A city can make any unit type that the technology allows | Only types that can leave the city: no ships without water beside it, no land units with only water around it |
| R6 | A city whose product changes keeps all of its progress | It keeps half when the old and the new type move in the same way, else nothing |
| R7, R27 | A city holds 15 units, itself counted (the information page says 14) | A city holds 8, itself counted |
| R23 | Units in a city are repaired also with an enemy beside it | A city with an enemy ground unit or ship beside it is besieged: neither the city nor the units in it get hit points back |
| R24 | Fields do not change what a city makes | Each field at most 2 hexes from a city, up to 5, makes production faster, half as much as one more point of city size |
| R29 | A city without a product is repaired and keeps its progress, until the player gives it a product again | "None" loses the progress. Instead a city can pause for 1 to 3 turns: it is repaired, keeps its product and progress, and goes on by itself |
| R8, R15 | Aircraft, the T.Boat and the Submarine do not strike from any city | They do from a city that nobody owns |
| R18 | A city can be disbanded like a unit | It can not |

### Units

| Rule | PowerBattle | Power Deluxe |
| --- | --- | --- |
| R25 | The Settler builds roads, fields, plain and fortresses; Engineers build bridges, plain and fortresses | There is no Settler. Engineers build all five |
| R25 | Every unit needs 2 turns for a fortress | Engineers need 1 |
| R25 | Terrain is broken by shots only | Engineers also demolish what a shot can break, and a fortress, in their own hex or beside it, at once |
| R11 | Parachute, AntiTank, Engineers and Mech Inf have parachutes | Only Parachute has one |
| R11 | Ships load in cities only, by the data of the demo; its manual says so of the Air Transport only | Transport and Carrier load anywhere, also from the shore beside them |
| R11, R26 | The HeliChop loads in cities only, and outside cities only units with parachutes leave it | The HeliChop loads and unloads anywhere. The Air Transport keeps the limits |
| R11 | A unit is loaded when a third of the hit points of its type is free in the carrier, and then takes a quarter: an Air Transport takes two Mech Inf | It needs and takes a quarter: three Mech Inf |
| | A unit on sentry wakes up when it sees an enemy move | It stays on sentry until the player wakes it |

## Corrected behavior

What the code of the original does and hardly means to do.

| Rule | PowerBattle | Power Deluxe |
| --- | --- | --- |
| R8 | An attack that the protected turns stop still costs the move points | A refused attack costs nothing |
| R15 | A shot that the protected turns stop still costs the shot and ammunition | A refused shot costs nothing |
| R15 | The same for a shot at units by one that may not fire from a city, such as an aircraft | A refused shot costs nothing |
| R21 | The protected turns do not stop shots at terrain without units | They stop every shot |
| R9 | Only a city of size 1 falls after the other units in it; a larger one can be destroyed before them | Every city falls last |
| R16 | The Mech Inf can hide, and then has neither attack nor defense and sees only its own hex | It can not hide |
| R17 | A bridge without a road, city, fortress or bridge beside it can be begun, and nothing comes of it | The order is refused |

## Changed values

### Unit types

Each entry is the value of the demo, then the one of Power Deluxe (`res/power_deluxe/unit_types_v2.json`). What is not listed is unchanged.

- Time is the base of the turns that a unit type takes. Attack and defense are against air, ground, sea and submarine (sub).
- The last column has factors in tenths: 10 changes nothing, 20 doubles. "Light" is for attacks on light ground units, "city" for attacks on what
  stands in a city, "ranged" for shots.

| Type | Time | Attack | Defense | Other values | Factors of the attack |
| --- | --- | --- | --- | --- | --- |
| Infantry | | | | hit points 5 -> 7 | |
| Parachute | 6 -> 7 | ground 5 -> 6 | sea 2 -> 8 | sees 2 -> 3 | city 12 -> 16 |
| AntiTank | 7 -> 8 | | ground 8 -> 9, sea 2 -> 8 | | light 2 -> 5 |
| Engineers | | | sea 2 -> 8 | | city 12 -> 20 |
| Mech Inf | 9 -> 10 | | | sees 2 -> 3 | |
| Panzer | 16 -> 14 | | sea 10 -> 12 | | light 5 -> 8 |
| H. Panzer | 18 -> 20 | | sea 12 -> 14 | | light 5 -> 7 |
| Buggy | 20 -> 26 | | sea 13 -> 15 | | light 5 -> 7 |
| Fighter | 16 -> 14 | | | | light 5 -> 7 |
| Bomber | | sea 7 -> 12 | sea 5 -> 8 | | light 5 -> 6, city 20 -> 17 |
| AtFighter | 20 -> 24 | | | | |
| AtBomber | 22 -> 26 | sea 9 -> 14 | | | city 20 -> 17 |
| Air Transport | 17 -> 14 | | | | |
| HeliChop | | | ground 12 -> 11 | sees 3 -> 4 | light 9 -> 7 |
| T.Boat | | sea 10 -> 14, sub 22 -> 6 | | | |
| Destroyer | | air 7 -> 6, ground 6 -> 8, sub 25 -> 20 | sea 10 -> 16 | | light 5 -> 7 |
| Cruiser | | air 9 -> 7, sub 10 -> 6 | sub 20 -> 16 | | light 5 -> 7 |
| Carrier | | ground 12 -> 6, sea 24 -> 10, sub 13 -> 10 | sea 24 -> 18 | | |
| BattleShip | 34 -> 38 | air 11 -> 8, sub 8 -> 4 | | | light 5 -> 7 |
| Transport | 15 -> 12 | | | | |
| Submarine | 27 -> 20 | sea 4 -> 6 | sea 4 -> 8 | | |
| Light AA | | air 4 -> 7 | air 4 -> 7 | technology 40 -> 38 | light 20 -> 10, ranged 20 -> 15 |
| Heavy AA | | air 5 -> 9, ground 8 -> 4 | air 6 -> 9 | | light 20 -> 10, ranged 20 -> 15 |
| Artillery | 17 -> 14 | sub 3 -> 1 | | | light 5 -> 7, city 10 -> 13 |
| Heavy Gun | | sub 5 -> 1 | | | light 5 -> 6, city 10 -> 12 |
| Coast Gun | 18 -> 15 | ground 4 -> 2, sub 7 -> 2 | sea 6 -> 12 | technology 42 -> 30, shots in a turn 3 -> 2 | |

What the changes are for (the reasons and measurements are in [plans/power_deluxe_balance.md](plans/power_deluxe_balance.md)):

- Anti-aircraft guns are for aircraft, and no longer the best guns against ground units.
- Tanks, aircraft and large ships do more to light ground units.
- Bombers hurt ships more and cities less; Artillery and Heavy Gun hurt cities more.
- The Carrier alone no longer beats everything, and the Submarine and the Coast Gun have a use.

### Terrain

| Defense factor of units in a city | PowerBattle | Power Deluxe |
| --- | --- | --- |
| City of size 4 | 15 | 13 |
| City of size 3 | 14 | 13 |
| City of size 2 | 13 | 12 |
| City of size 1 | 12 | 12 |

## New

### Playing with others

- Each player has a computer of their own, over a local network or the Internet. PowerBattle is played on one computer.
- Invitations that encrypt the game and keep others out.
- A player who loses the connection comes back; the host can take a player who stays away out of the game.

### Other additions

PowerBattle has none of these. Its manual asks for help with two of them, a map generator and computer players.

| Addition | What it does |
| --- | --- |
| Bots | Computer players with nine styles, from an easy builder to an early raider |
| AI agents | Language models can take a seat, by a program of its own (`power_deluxe_agent`) |
| Observing | The host watches a game of bots or agents, with all units in sight |
| Replays | A saved game can be watched again to any point |
| Map generator | One Land Mass or Free Form in three sizes; the same seed gives the same map |
| Turn Limit | When it is over, the player with the most cities wins (R19). Off at first |
| Resign | A player gives up, and the others play on (R14) |
| Show Enemy Health | The hit points of enemies in sight are shown (R22). It is chosen for each game and on at first |
| Battle Oracle and odds | The chances of any fight between two unit types, and of the attack that the pointer is on. PowerBattle shows the attack and defense values only |
| Help on the map | The area that a unit can reach, orange hexes that can hurt it, red ones that it does not come back from, lines for fuel and firing range, a question before a unit goes too far to refuel |

### Parts with another form

| Part | PowerBattle | Power Deluxe |
| --- | --- | --- |
| Saved games | Saved by hand at the end of a turn, in a file that the player names | Each hosted game is saved as it is played, and can be continued |
| What the others did | A turn begins with the combat report: the moves and fights that the player's units saw, one by one, each repeated until a key is pressed (a setting shows each once) | The recap plays them once, with buttons to go back, pause and change the speed; Reports lists them |
| Orders over several turns | A unit goes to the neighbor hex that is nearest to its target, whatever the terrain, and gives up where it can not go on | A move goes around danger, waits for own units and stops beside an enemy |
| City names | A city gets its name when it is captured, up to 11 characters; the first ones have the name of the player | Every city has a name from the start, also a free one |
| Messages | To one player, up to 22 characters, shown in the combat report of the receiver | To one player or all, up to 200 characters, at any time and at once |
| Editors | For the map, the unit types and the terrain types; the changes hold for every game | The same three. A game keeps the values that it started with, and players who join get them from the host |
| Help | One picture of the keys (H), and a manual as a text file | F1 shows the keys on a picture of the keyboard, and the manual has pictures |

## Not in Power Deluxe

- A game of several people who take turns at one program, with a password for each turn. A token that the program keeps lets a player back in instead.
- The small overview map, a click on which scrolls the large one, and the full-screen maps of the terrain, the units and the production (keys O, U and P) in two scales.
- Switches that hide and show aircraft, ground units, ships and submarines on the map of the units.
- Marking units for loading first and then loading all marked ones with one key. Each unit has a Load button.
- Keys for End Turn, for capturing a city, for loading and for the next and previous product. These are buttons and lists.
- The number of each unit and the city that made it.

## Graphics, sound and controls

### Graphics

| | PowerBattle | Power Deluxe |
| --- | --- | --- |
| Systems | Amiga | Windows, macOS, Linux, and Android tablets and phones |
| Units | Images of pixels | Vector images made from them, sharp at each zoom; cities and hexes with several units keep the images of pixels. View > Use SVG Icons turns them off |
| Terrain | One set of images | The same images; Tile Set takes others from `res/power_deluxe/tilesets/` |
| Selected unit | Blinks | Pulses. Options > Pulse Selected Unit turns the blinking on instead |
| Own unit that moves | 0.06 seconds for a hex, or slower in three steps to 0.24, by the settings file | 0.12 seconds. Options > Animate Moves and Battles turns the animation off |
| Unit of another player that moves | 0.24 seconds for a hex | The same; the speed of the recap can be changed |
| Explosion | At least 0.14 seconds | 0.28 seconds |

### Sound

The selected unit has its sound at the pitch of the Amiga, and explosions theirs; a city has the pitch that a city one size smaller has in PowerBattle. PowerBattle can turn its
sound off; the Volume is new, and that the sound follows the units that move while a game is observed.

### Controls

| | PowerBattle | Power Deluxe with keyboard and mouse |
| --- | --- | --- |
| Select a unit | Right click on it, on the map or in the panel; again for the next one in the hex | Left click |
| Move to a hex, attack a neighbor | Left click | Right click |
| Attack from afar | Right click | Right click; with Shift also at a hex without an enemy in sight |
| Unload | Right click on the unit in the panel, then a move | Click on the unit in the list, then right click on a hex |
| Move by a hex | Keypad 4 5 6 for the upper hexes, 1 2 3 for the lower ones | Keypad 7 8 9 and 4 5 6 (1 2 3 do the same as 4 5 6), U I O and J K L, or the six keys from Insert to Page Down |
| Previous and next unit | Keypad 7 and 8, or the four bracket keys | Left and Right |
| Skip a unit for the turn, sentry | Space or keypad 0, keypad period | Space, F |
| Road, field, plain | R, C, Shift and P | R, C, P |
| Fortress, bridge | F, B | T, B |
| Hide or dive | Minus | H |
| Disband | Shift and K, without a question | A button |
| Lists of units and of production | U, P | The windows Units and Cities, by buttons |
| Message | S | The window Messages, by a button |
| Scroll the map | Arrow keys, or the overview map | W A S D, or drag with the right button |
| Zoom | The key ~ changes the scale of the overview map; the large map has one scale | The wheel, comma and period, in small steps by the wheel |
| Grid | G | G |

Android has a touch interface of its own: hexagon buttons for the six directions and the commands, one and two finger gestures on the map, and vibration.
It has no map, unit or terrain editor.

## For developers and modders

- The unit and terrain types are JSON files in `res/power_deluxe/`. [power_deluxe.md](power_deluxe.md) "Definitions" tells which files a game reads and what it checks.
- The original unit types are kept for the tests of the rules, which therefore do not change with the balance. They have the values of the demo. Three things in that file are of
  Power Deluxe: the mark of the Settler as the start unit, Transport and Carrier that load anywhere, and the city types. PowerBattle has five, "City 5" to "City 1", uses the first
  four for the sizes 4 to 1, and never the last; the file has those four under the names of the sizes.
- The Missile, the Oil Rig, the Ore Mine and the RAN Mine have places in the list of types and can not be made, as in PowerBattle.
- The Grabber of PowerBattle takes new pictures of terrain and units from image files. In Power Deluxe the terrain has tile sets.

## Not certain

| Point | What is missing |
| --- | --- |
| The values of the types in 0.8037. The source keeps them in files of another format than those of the demo | The files `Unit.Def` and `Hex.Def` of October 1995. They can have other values |
| Loading outside cities. The code of 0.8037 has a flag that lets a carrier do it, and no unit of the demo has it | The same `Unit.Def`: whether ships have the flag there |
