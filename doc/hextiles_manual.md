# The manual of hextiles

Stability: experimental

<!-- The text of the manual that the packages of hextiles have. doc/hextiles.md "The manual" tells what the bold names, the keys
and the comments in this file mean, and how it becomes manual.html. Pictures and some tables are only in the built manual. -->

Welcome to hextiles<!-- version -->! It is a turn based strategy game on a map of hexes, for two to four players. You start with
a few cities. Your cities make units, your units explore the land, take more cities and fight for them, and the last player
who is left wins. You can play alone against bots, or with friends who each sit at their own computer.

The game is a new version of PowerBattle, a game for the Amiga from 1995. You need to know nothing of it.

In this manual a word in bold is one that you find on the screen: a window, a button or a menu.

## Starting the game

Unpack the whole archive that you downloaded, and start the program `hextiles` in the unpacked directory. Leave the other files
beside it, since the game needs them. The game writes nothing into this directory. It keeps your games and settings in a
directory of your own ("Where your files are" at the end).

If a double click does nothing on Linux, open a terminal in that directory and enter `./hextiles`.

The first start can take a few seconds longer than the later ones. On Linux and Windows the game draws with Vulkan, so if it
does not start, first install the newest driver of your graphics card.

You see the **Menu**:

<!-- picture: menu: The Menu window. -->

- **Host Game** starts a new game, also one against bots.
- **Join Game** takes you to a game that somebody else hosts.
- **Continue Game** goes on with a game that you hosted earlier.
- **Replays** shows finished games again.
- **Battle Oracle** tells how fights between the types of units go.
- **Settings** has the size of the text and the look of the map.
- **Manual** opens this text. During a game you find it at **Help > Manual**.

If the text is too small for you, drag the number at **UI Font Size** in **Settings** to the right.

## Your first game

Let us play the first turns together, against one bot. When you choose the same settings as
here, you get the same land and the same cities as in the pictures. With another seed the land, the cities and their names
are others.

### Set it up

1. Choose **Host Game**, and enter a name at **Your Name**.
2. In the list below the word "Map" choose **One Land Mass**. All land is connected then, which is easiest at the beginning.
3. In the list beside it choose **64x36**, the smallest map.
4. Enter 63 at **Seed**. The seed is the number from which the game makes the map.

<!-- picture: host-game: The settings of the first game in the **Host Game** window. -->

5. Click **Open Lobby**. In the lobby the players gather before the game starts.
6. Click **Add Bot**. Now there are two of you. If you want an easy opponent, choose **Builder** at **Style** before you
   click.

<!-- picture: lobby: The lobby with one bot. The address on the right is for friends who join; a game against bots needs none. -->

7. Click **Start**.

### Look around

<!-- picture: first-turn: The first turn. The land that you do not know yet is black. -->

You own two cities, one in the north and one in the south, and in each of them stands a unit of Engineers. If your land looks
different, look at the choices above again: the map, its size and the seed have to be the same. The largest window is the
**Map**. On the right, **Game** says whose turn it is, **Selection** has what you clicked, and **Reports** tells what happened.
**Hex Info** below the map describes the hex under the mouse pointer.

Move the map by dragging it with the right mouse button. Zoom with the mouse wheel.

### Make units

A city that makes nothing is a waste, so this comes first.

1. Click your southern city on the map. A city with a unit in it is a stack: the first click selects one of them, and the next
   click on the same hex the next one. Click until the city is marked in the list of the **Selection** window. You can click its
   name there too.
2. Open the list **Product** and choose **Infantry**. The list tells how many turns each type takes.
3. Do the same in your northern city.

<!-- picture: products: The list of products. Types with a technology number come later in the game, when your technology has grown to that number. -->

### Move

1. Click the southern city until its Engineers are selected. The green area shows how far they come in this turn.

<!-- picture: move-area: The Engineers of the southern city can go to the green hexes in this turn. -->

2. Move the pointer over the land south of the city until **Hex Info** says (58, 8), and click that hex with the right mouse
   button. The Engineers walk as far as they can now. They remember where they are going, and walk on by themselves in your next
   turn.
3. Click **End Turn** in the **Game** window. The bot plays, and then it is your turn again.

### Take a city

In the second turn you see something new south of your Engineers: a gray city. It is a free city, which nobody owns.

<!-- picture: free-city: The gray city is free. The Engineers are on their way. -->

