#!/usr/bin/env python3
"""Builds the manual of power_deluxe for Android, one HTML file with its pictures inside, from doc/power_deluxe_android_manual.md.

    python3 scripts/power_deluxe_android_manual.py [--power_deluxe <path>] [--output <file>] [--work <dir>]

Plays the touch interface on the screen of a phone with the desktop program (doc/power_deluxe.md "The manual"), so it needs no
device: a power_deluxe that is built from the same commit, pandoc and Pillow. It fails as power_deluxe_manual.py does.
"""
import json
import sys
from pathlib import Path

from PIL import Image

import power_deluxe_manual
from power_deluxe_manual import BATTLE, FIRST_GAME, FREE_CITY, ROOT, SCOUTED_HEX, SEA_AND_AIR, Program
from power_deluxe_verify import DIRECTIONS, SEARCH_PORT_VARIABLE, cities, distance, find_free_port, find_free_search_port, map_view, own_unit, tap, tap_hex, tap_panel, tap_product, units_of_type
from manual_common import Manual_error

SOURCE         = ROOT / "doc" / "power_deluxe_android_manual.md"
DEFAULT_OUTPUT = ROOT / "build" / "power_deluxe_android_manual" / "manual.html"

PHONE     = "360x780" # in dp; narrow enough for the browser of nearly every phone
LANDSCAPE = "780x360"
# As power_deluxe_manual.DENSITIES. Phones have a devicePixelRatio of 2 to 4; the first form is for readers at a computer.
DENSITIES = ((1, 1.25), (2, 2), (3, 3))
SETTLE    = {"wait": {"updates": 30}} # what a finger has touched is drawn as released, and the image of the unit is at rest
MAP_ZOOM  = 4 # pixels of the terrain for each dp, as the program begins
HEAD_DP   = 76  # of a page: Back and the title
FOOTER_DP = 100 # of a page: its fixed buttons


