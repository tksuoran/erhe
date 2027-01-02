# The Power Deluxe Manual for Android

Stability: experimental

<!-- The text of the manual that the Android package of power_deluxe has. doc/power_deluxe.md "The manual" tells what the bold names
and the comments in this file mean, and how it becomes manual.html. Pictures and some tables are only in the built manual.
A changed rule changes doc/power_deluxe_manual.md too. -->

Welcome to Power Deluxe<!-- version -->! Power Deluxe is a turn-based strategy game for two to four players. It is played on a
map of hexes, which are six-sided spaces. You start with a few cities. Your cities make units, and your units explore
the land, capture more cities, and fight for them. The last player left wins. You can play alone against bots, which
are computer players, or with friends who each have a device or a computer of their own.

This manual is for phones and tablets with Android. Power Deluxe for Windows, macOS, and Linux has the same rules, other
controls, and a manual of its own.

Players are called by the color of their units: White, Yellow, Blue, and Red. The host is
White. To take a place in a continued game from another device, tap the button that joins as your color.

In this manual, words in bold are names that you see on the screen: a page, a tab, or a button.

## Starting the game

Power Deluxe starts with the menu:

<!-- picture: menu: The menu. -->

- **Host Game** starts a new game, including a game against bots.
- **Join Game** takes you to a game that somebody else hosts, and back to your place in a game that you have left.
- **Continue Game** and **Replays** list the games that you have hosted. **Continue** resumes one.
- **Settings** changes the size of the text, the marks on the map, the sound, and the vibration.
- **How to Play** is a short summary of the controls.
- **Manual** opens this manual.
- On **Continue Game** and **Replays**, **Manage** beside a game lets you Archive it (out of the list, but kept under **Archived**), Email it as a file with your mail app, or Delete it for good.
- **Open Source Licenses** lists the software and files of others that the game contains, with their licenses.

The arrow at the top left of a page, **Back**, returns to the page before, and so does the back button or gesture of
Android. During a game, the button with three lines at the top left of the map opens the menu. The game goes on when you
go back.

You can hold the device upright or sideways, unless you have locked its rotation. The pictures here show a phone that is
held upright. Sideways, and on a tablet, the same buttons are beside the map:

<!-- picture: landscape: A game on a phone that is held sideways. -->

If the text is too small, open **Settings** and tap the plus button beside "UI Font Size".

## Your first game

This chapter takes you through the first few turns of a game against one bot. If you choose the settings shown here,
you get the same land and the same cities as in the pictures.

### Set it up

1. Tap **Host Game**.
2. In the **Map** list, choose **One Land Mass**. All the land is then connected, which is easiest for a first game.
3. In the **Map Size** list, choose **64x36**, the smallest map.

<!-- picture: host-game: The settings of the first game. -->

4. Tap **More Settings**, scroll down to **Seed**, and enter 63. The seed is the number from which the game makes the map.
   With a different seed, the land, the cities, and the names of the cities are different.
5. Scroll further down and tap **Add Bot**. The game opens a lobby, where the players gather before the game starts. If you
   want an easy opponent, choose Builder in the **Style** list first.

<!-- picture: lobby: The lobby with one bot. The address is for friends who want to join; a game against bots does not need it. -->

6. Tap **Start**.

### Look around

<!-- picture: first-turn: The first turn. Land that you have not explored yet is black. -->

You own two cities, Glasgow in the north and Naples in the south, and a unit of Engineers stands in each of them. If your
land looks different, compare your settings with the steps above: the map, its size, and the seed must be the same.

The map is at the top. Use two fingers to move or zoom the map. Tap a hex to select it.

Below the map is the panel. The **Unit** tab shows the selected unit and everything that it can do:

- The six large buttons are the six hexes around the unit. A yellow border means that the unit can go there.
- The smaller buttons around them are orders. You see only the orders that make sense at the moment.
- **Next** goes to the next unit that can still do something, or to a city that makes nothing. **Prev** goes back.
- **Skip** leaves the unit alone for this turn and goes to the next one.

A turn can therefore go like this: move a unit and tap **Next**, or tap **Skip**, and repeat this until you have dealt
with every unit. Then tap **End Turn** at the top of the map.