1. Select the Engineers and click the free city with the right mouse button.
2. End your turns until they are there. That is in turn 4. Meanwhile your cities have made their first Infantry.
3. With the Engineers selected, click **Capture City** in the **Selection** window.

<!-- picture: capture: The Engineers stand in the free city, and **Capture City** is there. You can type a new name for the city first. -->

The Engineers are gone now: they have become the city. That is the price of each city that you take, and it is worth it. The
city is yours, and it can make units from the next turn on.

If you forget to give it a product, **End Turn** reminds you. Click the name of the city to go there, or **End Anyway**.

<!-- picture: idle-cities: One city has nothing to do. -->

### Go on from here

You know all that a turn needs now: give your cities products, send your units out, end the turn. Some advice for
the next turns:

- Send each new Infantry in another direction to look for free cities. There are 22 cities on this map, and the bot looks for
  them too.
- Keep the Engineers of your northern city. They are the only unit that builds roads, fields and bridges.
- In the first four turns nobody can attack. Use them to grow. Later, keep a unit in each city that the enemy can reach.
- When you have a handful of cities, let the big ones make some Panzers. They are strong against soldiers and guns.
- Before you attack, point at the enemy. The game tells you the odds.

## The screen

You can drag the windows to other places and dock them beside each other. If you closed one, the **Window** menu brings it
back.

- **Map** shows what you know. Black hexes are unexplored. Darker hexes are out of sight now, so you see the land as it
  was when you last saw it, and no enemies. The map has no edge: who leaves it on the right comes back on the left, and the same
  holds for top and bottom. The yellow triangles at the sides of the window point to the selected unit.
- **Game** has the turn, your technology, **End Turn**, the buttons for the lists of your **Units** and **Cities**, and the ways out
  of the game.
- **Selection** has the hex that you clicked and all units in it, and everything that the selected unit or city can do.
- **Hex Info** describes the hex under the pointer: its terrain, how far it is, who stands there, what it costs to go there, and
  the odds of an attack.
- **Reports** lists what happened. Click a report to go to its place. What came during the turns of the others is marked as new.
- **Units** and **Cities** are tables of all that you have. Click the head of a column to sort them, and a name to
  go there. In **Cities** you can also change what each city makes.
- **Messages** is for talking with the other players.

<!-- picture: cities: The **Cities** window. -->

<!-- picture: units: The **Units** window. -->

### Marks on the map

- A light blue dot at a unit: it can still do something in this turn. A gray dot: it is on sentry.
- The bar below a unit: its hit points, from green over yellow to red. At a city, the amber bar above it shows how
  much of its product is done, and the small picture what it will be.
- The **View** menu turns each of these on and off: **Move Point Marks**, **Health Bars**, **City Production**,
  **City Names** and **Fuel Range**. **Use SVG Icons** draws the units with smooth lines.

### What the others did

At the start of your turn the game shows you again what you saw of the others since your last turn. You can control this at the top
of the **Reports** window: go back, play, pause, change the speed. **Now** ends it, and so does any order that you give.
If you do not want it to start by itself, turn off **Options > Play Recap When My Turn Starts**.

<!-- picture: reports: What Bob sees after a turn of Ann. The buttons at the top play it again. -->

## Turns and cities

The players take their turns one after the other. In your turn you can do things in any order, and nothing is lost when you take
your time: a human player has no time limit.

At the start of your turn all your units get new move points and shots, your cities work on their products, and units
that rest are repaired. At the end of your turn your technology grows by one.

### Products

A city makes one product after the other until you choose something else. How long it takes depends on three things:

- the type of the unit: the tables of the next chapter have the turns;
- the size of the city, from 1 to 4. All cities that players start with have size 4;
- the fields near it. Each field at most two hexes away counts, up to five of them. Each one helps half as much
  as one more size. The **Selection** window shows how many there are and what they save.

You can choose only what your technology allows, and only units that can leave the city: a city without water beside it makes no
ships. When you change the product, a city keeps half of its progress if the new type moves in the same way, such as from one land
unit to another. Otherwise it starts again. The list tells you what is kept.

A city has room for eight units, and it counts as one of them itself. In a full city a finished product waits. A player can have at
most 240 units, cities included.

### Taking cities