class Touch_program(Program):
    """One power_deluxe with the touch interface."""

    def __init__(self, seen, executable, directory, name, scale, size=PHONE, environment=None):
        state = Path(directory) / "state" / "power_deluxe"
        if not state.exists():
            state.mkdir(parents=True)
            (state / "view.json").write_text(json.dumps({"play_recap_at_turn_start": False}), encoding="utf-8")
            (state / "connection.json").write_text(json.dumps({"version": 1, "host_port": find_free_port()}), encoding="utf-8")
        super().__init__(seen, executable, directory, name, scale, size, environment, arguments=("--touch",))
        self.size_dp = [int(length) for length in size.split("x")]

    def picture(self, name, region=None):
        """Of the whole screen, or of the regions panel or map of a game."""
        path = self._path(name + ".png")
        self.play(SETTLE, {"screenshot": path})
        with Image.open(path) as image:
            image = image.convert("RGB")
            place = (0, 0, *image.size)
            if region:
                x, y, width, height = (round(value * self.scale) for value in self.view["touch"]["regions"]["panel"])
                place = (x, y, x + width, y + height) if region == "panel" else (0, 0, image.width, y)
            self.add_picture(name, image, place)

    # Pages

    def get_screen(self):
        """Width and height in pixels."""
        width, height = self.size_dp
        return round(width * self.scale), round(height * self.scale)

    def scroll(self, way_dp):
        """By a finger on the middle of the page; a negative way shows what is further down."""
        width, height = self.get_screen()
        self.play({"drag_finger": {"x": width / 2, "y": height / 2, "by": [0, round(way_dp * self.scale)]}}, SETTLE)

    def bring(self, page, label):
        """Scrolls the page until the item is between its head and its fixed buttons."""
        for _ in range(20):
            item = next(item for item in self.view["item_rects"] if item["window"] == page and item["label"] == label)
            top  = item["position"][1] / self.scale
            if top < HEAD_DP:
                self.scroll(200)
            elif top + item["size_dp"][1] > self.size_dp[1] - FOOTER_DP:
                self.scroll(-200)
            else:
                return
        raise Manual_error(f"{self.name}: {label} of the page {page} does not come in sight")

    def tap_in_list(self, label):
        """Taps an item of the Game tab, which scrolls."""
        x, y, width, height = (value * self.scale for value in self.view["touch"]["regions"]["list"])
        for _ in range(8):
            item = next(item for item in self.view["item_rects"] if item["window"] == "Panel" and item["label"] == label)
            if item["position"][1] + item["size_dp"][1] * self.scale <= y + height + 1:
                break
            self.play({"drag_finger": {"x": x + 0.8 * width, "y": y + 0.5 * height, "by": [0, -0.4 * height]}}, SETTLE)
        self.play(tap(label, window="Panel"), SETTLE)

    def tap_on(self, page, *labels):
        for label in labels:
            self.bring(page, label)
            self.play(tap(label, window=page), {"wait": {"updates": 5}})

    def choose(self, page, field, value):
        """From a list that opens."""
        self.tap_on(page, field)
        self.play(tap(value), {"wait": {"updates": 5}})

    # Playing

    def add_bot(self, count=2):
        self.tap_on("Host Game", "Add Bot")
        self.play({"wait": {"lobby_players": count}})

    def start(self):
        self.play({"presentation_time": 0}, tap("Start", window="Host Game"), {"wait": {"own_turn": True}}, SETTLE)

    def show(self, location, zoom=MAP_ZOOM):
        self.play(map_view(round(zoom * self.scale), center=location))

    def select(self, unit):
        """Taps its hex until it is selected."""
        location = own_unit(self.view, unit["id"])["location"]
        self.show(location)
        for _ in range(12):
            if self.view["selected_unit"] == unit["id"]:
                self.play(SETTLE)
                return
            tap_hex(self, location)
        raise Manual_error(f"{self.name}: taps do not select {unit['type']} at {location}")

    def produce(self, city, product):
        self.select(city)
        tap_panel(self, "City")
        tap_product(self, product)
        if own_unit(self.view, city["id"])["production"] != product:
            raise Manual_error(f"{self.name}: {city['name']} does not produce {product}")

    def go(self, unit, target):
        self.select(unit)
        tap_panel(self, "Unit", "Go To")
        self.show(target)
        tap_hex(self, target)
        tap_hex(self, target)
        self.play({"presentation_time": 3.0})
        return own_unit(self.view, unit["id"])

    def give_turn(self):
        self.play(tap("End Turn"), {"wait": {"updates": 5}})
        if any(item["label"] == "End Anyway" for item in self.view["item_rects"]):
            self.play(tap("End Anyway"))

    def end_turn(self):
        turn = self.view["turn"]
        self.give_turn()
        self.play({"wait": {"min_turn": turn + 1, "own_turn": True}}, {"presentation_time": 5.0}, SETTLE)

    def step(self, use, target=None):
        """Taps the direction of this use, the one nearest to the target; returns its label."""
        states = self.view["touch"]["directions"]
        found  = [index for index, state in enumerate(states) if state["use"] == use]
        if not found:
            return None
        index = found[0] if target is None else min(found, key=lambda index: distance(self.view, states[index]["position"], target))
        tap_panel(self, DIRECTIONS[index])
        self.play({"presentation_time": 3.0})
        return DIRECTIONS[index]


# ------------------------------------------------------------------------------------------------------------------------
# The pictures, in groups that run side by side. The first game is that of the other manual.
# ------------------------------------------------------------------------------------------------------------------------

def host_first_game(p):
    """As the text says it."""
    p.play(tap("Host Game", window="Menu"), {"wait": {"updates": 5}}, {"enter": {"item": "Your Name", "window": "Host Game", "text": "Ann"}})
    p.choose("Host Game", "Map", "One Land Mass")
    p.choose("Host Game", "Map Size", "64x36")