### Make units

What a city makes is called its product. In a new game your cities already have one: a city from which a ship can leave makes a T.Boat,
the others make Mech Inf. A city that makes nothing is wasted, so look at your cities first and give each the product that you want.

1. Tap Naples on the map, and then the **City** tab. It shows the city and all the products to choose from, with the number
   of turns that each one takes. The list scrolls. Each product has its own place in the list; one that the city can not
   make now is grey.

<!-- picture: city-tab: The **City** tab. Naples has the product that it started with. -->

2. Tap **Infantry**.
3. Tap **Next** until you see Glasgow, and choose **Infantry** there too.

The **Cities** button opens a table of all your cities. A city that makes nothing has a brown row. Tap its
product to choose another one, or tap its name to go to the city. This is the quickest way when you have many cities.

<!-- picture: cities: The **Cities** page. Glasgow still has the product that it started with. -->

A city can also make **None**. If a city makes nothing, **End Turn** reminds you. In the reminder, tap the name of the city to go to it, or tap
**End Anyway** to end the turn all the same.

<!-- picture: idle-cities: The reminder that one city makes nothing. -->

### Move

1. Select the Engineers in Naples: tap **Next**, or tap Naples again on the map, until the **Unit** tab shows them. Several
   units can share a hex, and a city counts as one of them; each tap on the hex selects the next one. The green area shows
   how far the Engineers can go in this turn.
2. Tap **Go To**. The button stays bright, and the game waits for a hex.
3. Tap the hex (58, 8), south of the city. The panel shows where the hex is and how long the way takes, and white dots show
   the way. If you have tapped another hex, tap again beside it.

<!-- picture: go-to: The first tap shows the way; the second tap on the same hex gives the order. -->

4. Tap the same hex again. The Engineers go as far as they can now. They remember their destination and continue on their
   own in your next turn.
5. Tap **End Turn**. The bot plays its turn, and then it is your turn again.

For a single step, tap one of the six large buttons instead.

### Take a city

On turn 2, you see something new south of your Engineers: a gray city. It is a free city, which means that nobody owns it.

<!-- picture: free-city: The gray city Tallinn is free, and the Engineers are on their way to it. The buttons at the sides are what Engineers can build here. -->

1. Select the Engineers, tap **Go To**, and tap the free city twice.
2. End your turns until the Engineers arrive, which happens on turn 4. By then, each of your cities has made its first
   Infantry.
3. With the Engineers selected, tap **Capture**.

<!-- picture: capture: The Engineers are in the free city, and the panel offers **Capture**. -->

The Engineers are gone now: they have become the city. Every city that you capture costs one unit in this way, and it is
worth the price. The city is yours, and it can make units from your next turn on. The **City** tab opens on its own, so that
you can choose a product at once.

### Go on from here

You now know everything that a turn needs: give your cities products, send your units out, and end the turn. Here is some
advice for the next turns:

- Send each new Infantry unit in a different direction to look for free cities. This map has 22 cities, and the bot is
  looking for them too.
- Keep the Engineers of your northern city. Engineers are the only units that build roads, fields, and bridges.
- Nobody can attack during the first four turns. Use them to grow. After that, keep a unit in every city that an enemy can
  reach.
- When you have a handful of cities, let the larger ones make some Panzers. These tanks are strong against foot soldiers and
  guns.

## The controls

### The map

| Finger | What it does |
| --- | --- |
| Tap | Select a hex; tap again to select the next unit in it |
| Double tap | Zoom in by one step, and from close up back out |
| Drag on the map | Scroll the map |
| Drag on the buttons of a unit | Aim at one of the six neighboring hexes, then lift to move |
| Two fingers | Move the map together or spread and pinch to zoom |
| Long press | Show what is known of the hex: its terrain, its units, and the odds of an attack |

To move a unit with a drag, open the **Unit** tab and start the drag anywhere on the part of the screen with the buttons,
also on a button. A finger that goes only a short way presses the button; one that goes further aims a move, and the button
is not pressed. Watch the arrow on the unit. To cancel, drag back toward where you started before lifting your finger.
**Move Gestures** in **Settings** turns this off.