A free city becomes yours when one of your units stands in it and you click **Capture City**. Any unit can do it, and the
unit is used up, so take the cheapest. It needs no move points: you can move in and capture in the same turn. If the unit carried others, they
are set down in the city.

A new city is weak: it has only 8 of its 33 hit points. Put a unit in it when an enemy is near.

To take the city of an enemy, first destroy everything in it. The city falls last. What stays is a free city, and then you
move in and capture it.

### Repair

These units rest at the start of your turn: those in your own cities, those that are carried by another unit, and
cities that make nothing. They get hit points, terrain defense and fuel back, and all of their ammunition. Everyone
else can only hope: a unit that has lost more than a quarter of its hit points gets one back in about every second turn.

So a damaged city repairs itself properly only while its product is **None**.

A city can be besieged. While an enemy ground unit or ship stands next to your city at the start of your turn, nobody in it gets hit points back
by resting, and neither does the city. Drive the enemy away first. Aircraft do not besiege.

<!-- table: cities -->
The built manual has a table here: how far a city of each size sees, and how strong it is.
<!-- end of table -->

## Units

Click a unit to see its values in the **Selection** window. This is what they mean:

- **Technology**: you can make the type when your technology has this number.
- Hit points: what it can take before it is destroyed.
- Move points: what it can spend on its way in a turn. Each terrain has its price.
- Terrain defense: how well it stands dangerous terrain ("Dangerous terrain" below).
- Sees, and seen from: how many hexes far it sees, and from how far an enemy can see it.
- Repair: the hit points that it gets back in each turn that it rests.
- Cargo size: how much room it takes in a transport.

<!-- table: units -->
The built manual has a table here: all types of units with these values.
<!-- end of table -->

The numbers for fights are in the next table. An attack is good against some and bad against others, so look
at the column of your opponent. "Light ground" are the types that move as light ground: soldiers on foot and the Mech Inf.

<!-- table: strengths -->
The built manual has a table here: attack and defense of all types against air, ground, sea and submarines, and their shots.
<!-- end of table -->

**Disband** in the **Selection** window removes a unit for good, with all that it carries. That is
useful when you are at the limit of 240 units.

## Moving

Select a unit and click a hex with the right mouse button. If the hex is far away, the unit goes there over several turns. It
chooses its way over the land that you know, avoids dangerous terrain where it can, goes around other units and never attacks by
itself. It stops when an enemy comes next to it. To stop it yourself, click its own hex with the right button or press
<kbd>X</kbd>.

You can also move step by step with the number pad: <kbd>Keypad 8</kbd> is up, <kbd>Keypad 2</kbd> is down, and the four corners go the
other ways.

<kbd>Right</kbd> goes to the next unit that can still do something. <kbd>Space</kbd> skips a unit for this turn. <kbd>F</kbd> puts it on
sentry: it is not offered to you again until you wake it up with <kbd>F</kbd>. It does not wake up by itself when an enemy comes, so
use it for units far behind the front.

### Who fits into a hex

Outside of cities a hex holds one unit of each kind: one ground unit, one aircraft, one ship and one submarine. In your own
cities it does not matter what they are, only how many.

### Terrain

Entering a hex costs move points, as many as its terrain says. For aircraft every hex costs one point, and they can go
everywhere. Heavy ground units are kept out by swamps, jungle and mountains, and the heavy ships need deep water. Light
ground units can even wade along the coast.

<!-- table: terrains -->
The built manual has a table here: what each terrain costs, how dangerous it is, how well it protects, and who can go there.
<!-- end of table -->

A name with a % is the broken kind: a road, bridge, field or plain that was hit or demolished. The five kinds of water go from "Water d",
the deepest, to "Water l". "Some" in the table means that hexes of this name differ; **Hex Info** tells it for each hex.

### Dangerous terrain

Each terrain has a threat, and each unit has terrain defense. When a ground unit or a ship enters a hex whose threat is higher than its
terrain defense, it can lose hit points, at most the difference less one. Each time it does, its terrain defense
drops by one as well, so a long march through forest and swamp wears a unit out. A rest in a city or in a carrier brings it back.

Such hexes are orange when you select the unit. Red hexes are another danger, which comes next.

### Fuel

Aircraft, ships and submarines have a tank. Each hex uses one unit of fuel, except when they enter one of your cities. An aircraft
outside of a city or carrier also uses one in each turn in which it does not move. In your cities and in carriers they get fuel back.