def pictures_of_first_game(new_program):
    p = new_program("first_game")
    p.picture("menu")
    host_first_game(p)
    p.tap_on("Host Game", "More Settings")
    p.bring("Host Game", "Seed")
    p.play({"enter": {"item": "Seed", "window": "Host Game", "text": "63"}}, SETTLE)
    chosen = p.view["host_map"]
    p.tap_on("Host Game", "Fewer Settings")
    p.scroll(2000)
    p.picture("host-game") # with the seed, which is another one at each start before
    p.play(tap("Back", window="Host Game"), SETTLE)
    p.host(**FIRST_GAME)
    if chosen["terrain_hash"] != p.view["host_map"]["terrain_hash"]:
        raise Manual_error("the choices that the text names make another map than the pictures show")
    p.add_bot()
    p.picture("lobby")
    p.start()

    southern_city = max(cities(p.view), key=lambda city: city["location"][1])
    northern_city = min(cities(p.view), key=lambda city: city["location"][1])
    engineers     = next(unit for unit in units_of_type(p.view, "Engineers") if unit["location"] == southern_city["location"])
    p.select(engineers)
    tap_panel(p, "Unit")
    p.picture("first-turn")
    tap_panel(p, "Game")
    p.picture("game-tab", "panel")
    tap_panel(p, "City")
    p.picture("city-tab", "panel")
    tap_product(p, "Infantry")
    p.play(tap("Cities", window="Lists"), SETTLE)
    p.picture("cities")
    p.play(tap("Back", window="Cities"))
    p.play(tap("End Turn"), {"wait": {"item": "End Anyway"}})
    p.picture("idle-cities")
    p.play(tap("Go Back"))
    p.produce(northern_city, "Infantry")

    p.select(engineers)
    tap_panel(p, "Unit", "Go To")
    p.show(SCOUTED_HEX)
    tap_hex(p, SCOUTED_HEX)
    p.picture("go-to")
    tap_hex(p, SCOUTED_HEX)
    p.play({"presentation_time": 3.0})
    p.end_turn()
    if list(FREE_CITY) not in p.view["free_cities"]:
        raise Manual_error("the free city of the first game is not in sight in turn 2")
    p.go(engineers, FREE_CITY)
    p.picture("free-city")
    while own_unit(p.view, engineers["id"])["location"] != list(FREE_CITY):
        if p.view["turn"] > 5:
            raise Manual_error("the Engineers of the first game do not reach the free city")
        p.end_turn()
    p.select(engineers)
    tap_panel(p, "Unit")
    p.picture("capture")
    tap_panel(p, "Capture")
    p.play(tap("Units", window="Lists"), SETTLE)
    p.picture("units")
    p.play(tap("Back", window="Units"))
    p.play(tap("Menu", window="Map Menu"), {"wait": {"item": "How to Play"}})
    p.quit()