A red arrow tells you why a move is blocked or marks an attack that needs a second tap. Orange warns of terrain damage
and purple warns of low fuel. You can cancel a risky move when the game asks for confirmation.

The map has no edge: a unit that leaves it on the right comes back on the left, and the same is true of the top and the
bottom. The yellow triangles at the edges point to the selected unit. Black hexes are unexplored. Darker hexes are out of
sight at the moment: you see the land as it was when you last saw it, but no enemy units.

A light blue dot on a unit means that the unit can still do something in this turn. A gray dot means that it is on sentry
duty. The bar below a unit shows its hit points. On a city, an amber bar above that bar shows how much of the product is
done, and a small picture shows what the product is.

### The six directions

The border of a button tells what a tap on it does:

<!-- picture: how-to-play: The meaning of the colors, on the **How to Play** page. -->

A gray button cannot be used now. Tap it, and the game tells you why.

### Orders that need a second tap

Some orders show you first what they would do. **Go To**, **Fire At**, **Demolish**, and **Unload** wait for a hex: tap the
hex to see what happens, and tap it again to give the order. An attack works in the same way with its direction button.
**Cancel** drops the order, and so does the back button of Android.

**Disband** always asks before it removes a unit.

### The tabs

- **Unit** and **City** show what you have selected. They change on their own when you select something else.
- **Reports** lists what has happened. The number on the tab counts the new reports. Tap a report to go to the place where
  it happened.
- **Game** shows the turn, your technology, and the players. It has the buttons **Resign** and **Leave Game**.

<!-- picture: game-tab: The **Game** tab. -->

- **Units** and **Cities** open tables of everything that you own. Tap a heading to sort the table, and tap a row to go to
  that unit or city. Hold the device sideways to see more columns.

<!-- picture: units: The **Units** page. -->

When several units share a hex, a button with a number such as 1/3 appears at the top of the panel. Each tap on it shows the
next of them.

### What the others did

When your turn starts, the game says **Your turn**. It tells the number of the turn, how many of your units were attacked, lost and produced since your
last turn, and how many units of each other player you saw. Tap "Ok". The game then replays what you saw the other players do since your last turn. The buttons on the
**Reports** tab control this: you can go back, play, pause, and change the speed. **Now** ends the replay. If you do not
want it to start on its own, turn off **Play Recap When My Turn Starts** in **Settings**.

<!-- picture: reports: The **Reports** tab. The buttons at the top replay the turns of the others. -->

## Turns and cities

The players take their turns one after another. During your turn, you can do things in any order, and you can take as long as
you like: human players have no time limit.

At the start of your turn, all your units get new move points and shots, your cities work on their products, and resting
units are repaired. At the end of your turn, your technology grows by one.

### Products

A city makes its product again and again until you choose a different one. How long a product takes depends on three things:

- The unit type. The tables in the next chapter give the number of turns.
- The size of the city, from 1 to 4. All cities that players start with have size 4.
- The fields near the city. Each field at most two hexes away counts, up to five fields, and each one helps half as much as
  one more point of size would. The **City** tab shows how many fields count.

You can choose only what your technology allows, and only units that can leave the city: a city with no water beside it makes
no ships. When you change the product, the city keeps half of its progress if the new unit type moves in the same way as the
old one, for example when both are ground units. Otherwise, the city starts again from nothing, and the game waits for a
second tap before it does so.

A city has room for eight units, and the city itself counts as one of them. In a full city, a finished product waits until
there is room. A player can have at most 240 units, cities included.

The button with a pencil gives a city a new name.

### Taking cities

A free city becomes yours when one of your units stands in it and you tap **Capture**. Any unit can capture a city, but the
unit is used up, so use your cheapest one. Capturing costs no move points: a unit can move in and capture in the same turn.
If the unit was carrying other units, they are set down in the city.

A newly captured city is weak: it has only 8 of its 33 hit points. Put a unit in it when an enemy is near.

To capture an enemy city, first destroy everything in it. The city itself falls last. What remains is a free city; move a
unit in and capture it.