An aircraft without fuel is destroyed! A ship without fuel is stuck.

The game helps you to keep an eye on it. When you select such a unit, an orange line shows how far its fuel goes, and a blue
line the hexes from where it can still come back to one of your cities or carriers. Red hexes are too far for the way back.

<!-- picture: fuel-range: A Fighter far from home. The blue line ends just in front of it: from the red hexes it does not come back. -->

If you want to go too far, the game asks. **Return to Refuel** sends the unit home, **Ignore** makes the move, and
**Cancel** leaves everything as it is.

<!-- picture: low-on-fuel: The question before a dangerous move. -->

## Fighting

In the first turns of a game nobody can attack. The **Game** window says until when.

### Attacking a neighbor

An enemy next to your selected unit has a red border. Point at it to see the odds in **Hex Info** and in the **Selection** window. Green
text means that the enemy has more to fear, red text that you do. Click it with the right button to attack.

<!-- picture: attack: The H. Panzer can attack the enemy with the red border, or fire at the city with the violet one. -->

<!-- picture: odds: The odds in the **Selection** window. This attack will destroy nobody, but it hurts the enemy much more than you. -->

What happens in an attack:

- There are up to six battle rounds. In each one the attackers strike first, then the defenders strike back.
- Everyone in the two hexes takes part, but not the units that are carried. So two units in one hex, such as a tank and an aircraft above it,
  fight side by side.
- Each strike draws a number for the attack and one for the defense, each between a quarter and the whole of its value. What is
  left of the attack is the damage.
- The attacker stays in its hex, also when it wins. The attack costs the move points that going there would cost.
- With move points left, a unit can attack again.

What makes a unit stronger or weaker:

- Terrain protects ground units and ships that stand on it. A fortress doubles their defense, and mountains nearly do. Aircraft and cities
  get nothing from it.
- A new unit has experience 10. It gains one point, up to 15, when it destroys a unit whose type has at least as many hit
  points as its own. Each point adds a tenth of the normal strength to attack and defense.
- Damage does not weaken a unit. It strikes with full force until it is destroyed.
- Aircraft, the T.Boat and the Submarine do not fight from a city that has an owner, neither when they attack nor when they are attacked.
  Move them out first. They do not defend your cities, so keep a ground unit there.

### Shots from afar

Some types fire over a distance: tanks, guns, the Submarine, most warships and a few aircraft. When you select one that can fire, a violet line shows
its range, and each enemy that you see in it has a violet border. Click it with the right button to fire. Next to the unit it
attacks as usual instead.

<!-- picture: fire-range: The Artillery in the city reaches everything inside the violet line. -->

A shot strikes everyone in the target hex once, and nobody strikes back. It costs no move points, only a shot and ammunition,
and shots come back in every turn. New ammunition comes only from a rest in a city or carrier. If the enemy does not see the unit that fired, it
does not learn who it was.

Guns shoot farther than they see. Let another unit go ahead and look.

Hold <kbd>Shift</kbd> to fire at any hex in range that you know, also without an enemy in sight. That breaks roads,
bridges, fields and plain, and turns jungle into forest and forest into broken plain, with some luck: the chance is in **Hex Info**.
If somebody hides there, the shot strikes them instead.

### The Battle Oracle

The **Battle Oracle** compares all types with each other. The attackers are the rows, the defenders the columns, and the number
is the chance to destroy in one attack. Blue is good for the attacker. Click a number to see why. Click the name of a type to
see what beats it: a good question before you choose the next product. **Ranged Attacks** shows the same for shots.

<!-- picture: oracle: The **Battle Oracle**. On the right: what happens when an H. Panzer attacks Infantry. -->

You can open it during a game. **Close** takes you back.

## Special skills

### Transport

Four types carry others:

<!-- table: carriers -->
The built manual has a table here: what each carrier takes, how much, and where.
<!-- end of table -->

Select the carrier. For each unit in its hex or next to it that it can take there is a button in the **Selection** window, such as
**Load Engineers**. Whatever is loaded travels along, rests as in a city, and is safe from fights, but it is lost with its carrier.

<!-- picture: cargo: The Transport has the Engineers on board. Click them in the list to unload them. -->

To unload, click the carried unit in the list. The hexes that it can go to are marked with green dots. Click one with the right button.

