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
import html
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

from PIL import Image

import hextiles_verify
from hextiles_verify import SEARCH_PORT_VARIABLE, cities, click, click_hex, distance, find_free_port, find_free_search_port, own_unit, units_of_type
from manual_common import WIKI_WIDTH, Manual_error, check_pandoc, encode_picture, write_manual

ROOT           = Path(__file__).resolve().parent.parent
SOURCE         = ROOT / "doc" / "hextiles_manual.md"
DEFAULT_OUTPUT = ROOT / "build" / "hextiles_manual" / "manual.html"
DEFINITIONS    = ROOT / "res" / "hextiles"

START_TIME  = 1767268800  # 2026-01-01 12:00 UTC, of every recording, so that two runs make the same bytes
SHOWN_PLACE = {"addresses": ["192.168.1.5"], "port": 34567}
SETTLE_MOVES = 5    # of the pointer: enough frames for the background of a question to become dark
CORNER      = {"point_window": {"x": 1300, "y": 6}} # the empty part of the menu bar: no tooltip

# Every picture is taken once for each kind of screen: (devicePixelRatio from which the page shows it, scale of the interface).
# The window has the same size in dp each time, so that both show the same. The whole window fits 1:1 into a browser on a
# screen of 1920 pixels, and on a Retina display of a laptop.
TALL_WINDOW_SIZE = "1472x1080" # for pictures of single windows, which have room for all that they hold
WINDOW_SIZES     = {"whole": "1472x832"} # for pictures of everything
DENSITIES        = ((1, 1.25), (2, 2))
# The pictures of the wiki are runs of their own (doc/hextiles.md "The manual")
WIKI_WINDOW_SIZES = {"whole": f"{WIKI_WIDTH}x832"}
WIKI_DENSITIES    = ((1, 1), (2, 2))


# ------------------------------------------------------------------------------------------------------------------------
# The program
# ------------------------------------------------------------------------------------------------------------------------

class Seen:
    """What the running programs have shown: the names that the text may use."""

    def __init__(self, max_width=None):
        self.max_width = max_width # of a picture, in dp
        self.names     = set()     # titles of windows, labels of items
        self.keys      = {}        # by command
        self.pictures  = {}        # name: Shot


