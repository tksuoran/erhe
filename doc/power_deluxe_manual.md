# The Power Deluxe Manual

Stability: experimental

<!-- The text of the manual that the packages of power_deluxe have. doc/power_deluxe.md "The manual" tells what the bold names, the keys
and the comments in this file mean, and how it becomes manual.html. Pictures and some tables are only in the built manual. -->

Welcome to Power Deluxe<!-- version -->! Power Deluxe is a turn-based strategy game for two to four players. It is played on a
map of hexes, which are six-sided spaces. You start with a few cities. Your cities make units, and your units explore
the land, capture more cities, and fight for them. The last player left wins. You can play alone against bots, which
are computer players, or with friends who each sit at their own computer.

Power Deluxe is a new version of PowerBattle, a 1995 game for the Amiga. You do not need to know PowerBattle to play it.

In this manual, words in bold are names that you see on the screen: a window, a button, or a menu item.

## Starting the game

Unpack the whole archive that you downloaded, and start the program `power_deluxe` in the unpacked folder. Leave the other
files beside it, because the game needs them. The game writes nothing into this folder. It keeps your saved games and
your settings in a folder of your own (see [Where your files are](#where-your-files-are)).

On Linux, choose a normal folder in your home folder, not `/tmp` or a hidden folder: some browsers cannot open this
manual from there. If double-clicking the program does nothing, open a terminal in the unpacked folder and enter
`./power_deluxe`.

The first start can take a few seconds longer than later ones. On Linux and Windows, the game draws with Vulkan. If
the game does not start, install the latest driver for your graphics card first.

The **Menu** window appears:

<!-- picture: menu: The **Menu** window. -->

- **Host Game** starts a new game, including a game against bots.
- **Join Game** takes you to a game that somebody else hosts.
- **Continue Game** resumes a game that you hosted earlier.
- **Replays** plays back games that you have hosted.
- **Battle Oracle** shows how fights between unit types turn out.
- **Settings** changes the size of the text and the look of the map.
- **Manual** opens this manual. During a game, you find it under **Help > Manual**.

The three editors in the **Menu** are described in [The editors](#the-editors).

If the text is too small, open **Settings** and drag the **UI Font Size** number to the right.

## Your first game

This chapter takes you through the first few turns of a game against one bot. If you choose the settings shown here,
you get the same land and the same cities as in the pictures.

### Set it up

1. Choose **Host Game**, and enter a name in **Your Name**.
2. In the list below the word "Map", choose **One Land Mass**. All the land is then connected, which is easiest for a
   first game.
3. In the list beside it, choose **64x36**, the smallest map.
4. Enter 63 in **Seed**. The seed is the number from which the game makes the map. With a different seed, the land,
   the cities, and the names of the cities are different.

<!-- picture: host-game: The settings of the first game in the **Host Game** window. -->

5. Click **Open Lobby**. The lobby is where the players gather before the game starts.
6. Click **Add Bot**. Now there are two players. If you want an easy opponent, choose **Builder** in **Style** before
   you click **Add Bot**.

<!-- picture: lobby: The lobby with one bot. The address on the right is for friends who want to join; a game against bots does not need it. -->

7. Click **Start**.

### The controls

You can play with the mouse alone, but the keyboard is faster, and a few keys are enough for most of a turn. Press
<kbd>F1</kbd> at any time to open the **Help** window. It shows the keys on a picture of the keyboard, lists the mouse
actions, and has a link to this manual. On many laptops you hold <kbd>Fn</kbd> for <kbd>F1</kbd>; **Help > Keys and
Mouse** in the menu bar opens the window too.

<!-- picture: help: The **Help** window. Each yellow block of six keys stands for the six hexes around your unit. -->

- <kbd>Right</kbd> selects the next unit that can still do something, and <kbd>Left</kbd> selects the previous one.
  They also stop at your cities that make nothing.
  Your orders go to the selected unit.
- <kbd>U</kbd>, <kbd>I</kbd>, <kbd>O</kbd>, <kbd>J</kbd>, <kbd>K</kbd>, and <kbd>L</kbd> move the selected unit one
  hex. These six keys are arranged on the keyboard as the six hexes are arranged around the unit: <kbd>I</kbd> moves
  the unit up, for example, and <kbd>L</kbd> moves it down and to the right. If your keyboard has them,
  <kbd>Insert</kbd>, <kbd>Home</kbd>, <kbd>Page Up</kbd>, <kbd>Delete</kbd>, <kbd>End</kbd>, and <kbd>Page Down</kbd>
  do the same.
- <kbd>Space</kbd> skips the selected unit for this turn and selects the next one.

A turn can therefore go like this: move a unit and press <kbd>Right</kbd>, or skip the unit with <kbd>Space</kbd>, and
repeat this until you have dealt with every unit. The steps below use the mouse; use the keys wherever you prefer
them. [Keys](#keys) lists all of them.

### Look around

<!-- picture: first-turn: The first turn. Land that you have not explored yet is black. -->

You own two cities, one in the north and one in the south, and a unit of Engineers stands in each of them. If your
land looks different, compare your settings with the steps above: the map, its size, and the seed must be the same.

The largest window is the **Map**. To its right, **Game** shows whose turn it is, **Selection** shows what you have
selected, and **Reports** lists what has happened. Below the map, **Hex Info** describes the hex under the mouse
pointer.

To move the map, drag it with the right mouse button, or press <kbd>W</kbd>, <kbd>A</kbd>, <kbd>S</kbd>, or
<kbd>D</kbd>. To zoom, turn the mouse wheel, or press <kbd>,</kbd> or <kbd>.</kbd>.

### Make units

What a city makes is called its product. In a new game your cities already have one: a city from which a ship can leave makes a T.Boat,
the others make Mech Inf. A city that makes nothing is wasted, so look at your cities first and give each the product that you want.

The best way to choose products, especially at the start of a game, is the **Cities** window. It shows all your cities
in one table, each with its product, so you can go from one city to the next without searching the map.

1. Click **Cities** in the **Game** window. The **Cities** window opens with one row for each of your cities.

<!-- picture: first-cities: The **Cities** window on turn 1, with the products that the cities start with. -->

2. In the row of the first city, open the list in the **Product** column and choose **Infantry**. The list shows how
   many turns each unit type takes.
3. Do the same in the row of the other city. Click **Cities** again to close the window.

<!-- picture: products: The list of products. A unit type with a technology number becomes available later: your technology grows every turn until it reaches that number. -->

The **Selection** window offers a second way, which is convenient later, when you are looking at one city anyway.
Click the city on the map until the city itself, and not a unit in it, is highlighted in the list of the
**Selection** window, or click the name of the city in that list. Then open the **Product** list there.

### Move

1. Select the Engineers in your southern city: click the city until the Engineers are highlighted in the **Selection**
   window, or press <kbd>Right</kbd> until they are. Several units can share a hex, and a city counts as one of them;
   each click on the hex selects the next one. The green area shows how far the Engineers can go in this turn.

<!-- picture: move-area: The Engineers of the southern city can reach the green hexes in this turn. -->

2. Move the pointer over the land south of the city until **Hex Info** shows (58, 8), and right-click that hex, that
   is, click it with the right mouse button. The Engineers go as far as they can now. They remember their destination
   and continue on their own in your next turn.
3. Click **End Turn** in the **Game** window. The bot plays its turn, and then it is your turn again.

### Take a city

On turn 2, you see something new south of your Engineers: a gray city. It is a free city, which means that nobody
owns it.

<!-- picture: free-city: The gray city is free. The Engineers are on their way to it. -->

1. Select the Engineers and right-click the free city.
2. End your turns until the Engineers arrive, which happens on turn 4. By then, each of your cities has made its first
   Infantry.
3. With the Engineers selected, click **Capture City** in the **Selection** window.

<!-- picture: capture: The Engineers are in the free city, and the **Selection** window offers **Capture City**. You can type a new name for the city first. -->

The Engineers are gone now: they have become the city. Every city that you capture costs one unit in this way, and it
is worth the price. The city is yours, and it can make units from your next turn on. Open the **Cities** window again
and give the new city a product.

<!-- picture: cities: The **Cities** window on turn 4, just after the capture. The new city does not have a product yet. -->

If you forget, **End Turn** reminds you. In the reminder, click the name of a city to go to it, or click
**End Anyway** to end the turn all the same.

<!-- picture: idle-cities: The reminder that one city makes nothing. -->

### Go on from here

You now know everything that a turn needs: give your cities products, send your units out, and end the turn. Here is
some advice for the next turns:

- Send each new Infantry unit in a different direction to look for free cities. This map has 22 cities, and the bot is
  looking for them too.
- Keep the Engineers of your northern city. Engineers are the only units that build roads, fields, and bridges.
- Nobody can attack during the first four turns. Use them to grow. After that, keep a unit in every city that an enemy
  can reach.
- When you have a handful of cities, let the larger ones make some Panzers. These tanks are strong against foot
  soldiers and guns.
- Before you attack, point at the enemy. The game shows you the odds.

## The screen

You can drag the windows to other places and dock them beside one another. If you have closed a window, the **Window**
menu brings it back.

- **Map** shows what you know of the world. Black hexes are unexplored. Darker hexes are out of sight at the moment:
  you see the land as it was when you last saw it, but no enemy units. The map has no edge: a unit that leaves it on
  the right comes back on the left, and the same is true of the top and the bottom. The yellow triangles at the edges
  of the window point to the selected unit.
- **Game** shows the turn and your technology. Its buttons end your turn (**End Turn**), open the **Units**,
  **Cities**, and **Messages** windows, and let you leave the game.
- **Selection** shows the hex that you clicked, all the units in it, and everything that the selected unit or city
  can do.
- **Hex Info** describes the hex under the pointer: its terrain, how far away it is, which units are in it, what it
  costs to move there, and the odds of an attack.
- **Reports** lists what has happened. Click a report to go to the place where it happened. Reports of what happened
  during the other players' turns are marked as new.
- **Units** and **Cities** are tables of everything that you own. Click a column heading to sort the table, and click
  a name to go to that unit or city. In **Cities**, you can also choose the product of each city (see
  [Products](#products)).
- **Messages** is for talking with the other players.

<!-- picture: units: The **Units** window. -->

### Marks on the map

- A light blue dot on a unit means that the unit can still do something in this turn. A gray dot means that the unit
  is on sentry duty (see [Moving](#moving)).
- The bar below a unit shows its hit points. It changes from green through yellow to red as the unit loses them. On a
  city, an amber bar above that bar shows how much of the product is done, and a small picture shows what the product
  is.
- The **View** menu turns the marks on and off: **Move Point Marks**, **Health Bars**, **City Production**,
  **City Names**, and **Fuel Range**. **Use SVG Icons** draws the units with smooth lines.

### What the others did

At the start of your turn, the game replays what you saw the other players do since your last turn. This replay is
called the recap. The buttons at the top of the **Reports** window control it: you can go back, play, pause, and
change the speed. **Now** ends the recap, and so does any order that you give. If you do not want the recap to start
on its own, turn off **Options > Play Recap When My Turn Starts**.

<!-- picture: reports: What Bob sees after Ann's turn. The buttons at the top replay it. -->

## Turns and cities

The players take their turns one after another. During your turn, you can do things in any order, and you can take as
long as you like: human players have no time limit.

At the start of your turn, all your units get new move points and shots, your cities work on their products, and
resting units are repaired. At the end of your turn, your technology grows by one.

### Products

A city makes its product again and again until you choose a different one. To choose, use the **Product** column of
the **Cities** window or, for a single city, the **Product** list of the **Selection** window. The **Cities** window
is the better way at the start of a game and whenever several cities need a product: it shows all your cities in one
table, each with its product, its progress, and the number of turns until the product is ready.

How long a product takes depends on three things:

- The unit type. The tables in the next chapter give the number of turns.
- The size of the city, from 1 to 4. All cities that players start with have size 4.
- The fields near the city. Each field at most two hexes away counts, up to five fields, and each one helps half as
  much as one more point of size would. The **Selection** window shows how many fields count and what they save.

You can choose only what your technology allows, and only units that can leave the city: a city with no water beside
it makes no ships. When you change the product, the city keeps half of its progress if the new unit type moves in the
same way as the old one, for example when both are ground units. Otherwise, the city starts again from nothing. The
list shows what the city would keep.

A city has room for eight units, and the city itself counts as one of them. In a full city, a finished product waits
until there is room. A player can have at most 240 units, cities included.

### Taking cities

A free city becomes yours when one of your units stands in it and you click **Capture City**. Any unit can capture a
city, but the unit is used up, so use your cheapest one. Capturing costs no move points: a unit can move in and
capture in the same turn. If the unit was carrying other units, they are set down in the city.

A newly captured city is weak: it has only 8 of its 33 hit points. Put a unit in it when an enemy is near.

To capture an enemy city, first destroy everything in it. The city itself falls last. What remains is a free city;
move a unit in and capture it.

### Repair

The following units rest at the start of your turn: units in your own cities, units that another unit carries (see
[Transport](#transport)), and cities that make nothing. A resting unit regains hit points, terrain defense, and fuel,
and it gets all of its ammunition back. Units that are not resting must rely on luck: a unit that has lost more than a
quarter of its hit points regains one in about every second turn.

A damaged city is therefore repaired properly only while it makes nothing. The best way is a pause: select the city and
click **Pause 1**, **Pause 2**, or **Pause 3** in the **Selection** window, or choose the turns in the **Pause** column of the
**Cities** window. The city then makes nothing for that many
turns, keeps its product and all of its progress, and goes on by itself afterwards. Click the same button again to end
the pause early. If you choose **None** as the product instead, the progress is lost.

A city can be besieged. While an enemy ground unit or ship stands next to your city at the start of your turn, neither
the city nor any unit in it regains hit points by resting. Drive the enemy away first. Aircraft do not besiege a city.

<!-- table: cities -->
The built manual has a table here that shows how far a city of each size sees and how strong it is.
<!-- end of table -->

## Units

Click a unit to see its values in the **Selection** window. The values have the following meanings:

- Technology: you can make the unit type once your technology has reached this number.
- Hit points: how much damage the unit can take before it is destroyed.
- Move points: what the unit can spend on moving in one turn. Each terrain has its own cost.
- Terrain defense: how well the unit withstands dangerous terrain (see [Dangerous terrain](#dangerous-terrain)).
- Sees and seen from: how many hexes away the unit can see, and from how many hexes away an enemy can see it.
- Repair: the hit points that the unit regains in each turn in which it rests.
- Cargo size: how much room the unit takes up in a carrier, which is a unit that carries others.

<!-- table: units -->
The built manual has a table here that lists all unit types with these values.
<!-- end of table -->

The next table has the values for fighting. An attack value is good against some kinds of units and poor against
others, so look at the column for the kind of unit that you face. "Light ground" means the unit types that move as
light ground: the foot soldiers (Infantry, Parachute, AntiTank, and Engineers) and the Mech Inf.

<!-- table: strengths -->
The built manual has a table here that lists the attack and defense of all unit types against air, ground, sea, and
submarine targets, and their shots.
<!-- end of table -->

**Disband** in the **Selection** window removes a unit for good, together with everything that it carries. Disbanding
is useful when you have reached the limit of 240 units.

## Moving

Select a unit and right-click a hex. If the hex is far away, the unit travels there over several turns. It finds its
own way across the land that you have explored, avoids dangerous terrain where it can, goes around other units, and
never attacks on its own. It stops when an enemy unit comes next to it. To stop it yourself, right-click the unit's
own hex or press <kbd>X</kbd>.

You can also move a unit one hex at a time, either with the six keys described in [The controls](#the-controls) or
with the number pad: <kbd>Keypad 7</kbd>, <kbd>Keypad 8</kbd>, and <kbd>Keypad 9</kbd> are the three upper hexes, and
<kbd>Keypad 4</kbd>, <kbd>Keypad 5</kbd>, and <kbd>Keypad 6</kbd> the three lower ones. <kbd>Keypad 1</kbd>,
<kbd>Keypad 2</kbd>, and <kbd>Keypad 3</kbd> do the same as the row above them.

<kbd>Space</kbd> skips a unit for one turn only. <kbd>F</kbd> puts a unit on sentry duty: <kbd>Right</kbd> and
<kbd>Left</kbd> pass over the unit until you wake it with <kbd>F</kbd>. A unit on sentry duty does not wake on its own
when an enemy approaches, so use sentry duty only for units far behind the front.

### Who fits into a hex

Outside cities, a hex holds one unit of each kind: one ground unit, one aircraft, one ship, and one submarine. In your
own cities, the kinds do not matter, only the number of units.

### Terrain

Entering a hex costs move points, and the terrain of the hex sets the cost. For aircraft, every hex costs one move
point, and they can go anywhere. Swamps, jungle, and mountains keep heavy ground units out, and heavy ships need deep
water. Light ground units can even wade along the coast.

<!-- table: terrains -->
The built manual has a table here that shows what each terrain costs, how dangerous it is, how well it protects, and
which units can enter it.
<!-- end of table -->

A name with a % sign is the broken form of a terrain: a road, bridge, field, or plain that was hit or demolished. The
five kinds of water range from "Water d", the deepest, to "Water l". "Some" in the table means that hexes with this
name differ; **Hex Info** shows the value for each hex.

### Dangerous terrain

Every terrain has a threat value, and every unit has a terrain defense value. When a ground unit or a ship enters a
hex whose threat is higher than the unit's terrain defense, the unit can lose hit points: at most one less than the
difference. Each time that happens, its terrain defense also drops by one, so a long march through forest and swamp
wears a unit down. Resting in a city or in a carrier restores terrain defense, two points in each turn.

Such hexes are orange when you select the unit. Red hexes mark a different danger, which the next section explains.

### Fuel

Aircraft, ships, and submarines have a fuel tank. Each hex that such a unit enters uses one point of fuel, unless the
hex is one of your cities. An aircraft outside a city or a carrier also uses one point of fuel in every turn in which
it does not move. In your cities and in carriers, these units get fuel back.

An aircraft that runs out of fuel is destroyed. A ship that runs out of fuel is stranded.

The game helps you keep an eye on fuel. When you select a unit with a fuel tank, an orange line shows how far its fuel
takes it, and a blue line surrounds the hexes from which it can still return to one of your cities or carriers. Red
hexes are too far away for the unit to return.

<!-- picture: fuel-range: A Fighter far from home. The blue line ends just in front of it: from the red hexes, it cannot return. -->

If you order a move that goes too far, the game asks first. **Return to Refuel** sends the unit home, **Ignore** makes
the move anyway, and **Cancel** leaves everything as it is.

<!-- picture: low-on-fuel: The question that the game asks before a dangerous move. -->

## Fighting

Nobody can attack during the first turns of a game. The **Game** window shows when attacks begin.

### Attacking a neighbor

An enemy unit next to your selected unit has a red border. Point at it to see the odds in **Hex Info** and in the
**Selection** window. Green text means that the enemy has more to fear; red text means that you do. Right-click the
enemy to attack.

<!-- picture: attack: The H. Panzer can attack the enemy unit with the red border, or fire at the city with the violet border. -->

<!-- picture: odds: The odds in the **Selection** window. This attack will destroy neither unit, but it will hurt the enemy much more than you. -->

An attack works as follows:

- There are up to six battle rounds. In each round, the attackers strike first, and then the defenders strike back.
- Every unit in the two hexes takes part, except units that are being carried. Two units in one hex, such as a tank
  and an aircraft above it, therefore fight side by side.
- For each strike, the game draws one random number for the attack and one for the defense, each between a quarter of
  its value and the whole value. The damage is the amount by which the attack number exceeds the defense number.
- The attacker stays in its hex, even when it wins. The attack costs as many move points as moving into the enemy's
  hex would cost.
- A unit that has move points left can attack again.

Several things make a unit stronger or weaker:

- Terrain protects the ground units and ships that stand on it. A fortress doubles their defense, and mountains nearly
  double it. Aircraft and cities get no protection from terrain.
- A new unit has experience 10. It gains one point, up to 15, each time it destroys a unit whose type has at least as
  many hit points as its own type. Each point above 10 adds a tenth of the unit's normal strength to its attack and
  defense.
- Damage does not weaken a unit. It strikes with full force until it is destroyed.
- Aircraft, the T.Boat, and the Submarine do not fight from a city that has an owner, either when they attack or when
  they are attacked. Move them out of the city first. Because they do not defend your cities, keep a ground unit in
  each city.

### Shots from afar

Some unit types can fire over a distance: tanks, guns, the Submarine, most warships, and a few aircraft. When you
select a unit that can fire, a violet line shows its range, and every enemy unit that you see within the range has a
violet border. Right-click such an enemy to fire at it. An enemy next to the unit is attacked in the usual way
instead.

<!-- picture: fire-range: The Artillery in the city can reach everything inside the violet line. -->

A shot strikes every unit in the target hex once, and nobody strikes back. It costs no move points, only one shot and
ammunition. A unit gets its shots back every turn, but it gets new ammunition only by resting in a city or in a
carrier. If the enemy does not see the unit that fired, the enemy does not learn which unit it was.

Guns fire farther than they can see, so let another unit go ahead and look.

Hold <kbd>Shift</kbd> to fire at any hex in range that you have explored, even when you see no enemy there. With some
luck, such a shot breaks roads, bridges, fields, and plain, and turns jungle into forest and forest into broken plain.
**Hex Info** shows the chance. If a unit is hiding in the hex, the shot strikes that unit instead.

### The Battle Oracle

The **Battle Oracle** compares every unit type with every other. The rows are the attackers, the columns are the
defenders, and each number is the chance that the attacker destroys the defender in one attack. Blue is good for the
attacker. Click a number to see how it comes about. Click the name of a unit type to see what beats it, which is worth
knowing before you choose your next product. **Ranged Attacks** shows the same for shots.

<!-- picture: oracle: The **Battle Oracle**. The details show what happens when an H. Panzer attacks Infantry. -->

You can also open the **Battle Oracle** during a game. **Close** takes you back.

## Special skills

### Transport

Four unit types, the carriers, carry other units:

<!-- table: carriers -->
The built manual has a table here that shows what each carrier takes, how much, and where.
<!-- end of table -->

Select the carrier. For every unit in its hex or next to it that it can take, the **Selection** window has a button,
such as **Load Engineers**. A loaded unit travels with its carrier, rests as it would in a city, and is safe from
fights, but it is lost if its carrier is destroyed.

<!-- picture: cargo: The Transport is carrying the Engineers. To unload them, click them in the list. -->

To unload a unit, click it in the list of the **Selection** window. Green dots mark the hexes to which it can go.
Right-click one of them.

Loading and unloading both count toward the carrier's limit for a turn.

### Hiding and diving

Foot soldiers can hide in swamps, forests, jungle, and mountains, and on bridges. A Submarine can dive in any water
that is not close to the coast. Press <kbd>H</kbd>, or click **Hide** or **Dive**. Press <kbd>H</kbd> again or click
**Come Up** to stop hiding or to surface.

An enemy sees a hidden unit only from an adjacent hex. A hidden unit defends better, but it sees only one hex itself
and has fewer move points. For foot soldiers, these move points are too few for most of the places where they can
hide, so they must come up before they move on.

<!-- table: hiding -->
The built manual has a table here that shows how hiding changes each unit type.
<!-- end of table -->

### Building

A unit builds in the hex where it stands. Use the buttons in the **Selection** window or the keys listed in
[Keys](#keys). The number on a button is the number of turns that the work takes.

<!-- picture: road: Engineers have built a road and a fortress. -->

- **Fortress** doubles the defense of the ground units in it. Any ground unit can build a fortress, and Engineers
  build one twice as fast.
- **Road** costs few move points and is hardly dangerous. Only Engineers build roads.
- **Field** helps the cities near it make units faster. Only Engineers build fields.
- **Bridge** lets all ground units cross a coast hex. Only Engineers build bridges. A bridge must start at a road, a
  city, a fortress, or another bridge in an adjacent hex.
- **Plain** clears the hex. Most ground units can make plain.

Roads and plain are finished at once. For the others, the unit must stay and do nothing else: a move, an attack, or a
shot ends the work.

**Demolish** is for Engineers only. It breaks what stands in their own hex or in an adjacent one: click the button and
then the hex. A city cannot be demolished, and neither can a hex in which a unit stands that could not stay there
afterward. To blow up a bridge, wait until no unit is on it.

## Winning and losing

A player with no units and no cities is out of the game. The last player left wins.

<!-- picture: victory: The end of a game. -->

If you do not want to play that long, set **Turn Limit** in the **Host Game** window. When that turn is over, the
player with the most cities wins. If the leading players have the same number of cities, the one with the most units
wins. If the two best players are equal in both, the game continues until one of them is ahead.

**Resign** gives up the game: your units and cities are removed, and the other players play on. If you only want to
stop for the day, choose **Leave Game** instead. The game is saved.

When you are out of the game, you can watch the other players. If you are the host, stay until the game is over,
because the game stops for everybody when you leave.

## Settings of a new game

In the **Host Game** window, you choose what kind of game it will be:

- **Player Limit**: how many players can join. The game can start with fewer, but it needs at least two.
- **Seconds per Turn**: the time limit for a turn. It applies to bots only; human players have all the time they
  want.
- **Coastal Cities** and **Land Cities**: how many cities the map has. **Starting Cities**: how many cities each
  player has at the beginning. **Minimum City Distance**: the smallest distance between two cities.
- **Protected Turns**: the number of turns at the beginning during which nobody can attack.
- **Starting Technology**: a higher number gives you the stronger unit types sooner. **Technology Factor**: 10 is
  normal; with 20, your technology counts double.
- **Production Factor**: 10 is normal; with 5, everything takes half as long.
- **Show Enemy Health**: whether you see how many hit points enemy units have left.
- **Seed**: the number that determines the map, the cities, and the luck of the game. **New Seed** picks another one.

There are three choices for the map. **One Land Mass** connects all the land. **Free Form** can be anything from
islands to continents, and **Water** sets how much of the map is sea. **Map from the Map Editor** is the map that you
have drawn yourself (see [The editors](#the-editors)). The three sizes are for short, medium, and long games.

### Bots

**Add Bot** adds a computer player, even to a game with friends. **Style** sets how the next bot plays. A Builder is
an easy opponent, a Raider attacks early, a Guardian defends well, and other styles favor aircraft, tanks, guns, or
ships. With **By Seed**, you do not know which style you get.

Bots are slow to cross water. For a good fight, give them **One Land Mass**.

## Playing with others

Every player needs a computer with the same version of Power Deluxe. One player is the host: the game runs on the host's
computer.

### In the same house

1. The host chooses **Host Game**, sets **Player Limit**, and clicks **Open Lobby**. The lobby shows one or more
   addresses, such as 192.168.1.5, and a port.
2. Each of the other players chooses **Join Game**. When the window lists the game as an open one in your network,
   they enter a name and click **Join** beside it. Otherwise each enters a name, one of these addresses, and the port,
   and clicks **Join**.
3. When everybody is in the lobby, the host clicks **Start**. After that, no new player can join.

<!-- picture: join: Bob joins the game at the address that the host's lobby shows. -->

If nobody can connect, the most likely cause is a firewall on the host's computer. The firewall must let other
computers in on TCP port 34567. If Windows asks about this, allow private networks. On a Linux system with the `ufw`
firewall, this command opens the port: `sudo ufw allow 34567/tcp`. The other players do not need to open anything.

### Invitations

If you turn on **Require Invitation** before you open the lobby, only the players whom you invite can join. The
connection is then encrypted. Without an invitation it is not, so play that way only on a network that you trust.

The lobby has a **Copy Invitation** button beside each address. Click the button, and paste the text into a
message to your friends. They paste it into the **Invitation** field of their **Join Game** window, which fills in
everything else, and click **Join**. Anyone who has the text can join, so send it only to the players.

### Players elsewhere

To play over the Internet, the host's router must let the other players in. There are two ways to arrange this, and
both require an invitation:

- **Open to the Internet**: Power Deluxe asks your router to open the port for as long as the game lasts. The router must
  allow this. In its settings, the feature is called UPnP or NAT-PMP.
- **Manual Port Forwarding**: you open the port yourself in the settings of the router. This way is safer, because
  with UPnP any program or device on your network can open ports.

To forward the port by hand, follow these steps:

1. In the settings of the router, give your computer a fixed address.
2. Look for "port forwarding" or "virtual server", and add one rule: TCP, port 34567, to the address of your computer,
   port 34567.
3. Look up the public address of the router. If it starts with 10, 192.168, 172.16 to 172.31, or 100.64 to 100.127,
   this way does not work with your connection. Ask your Internet provider for a public address, or let another player
   host.
4. In **Host Game**, choose **Manual Port Forwarding**, enter that address in **Public Address**, and open the lobby.
   Use the lower **Copy Invitation** button.
5. Turn the rule off again when you are not playing.

Power Deluxe cannot check whether the port is really open. Ask a friend to try.

<!-- picture: invitation: A lobby with invitations. The upper button is for your own network, and the lower one is for players elsewhere. -->

### When somebody is gone

If a player's connection breaks, the other players see that the player is away. The game continues, and it waits when
it is that player's turn.

<!-- picture: away: Bob is away. The host can wait or, if Bob stays away, remove Bob's units and cities with **Resign Bob**. -->

To come back, use the rejoin button of the **Game** window. If you have started Power Deluxe again, you find the game in the
**Join Game** window: click **Join** beside it. Your units are as you left them, and they still have their orders to go somewhere and their sentry duty.

When the host leaves, the game stops for everybody. It is saved on the host's computer, and the host can continue it
later.

### Messages

Click **Messages** in the **Game** window. Choose who receives the message, type it, and press Enter. You can write at
any time, even when it is not your turn. Bots do not answer.

<!-- picture: messages: Messages between Ann and Bob. -->

### Watching bots

In **Host Game**, choose **Observe** instead of **Play**, add two or more bots, and start the game. You see the whole
map and watch the bots fight. This works only as long as no human plays in the game.

## Continuing and watching again

Every game that you host is saved while it is played. You do not have to do anything, and an old game is never
overwritten.

To continue a game, follow these steps:

1. The host chooses **Continue Game** in the **Menu** and clicks **Continue** beside the game.
2. The other players choose **Join Game** and use the same names as before. The bots come back on their own.
3. If a player does not come, the host drops that player with a button such as **Drop Bob**. The game can then start
   without waiting, and the player can still come back later.
4. The host clicks **Start**.

<!-- picture: continue: The game between Ann and Bob continues when Bob is back. -->

In a game without invitations, a name is all that somebody needs to take a player's old place, so continue such games
only with people whom you trust.

**Replays** in the **Menu** lists all the games that you have hosted. **Open** shows a game from the beginning, with
the units of all players.

<!-- picture: replays: The list of games in the **Replays** window. -->

The buttons in the **Replay** window go backward and forward by one command, one player, or one turn, and they jump to
the next battle or the next captured city. You can also click anywhere on the line that represents the whole game, and
you can choose to see the game through the eyes of one player.

<!-- picture: replay: A game between two bots, viewed at its midpoint. -->

## Keys

The keys work whenever you are not typing text and no question is open.

| Key | What it does |
| --- | --- |
| <kbd>Right</kbd> <!-- keys: Game.select_next_unit --> | Select the next unit that can still do something, or city that makes nothing |
| <kbd>Left</kbd> <!-- keys: Game.select_previous_unit --> | Select the previous one |
| <kbd>Space</kbd> <!-- keys: Game.skip_unit --> | Skip the unit for this turn |
| <kbd>F</kbd> <!-- keys: Game.sentry --> | Put the unit on sentry duty, or wake it |
| <kbd>X</kbd> <!-- keys: Game.cancel_orders --> | Cancel the unit's order to go somewhere |
| <kbd>I</kbd> <kbd>Home</kbd> <kbd>Keypad 8</kbd> <!-- keys: Game.move_unit_n --> | Move up |
| <kbd>O</kbd> <kbd>Page Up</kbd> <kbd>Keypad 9</kbd> <!-- keys: Game.move_unit_ne --> | Move up and to the right |
| <kbd>L</kbd> <kbd>Page Down</kbd> <kbd>Keypad 6</kbd> <kbd>Keypad 3</kbd> <!-- keys: Game.move_unit_se --> | Move down and to the right |
| <kbd>K</kbd> <kbd>End</kbd> <kbd>Keypad 5</kbd> <kbd>Keypad 2</kbd> <!-- keys: Game.move_unit_s --> | Move down |
| <kbd>J</kbd> <kbd>Delete</kbd> <kbd>Keypad 4</kbd> <kbd>Keypad 1</kbd> <!-- keys: Game.move_unit_sw --> | Move down and to the left |
| <kbd>U</kbd> <kbd>Insert</kbd> <kbd>Keypad 7</kbd> <!-- keys: Game.move_unit_nw --> | Move up and to the left |
| <kbd>H</kbd> <!-- keys: Game.toggle_mode --> | Hide or dive, or come up again |
| <kbd>R</kbd> <!-- keys: Game.build_road --> | Build a road |
| <kbd>T</kbd> <!-- keys: Game.build_fortress --> | Build a fortress |
| <kbd>B</kbd> <!-- keys: Game.build_bridge --> | Build a bridge |
| <kbd>C</kbd> <!-- keys: Game.build_field --> | Build a field |
| <kbd>P</kbd> <!-- keys: Game.build_plain --> | Make plain |
| <kbd>M</kbd> <!-- keys: Game.demolish --> | Demolish; then click the hex, or press the key again for the unit's own hex |
| <kbd>Escape</kbd> <!-- keys: Game.cancel_demolition --> | Cancel the demolition |
| <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> <!-- keys: Map.scroll_up Map.scroll_left Map.scroll_down Map.scroll_right --> | Scroll the map |
| <kbd>,</kbd> <kbd>.</kbd> <!-- keys: Map.zoom_in Map.zoom_out --> | Zoom in and out |
| <kbd>G</kbd> <!-- keys: Map.grid_cycle --> | Show one of two grids, or none |
| <kbd>Space</kbd> <!-- keys: Map_editor.toggle_tile_set --> | In the map editor, switch between the classic tile sets |
| <kbd>F1</kbd> <!-- keys: Help.toggle --> | Open or close the **Help** window |

The mouse does the following:

| Mouse | What it does |
| --- | --- |
| Click | Select a hex; click again to select the next unit in it |
| Right-click | Move, attack, fire, or unload |
| <kbd>Shift</kbd> and right-click | Fire at any hex in range; Engineers demolish the hex instead |
| Drag with the right button | Move the map |
| Mouse wheel | Zoom |

## Settings and sound

<!-- picture: settings: The **Settings** window. -->

**UI Font Size** makes the text, and with it all the windows, larger or smaller. **Tile Set** selects the look of the
terrain, if you have more than one tile set.

The **Options** menu has the other settings: **Sound Effects** and **Volume**, **Animate Moves and Battles**,
**Pulse Selected Unit**, and **Warn Before Fuel Runs Out**.

**Help > Open Source Licenses**, or the button of the same name in the menu, lists the software and files of others that
the game contains, with their licenses.

## The editors

You can change the game itself. The editors are tools for the curious, and they offer little comfort: they overwrite
without asking, and they have no undo.

**Map Editor**: choose a terrain in the **Terrain Palette**, and paint with the left mouse button. **Save Map** and
**Load Map** in the **Map Tool** window write a map to a file and read it back. **Generator** makes a new map from
numbers. To play on your map, go back to the **Menu**, choose **Host Game**, and choose **Map from the Map Editor**
there.

<!-- picture: map-editor: The **Map Editor**. -->

**Unit Editor** and **Terrain Editor**: these are tables of all the values that this manual describes. **Save** keeps
your changes for the next start of the program. New games use the changed values, and players who join get them from
the host. Games that you have already started keep their own values.

## When something goes wrong

- The host is not found: check the address and the port, and make sure that the lobby is open. Then check the host's
  firewall and, if you play over the Internet, the host's router.
- The host refuses you: you may have a different version of Power Deluxe. All players need the same version.
- You need an invitation: ask the host for one.
- A window is gone: look in the **Window** menu.

### Where your files are

Your saved games, your settings, and the log are in one folder:

| System | Folder |
| --- | --- |
| Linux | `~/.local/share/erhe/power_deluxe` |
| Windows | `%LOCALAPPDATA%\erhe\power_deluxe` |
| macOS | `~/Library/Application Support/erhe/power_deluxe` |

The saved games are in `state/power_deluxe/recordings` inside it. If you delete the whole folder, Power Deluxe starts as it
did on the first day.

### Reporting a problem

Report problems at <https://github.com/tksuoran/erhe/issues>. You need a free GitHub account to write a report there.

Describe what you did and what happened, and attach the file `logs/log.txt` from that folder. Copy the file before you
start Power Deluxe again, because every start begins a new log. If the problem occurred in a game, attach the saved game
too: with it, other people can see the whole game. Everyone can read a report and its files, and a saved game contains
the names of the players and all the messages that they wrote. Leave it out if they should not be public.