Loading and unloading both count towards the limit for a turn.

### Hiding and diving

Soldiers on foot can hide in swamps, forests, jungle and mountains and on bridges. A Submarine can dive in all water that is not close to the
coast. Press <kbd>H</kbd> or the button **Hide** or **Dive**. <kbd>H</kbd> or **Come Up** ends it.

An enemy sees a hidden unit only from the next hex. It defends better, but it sees only one hex itself and has fewer move points. For soldiers
these are too few for most of the places where they can hide, so they come up before they walk on.

<!-- table: hiding -->
The built manual has a table here: how hiding changes each type.
<!-- end of table -->

### Building

Units build in the hex where they stand, with the buttons of the **Selection** window or a key. The number on the button is how many turns it
takes.

<!-- picture: road: Engineers have built a road and a fortress. -->

- **Fortress**: doubles the defense of the ground units in it. Every ground unit can build one, and Engineers are twice as fast.
- **Road**: costs few move points and is hardly dangerous. Only Engineers build roads.
- **Field**: helps the cities near it to make units faster. Only Engineers.
- **Bridge**: lets all ground units cross a hex of coast. Only Engineers. It has to begin at a road, a city, a fortress or another
  bridge in a neighbor hex.
- **Plain**: clears the hex. Most ground units can do it.

Roads and plain are ready at once. For the others the unit has to stay and do nothing else: a move, an attack or a shot ends the work.

**Demolish** is for Engineers too. It breaks what stands in their own hex or in the next one: click the button, then the hex. A
city can not be demolished, and neither can a hex on which somebody stands who could not stay there afterwards. To blow up a bridge, wait until
nobody is on it.

## Winning and losing

A player without units and cities is out. The last one who is left wins.

<!-- picture: victory: The end of a game. -->

If you do not want to play that long, set **Turn Limit** in the **Host Game** window. When that turn is over, the player with
the most cities wins, and with equal cities the one with the most units. If the best two are equal in both, the game goes on until one is ahead.

**Resign** gives up: your units and cities are removed, and the others play on. If you only want to stop for today, take **Leave Game**
instead. The game is saved.

If you are out you can watch the others. When you are the host, stay until the game is over, because it ends for everybody when you go.

## Settings of a new game

In the **Host Game** window you choose what game it will be:

- **Player Limit**: how many can join. The game can start with fewer, but it needs two.
- **Seconds for a Turn**: for bots only. Human players have all the time they want.
- **Coastal Cities** and **Land Cities**: how many cities there are. **Starting Cities**: how many each player has at the
  beginning. **Minimum City Distance**: how far apart they are at least.
- **Protected Turns**: in how many turns at the beginning nobody can attack.
- **Starting Technology**: with a higher number you have the big units sooner. **Technology Factor**: 10 is normal, with 20 your technology counts
  double.
- **Production Factor**: 10 is normal, with 5 everything takes half the time.
- **Show Enemy Health**: whether you see how many hit points enemy units have left.
- **Seed**: the number from which the map, the cities and the luck of the game are made. **New Seed** takes another one.

For the map there are three choices. **One Land Mass** connects all land. **Free Form** can be anything, from islands to
continents, and **Water** says how much of it is sea. **Map of the Map Editor** is the one that you drew yourself.
The three sizes are for short, normal and long games.

### Bots

**Add Bot** adds a computer player, also to a game with friends. **Style** chooses how the next one plays. A Builder is an easy opponent, a
Raider attacks early, a Guardian defends well, and others love aircraft, tanks, guns or ships. With **By Seed** you do not know what you get.

Bots are slow to cross water. Give them **One Land Mass** for a good fight.

## Playing with others

Each player needs a computer with the same version of hextiles. One of you is the host: the game runs on that computer.

### In the same house

1. The host chooses **Host Game**, sets **Player Limit** and clicks **Open Lobby**. The lobby shows one or more addresses, such as 192.168.1.5,
   and a port.
2. The others choose **Join Game**, enter their name, one of these addresses and the port, and click **Connect**.
3. When all are in the lobby, the host clicks **Start**. Nobody new can join after that.

<!-- picture: join: Bob joins the game at the address that the lobby of the host shows. -->

If nobody can connect, a firewall on the computer of the host is the most likely reason. It has to let others in at TCP port 34567. If
Windows asks about it, allow private networks. On a Linux system with the firewall `ufw` this command opens the port:
`sudo ufw allow 34567/tcp`. The other players need to open nothing.