### Repair

The following units rest at the start of your turn: units in your own cities, units that another unit carries, and cities
that make nothing. A resting unit regains hit points, terrain defense, and fuel, and it gets all of its ammunition back.
Units that are not resting must rely on luck: a unit that has lost more than a quarter of its hit points regains one in about
every second turn.

A damaged city is therefore repaired properly only while it makes nothing. The best way is a pause: tap **Pause 1**,
**Pause 2**, or **Pause 3** on the **City** tab. The city then makes nothing for that many turns, keeps its product and all
of its progress, and goes on by itself afterwards. Tap the same button again to end the pause early. If you choose **None**
as the product instead, the progress is lost.

While an enemy ground unit or ship stands next to your city at the start of your turn, the city is besieged: neither the city
nor any unit in it regains hit points by resting. Drive the enemy away first. Aircraft do not besiege a city.

<!-- table: cities -->
The built manual has a table here that shows how far a city of each size sees and how strong it is.
<!-- end of table -->

## Units

The values in the table have the following meanings:

- Technology: you can make the unit type once your technology has reached this number.
- Hit points: how much damage the unit can take before it is destroyed.
- Move points: what the unit can spend on moving in one turn. Each terrain has its own cost.
- Terrain defense: how well the unit withstands dangerous terrain.
- Sees and seen from: how many hexes away the unit can see, and from how many hexes away an enemy can see it.
- Repair: the hit points that the unit regains in each turn in which it rests.
- Cargo size: how much room the unit takes up in a carrier, which is a unit that carries others.

The tables are wide: move them sideways with a finger.

<!-- table: units -->
The built manual has a table here that lists all unit types with these values.
<!-- end of table -->

The next table has the values for fighting. An attack value is good against some kinds of units and poor against others, so
look at the column for the kind of unit that you face. "Light ground" means the unit types that move as light ground: the foot
soldiers (Infantry, Parachute, AntiTank, and Engineers) and the Mech Inf.

<!-- table: strengths -->
The built manual has a table here that lists the attack and defense of all unit types against air, ground, sea, and
submarine targets, and their shots.
<!-- end of table -->

## Moving

With **Go To**, a unit travels over several turns if the hex is far away. It finds its own way across the land that you have
explored, avoids dangerous terrain where it can, goes around other units, and never attacks on its own. It stops when an enemy
unit comes next to it. To stop it yourself, tap "Stop" beside its name.

**Sentry** puts a unit on sentry duty: **Next** and **Prev** pass over it until you wake it with the same button. A unit on sentry
duty does not wake on its own when an enemy approaches, so use sentry duty only for units far behind the front.

Outside cities, a hex holds one unit of each kind: one ground unit, one aircraft, one ship, and one submarine. In your own
cities, the kinds do not matter, only the number of units.

### Terrain

Entering a hex costs move points, and the terrain of the hex sets the cost. For aircraft, every hex costs one move point, and
they can go anywhere. Swamps, jungle, and mountains keep heavy ground units out, and heavy ships need deep water. Light ground
units can even wade along the coast.

<!-- table: terrains -->
The built manual has a table here that shows what each terrain costs, how dangerous it is, how well it protects, and which
units can enter it.
<!-- end of table -->

A name with a % sign is the broken form of a terrain: a road, bridge, field, or plain that was hit or demolished. The five
kinds of water range from "Water d", the deepest, to "Water l". "Some" in the table means that hexes with this name differ; a
long press on a hex shows the value for that hex.

### Dangerous terrain

Every terrain has a threat value, and every unit has a terrain defense value. When a ground unit or a ship enters a hex whose
threat is higher than the unit's terrain defense, the unit can lose hit points: at most one less than the difference. Each
time that happens, its terrain defense also drops by one, so a long march through forest and swamp wears a unit down. Resting
in a city or in a carrier restores terrain defense, two points in each turn.

Such hexes are orange on the map, and their direction buttons say "Risk".

### Fuel

Aircraft, ships, and submarines have a fuel tank. Each hex that such a unit enters uses one point of fuel, unless the hex is
one of your cities. An aircraft outside a city or a carrier also uses one point of fuel in every turn in which it does not
move. In your cities and in carriers, these units get fuel back.