class Shot:
    """A part of a screenshot: its place as (x0, y0, x1, y1), and the image with what is around it."""
    MARGIN = 8 # pixels

    def __init__(self, image, place):
        x0, y0, x1, y1 = place
        left, top  = max(0, x0 - self.MARGIN), max(0, y0 - self.MARGIN)
        self.image = image.crop((left, top, min(image.width, x1 + self.MARGIN), min(image.height, y1 + self.MARGIN)))
        self.place = (x0 - left, y0 - top, x1 - left, y1 - top)
        self.size  = (x1 - x0, y1 - y0)

    def encode(self, width=None):
        """The picture; with a width in pixels it gets or loses a little on both sides."""
        x0, y0, x1, y1 = self.place
        if width:
            x0 = max(0, min(x0 - (width - (x1 - x0)) // 2, self.image.width - width))
            x1 = x0 + width
        if x1 > self.image.width:
            raise Manual_error(f"a picture that is {self.size[0]} pixels wide has no room for {width}")
        return encode_picture(self.image.crop((x0, y0, x1, y1)))


class Program(hextiles_verify.Player):
    """One hextiles without a window. Every answer adds to what was seen."""

    def __init__(self, seen, executable, directory, name, scale, size=TALL_WINDOW_SIZE, environment=None, arguments=()):
        hextiles_verify.make_working_directory(str(directory))
        (Path(directory) / "doc").mkdir(exist_ok=True)
        (Path(directory) / "doc" / "manual.html").touch() # so that the item of the menu is as in a package
        if seen.max_width:
            forget_menu_place(Path(directory))
        super().__init__(name, str(executable), str(directory), "manual", arguments=("--tablet", f"{size}@{scale:g}", *arguments), environment={"TZ": "UTC", **(environment or {})})
        self.seen  = seen
        self.scale = scale
        self.play({"random_seed": 63}) # before a window shows a random number: also the order in which the glyphs of a text come into their texture changes a pixel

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

    def picture(self, name, *windows, map_area=None, wiki_parts=None):
        """Takes a picture: of these windows, or of the middle of the map in this size in dp; else of everything.
        wiki_parts(self, place of the window) gives the places that the wiki shows of a window that is too wide for it."""
        path = self._path(name + ".png")
        self.play(*[CORNER] * SETTLE_MOVES, {"screenshot": path})
        with Image.open(path) as image:
            image = image.convert("RGB")
            place = (0, 0, *image.size)
            if windows:
                places = [self.get_window_place(window) for window in windows]
                place  = (min(p[0] for p in places), min(p[1] for p in places), max(p[2] for p in places), max(p[3] for p in places))
                if len(windows) == 1:
                    place = (*place[:3], place[1] + get_filled_height(image.crop(place), self.scale))
                if wiki_parts and self.seen.max_width:
                    image = stack_parts(image, wiki_parts(self, place), round(self.seen.max_width * self.scale), self.scale)
                    place = (0, 0, *image.size)
            elif map_area:
                x0, y0, x1, y1 = self.get_window_place("Map")
                x, y  = (x0 + x1) // 2, (y0 + round(20 * self.scale) + y1) // 2 # below the title
                half_width, half_height = (round(size * self.scale / 2) for size in (min(map_area[0], self.seen.max_width or map_area[0]), map_area[1]))
                place = (x - half_width, y - half_height, x + half_width, y + half_height)
            self.add_picture(name, image, place)

    def add_picture(self, name, image, place):
        if name in self.seen.pictures:
            raise Manual_error(f"two pictures are named {name}")
        self.seen.pictures[name] = Shot(image, place)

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
        """The offset is in dp. A pixel of the terrain has a whole number of pixels, near zoom for each dp."""
        self.play({"map_view": {"x": location[0], "y": location[1], "zoom": math.floor(zoom * self.scale + 0.5), "offset": [round(x * self.scale), round(y * self.scale)]}}, CORNER)

    def zoom_map(self, zoom):
        self.show(self.view["map_window"]["center_tile"], zoom)


def get_key_blocks(program, place):
    """Of the Help window: the keys that move a unit, and the hexes around it."""
    _, y0, x1, _ = place
    top, end = (y0 + round(height * program.scale) for height in KEYBOARD_ROWS)
    return [(x1 - round(program.seen.max_width * program.scale), top, x1, end)]


def get_table_and_details(program, place):
    """Of the Battle Oracle: its settings without the buttons at their end, the table, and the details beside it."""
    x0, y0, x1, y1 = place
    def find(label):
        return next(map(round, item["position"]) for item in program.view["item_rects"] if item["window"] == "Battle Oracle" and item["label"].startswith(label))
    (button, _), (details, top) = find("Exchange Sides"), find("Battle Oracle/details")
    return [(x0, y0, button - round(4 * program.scale), top), (x0, top, details, y1), (details, top, x1, y1)]


def stack_parts(image, places, width, scale):
    """Parts of a window, one below the other, on the color of its empty end."""
    parts = [image.crop(place) for place in places]
    parts = [part.crop((0, 0, part.width, get_filled_height(part, scale))) for part in parts]
    stack = Image.new("RGB", (width, sum(part.height for part in parts)), parts[-1].getpixel((parts[-1].width // 2, parts[-1].height - 1)))
    y = 0
    for part in parts:
        stack.paste(part, (0, y))
        y += part.height
    return stack


def forget_menu_place(directory):
    """The committed layout is for a window of 1920 pixels: in a narrow one the Menu would be cut off."""
    path = directory / "config" / "hextiles" / "window_imgui_host_imgui.ini"
    path.write_text(re.sub(r"^\[Window\]\[Menu\]\n(?:.+\n)*", "", path.read_text(encoding="utf-8"), flags=re.MULTILINE), encoding="utf-8")


def get_filled_height(image, scale):
    """The height of the image of a window without the empty rows at its bottom."""
    width, height = image.size
    inner = image.crop((round(8 * scale), 0, width - round(24 * scale), height)) # without the border and the corner to drag
    end   = height - round(24 * scale)
    empty = inner.crop((0, end, inner.width, end + 1)).tobytes()
    row   = end
    while row > 0 and inner.crop((0, row - 1, inner.width, row)).tobytes() == empty:
        row -= 1
    return height if end - row < 60 * scale else min(height, row + round(10 * scale))


# ------------------------------------------------------------------------------------------------------------------------
# The pictures, in groups that run side by side. The numbers of the first game are those that the text tells the reader.
# ------------------------------------------------------------------------------------------------------------------------

FIRST_GAME    = {"player_limit": 4, "map": "one_land_mass", "map_size": "64x36", "parameters": {"seed": 63}}
SCOUTED_HEX   = (58, 8)
FREE_CITY     = (59, 10)
MAP_PICTURE   = (900, 560)
KEYBOARD_ROWS = (44, 392) # of the Help window, in dp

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
    p.picture("help", "Help", wiki_parts=get_key_blocks)
    p.play({"key": "f1"}, CORNER)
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


def picture_of_first_turn(new_program):
    p = new_program("first_turn", size="whole")
    p.host(**FIRST_GAME)
    p.add_bot()
    p.start()
    p.zoom_map(3)
    p.picture("first-turn")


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
    ann.show(place, 6)
    ann.play({"point_hex": {"x": place[0], "y": place[1]}}) # after the map has moved below the pointer
    ann.picture("attack", map_area=(760, 440))
    ann.picture("odds", "Selection")
    if (ann.view["attack_odds"] or {}).get("target") != list(place):
        raise Manual_error(f"the odds are not those of the attack on {place}: {ann.view['attack_odds']}")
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
    bob.play(click("Join Game", "Menu"), {"wait": {"item": "Join Your Game"}}, CORNER)
    bob.play(click("Join Your Game", "Join Game"), {"wait": {"state": "playing"}}, CORNER)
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


OBSERVED_GAME_TIMEOUT_S = 1200 # four minutes on lavapipe with four cores, in a larger window
RECORDINGS              = Path("state") / "hextiles" / "recordings"


class Observed_game:
    """A game of two bots, played once: the programs of all densities show its recording."""

    def __init__(self):
        self.lock      = threading.Lock()
        self.directory = None

    def give_recording(self, new_program, program):
        with self.lock:
            if self.directory is None:
                self.play(new_program("observed", size="1000x720"))
        shutil.copytree(self.directory / RECORDINGS, Path(program.working_directory) / RECORDINGS, dirs_exist_ok=True)

    def play(self, p):
        """In a small window, since a software renderer spends the time on the pixels."""
        p.host(role="observer", player_limit=2, turn_limit=60, map="one_land_mass", map_size="64x36", parameters={"seed": 14, "starting_city_count": 4, "protection_turn_count": 2, "max_turn_count": 60})
        p.add_bot(1)
        p.add_bot(2)
        p.play(click("Start", "Host Game"), {"wait": {"replay": True}})
        p.play(click("Speed", "Replay"), {"wait": {"item": "As they come"}}, click("As they come"), {"wait": {"game_over": True}, "timeout_s": OBSERVED_GAME_TIMEOUT_S}, CORNER)
        p.play(click("Leave Game", "Game"), {"wait": {"item": "Leave"}}, click("Leave"), {"wait": {"item": "Replays"}})
        p.quit()
        self.directory = Path(p.working_directory)


OBSERVED_GAME = Observed_game()


def pictures_of_observing(new_program):
    p = new_program("observing", size="whole")
    OBSERVED_GAME.give_recording(new_program, p)
    p.play(click("Replays", "Menu"), {"wait": {"item": "Open"}}, CORNER)
    p.picture("replays", "Replays")
    p.play(click("Open", "Replays"), {"wait": {"reviewing": True, "replay": True}}, CORNER)
    p.play(click("Battle >", "Replay"), {"replay_to": p.view["replay"]["end"] // 2}, click("Battle >", "Replay"), {"presentation_time": 5.0}, CORNER)
    p.zoom_map(3)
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
    p.picture("oracle", "Battle Oracle", wiki_parts=get_table_and_details)
    p.play(click("Close", "Battle Oracle"), {"wait": {"item": "Map Editor"}})
    for button, item in (("Terrain Editor", "Save"), ("Unit Editor", "Save")):
        p.play(click(button, "Menu"), {"wait": {"item": item}}, CORNER)
        p.play(click("Back to Menu"), {"wait": {"item": "Map Editor"}})


def picture_of_map_editor(new_program):
    p = new_program("map_editor", size="whole")
    p.play({"wait": {"item": "Map Editor"}}, click("Map Editor", "Menu"), {"wait": {"item": "Generator"}}, CORNER)
    p.zoom_map(3)
    p.picture("map-editor")


def press_end_turn(program):
    is_idle = any(not city["production"] for city in cities(program.view))
    program.play(click("End Turn", "Game"), *([{"wait": {"item": "End Anyway"}}, click("End Anyway")] if is_idle else []))


GROUPS = [pictures_of_observing, pictures_of_battle, pictures_of_first_game, pictures_of_sea_and_air, pictures_of_the_rest, picture_of_first_turn, picture_of_map_editor] # the longest first


def take_pictures(executable, work, groups=None, densities=DENSITIES, program_class=Program, sizes=WINDOW_SIZES, max_width=None):
    """Everything that the programs show, from all groups. Each picture has a form for each density.
    max_width is for the wiki: no picture is wider, in dp, and all forms of a picture have the same width in dp."""
    seen_by_ratio = {ratio: Seen(max_width) for ratio, _ in densities}

    def run(group, ratio, scale):
        programs = []

        def new_program(name, directory=None, **options):
            if "size" in options:
                options["size"] = sizes.get(options["size"], options["size"])
            program = program_class(seen_by_ratio[ratio], executable, work / f"{directory or name}_{ratio}", name, scale, **options)
            programs.append(program)
            return program
        try:
            group(new_program)
        except Exception as error:
            raise Manual_error(f"{group.__name__}() at a scale of {scale:g}: {error}") from error
        finally:
            for program in programs:
                program.stop()

    with concurrent.futures.ThreadPoolExecutor(max(2, min(5, (os.cpu_count() or 2) // 2))) as executor: # a group has two programs at most, of which one waits
        jobs    = [(group, ratio, scale) for ratio, scale in densities for group in groups or GROUPS] # the second use of the observed game comes late
        futures = [executor.submit(run, *job) for job in jobs]
        try:
            for future in concurrent.futures.as_completed(futures):
                future.result()
        except Manual_error:
            executor.shutdown(wait=False, cancel_futures=True) # those that have not begun
            raise
    return join_forms(seen_by_ratio, dict(densities), max_width)


MAX_SIZE_DIFFERENCE = 0.08 # of the forms of a picture, in dp: lengths and the zoom of the map are whole numbers of pixels
MAX_WIKI_DIFFERENCE = 8    # of the widths for the wiki, in dp, before they are made the same
MAX_WIKI_HEIGHT     = 1.35 # of the higher form for the wiki: a list has icons of at least 24 pixels at any scale


def join_forms(seen_by_ratio, scales, max_width=None):
    """One Seen, whose pictures are lists of forms (manual_common.get_forms())."""
    seen, errors = Seen(), []
    for other in seen_by_ratio.values():
        seen.names |= other.names
        seen.keys.update(other.keys)
    for name in sorted({name for other in seen_by_ratio.values() for name in other.pictures}):
        shots = {ratio: other.pictures[name] for ratio, other in seen_by_ratio.items() if name in other.pictures}
        sizes = [[length / scales[ratio] for length in shot.size] for ratio, shot in shots.items()]
        told  = f"{name}: " + ", ".join(f"{width:g} x {height:g} dp" for width, height in sizes)
        if len(shots) != len(scales):
            errors.append(f"{told}, and no other form")
        elif max_width:
            widths, heights = zip(*sizes)
            width = math.ceil(max(widths))
            if width > max_width or width - min(widths) > MAX_WIKI_DIFFERENCE or max(heights) > MAX_WIKI_HEIGHT * min(heights):
                errors.append(f"{told}; the width may be {max_width} dp")
            else:
                seen.pictures[name] = [(ratio, *shot.encode(width * scales[ratio])) for ratio, shot in shots.items()]
        elif any(max(lengths) > (1 + MAX_SIZE_DIFFERENCE) * min(lengths) for lengths in zip(*sizes)):
            errors.append(told)
        else:
            seen.pictures[name] = [(ratio, *shot.encode()) for ratio, shot in shots.items()]
    if errors:
        raise Manual_error("the forms of these pictures do not fit:\n  " + "\n  ".join(errors))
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


def build(arguments, work, source=SOURCE, wiki_page="Hextiles-Manual", groups=None, densities=DENSITIES, program_class=Program, tables=None, has_keys=True):
    """Runs at the densities for the HTML file, and those of WIKI_DENSITIES when there is a wiki."""
    executable = (ROOT / arguments.hextiles).resolve()
    if not executable.is_file():
        raise Manual_error(f"there is no {executable}: build hextiles, or name it with --hextiles")
    check_pandoc()
    version_line = subprocess.run([str(executable), "--version"], capture_output=True, text=True, check=True).stdout.strip()
    text         = source.read_text(encoding="utf-8")
    seen         = take_pictures(executable, work, groups, densities, program_class)
    wiki         = None
    if arguments.wiki:
        (work / "wiki").mkdir()
        wiki_seen = take_pictures(executable, work / "wiki", groups, WIKI_DENSITIES, program_class, WIKI_WINDOW_SIZES, WIKI_WIDTH)
        wiki      = (wiki_page, arguments.wiki, wiki_seen.pictures)
    keys         = {command: [get_key_name(key) for key in command_keys] for command, command_keys in seen.keys.items()} if has_keys else {}
    write_manual(text, source, arguments.output, version_line, seen.pictures, tables or TABLES, seen.names, keys, work, MODIFIERS, UNLISTED_COMMANDS,
                 wiki=wiki)


def main(description=__doc__, default_output=DEFAULT_OUTPUT, **options):
    """The options are those of build()."""
    parser = argparse.ArgumentParser(description=description, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--hextiles", type=Path, default=Path(hextiles_verify.default_hextiles()), help="the program (default: ERHE_HEXTILES, or that of a build tree)")
    parser.add_argument("--output", type=Path, default=default_output, help=f"the HTML file (default: {default_output.relative_to(ROOT).as_posix()})")
    parser.add_argument("--work", type=Path, help="directory for the runs, which stays with their logs (default: a temporary one that is removed)")
    parser.add_argument("--wiki", type=Path, metavar="CLONE", help="also write the manual as a page of the GitHub wiki into this clone of it")
    arguments = parser.parse_args()
    try:
        if arguments.work:
            shutil.rmtree(arguments.work / "runs", ignore_errors=True)
            (arguments.work / "runs").mkdir(parents=True)
            build(arguments, (arguments.work / "runs").resolve(), **options)
        else:
            with tempfile.TemporaryDirectory(prefix="hextiles_manual_") as directory:
                build(arguments, Path(directory).resolve(), **options)
    except Manual_error as error:
        print(f"{Path(sys.argv[0]).name}: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
