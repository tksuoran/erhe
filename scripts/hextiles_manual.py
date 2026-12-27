#!/usr/bin/env python3
"""Builds the manual of hextiles, one HTML file with its pictures inside, from doc/hextiles_manual.md.

    python3 scripts/hextiles_manual.py [--hextiles <path>] [--output <file>] [--work <dir>]

Takes the pictures with the program itself (doc/hextiles.md "The manual"), so it needs a hextiles that is built from the
same commit, pandoc and Pillow, but no display. It fails when a step to a picture fails, and when the text names a window, a
button or a key that the program does not have.
"""
import argparse
import base64
import concurrent.futures
import difflib
import html
import io
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image

import hextiles_verify
from hextiles_verify import SEARCH_PORT_VARIABLE, cities, click, click_hex, distance, find_free_port, find_free_search_port, own_unit, units_of_type

ROOT           = Path(__file__).resolve().parent.parent
SOURCE         = ROOT / "doc" / "hextiles_manual.md"
DEFAULT_OUTPUT = ROOT / "build" / "hextiles_manual" / "manual.html"
DEFINITIONS    = ROOT / "res" / "hextiles"

MAX_COLORS  = 256   # of a picture
START_TIME  = 1767268800  # 2026-01-01 12:00 UTC, of every recording, so that two runs make the same bytes
SHOWN_PLACE = {"addresses": ["192.168.1.5"], "port": 34567}
SETTLE_MOVES = 5    # of the pointer: enough frames for the background of a question to become dark
CORNER      = {"point_window": {"x": 1300, "y": 6}} # the empty part of the menu bar: no tooltip


class Manual_error(Exception):
    pass


# ------------------------------------------------------------------------------------------------------------------------
# The program
# ------------------------------------------------------------------------------------------------------------------------

class Seen:
    """What the running programs have shown: the names that the text may use."""

    def __init__(self):
        self.names    = set() # titles of windows, labels of items
        self.keys     = {}    # by command
        self.pictures = {}    # name: PNG file as bytes