An aircraft that runs out of fuel is destroyed. A ship that runs out of fuel is stranded.

When you select a unit with a fuel tank, an orange line shows how far its fuel takes it, and a blue line surrounds the hexes
from which it can still return to one of your cities or carriers. Red hexes are too far away for the unit to return, and
their direction buttons say "Fuel?".

<!-- picture: fuel-range: A Fighter at the edge of its range. From the hexes with the purple buttons, it cannot return. -->

If you order a move that goes too far, the game asks first. **Return to Refuel** sends the unit home, **Ignore** makes the
move anyway, and **Cancel** leaves everything as it is.

<!-- picture: low-on-fuel: The question that the game asks before a dangerous move. -->

## Fighting

Nobody can attack during the first turns of a game. The **Game** tab shows when attacks begin.

### Attacking a neighbor

The button in the direction of an enemy is red. It shows two crossed swords and the chance that you destroy the enemy. Tap it to
see more: "win" is the chance to destroy the enemy, "lose" is the chance to lose your own unit, and "Left" tells how many hit
points both will have left on average. Tap the button again to attack, or tap anything else to leave it.

<!-- picture: attack: The first tap on the red button shows the odds. The second tap attacks. -->

An attack works as follows:

- There are up to six battle rounds. In each round, the attackers strike first, and then the defenders strike back.
- Every unit in the two hexes takes part, except units that are being carried. Two units in one hex, such as a tank and an
  aircraft above it, therefore fight side by side.
- For each strike, the game draws one random number for the attack and one for the defense, each between a quarter of its value
  and the whole value. The damage is the amount by which the attack number exceeds the defense number.
- The attacker stays in its hex, even when it wins. The attack costs as many move points as moving into the enemy's hex would
  cost.
- A unit that has move points left can attack again.

Several things make a unit stronger or weaker:

- Terrain protects the ground units and ships that stand on it. A fortress doubles their defense, and mountains nearly double
  it. Aircraft and cities get no protection from terrain.
- A new unit has experience 10. It gains one point, up to 15, each time it destroys a unit whose type has at least as many hit
  points as its own type. Each point above 10 adds a tenth of the unit's normal strength to its attack and defense.
- Damage does not weaken a unit. It strikes with full force until it is destroyed.
- Aircraft, the T.Boat, and the Submarine do not fight from a city that has an owner, either when they attack or when they are
  attacked. Move them out of the city first. Because they do not defend your cities, keep a ground unit in each city.

### Shots from afar

Some unit types can fire over a distance: tanks, guns, the Submarine, most warships, and a few aircraft. Such a unit has the
button **Fire At**. Tap it: a violet line shows the range, and violet dots mark the hexes that you can fire at. Tap a hex to see
the odds, and tap it again to fire.

<!-- picture: fire-at: The H. Panzer in the city can fire at everything inside the violet line. -->

A shot strikes every unit in the target hex once, and nobody strikes back. It costs no move points, only one shot and
ammunition. A unit gets its shots back every turn, but it gets new ammunition only by resting in a city or in a carrier. If the
enemy does not see the unit that fired, the enemy does not learn which unit it was.

Guns fire farther than they can see, so let another unit go ahead and look.

You can fire at any hex in range that you have explored, even when you see no enemy there. With some luck, such a shot breaks
roads, bridges, fields, and plain, and turns jungle into forest and forest into broken plain. If a unit is hiding in the hex,
the shot strikes that unit instead.

## Special skills

### Transport

Four unit types, the carriers, carry other units:

<!-- table: carriers -->
The built manual has a table here that shows what each carrier takes, how much, and where.
<!-- end of table -->

Select the carrier and tap **Load**. If there are several units that it can take, the game asks which one. You can also select
the other unit and tap the direction button of the carrier, which then says "Load".

A loaded unit travels with its carrier, rests as it would in a city, and is safe from fights, but it is lost if its carrier is
destroyed.

<!-- picture: cargo: The Transport carries the Engineers. A tap on the button with 2/2 goes on to the next unit in the hex. -->