### Invitations

Turn on **Require Invitation** before you open the lobby, and only those whom you invite can join. The connection is encrypted then; without an
invitation it is not, so play like that only in a network that you trust.

The lobby now has a button **Copy Invitation** beside each address. Click it, and paste the text into a message to your friends. They paste it into
the field **Invitation** of their **Join Game** window, which fills in everything else, and click **Connect**. Whoever has the text can join, so
send it only to the players.

### Players elsewhere

To play over the Internet, the router of the host has to let the others in. There are two ways, and both require an invitation:

- **Open to Internet**: hextiles asks your router to open the port while the game is there. The router has to allow this. In its settings it
  is called UPnP or NAT-PMP.
- **Port Forwarded by Hand**: you do it yourself in the settings of the router. This is safer, because with UPnP every program and
  device in your network can open ports.

By hand it goes like this:

1. In the settings of the router, give your computer a fixed address.
2. Look for "port forwarding" or "virtual server", and add one rule: TCP, port 34567, to the address of your computer, port 34567.
3. Look up the public address of the router. If it starts with 10, 192.168, 172.16 to 172.31 or 100.64 to 100.127, this way does not
   work with your connection. Ask your provider for a public address, or let another player host.
4. In **Host Game** choose **Port Forwarded by Hand**, enter that address at **Public Address**, and open the lobby. Use the lower
   **Copy Invitation**.
5. Turn the rule off again when you do not play.

Hextiles can not check whether the port is really open. Let a friend try.

<!-- picture: invitation: A lobby with invitations: the upper button is for the own network, the lower one for players elsewhere. -->

### When somebody is gone

If the connection of a player breaks, the others see that the player is away. The game goes on and waits when it is that player's turn.

<!-- picture: away: Bob is away. The host can wait, or resign Bob if Bob does not come back. -->

To come back, click **Rejoin** in the **Game** window. After you started hextiles again, you find **Rejoin** in the **Join Game** window.
Your units are as you left them, but orders to go somewhere and sentries are forgotten.

When the host leaves, the game stops for everybody. It is saved on the computer of the host, who can continue it later.

### Messages

Click **Messages** in the **Game** window. Choose who gets the message, type it and press Enter. You can write at any
time, also when it is not your turn. The bots do not answer.

<!-- picture: messages: Ann and Bob are polite. -->

### Watching bots

Choose **Observe** instead of **Play** in **Host Game**, add two or more bots and start. You see the whole map and watch them fight. This works
only as long as no human plays in the game, of course.

## Continuing and watching again

Every game that you host is saved while it is played. There is nothing that you have to do, and an old game is never overwritten.

To go on with one:

1. The host chooses **Continue Game** in the **Menu**, and clicks **Continue** beside the game.
2. The others choose **Join Game** and use the same name as before. Bots are there by themselves.
3. If somebody does not come, drop that player with the button, such as **Drop Bob**. The game then starts without waiting, and
   the player can still come back later.
4. Click **Start**.

<!-- picture: continue: The game of Ann and Bob goes on when Bob is back. -->

The name is all that a player needs to get the old seat in a game without invitation, so continue games with people whom you trust.

**Replays** in the **Menu** lists all games that you hosted. **Open** shows one from the beginning, with the units of all players.

<!-- picture: replays: The list of games. -->

The buttons of the **Replay** window go back and forward by a command, a player or a turn, and jump to the next battle or the next captured
city. You can click anywhere on the line that shows the whole game, and choose to see it through the eyes of one player.

<!-- picture: replay: A game of two bots, looked at in the middle. -->

## Keys

The keys work while you are not typing and no question is open.