class Program(hextiles_verify.Player):
    """One hextiles without a window. Every answer adds to what was seen."""

    def __init__(self, seen, executable, directory, name, environment=None):
        hextiles_verify.make_working_directory(str(directory))
        (Path(directory) / "doc").mkdir(exist_ok=True)
        (Path(directory) / "doc" / "manual.html").touch() # so that the item of the menu is as in a package
        super().__init__(name, str(executable), str(directory), "manual", environment={"TZ": "UTC", "ERHE_DETERMINISTIC_CLOCK": "1", **(environment or {})})
        self.seen = seen

    def receive(self):
        try:
            view = super().receive()
        except RuntimeError as error:
            raise Manual_error(self.get_failure() or str(error)) from error
        self.seen.names.update(view["windows"])
        self.seen.names.update(label for _, label in view["items"])
        self.seen.keys.update(view["keys"])
        return view

    def print_log_end(self):
        """The error has the line that counts."""

    def get_failure(self):
        """The line of the log that names the step and its reason."""
        with open(self.log, encoding="utf-8", errors="replace") as file:
            failures = re.findall(r"\[erhe\.imgui\.input_script\] Step \d+ failed: (.*)", file.read())
        return f"in the program {self.name} this step failed: {failures[-1]}" if failures else None

    # Pictures

    def picture(self, name, *windows, map_area=None):
        """Takes a picture: of these windows, or of the middle of the map in this size; else of everything."""
        path = self._path(name + ".png")
        self.play(*[CORNER] * SETTLE_MOVES, {"screenshot": path})
        with Image.open(path) as image:
            image = image.convert("RGB")
            if windows:
                places = [self.get_window_place(window) for window in windows]
                image  = image.crop((min(p[0] for p in places), min(p[1] for p in places), max(p[2] for p in places), max(p[3] for p in places)))
                if len(windows) == 1:
                    image = cut_empty_end(image)
            elif map_area:
                x0, y0, x1, y1 = self.get_window_place("Map")
                x, y  = (x0 + x1) // 2, (y0 + 20 + y1) // 2 # below the title
                image = image.crop((x - map_area[0] // 2, y - map_area[1] // 2, x + map_area[0] // 2, y + map_area[1] // 2))
            stream = io.BytesIO()
            image.quantize(MAX_COLORS, dither=Image.Dither.NONE).save(stream, "PNG", optimize=True)
        if name in self.seen.pictures:
            raise Manual_error(f"two pictures are named {name}")
        self.seen.pictures[name] = (stream.getvalue(), image.size)

    def get_window_place(self, window):
        if window not in self.view["windows"]:
            raise Manual_error(f"{self.name}: the window {window} is not shown; there are {', '.join(sorted(self.view['windows']))}")
        x, y, width, height = self.view["windows"][window]
        return round(x), round(y), round(x + width), round(y + height)

    # Playing

    def host(self, port=None, **arguments):
        """Opens a lobby; returns its port."""
        port = port or find_free_port()
        self.play({"host": {"name": "Ann", "port": port, "shown_place": SHOWN_PLACE, "start_time": START_TIME, **arguments}}, {"wait": {"state": "lobby"}})
        return port

    def add_bot(self, count=2):
        self.play(click("Add Bot", "Host Game"), {"wait": {"lobby_players": count}})

    def start(self):
        """The clock of the animation stands still from here on, so that the selected unit is always as bright."""
        self.play({"presentation_time": 0}, click("Start", "Host Game"), {"wait": {"own_turn": True}}, CORNER)

    def select(self, unit):
        """Clicks its hex until it is selected."""
        for _ in range(12):
            if self.view["selected_unit"] == unit["id"]:
                self.play(CORNER)
                return
            self.play(click_hex(own_unit(self.view, unit["id"])["location"]))
        raise Manual_error(f"{self.name}: clicks do not select {unit['type']} at {unit['location']}")

    def produce(self, city, product):
        self.select(city)
        rows = len([unit for unit in units_of_type(self.view, product) if unit["location"] == city["location"] and unit["carrier"] == 0])
        self.play(click("Product", "Selection"), {"wait": {"item": "None"}}, click(product, index=rows), CORNER)
        if own_unit(self.view, city["id"])["production"] != product:
            raise Manual_error(f"{self.name}: {city['name']} does not produce {product}")

    def go(self, unit, target):
        self.select(unit)
        self.play(click_hex(target, "right"), {"presentation_time": 3.0})
        return own_unit(self.view, unit["id"])

    def end_turn(self):
        """Ends the turn and waits for the next own one."""
        turn = self.view["turn"]
        press_end_turn(self)
        self.play({"wait": {"min_turn": turn + 1, "own_turn": True}}, {"presentation_time": 5.0}, CORNER)

    def show(self, location, zoom, x=0, y=0):
        self.play({"map_view": {"x": location[0], "y": location[1], "zoom": zoom, "offset": [x, y]}}, CORNER)


def cut_empty_end(image):
    """Without the empty rows at the bottom of a window."""
    width, height = image.size
    inner = image.crop((8, 0, width - 24, height)) # without the border and the corner to drag
    end   = height - 24
    empty = inner.crop((0, end, inner.width, end + 1)).tobytes()
    row   = end
    while row > 0 and inner.crop((0, row - 1, inner.width, row)).tobytes() == empty:
        row -= 1
    return image if end - row < 60 else image.crop((0, 0, width, min(height, row + 10)))


# ------------------------------------------------------------------------------------------------------------------------
# The pictures, in groups that run side by side. The numbers of the first game are those that the text tells the reader.
# ------------------------------------------------------------------------------------------------------------------------

FIRST_GAME   = {"player_limit": 4, "map": "one_land_mass", "map_size": "64x36", "parameters": {"seed": 63}}
SCOUTED_HEX  = (58, 8)
FREE_CITY    = (59, 10)
MAP_PICTURE  = (900, 560)

# Two cities five hexes from each other, no protection, all technology
BATTLE       = {"player_limit": 2, "parameters": dict(hextiles_verify.SHORT_GAME_PARAMETERS, enemy_health=1)}
# Three cities for each, some at the sea, and nobody attacks
SEA_AND_AIR  = {"player_limit": 2, "parameters": dict(hextiles_verify.PARAMETERS, starting_technology=66, production_factor=5, protection_turn_count=20)}


def pictures_of_first_game(new_program):
    p = new_program("first_game")
    p.play(CORNER)
    p.picture("menu", "Menu")
    p.play(click("Host Game", "Menu"), {"wait": {"item": "Open Lobby"}})
    # As the text says it, so that a renamed choice stops the build
    p.play(click("Map", "Host Game"), {"wait": {"item": "One Land Mass"}})
    p.play(click("One Land Mass"))
    p.play(click("Map Size", "Host Game"), {"wait": {"item": "64x36"}})
    p.play(click("64x36"))
    p.play({"enter": {"item": "Seed", "window": "Host Game", "text": "63"}}, {"enter": {"item": "Your Name", "window": "Host Game", "text": "Ann"}}, CORNER)
    p.picture("host-game", "Host Game")
    chosen = p.view["host_map"]
    p.host(**FIRST_GAME)
    if chosen["terrain_hash"] != p.view["host_map"]["terrain_hash"]:
        raise Manual_error("the choices that the text names make another map than the pictures show")
    p.add_bot()
    p.play(CORNER)
    p.picture("lobby", "Host Game")
    p.start()
    p.play({"key": "f1"}, {"wait": {"item": "Manual"}}, CORNER)
    p.picture("help", "Help")
    p.play({"key": "f1"}, CORNER)
    p.picture("first-turn")
    p.play(click("Cities", "Game"), CORNER)
    p.picture("first-cities", "Cities")
    p.play(click("Cities", "Game"), CORNER)

    southern_city = max(cities(p.view), key=lambda city: city["location"][1])
    p.select(southern_city)
    p.play(click("Product", "Selection"), {"wait": {"item": "Infantry"}}, CORNER)
    p.picture("products", "popup")
    p.play({"key": "escape"})
    for city in cities(p.view):
        p.produce(city, "Infantry")
    engineers = next(unit for unit in units_of_type(p.view, "Engineers") if unit["location"] == southern_city["location"])
    p.select(engineers)
    p.show(engineers["location"], 4, y=-10)
    p.picture("move-area", map_area=MAP_PICTURE)
    p.go(engineers, SCOUTED_HEX)
    p.end_turn()
    if list(FREE_CITY) not in p.view["free_cities"]:
        raise Manual_error("the free city of the first game is not in sight in turn 2")
    p.go(engineers, FREE_CITY)
    p.show(FREE_CITY, 4, y=-120)
    p.picture("free-city", map_area=MAP_PICTURE)
    while own_unit(p.view, engineers["id"])["location"] != list(FREE_CITY):
        if p.view["turn"] > 5:
            raise Manual_error("the Engineers of the first game do not reach the free city")
        p.end_turn()
    p.select(engineers)
    p.picture("capture", "Selection")
    p.play(click("Capture City", "Selection"), CORNER)
    p.play(click("End Turn", "Game"), {"wait": {"item": "End Anyway"}}, CORNER)
    p.picture("idle-cities", "Cities without production")
    p.play(click("Go Back"))
    p.play(click("Cities", "Game"), CORNER)
    p.picture("cities", "Cities")
    p.play(click("Cities", "Game"), click("Units", "Game"), CORNER)
    p.picture("units", "Units")
    p.quit()


def pictures_of_battle(new_program):
    network  = {SEARCH_PORT_VARIABLE: str(find_free_search_port())} # Join Game lists the lobby
    ann, bob = new_program("battle_ann", environment=network), new_program("battle_bob", environment=network)
    port = ann.host(**BATTLE)
    bob.play(click("Join Game", "Menu"), {"wait": {"item": "Join"}}, {"enter": {"item": "Your Name", "text": "Bob"}},
             {"enter": {"item": "Address of the Host", "text": SHOWN_PLACE["addresses"][0]}}, CORNER)
    bob.picture("join", "Join Game")
    bob.play({"join": {"name": "Bob", "address": "127.0.0.1", "port": port}}, {"wait": {"state": "lobby"}})
    ann.play({"wait": {"lobby_players": 2}})
    ann.start()

    def next_turn():
        bob.play({"wait": {"own_turn": True}}) if not ann.view["is_own_turn"] else None
        press_end_turn(ann)
        bob.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0})
        press_end_turn(bob)
        ann.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, CORNER)

    home, target = cities(ann.view)[0], cities(bob.play({"wait": {"own_turn": False}}))[0]
    ann.produce(home, "Artillery")
    bob.play({"wait": {"own_turn": False}})
    has_products = False
    while len(units_of_type(ann.view, "H. Panzer")) < 2:
        next_turn()
        if units_of_type(ann.view, "Artillery") and not has_products:
            has_products = True
            ann.produce(home, "H. Panzer")
    # A Panzer of Bob waits in front of his city
    press_end_turn(ann)
    bob.play({"wait": {"own_turn": True}}, CORNER)
    bob.produce(target, "Panzer")
    while not units_of_type(bob.view, "Panzer"):
        press_end_turn(bob)
        ann.play({"wait": {"own_turn": True}})
        press_end_turn(ann)
        bob.play({"wait": {"own_turn": True}}, CORNER)
    panzer = units_of_type(bob.view, "Panzer")[0]
    bob.select(panzer)
    place = min((n["location"] for n in bob.view["neighbors"] if n["use"] == "move"), key=lambda location: distance(bob.view, location, home["location"]))
    bob.go(panzer, place)
    press_end_turn(bob)
    ann.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, CORNER)

    attacker, gun = units_of_type(ann.view, "H. Panzer")[0], units_of_type(ann.view, "Artillery")[0]
    while True:
        attacker = own_unit(ann.view, attacker["id"])
        ann.select(attacker)
        if any(n["use"] == "attack" for n in ann.view["neighbors"]):
            break
        if attacker["move_points"] < 35 or ann.view["turn"] > 60:
            next_turn()
            continue
        here  = distance(ann.view, attacker["location"], place)
        steps = [n["location"] for n in ann.view["neighbors"] if n["use"] == "move" and distance(ann.view, n["location"], place) < here]
        ann.go(attacker, steps[0])
        next_turn()
    ann.play({"point_hex": {"x": place[0], "y": place[1]}})
    ann.show(place, 6)
    ann.picture("attack", map_area=(760, 440))
    ann.picture("odds", "Selection")
    if not ann.view["attack_odds"]:
        raise Manual_error("there are no odds of the attack")
    ann.select(gun)
    ann.show(home["location"], 3, x=80)
    ann.picture("fire-range", map_area=(760, 620))
    ann.play(click_hex(place, "right"), {"presentation_time": 5.0})
    ann.select(attacker)
    ann.play(click_hex(place, "right"), {"presentation_time": 5.0}, CORNER)
    press_end_turn(ann)
    bob.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, CORNER)
    bob.picture("reports", "Reports")

    # Messages, and a player who is away
    bob.play(click("Messages", "Game"), {"wait": {"item": {"item": "Message", "window": "Messages"}}}, {"enter": {"item": "Message", "window": "Messages", "text": "Nice shot!"}}, CORNER)
    ann.play({"wait": {"min_messages": 1}}, click("Messages", "Game"), {"wait": {"item": {"item": "Message", "window": "Messages"}}}, {"enter": {"item": "Message", "window": "Messages", "text": "Thank you"}}, CORNER)
    ann.play({"wait": {"min_messages": 2}}, {"key": "escape"}) # out of the field, whose cursor blinks
    ann.picture("messages", "Messages")
    bob.stop()
    ann.play({"wait": {"away_players": 1}}, click("Resign Bob", "Game"), {"wait": {"item": "Resign Player"}})
    ann.play(click("Keep Waiting"), CORNER)
    ann.picture("away", "Game")
    bob = new_program("battle_bob_again", directory="battle_bob")
    bob.play(click("Join Game", "Menu"), {"wait": {"item": "Rejoin"}}, CORNER)
    bob.play(click("Rejoin", "Join Game"), {"wait": {"state": "playing"}}, CORNER)
    bob.play(click("Resign", "Game"), {"wait": {"item": "Play On"}}, click("Play On"))
    bob.play(click("Leave Game", "Game"), {"wait": {"item": "Leave"}}, click("Leave"), {"wait": {"item": "Join Game"}})

    # The host leaves, and the game goes on later
    ann.play(click("Leave Game", "Game"), {"wait": {"item": "Leave"}}, click("Leave"), {"wait": {"item": "Continue Game"}})
    ann.play(click("Continue Game", "Menu"), {"wait": {"item": "Continue"}}, CORNER)
    ann.play(click("Continue", "Replays"), {"wait": {"state": "lobby"}}, CORNER)
    ann.play({"wait": {"item": "Drop Bob"}}, CORNER)
    ann.picture("continue", "Host Game")
    ann.play(click("Drop Bob"), {"wait": {"item": "Start"}}, click("Start", "Host Game"), {"wait": {"away_players": 1}})
    ann.play(click("Resign Bob", "Game"), {"wait": {"item": "Resign Player"}}, click("Resign Player"), {"wait": {"item": "Look at the Map"}}, CORNER)
    ann.picture("victory", *[window for window in ann.view["windows"] if "Look at the Map" in {label for shown_in, label in ann.view["items"] if shown_in == window}])