To unload a unit, select it: tap the button with the numbers until the panel shows the unit. Then tap a direction, or tap
**Unload** and then a neighboring hex twice.

Loading and unloading both count toward the carrier's limit for a turn.

### Hiding and diving

Foot soldiers can hide in swamps, forests, jungle, and mountains, and on bridges. A Submarine can dive in any water that is not
close to the coast. The button is "Hide" or "Dive", and "Come Up" ends it.

An enemy sees a hidden unit only from an adjacent hex. A hidden unit defends better, but it sees only one hex itself and has
fewer move points. For foot soldiers, these move points are too few for most of the places where they can hide, so they must
come up before they move on.

<!-- table: hiding -->
The built manual has a table here that shows how hiding changes each unit type.
<!-- end of table -->

### Building

A unit builds in the hex where it stands. The buttons are orange, and each one shows the number of turns that the work takes.

- **Fortress** doubles the defense of the ground units in it. Any ground unit can build a fortress, and Engineers build one
  twice as fast.
- **Road** costs few move points and is hardly dangerous. Only Engineers build roads.
- **Field** helps the cities near it make units faster. Only Engineers build fields.
- "Bridge" lets all ground units cross a coast hex. Only Engineers build bridges. A bridge must start at a road, a city, a
  fortress, or another bridge in an adjacent hex.
- **Plain** clears the hex. Most ground units can make plain.

Roads and plain are finished at once. For the others, the unit must stay and do nothing else: a move, an attack, or a shot ends
the work.

**Demolish** is for Engineers only. It breaks what stands in their own hex or in an adjacent one. A city cannot be demolished,
and neither can a hex in which a unit stands that could not stay there afterward. To blow up a bridge, wait until no unit is on
it.

## Winning and losing

A player with no units and no cities is out of the game. The last player left wins.

If you do not want to play that long, set "Turn Limit" under **More Settings** on the **Host Game** page. When that turn is
over, the player with the most cities wins. If the leading players have the same number of cities, the one with the most units
wins. If the two best players are equal in both, the game continues until one of them is ahead.

**Resign** gives up the game: your units and cities are removed, and the other players play on. If you only want to stop for the
day, tap **Leave Game** instead. The game is saved.

When you are out of the game, you can watch the other players. If you are the host, stay until the game is over, because the
game stops for everybody when you leave.

## Settings of a new game

On the **Host Game** page, you choose what kind of game it will be. Most of these are under **More Settings**:

- "Players": how many players can join. The game can start with fewer, but it needs at least two.
- "Seconds per Turn": the time limit for a turn. It applies to bots only; human players have all the time they want.
- "Coastal Cities" and "Land Cities": how many cities the map has. "Starting Cities": how many cities each player has at the
  beginning. "Minimum City Distance": the smallest distance between two cities.
- "Protected Turns": the number of turns at the beginning during which nobody can attack.
- "Starting Technology": a higher number gives you the stronger unit types sooner. "Technology Factor": 10 is normal; with 20,
  your technology counts double.
- "Production Factor": 10 is normal; with 5, everything takes half as long.
- **Show Enemy Health**: whether you see how many hit points enemy units have left.
- **Seed**: the number that determines the map, the cities, and the luck of the game. **New Seed** picks another one.

There are two kinds of maps. **One Land Mass** connects all the land. **Free Form** can be anything from islands to continents,
and **Water** sets how much of the map is sea. The three sizes are for short, medium, and long games.

**Style** sets how the next bot plays. A Builder is an easy opponent, a Raider attacks early, a Guardian defends well, and other
styles favor aircraft, tanks, guns, or ships. With "By Seed", you do not know which style you get. Bots are slow to cross water.
For a good fight, give them **One Land Mass**.

## Playing with others

Every player needs a device or a computer with the same version of Power Deluxe. Phones, tablets, and computers can play together. One
player is the host: the game runs on the host's device.

### In the same Wi-Fi

1. The host taps **Host Game** and then **Open Lobby**.
2. Each of the other players taps **Join Game**, and taps **Join** beside the host's game.
3. When everybody is in the lobby, the host taps **Start**. After that, no new player can join.