def pictures_of_battle(new_program):
    network  = {SEARCH_PORT_VARIABLE: str(find_free_search_port())} # Join Game lists the lobby
    ann, bob = new_program("battle_ann", environment=network), new_program("battle_bob", environment=network)
    port = ann.host(**BATTLE)
    bob.play(tap("Join Game", window="Menu"), {"wait": {"item": "Join"}}, {"enter": {"item": "Your Name", "window": "Join Game", "text": "Bob"}}, SETTLE)
    bob.picture("join")
    bob.play({"join": {"name": "Bob", "address": "127.0.0.1", "port": port}}, {"wait": {"state": "lobby"}})
    ann.play({"wait": {"lobby_players": 2}})
    ann.start()

    def next_turn():
        ann.give_turn()
        bob.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0})
        bob.give_turn()
        ann.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, SETTLE)

    home, target = cities(ann.view)[0], cities(bob.play({"wait": {"own_turn": False}}))[0]
    ann.produce(home, "H. Panzer")
    ann.give_turn()
    bob.play({"wait": {"own_turn": True}}, SETTLE)
    bob.produce(target, "Panzer")
    while not units_of_type(bob.view, "Panzer") or not units_of_type(ann.view, "H. Panzer"):
        bob.give_turn()
        ann.play({"wait": {"own_turn": True}})
        ann.give_turn()
        bob.play({"wait": {"own_turn": True}}, SETTLE)
    panzer = units_of_type(bob.view, "Panzer")[0]
    while distance(bob.view, own_unit(bob.view, panzer["id"])["location"], home["location"]) > 2: # near enough for a shot
        bob.select(panzer)
        tap_panel(bob, "Unit")
        here = distance(bob.view, own_unit(bob.view, panzer["id"])["location"], home["location"])
        bob.step("move", home["location"])
        if distance(bob.view, own_unit(bob.view, panzer["id"])["location"], home["location"]) >= here or bob.view["turn"] > 60:
            bob.give_turn()
            ann.play({"wait": {"own_turn": True}})
            ann.give_turn()
            bob.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, SETTLE)
    place = own_unit(bob.view, panzer["id"])["location"]
    bob.give_turn()
    ann.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, SETTLE)

    attacker = units_of_type(ann.view, "H. Panzer")[0]
    ann.select(attacker)
    tap_panel(ann, "Unit", "Fire At")
    tap_hex(ann, place)
    ann.picture("fire-at")
    tap_hex(ann, place)
    ann.play({"presentation_time": 5.0})
    ann.step("move", place)
    if ann.step("attack") is None:
        raise Manual_error("the H. Panzer does not come beside the enemy")
    ann.picture("attack")
    ann.step("attack")
    ann.give_turn()
    bob.play({"wait": {"own_turn": True}}, {"presentation_time": 5.0}, SETTLE)
    tap_panel(bob, "Reports")
    bob.picture("reports", "panel")

    # Messages, and a player who is away
    tap_panel(bob, "Game")
    bob.tap_in_list("Messages")
    bob.play({"enter": {"item": "Message", "window": "Messages", "text": "Nice shot!"}}, SETTLE)
    ann.play({"wait": {"min_messages": 1}}, SETTLE)
    tap_panel(ann, "Game")
    ann.tap_in_list("Messages")
    ann.play({"enter": {"item": "Message", "window": "Messages", "text": "Thank you"}}, {"wait": {"min_messages": 2}}, SETTLE)
    ann.play(tap("Back", window="Messages"))
    bob.stop()
    ann.play({"wait": {"away_players": 1}}, SETTLE)
    ann.picture("away", "panel")
    ann.tap_in_list("Leave Game")
    ann.play({"wait": {"item": "Leave"}}, tap("Leave"), {"wait": {"item": "Continue Game"}})
    ann.play(tap("Continue Game", window="Menu"), {"wait": {"item": "Continue"}}, SETTLE)
    ann.picture("continue")
    ann.play(tap("Continue", window="Replays"), {"wait": {"state": "lobby"}}, SETTLE, {"wait": {"item": "Drop Bob"}})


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

    p.select(units_of_type(p.view, "Transport")[0])
    tap_panel(p, "Unit", "Load")
    p.picture("cargo", "panel")

    # A fighter flies north until its button has the color of the fuel, and one hex further
    fighter = units_of_type(p.view, "Fighter")[0]
    p.select(fighter)
    tap_panel(p, "Unit")
    while p.view["touch"]["directions"][0].get("risk") != "fuel":
        if own_unit(p.view, fighter["id"])["move_points"] == 0:
            p.end_turn()
            p.select(fighter)
            tap_panel(p, "Unit")
            continue
        if p.view["turn"] > 12:
            raise Manual_error("the way north of the Fighter has no risk for its fuel")
        tap_panel(p, DIRECTIONS[0])
        p.play({"presentation_time": 1.0})
    p.picture("fuel-range")
    tap_panel(p, DIRECTIONS[0])
    p.play({"wait": {"item": "Return to Refuel"}})
    p.picture("low-on-fuel")
    p.play(tap("Cancel"), SETTLE)

    # Names that only some units have
    engineers = next(unit for unit in units_of_type(p.view, "Engineers") if unit["location"] == home["location"])
    p.select(engineers)
    tap_panel(p, "Unit")
    p.step("move")
    p.play(SETTLE, {"wait": {"item": "Fortress"}})


def pictures_of_the_rest(new_program):
    p = new_program("rest")
    p.play(tap("How to Play", window="Menu"), SETTLE)
    p.scroll(-400)
    p.picture("how-to-play")
    p.play(tap("Back", window="How to Play"), tap("Settings", window="Menu"), SETTLE)
    p.picture("settings")
    p.play(tap("Back", window="Settings"), tap("Join Game", window="Menu"), SETTLE, tap("Back", window="Join Game"))

    p = new_program("landscape", size=LANDSCAPE)
    p.host(**FIRST_GAME)
    p.add_bot()
    p.start()
    p.select(min(units_of_type(p.view, "Engineers"), key=lambda unit: unit["location"][1]))
    tap_panel(p, "Unit")
    p.picture("landscape")


GROUPS = [pictures_of_battle, pictures_of_first_game, pictures_of_sea_and_air, pictures_of_the_rest]


if __name__ == "__main__":
    sys.exit(power_deluxe_manual.main(__doc__, DEFAULT_OUTPUT, source=SOURCE, wiki_page="Power-Deluxe-Android-Manual", groups=GROUPS, densities=DENSITIES,
                                  program_class=Touch_program, has_keys=False))