def pictures_of_sea_and_air(new_program):
    p = new_program("sea_and_air")
    p.host(**SEA_AND_AIR)
    p.add_bot()
    p.start()
    harbor = next(city for city in cities(p.view) if "Transport" in city["can_produce"])
    home   = next(city for city in cities(p.view) if city["id"] != harbor["id"])
    p.produce(harbor, "Transport")
    p.produce(home, "Fighter")
    while not units_of_type(p.view, "Fighter") or not units_of_type(p.view, "Transport"):
        p.end_turn()

    # A transport takes the Engineers of the harbor and sets them down again
    transport = units_of_type(p.view, "Transport")[0]
    p.select(transport)
    p.play(click("Load Engineers", "Selection"), CORNER)
    p.picture("cargo", "Selection")
    p.play(click("Engineers", "Selection"), {"wait": {"item": "Select Carrier"}}, click("Select Carrier"), CORNER)
    p.produce(harbor, "Submarine")

    # A fighter flies north until the program asks
    fighter = units_of_type(p.view, "Fighter")[0]
    p.select(fighter)
    while True:
        while own_unit(p.view, fighter["id"])["move_points"] == 0 or p.view["selected_unit"] != fighter["id"]:
            p.end_turn()
            p.select(fighter)
        p.play({"key": "keypad 8"}, {"presentation_time": 1.0})
        if p.view["fuel_question"]:
            break
        if p.view["turn"] > 12:
            raise Manual_error("the program does not ask about the fuel of the Fighter")
    p.play({"wait": {"item": "Return to Refuel"}}, CORNER)
    p.picture("low-on-fuel", "Low on fuel")
    p.play(click("Cancel", "Low on fuel"), CORNER)
    p.show(own_unit(p.view, fighter["id"])["location"], 2, x=-60, y=120)
    p.picture("fuel-range", map_area=(620, 480))

    # Engineers build a road and a fortress
    engineers = next(unit for unit in units_of_type(p.view, "Engineers") if unit["location"] == home["location"])
    p.select(engineers)
    p.play({"key": "keypad 9"}, {"presentation_time": 1.0}, {"key": "r"}, {"key": "keypad 9"}, {"presentation_time": 1.0})
    for _ in range(3):
        p.end_turn()
        p.select(engineers)
        p.play({"key": "r"}, {"key": "keypad 9"}, {"presentation_time": 1.0})
    p.play({"key": "t"})
    p.end_turn()
    p.select(engineers)
    p.show(engineers["location"], 5, x=80, y=-80)
    p.picture("road", map_area=(760, 440))

    # Names of the Selection window that only some units have
    p.play({"key": "keypad 2"}, {"presentation_time": 1.0}) # into the forest
    p.end_turn()
    p.select(engineers)
    p.play({"key": "h"}, {"wait": {"item": "Come Up"}}, {"key": "f"})
    p.select(engineers)
    p.play({"wait": {"item": "Wake Up"}}, click("Wake Up"), click("Disband", "Selection"), {"wait": {"item": "Keep Unit"}}, click("Keep Unit"))
    while not units_of_type(p.view, "Submarine"):
        p.end_turn()
    p.select(units_of_type(p.view, "Submarine")[0])
    p.play({"wait": {"item": "Skip"}})