| Key | What it does |
| --- | --- |
| <kbd>Right</kbd> <!-- keys: Game.select_next_unit --> | Next unit that can still do something |
| <kbd>Left</kbd> <!-- keys: Game.select_previous_unit --> | The one before |
| <kbd>Space</kbd> <!-- keys: Game.skip_unit --> | Skip this unit for this turn |
| <kbd>F</kbd> <!-- keys: Game.sentry --> | Sentry, and wake up |
| <kbd>X</kbd> <!-- keys: Game.cancel_orders --> | Forget where the unit was going |
| <kbd>Keypad 8</kbd> <kbd>Home</kbd> <!-- keys: Game.move_unit_n --> | Go up |
| <kbd>Keypad 9</kbd> <kbd>Page Up</kbd> <!-- keys: Game.move_unit_ne --> | Go up and right |
| <kbd>Keypad 3</kbd> <kbd>Page Down</kbd> <!-- keys: Game.move_unit_se --> | Go down and right |
| <kbd>Keypad 2</kbd> <kbd>End</kbd> <!-- keys: Game.move_unit_s --> | Go down |
| <kbd>Keypad 1</kbd> <kbd>Delete</kbd> <!-- keys: Game.move_unit_sw --> | Go down and left |
| <kbd>Keypad 7</kbd> <kbd>Insert</kbd> <!-- keys: Game.move_unit_nw --> | Go up and left |
| <kbd>H</kbd> <!-- keys: Game.toggle_mode --> | Hide or dive, and come up |
| <kbd>R</kbd> <!-- keys: Game.build_road --> | Build a road |
| <kbd>T</kbd> <!-- keys: Game.build_fortress --> | Build a fortress |
| <kbd>B</kbd> <!-- keys: Game.build_bridge --> | Build a bridge |
| <kbd>C</kbd> <!-- keys: Game.build_field --> | Build a field |
| <kbd>P</kbd> <!-- keys: Game.build_plain --> | Make plain |
| <kbd>M</kbd> <!-- keys: Game.demolish --> | Demolish: then click the hex |
| <kbd>Escape</kbd> <!-- keys: Game.cancel_demolition --> | Do not demolish after all |
| <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd> <!-- keys: Map.scroll_up Map.scroll_left Map.scroll_down Map.scroll_right --> | Scroll the map |
| <kbd>.</kbd> <kbd>,</kbd> <!-- keys: Map.zoom_in Map.zoom_out --> | Zoom |
| <kbd>G</kbd> <!-- keys: Map.grid_cycle --> | Show a grid |

With the mouse:

| Mouse | What it does |
| --- | --- |
| Left click | Select a hex; again: the next unit in it |
| Right click | Go there, attack, fire or unload |
| <kbd>Shift</kbd> and right click | Fire at any hex in range. Engineers demolish the hex instead |
| Drag with the right button | Move the map |
| Wheel | Zoom |

## Settings and sound

<!-- picture: settings: The **Settings** window. -->

**UI Font Size** makes the text and with it all windows larger or smaller. **Tile Set** is the look of the terrain, if you have
more than one.

The **Options** menu has the rest: **Mute Sound** and **Volume**, **Animate Moves and Battles**, **Pulse Selected Unit**, and
**Warn Before Fuel Runs Out**.

## The editors

You can change the game itself. The editors are tools for the curious, with little comfort: they do not ask before they
overwrite, and there is no undo.

**Map Editor**: choose a terrain in the **Terrain Palette** and paint with the left mouse button. **Save Map** and **Load Map** in the
**Map Tool** window store a map in a file. **Generator** makes a new one from numbers. To play on your map, go
back to the menu, choose **Host Game** and there **Map of the Map Editor**.

<!-- picture: map-editor: The **Map Editor**. -->

**Unit Editor** and **Terrain Editor**: these are the tables with all the values that you have read about. **Save** keeps your changes for
the next start. New games use them, and players who join get them from the host. Games that you have already started
keep their own values.

## When something goes wrong

- The host was not found: check the address and the port, and that the lobby is open. Then look at the firewall of the host, and
  if you play over the Internet, at the router.
- The host refuses you: you may have another version of hextiles. All players need the same.
- You need an invitation: ask the host for one.
- A window is gone: look in the **Window** menu.

### Where your files are

Your games, your settings and the log are in one directory:

| System | Directory |
| --- | --- |
| Linux | `~/.local/share/erhe/hextiles` |
| Windows | `%LOCALAPPDATA%\erhe\hextiles` |
| macOS | `~/Library/Application Support/erhe/hextiles` |

The saved games are in `state/hextiles/recordings` below it. If you delete this directory, hextiles starts as on the first day.

### Reporting a problem

Tell what you did and what happened, and send the file `logs/log.txt` of that directory. Copy it before you start hextiles again, since each start
begins a new one. If the problem is in a game, send its file from the saved games too: with it others can see the whole
game. A game file has the names of the players and all messages that they wrote.