<!-- picture: join: Yellow sees White's game in the list. -->

If the game is not in the list, the host can tap **Share Invitation** in the lobby and send the text with any messaging app. The
other player copies the text and taps **Paste Invitation**. You can also type the address and the port that the lobby shows:
tap **Enter Address**. Some Wi-Fi networks for guests do not let devices reach each other; there, no player can join.

If you turn on **Require Invitation** under **More Settings** before you open the lobby, only the players whom you invite can
join, and the connection is encrypted. Without an invitation it is not, so play that way only in a network that you trust. Anyone
who has the text of an invitation can join, so send it only to the players.

### Players elsewhere

To play over the Internet, let somebody host on a computer if you can: its manual tells how to open the way through the router.
To host on a phone or a tablet, choose **Manual Port Forwarding** under **More Settings** and forward TCP port 34567 to your device
in the settings of the router. This does not work in a mobile network. Joining a game works from everywhere, also from a mobile
network.

### Using other apps during a game

When you host a game for other people, you can use other apps or turn the screen off: a notification shows that the game stays
open. Allow Power Deluxe to show notifications when Android asks, or you do not see it. The game stops for all players when you leave
the game or swipe Power Deluxe away from the list of recent apps.

In a game against bots alone, Android stops Power Deluxe some time after you have left it. Nothing is lost: the game goes on when you
come back. If Android has ended Power Deluxe meanwhile, tap **Continue Game**.

If you are not the host, you may lose the connection while you use another app. Power Deluxe comes back to the game on its own when you
return.

### When somebody is gone

If a player's connection breaks, the other players see that the player is away. The game continues, and it waits when it is that
player's turn.

<!-- picture: away: Yellow is away. The host can wait or, if Yellow stays away, remove Yellow's units and cities with **Resign Yellow**. -->

To come back after you have started Power Deluxe again, open **Join Game** and tap **Join** beside the game. Your units are as you left
them.

When the host leaves, the game stops for everybody. It is saved on the host's device, and the host can continue it later.

## Continuing a game

Every game that you host is saved while it is played. You do not have to do anything, and an old game is never overwritten.

1. The host taps **Continue Game** in the menu and **Continue** beside the game.
2. The other players tap **Join Game** and **Join** beside the game. The bots come back on their own.
3. If a player does not come, the host drops that player with a button such as **Drop Yellow**. The game can then start without
   waiting, and the player can still come back later.
4. The host taps **Start**.

<!-- picture: continue: The list of games. -->

In a game without invitations, choosing a free color is all that somebody needs to take a player's old place, so continue such games only with
people whom you trust.

## Settings

<!-- picture: settings: The first part of the **Settings** page. -->

Each change acts at once, also during a game.

- "UI Font Size" makes the text larger or smaller. **Tile Set** selects the look of the terrain, if you have more than one tile
  set.
- The switches below "Map" turn the marks on the map on and off. **Grid** draws lines between the hexes.
- **Animate Moves and Battles**, **Pulse Selected Unit**, and **Play Recap When My Turn Starts** change how the game shows what
  happens. **Warn Before Fuel Runs Out** is the question that protects your aircraft.
- **Move Gestures** lets a drag on the buttons of a unit move it.
- **Sound Effects** and "Volume" are for the sound.
- **Vibrate on Press** lets the device vibrate a little when you press a button, and "Strength" sets how much.

## When something goes wrong

- The host is not in the list: both devices must be in the same Wi-Fi, and the lobby must be open. Try **Share Invitation**.
- The host refuses you: you may have a different version of Power Deluxe. All players need the same version.
- You need an invitation: ask the host for one.
- The text or the buttons are too small: change "UI Font Size" in **Settings**. A phone that is held upright has larger buttons than
  one that is held sideways.

Power Deluxe keeps your saved games and your settings in its own storage. They are deleted when you uninstall Power Deluxe.

Report problems at <https://github.com/tksuoran/erhe/issues>. You need a free GitHub account to write a report there. Describe
what you did and what happened, and name the device and its version of Android. Everyone can read a report.