OBSERVED_GAME_TIMEOUT_S = 1200 # four minutes on lavapipe with four cores


def pictures_of_observing(new_program):
    p = new_program("observing")
    p.host(role="observer", player_limit=2, turn_limit=60, map="one_land_mass", map_size="64x36", parameters={"seed": 14, "starting_city_count": 4, "protection_turn_count": 2, "max_turn_count": 60})
    p.add_bot(1)
    p.add_bot(2)
    p.play(click("Start", "Host Game"), {"wait": {"replay": True}})
    p.play(click("Speed", "Replay"), {"wait": {"item": "As they come"}}, click("As they come"), {"wait": {"game_over": True}, "timeout_s": OBSERVED_GAME_TIMEOUT_S}, CORNER)
    p.play(click("Leave Game", "Game"), {"wait": {"item": "Leave"}}, click("Leave"), {"wait": {"item": "Replays"}})
    p.play(click("Replays", "Menu"), {"wait": {"item": "Open"}}, CORNER)
    p.picture("replays", "Replays")
    p.play(click("Open", "Replays"), {"wait": {"reviewing": True, "replay": True}}, CORNER)
    p.play(click("Battle >", "Replay"), {"replay_to": p.view["replay"]["end"] // 2}, click("Battle >", "Replay"), {"presentation_time": 5.0}, CORNER)
    p.picture("replay")


def pictures_of_the_rest(new_program):
    p = new_program("rest")
    p.play({"wait": {"item": "Settings"}}, click("Settings", "Menu"), {"wait": {"item": "Tile Set"}}, CORNER)
    p.picture("settings", "Settings")
    p.play(click("Window"), {"wait": {"item": "Close All"}}, click("Settings", "Window"), {"key": "escape"}) # it covers the Menu
    for menu, item in (("File", "Exit"), ("View", "Fuel Range"), ("Options", "Volume"), ("Window", "Close All"), ("Help", "Manual")):
        p.play(click(menu), {"wait": {"item": item}})
        p.play({"key": "escape"}, {"key": "escape"}, CORNER)

    # An invitation, for the own network and for players elsewhere
    p.play(click("Host Game", "Menu"), {"wait": {"item": "Open Lobby"}}, click("Manual Port Forwarding", "Host Game"), {"wait": {"item": "Public Address"}})
    p.host(player_limit=4, public_address="games.example.org", map="one_land_mass", map_size="64x36", parameters={"seed": 63})
    p.play({"wait": {"item": "Copy Invitation"}}, click("Style", "Host Game"), {"wait": {"item": "Builder"}})
    p.play({"key": "escape"}, CORNER)
    p.picture("invitation", "Host Game")
    p.play(click("Close Lobby", "Host Game"), {"wait": {"item": "Open Lobby"}}, click("Back to Menu", "Host Game"), {"wait": {"item": "Battle Oracle"}})

    p.play(click("Battle Oracle", "Menu"), {"wait": {"item": "H. Panzer attacks Infantry"}}, click("H. Panzer attacks Infantry", "Battle Oracle"), CORNER)
    p.picture("oracle", "Battle Oracle")
    p.play(click("Close", "Battle Oracle"), {"wait": {"item": "Map Editor"}})
    for button, item in (("Map Editor", "Generator"), ("Terrain Editor", "Save"), ("Unit Editor", "Save")):
        p.play(click(button, "Menu"), {"wait": {"item": item}}, CORNER)
        if button == "Map Editor":
            p.picture("map-editor")
        p.play(click("Back to Menu"), {"wait": {"item": "Map Editor"}})


def press_end_turn(program):
    is_idle = any(not city["production"] for city in cities(program.view))
    program.play(click("End Turn", "Game"), *([{"wait": {"item": "End Anyway"}}, click("End Anyway")] if is_idle else []))


GROUPS = [pictures_of_first_game, pictures_of_battle, pictures_of_sea_and_air, pictures_of_observing, pictures_of_the_rest]


def take_pictures(executable, work, groups=None):
    """Everything that the programs show, from all groups."""
    seen = Seen()

    def run(group):
        programs = []

        def new_program(name, directory=None, environment=None):
            program = Program(seen, executable, work / (directory or name), name, environment)
            programs.append(program)
            return program
        try:
            group(new_program)
        except Exception as error:
            raise Manual_error(f"{group.__name__}(): {error}") from error
        finally:
            for program in programs:
                program.stop()

    with concurrent.futures.ThreadPoolExecutor(2) as executor: # a group has two programs at most
        futures = [executor.submit(run, group) for group in groups or GROUPS]
        try:
            for future in concurrent.futures.as_completed(futures):
                future.result()
        except Manual_error:
            executor.shutdown(wait=False, cancel_futures=True) # those that have not begun
            raise
    return seen


# ------------------------------------------------------------------------------------------------------------------------
# The tables, from the files that the program reads
# ------------------------------------------------------------------------------------------------------------------------

MOVEMENT_TYPES = ["air", "advanced air", "light ground", "heavy ground", None, "light sea", "heavy sea", "underwater"] # by bit
CITY_SIZES     = (1, 4)
BIT_CITY_LOAD  = 7
BIT_PARACHUTE  = 0
BIT_STEALTH    = 9


def read_definitions(name):
    path = max(DEFINITIONS.glob(f"{name}_v*.json"), key=lambda path: int(re.search(r"_v(\d+)", path.name)[1]))
    return json.loads(path.read_text(encoding="utf-8"))[name]


def get_movement(mask):
    return ", ".join(name for bit, name in enumerate(MOVEMENT_TYPES) if name and mask >> bit & 1)


def get_production_turns(unit, city_size):
    return unit["production_time"] * 10 // (8 + 2 * city_size) # as get_production_time() of the program, without fields


def make_table(headers, rows, class_name=""):
    """Cells are HTML; the first one of a row is its header."""
    head  = "".join(f"<th>{header}</th>" for header in headers)
    body  = "\n".join("<tr>" + f'<th scope="row">{row[0]}</th>' + "".join(f"<td>{cell}</td>" for cell in row[1:]) + "</tr>" for row in rows)
    return f'<div class="table {class_name}"><table>\n<thead><tr>{head}</tr></thead>\n<tbody>\n{body}\n</tbody></table></div>'


def get_produced_units():
    return [(index, unit) for index, unit in enumerate(read_definitions("unit_types")) if index > 0 and unit["production_time"] > 0 and unit["city_size"] == 0]


def get_unit_header(index, unit):
    icon = next((DEFINITIONS / "unit_icons").glob(f"{index:02}_*.svg"))
    data = base64.b64encode(icon.read_bytes()).decode("ascii")
    return f'<img class="icon" src="data:image/svg+xml;base64,{data}" alt=""> {html.escape(unit["name"])}'


def times(tenths):
    return f"x{tenths / 10:g}"


def table_of_units():
    rows = []
    for index, unit in get_produced_units():
        turns = [get_production_turns(unit, size) for size in CITY_SIZES]
        rows.append([
            get_unit_header(index, unit), unit["tech_level"], f"{turns[0]} / {turns[1]}", unit["hitpoints"], unit["moves"][0], get_movement(unit["move_type_bits"]),
            unit["terrain_defense"], unit["fuel"] or "-", unit["vision_range"][0], unit["visible_from"][0], unit["repair_per_turn"], unit["hitpoints"] // 4
        ])
    return make_table(["Type", "Technology", f"Turns in a city of size {CITY_SIZES[0]} / {CITY_SIZES[1]}", "Hit points", "Move points", "Moves as", "Terrain defense", "Fuel", "Sees", "Seen from", "Repair", "Cargo size"], rows)


def table_of_strengths():
    rows = []
    for index, unit in get_produced_units():
        has_range = unit["range"][0] > 1 and unit["ranged_attack_count_per_turn"] > 0
        rows.append([
            get_unit_header(index, unit), *unit["attack"], *unit["defense"], times(unit["city_light_ground_modifier"]), times(unit["city_attack_modifier"]),
            *([unit["range"][0], unit["ranged_attack_count_per_turn"], unit["ranged_attack_ammo"], times(unit["ranged_attack_modifier"])] if has_range else ["-"] * 4)
        ])
    return make_table(["Type", "Attack: air", "ground", "sea", "sub", "Defense: air", "ground", "sea", "sub", "Against light ground", "Against a city hex",
                       "Range", "Shots in a turn", "Ammunition", "Strength of a shot"], rows, "numbers")


def table_of_cities():
    cities_by_size = sorted((unit for unit in read_definitions("unit_types") if unit["city_size"] > 0), key=lambda unit: unit["city_size"])
    rows = [[f"City of size {unit['city_size']}", unit["vision_range"][0], unit["hitpoints"], *unit["attack"], *unit["defense"]] for unit in cities_by_size]
    return make_table(["City", "Sees", "Hit points", "Attack: air", "ground", "sea", "sub", "Defense: air", "ground", "sea", "sub"], rows)


def table_of_hiding():
    rows = [
        [get_unit_header(index, unit), " -> ".join(map(str, unit["moves"])), " -> ".join(map(str, unit["vision_range"])), " -> ".join(map(str, unit["visible_from"])),
         times(unit["stealth_attack"]), times(unit["stealth_defense"])]
        for index, unit in get_produced_units() if unit["flags"] >> BIT_STEALTH & 1
    ]
    return make_table(["Type", "Move points", "Sees", "Seen from", "Attack when hidden", "Defense when hidden"], [[row[0], *(cell.replace("->", "&rarr;") for cell in row[1:])] for row in rows])


def table_of_carriers():
    rows = []
    for index, unit in get_produced_units():
        if not unit["cargo_space"]:
            continue
        is_bound = bool(unit["flags"] >> BIT_CITY_LOAD & 1)
        cargo    = [other for _, other in get_produced_units() if other["move_type_bits"] & unit["cargo_types"] and other["hitpoints"] // 4 <= unit["cargo_space"]]
        jumpers  = [other["name"] for other in cargo if other["flags"] >> BIT_PARACHUTE & 1]
        place    = f"in cities only; {', '.join(jumpers)} can leave it anywhere" if is_bound else "anywhere"
        rows.append([get_unit_header(index, unit), ", ".join(other["name"] for other in cargo), unit["cargo_space"], unit["cargo_load_count_per_turn"], place])
    return make_table(["Carrier", "Takes", "Space", "Loads and unloads in a turn", "Where"], rows, "words")


def get_range(values):
    return str(min(values)) if min(values) == max(values) else f"{min(values)} - {max(values)}"


def table_of_terrains():
    variants = {}
    for terrain in read_definitions("terrain_types"):
        name = re.sub(r" [|/\\\\]$", "", terrain["name"]) # a bridge has a mark for its direction
        if terrain["move_type_allow_mask"] and not name.startswith("Hex N"): # a place holder
            variants.setdefault(name, []).append(terrain)

    def tell(terrains, field, bit):
        count = sum(terrain[field] >> bit & 1 for terrain in terrains)
        return "yes" if count == len(terrains) else ("some" if count else "-")

    rows = []
    for name, terrains in variants.items():
        ground, heavy_ground, sea, heavy_sea, underwater = (tell(terrains, "move_type_allow_mask", bit) for bit in (2, 3, 5, 6, 7))
        defense = [terrain["defence_bonus"] / 10 for terrain in terrains]
        rows.append([
            html.escape(name), get_range([terrain["move_cost"] for terrain in terrains]), get_range([terrain["threat"] for terrain in terrains]), "x" + get_range([f"{value:g}" for value in defense]),
            ground, heavy_ground, sea, heavy_sea, underwater, tell(terrains, "move_type_level_mask", 2)
        ])
    return make_table(["Terrain", "Move cost", "Threat", "Defense", "Light ground", "Heavy ground", "Light sea", "Heavy sea", "Underwater", "Foot soldiers hide"], rows)


TABLES = {"units": table_of_units, "strengths": table_of_strengths, "cities": table_of_cities, "hiding": table_of_hiding, "carriers": table_of_carriers, "terrains": table_of_terrains}


# ------------------------------------------------------------------------------------------------------------------------
# The text
# ------------------------------------------------------------------------------------------------------------------------

UNLISTED_COMMANDS = {"Logs.toggle_pause"} # for developers
MODIFIERS         = {"Shift", "Fn"}
KEY_NAMES         = {"period": ".", "comma": ","} # others as the program has them, with capitals


def get_key_name(key):
    return KEY_NAMES.get(key, " ".join(word.capitalize() for word in key.split(" ")))


def get_line(text, position):
    return text.count("\n", 0, position) + 1


def check_names(text, names, errors):
    """What is bold names a window or an item of the program, and a > goes from a menu to its item."""
    known = names | {re.sub(r" \(.*\)$", "", name) for name in names} # "Fortress (2)": the turns it takes
    for match in re.finditer(r"\*\*(.+?)\*\*", text, re.DOTALL):
        for name in re.split(r"\s+>\s+", " ".join(match[1].split())):
            if name not in known:
                close = difflib.get_close_matches(name, sorted(known), 1)
                errors.append(f"line {get_line(text, match.start())}: the program shows no window, button or menu item '{name}'" + (f"; there is '{close[0]}'" if close else ""))


def check_keys(text, keys, errors):
    """Keys are <kbd>; a row of the key table names its commands in a comment."""
    names = {command: [get_key_name(key) for key in command_keys] for command, command_keys in keys.items()}
    known = {name for command_names in names.values() for name in command_names} | MODIFIERS
    for match in re.finditer(r"<kbd>(.*?)</kbd>", text):
        if match[1] not in known:
            errors.append(f"line {get_line(text, match.start())}: the program has no use for the key {match[1]}")
    told = set()
    for match in re.finditer(r"^.*<!-- keys: (.*?) -->.*$", text, re.MULTILINE):
        commands = match[1].split()
        line     = get_line(text, match.start())
        unknown  = [command for command in commands if command not in names]
        if unknown:
            errors.append(f"line {line}: the program has no key for {', '.join(unknown)}")
            continue
        told.update(commands)
        wanted  = sorted(name for command in commands for name in names[command])
        written = sorted(re.findall(r"<kbd>(.*?)</kbd>", match[0].split("<!-- keys:")[0]))
        if written != wanted:
            errors.append(f"line {line}: the keys of {match[1]} are {', '.join(wanted)}, and the text has {', '.join(written)}")
    missing = set(names) - told - UNLISTED_COMMANDS
    if missing:
        errors.append(f"the key table has no row for {', '.join(sorted(missing))}")


def check_markers(text, pictures, errors):
    for kind, wanted in (("picture", set(pictures)), ("table", set(TABLES))):
        used = re.findall(rf"<!-- {kind}: ([\w-]+)", text)
        errors.extend(f"there is no {kind} {name}" for name in sorted(set(used) - wanted))
        errors.extend(f"the text has no place for the {kind} {name}" for name in sorted(wanted - set(used)))
        errors.extend(f"the {kind} {name} is there twice" for name in sorted({name for name in used if used.count(name) > 1}))


def make_figure(name, caption, pictures):
    data, (width, height) = pictures[name]
    shown = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", html.escape(caption))
    plain = html.escape(caption.replace("**", ""), quote=True)
    size  = "wide" if width > 1000 else ("narrow" if width < 500 else "")
    return (f'<figure class="{size}"><img width="{width}" height="{height}" alt="{plain}" src="data:image/png;base64,{base64.b64encode(data).decode("ascii")}">'
            f"<figcaption>{shown}</figcaption></figure>")


STYLE = """
:root { color-scheme: light dark; --text: #1d2125; --back: #fbfaf7; --soft: #5d666f; --line: #d9d6cd; --shade: #f0eee7; --link: #1a5fa8; }
@media (prefers-color-scheme: dark) { :root { --text: #dcdfe2; --back: #17191b; --soft: #9aa3ab; --line: #383d42; --shade: #22262a; --link: #7db4ee; } }
* { box-sizing: border-box; }
html { -webkit-text-size-adjust: 100%; scroll-behavior: smooth; }
body { margin: 0; padding: 0 1rem 4rem; background: var(--back); color: var(--text); font: 1.0625rem/1.6 system-ui, sans-serif; overflow-wrap: break-word; }
main { max-width: 44rem; margin: 0 auto; }
h1 { font-size: 2.2rem; line-height: 1.2; margin: 2.5rem 0 1rem; }
h2 { font-size: 1.6rem; line-height: 1.25; margin: 3.5rem 0 1rem; padding-top: 1rem; border-top: 1px solid var(--line); }
h3 { font-size: 1.2rem; margin: 2rem 0 .5rem; }
a { color: var(--link); }
nav { margin: 2rem 0; background: var(--shade); border-radius: .5rem; padding: 1rem 1.25rem; font-size: .95rem; }
nav > p { margin: 0 0 .5rem; font-weight: 600; }
nav ul { margin: 0; padding-left: 1.1rem; }
nav > ul { columns: 19rem; column-gap: 2rem; padding-left: 0; list-style: none; }
nav > ul > li { break-inside: avoid; margin-bottom: .5rem; }
nav li li { color: var(--soft); }
figure { margin: 1.75rem auto; text-align: center; }
figure img { display: block; margin: 0 auto; max-width: 100%; height: auto; border-radius: .25rem; }
figure.wide { width: min(100vw - 2rem, 76rem); margin-left: 50%; transform: translateX(-50%); }
figcaption { max-width: 44rem; margin: .5rem auto 0; color: var(--soft); font-size: .9rem; }
kbd { border: 1px solid var(--line); border-bottom-width: 2px; border-radius: .25rem; background: var(--shade); padding: .05em .4em; font: .85em system-ui, sans-serif; white-space: nowrap; }
code { background: var(--shade); border-radius: .2rem; padding: .1em .3em; font-size: .9em; }
.table, main > table { display: block; overflow-x: auto; margin: 1.5rem 0; max-width: 100%; }
table { border-collapse: collapse; font-size: .9rem; line-height: 1.35; }
.table { width: min(100vw - 2rem, 76rem); max-width: none; margin-left: 50%; transform: translateX(-50%); }
.table table { margin: 0 auto; }
th, td { text-align: left; vertical-align: top; padding: .4rem .6rem; border-bottom: 1px solid var(--line); }
thead th { vertical-align: bottom; }
.table td { white-space: nowrap; }
.table.words td { white-space: normal; }
.table tbody th { position: sticky; left: 0; background: var(--back); white-space: nowrap; font-weight: 500; }
img.icon { width: 1.75rem; height: 1.5rem; vertical-align: middle; }
"""

TEMPLATE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="generator" content="hextiles %VERSION%">
<title>$pagetitle$</title>
<style>%STYLE%</style>
</head>
<body>
$toc$
<main>
$body$
</main>
</body>
</html>
"""


def move_contents(page):
    """The table of contents goes behind the introduction, without the title of the manual."""
    toc = re.search(r"<body>\n<ul>\n<li><a [^>]*>[^<]*</a>\n?(<ul>.*</ul>)</li>\n</ul>\n<main>", page, re.DOTALL)
    if toc is None:
        raise Manual_error("pandoc has made another table of contents than this script knows")
    page = page.replace(toc[0], "<body>\n<main>")
    return page.replace("<h2", f'<nav aria-label="Contents"><p>Contents</p>\n{toc[1]}\n</nav>\n<h2', 1)


def convert(text, version, pictures, work):
    """The Markdown as one HTML file."""
    text  = re.sub(r"^Stability: .*\n", "", text, flags=re.MULTILINE)
    title = re.search(r"^# (.*)$", text, re.MULTILINE)[1]
    text  = text.replace("<!-- version -->", f" {version}")
    text  = re.sub(r"<!-- keys: .*? -->", "", text)
    text  = re.sub(r"<!-- table: ([\w-]+) -->.*?<!-- end of table -->", r"<!--table \1-->", text, flags=re.DOTALL)
    captions = {}

    def take_caption(match):
        captions[match[1]] = " ".join(match[2].split())
        return f"<!--picture {match[1]}-->"
    text = re.sub(r"<!-- picture: ([\w-]+): (.*?) -->", take_caption, text, flags=re.DOTALL)
    text = re.sub(r"<!-- .*?-->\n?", "", text, flags=re.DOTALL) # for who edits the text

    template = work / "template.html"
    template.write_text(TEMPLATE.replace("%VERSION%", version).replace("%STYLE%", STYLE.replace("$", "$$")), encoding="utf-8")
    command = ["pandoc", "--from=gfm", "--to=html5", "--standalone", "--toc", "--toc-depth=3", "--wrap=none", "--metadata", f"pagetitle={title}", f"--template={template}"]
    result  = subprocess.run(command, input=text.encode("utf-8"), capture_output=True)
    if result.returncode != 0:
        raise Manual_error(f"pandoc: {result.stderr.decode('utf-8', errors='replace')}")
    page = result.stdout.decode("utf-8").replace("\r\n", "\n")
    page = move_contents(page)
    page = re.sub(r"<!--table ([\w-]+)-->", lambda match: TABLES[match[1]](), page)
    page = re.sub(r"<!--picture ([\w-]+)-->", lambda match: make_figure(match[1], captions[match[1]], pictures), page)
    ids     = set(re.findall(r'\bid="([^"]+)"', page))
    missing = sorted(set(re.findall(r'href="#([^"]+)"', page)) - ids)
    if missing:
        raise Manual_error(f"links lead to no heading: {', '.join(missing)}")
    if "<!--" in page or re.search(r'(?:src|href)="(?!data:|#|https://)', page):
        raise Manual_error("a marker or a link to another file is left in the page")
    return page


def build(arguments, work):
    executable = (ROOT / arguments.hextiles).resolve()
    if not executable.is_file():
        raise Manual_error(f"there is no {executable}: build hextiles, or name it with --hextiles")
    if not shutil.which("pandoc"):
        raise Manual_error("pandoc is missing: install it (https://pandoc.org), on Ubuntu with 'apt install pandoc'")
    version_line = subprocess.run([str(executable), "--version"], capture_output=True, text=True, check=True).stdout
    version      = version_line.split()[1]
    text         = SOURCE.read_text(encoding="utf-8")
    seen         = take_pictures(executable, work)
    errors       = []
    check_markers(text, seen.pictures, errors)
    check_names(text, seen.names, errors)
    check_keys(text, seen.keys, errors)
    if errors:
        raise Manual_error("doc/hextiles_manual.md does not fit the program:\n  " + "\n  ".join(errors))
    page   = convert(text, version, seen.pictures, work)
    output = arguments.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(page.encode("utf-8"))
    print(f"{output}  {output.stat().st_size / (1024 * 1024):.1f} MiB, {len(seen.pictures)} pictures")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--hextiles", type=Path, default=Path(hextiles_verify.default_hextiles()), help="the program (default: ERHE_HEXTILES, or that of a build tree)")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="the HTML file (default: build/hextiles_manual/manual.html)")
    parser.add_argument("--work", type=Path, help="directory for the runs, which stays with their logs (default: a temporary one that is removed)")
    arguments = parser.parse_args()
    try:
        if arguments.work:
            shutil.rmtree(arguments.work / "runs", ignore_errors=True)
            (arguments.work / "runs").mkdir(parents=True)
            build(arguments, (arguments.work / "runs").resolve())
        else:
            with tempfile.TemporaryDirectory(prefix="hextiles_manual_") as directory:
                build(arguments, Path(directory).resolve())
    except Manual_error as error:
        print(f"hextiles_manual.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
