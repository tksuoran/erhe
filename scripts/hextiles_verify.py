"""Plays the beginning of a hextiles network game and a short whole one between two processes, through the user interface.

Starts two headless hextiles on a free port, one hosts and one joins, and drives both with --script
(doc/hextiles.md "Script"). Each player gets a list of steps and answers with the view of its player, so what is done
next can depend on the game. The steps, the views and the screenshots are in <cwd>/logs/hextiles_verify*/ of each.

    python3 scripts/hextiles_verify.py [--hextiles <path>] [--cwd <dir>] [--client-cwd <dir>] [--only-game] [--only-rejoin]

Groups; without an --only-* option all of them run:
  --only-game    the windows, the beginning of a game, a host that leaves a game and a lobby, a whole short game
  --only-rejoin  a client that is killed and comes back as a new process, resigning, a host that is killed

The two processes need a working directory each, since both write logs/. A directory that does not exist is made, with
config/ of the last commit and links to res/, src/ and the shader caches. ERHE_HEXTILES names another executable.
"""

import argparse
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile

import editor_build

REPO_ROOT = editor_build.REPO_ROOT
WAIT_FOR_DRIVER_S = 600  # how long a process waits for its next steps
ANSWER_TIMEOUT_S = 180
SEED = 7
# Short distances, so that a city is within reach in the first rounds
PARAMETERS = {"seed": SEED, "coastal_city_count": 40, "land_city_count": 50, "minimum_city_distance": 4, "starting_city_count": 3}

# Two cities five hexes from each other and no protection: a whole game in a few turns
SHORT_GAME_PARAMETERS = {"seed": 323, "coastal_city_count": 0, "land_city_count": 2, "minimum_city_distance": 3, "starting_city_count": 1,
                         "protection_turn_count": 0, "starting_technology": 66, "production_factor": 5}
SHORT_GAME_TURN_LIMIT = 80
HOST_LEFT = "The host has closed the game"
ATTACKER_COUNT = 4  # fewer do not take a city that heals

failures = []
check_count = 0


def check(condition, text):
    global check_count
    check_count += 1
    print(f"{'ok  ' if condition else 'FAIL'} {text}", flush=True)
    if not condition:
        failures.append(text)


def default_hextiles():
    named = os.environ.get("ERHE_HEXTILES")
    if named:
        return named
    editor = editor_build.default_editor()
    return os.path.join(os.path.dirname(editor), "hextiles" + os.path.splitext(editor)[1])


def make_working_directory(path):
    if os.path.isdir(os.path.join(path, "config")):
        return
    os.makedirs(path, exist_ok=True)
    archive = subprocess.run(["git", "archive", "HEAD", "config"], cwd=REPO_ROOT, check=True, capture_output=True).stdout
    subprocess.run(["tar", "x"], cwd=path, input=archive, check=True)
    os.makedirs(os.path.join(path, "logs"), exist_ok=True)
    for name in ("res", "src", "spirv_cache", "pipeline_cache"):
        if os.path.exists(os.path.join(REPO_ROOT, name)):
            os.symlink(os.path.join(REPO_ROOT, name), os.path.join(path, name))


def find_free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class Player:
    def __init__(self, name, executable, working_directory, log_directory="hextiles_verify"):
        self.name = name
        self.executable = executable
        self.working_directory = working_directory
        self.directory = os.path.join(working_directory, "logs", log_directory)
        shutil.rmtree(self.directory, ignore_errors=True)
        os.makedirs(self.directory)
        self.request_count = 0
        self.view = None
        self._write("steps_0.json", [self._next_steps(1)])
        self.log = os.path.join(self.directory, "log.txt")
        environment = dict(os.environ, ERHE_LOG_FILE=self.log)
        with open(os.path.join(self.directory, "output.txt"), "w", encoding="utf-8") as output:
            self.process = subprocess.Popen([executable, "--headless", "--script", self._path("steps_0.json")], cwd=working_directory,
                                            env=environment, stdout=output, stderr=subprocess.STDOUT)

    def _path(self, name):
        return os.path.join(self.directory, name)

    def _next_steps(self, index):
        return {"run": self._path(f"steps_{index}.json"), "timeout_s": WAIT_FOR_DRIVER_S}

    def _write(self, name, steps):
        with open(self._path(name + ".partial"), "w", encoding="utf-8") as file:
            json.dump(steps, file, indent=1)
        os.replace(self._path(name + ".partial"), self._path(name))

    def send(self, *steps):
        """Gives the process steps and does not wait for them."""
        self.request_count += 1
        n = self.request_count
        self._write(f"steps_{n}.json", [*steps, {"view": self._path(f"view_{n}.json")}, self._next_steps(n + 1)])

    def receive(self):
        """The view after the last steps."""
        path = self._path(f"view_{self.request_count}.json")
        try:
            editor_build.wait_for_process_condition(self.process, lambda: os.path.isfile(path), ANSWER_TIMEOUT_S, f"the steps of {self.name}")
        except RuntimeError:
            print(f"--- end of {self.log}")
            with open(self.log, encoding="utf-8", errors="replace") as file:
                print("".join(file.readlines()[-12:]))
            raise
        with open(path, encoding="utf-8") as file:
            self.view = json.load(file)
        return self.view

    def play(self, *steps):
        self.send(*steps)
        return self.receive()

    def screenshot(self, name):
        path = self._path(name + ".png")
        self.play({"screenshot": path})
        print(f"     {path}", flush=True)

    def quit(self):
        self.request_count += 1
        self._write(f"steps_{self.request_count}.json", [{"quit": True}])
        return self.process.wait(timeout=60)

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()


def click(item, window=None, index=0):
    arguments = {"item": item, "index": index}
    if window is not None:
        arguments["window"] = window
    return {"click": arguments}


def click_hex(location, button="left"):
    return {"click_hex": {"x": location[0], "y": location[1], "button": button}}


def own_unit(view, unit_id):
    return next((unit for unit in view["own_units"] if unit["id"] == unit_id), None)


def units_of_type(view, type_name):
    return [unit for unit in view["own_units"] if unit["type"] == type_name]


def cities(view):
    return [unit for unit in view["own_units"] if unit["is_city"]]


def distance(view, a, b):
    """Map::distance()"""
    width, height = view["map"]
    dx = (b[0] - a[0] + width // 2) % width - width // 2
    dy = (b[1] - a[1] + height // 2) % height - height // 2
    offset = 0 if dx % 2 == 0 else (1 if a[0] % 2 else -1)
    direct = abs(2 * dy + offset)
    dy2 = min(direct, 2 * height - direct)
    return abs(dx) if abs(dx) > dy2 else (abs(dx) + dy2) // 2


def open_lobby(host, client, port):
    view = host.play({"screenshot": host._path("00_menu.png")}, click("Host Game", "Menu"), {"wait": {"item": {"item": "Open Lobby"}}},
                     {"screenshot": host._path("00_host_game.png")})
    check(view["state"] == "none", "the Host Game window opens without a session")
    view = host.play({"host": {"name": "Ann", "port": port, "player_limit": 2, "parameters": PARAMETERS}}, {"wait": {"state": "lobby"}})
    check(view["lobby"] == ["Ann"], "the host is in its lobby")

    view = client.play(click("Join Game", "Menu"), {"join": {"name": "Ann", "address": "127.0.0.1", "port": port}}, {"wait": {"state": "closed"}})
    check((view["end"], view["refusal"]) == ("The host refused the connection", "The name is taken") or "name" in view["refusal"].lower(),
          f"a second Ann is refused: {view['refusal']}")
    client.screenshot("01_refused")
    view = client.play({"enter": {"item": "Your Name", "text": "Bob"}}, {"enter": {"item": "Port", "text": str(find_free_port())}},
                       click("Connect", "Join Game"), {"wait": {"state": "closed"}})
    check((view["end"], view["refusal"]) == ("The host was not found", "The host refused the connection"), f"Connect to another port fails: {view['end']}")
    view = client.play({"enter": {"item": "Port", "text": str(port)}}, click("Connect", "Join Game"), {"wait": {"state": "lobby"}})
    check(view["lobby"] == ["Ann", "Bob"], "Bob joins through the window")
    view = host.play({"wait": {"lobby_players": 2}})
    check(view["lobby"] == ["Ann", "Bob"], "the host sees Bob")
    host.screenshot("02_host_lobby")
    client.screenshot("02_join_lobby")

    view = host.play(click("Start", "Host Game"), {"wait": {"own_turn": True}})
    other = client.play({"wait": {"own_turn": False}})
    check((view["turn"], view["round"], view["player"], view["is_own_turn"]) == (1, 1, 0, True), "the host has the first turn")
    check((other["turn"], other["player"], other["is_own_turn"]) == (1, 1, False), "the other player waits")
    check(len(cities(view)) == 3 and len(units_of_type(view, "Settler")) == 3, "three cities and three settlers")
    check("seed" not in json.dumps(other), "the view of the client does not have the seed")
    names = [city["name"] for city in cities(view) + cities(other)]
    check(all(names) and len(set(names)) == 6, "the cities of both players have different names")
    check(not any(city["name"] in json.dumps(other) for city in cities(view)), "the client is not told the names of the host's cities")
    host.screenshot("03_first_turn")
    client.screenshot("03_waiting")


def check_waiting_player(client):
    """Commands of the player who waits do nothing."""
    unit = units_of_type(client.view, "Settler")[0]
    before = client.view
    view = client.play(click_hex(unit["location"]), click_hex(unit["location"]), {"key": "end"}, {"key": "keypad 8"})
    check(view["own_units"] == before["own_units"] and view["round"] == before["round"], "a waiting player can look but not move")
    check(view["selected_unit"] != 0 and view["neighbors"] == [], "a waiting player can select")


def set_production(player, city, type_name):
    view = player.play(click_hex(city["location"]))
    if view["selected_unit"] != city["id"]:
        view = player.play(click_hex(city["location"]))
    check(view["selected_unit"] == city["id"], f"a click on the hex selects the city {city['id']}")
    view = player.play(click("Product", "Selection"), {"wait": {"item": type_name}}, {"screenshot": player._path("04_product_combo.png")}, click(type_name))
    check(own_unit(view, city["id"])["production"] == type_name, f"the city produces {type_name}")


def select_unit(player, unit):
    for _ in range(15):
        if player.view["selected_unit"] == unit["id"]:
            return
        player.play(click_hex(unit["location"]))
    raise RuntimeError(f"clicks do not select unit {unit['id']}")


def move_settler(player):
    settler = units_of_type(player.view, "Settler")[0]
    select_unit(player, settler)
    check(player.view["selected_unit"] == settler["id"], "repeated clicks reach the settler in the city")
    target = next(n["location"] for n in player.view["neighbors"] if n["use"] == "move")
    view = player.play(click_hex(target, "right"))
    moved = own_unit(view, settler["id"])
    check(moved["location"] == target and moved["move_points"] < settler["move_points"], "a right click on a neighbor hex moves the settler")
    waiting = view["waiting_count"]
    view = player.play({"key": "space"})
    check(view["selected_unit"] != settler["id"] and view["waiting_count"] <= waiting, "space skips the unit and selects the next one")


def is_round_over(before, after):
    return (after["turn"], after["round"], after["current_player"]) != (before["turn"], before["round"], before["current_player"])


def end_round(player):
    before = player.view
    view = player.play(click("End Round", "Game"))
    check(is_round_over(before, view), f"End Round ends round {before['round']} of turn {before['turn']}")
    return view


def capture_city(player):
    """A settler walks to a free city with one far right click, over several rounds, and becomes the city."""
    view = player.view
    ordered = None
    for _ in range(11):
        view = player.view
        if not view["is_own_turn"]:
            break
        settlers = units_of_type(view, "Settler")
        choices = sorted((distance(view, s["location"], c), s["id"], c) for s in settlers for c in view["free_cities"])
        arrived = next((s for s in settlers if s["location"] in view["free_cities"]), None)
        if arrived is not None:
            select_unit(player, arrived)
            player.screenshot("06_free_city")
            player.play({"enter": {"item": "City Name", "window": "Selection", "text": "New Rome"}})
            view = player.play(click("Capture City", "Selection"))
            city = own_unit(view, arrived["id"])
            check(city["is_city"] and city["name"] == "New Rome", "the settler becomes the city New Rome")
            check(any("captured the city New Rome" in report["text"] for report in view["reports"]), "there is a report of the capture")
            check(ordered is not None, "a far right click brought the settler there")
            player.screenshot("07_captured")
            return True
        if ordered is None or own_unit(view, ordered)["move_to"] is None:
            for (length, settler_id, city) in choices:
                if length < 2:
                    continue
                select_unit(player, own_unit(view, settler_id))
                view = player.play(click_hex(city, "right"))
                if own_unit(view, settler_id)["move_to"] is not None or own_unit(view, settler_id)["location"] == city:
                    ordered = settler_id
                    player.screenshot("05_move_to")
                    break
            else:
                # Nothing to go to yet: look around with the first settler
                player.play(*[{"key": "end"}] * 2)
        end_round(player)
    check(False, "no free city was reached")
    return False


def orders(view):
    """What the keys change."""
    return [(unit["id"], unit["location"], unit["is_waiting"], unit["is_on_sentry"]) for unit in view["own_units"]] + [view["selected_unit"], view["round"]]


def check_keys_of_the_windows(player):
    """A popup and a text field keep the keys of the game, and the game has them back afterwards."""
    city = cities(player.view)[0]
    settler = next(unit for unit in units_of_type(player.view, "Settler") if unit["is_waiting"])
    select_unit(player, settler)
    game_keys = [{"key": name} for name in ("f", "x", "right", "keypad 8", "end", "space")]
    before = orders(player.view)
    view = player.play(click("Leave Game", "Game"), {"wait": {"item": "Stay"}}, *game_keys[:-1], {"wait": {"item": "Stay"}}, click("Stay"))
    check(orders(view) == before, "the keys do nothing while the question to leave is open")
    view = player.play(click("Leave Game", "Game"), {"wait": {"item": "Stay"}}, {"key": "right"}, {"key": "space"})
    check(view["state"] == "playing" and orders(view) == before, "space answers the question and does not skip the unit")

    select_unit(player, city)
    before = orders(player.view)
    view = player.play(click("Product", "Selection"), {"wait": {"item": "Infantry"}}, {"key": "right"}, {"key": "f"}, {"wait": {"item": "Infantry"}},
                       {"key": "escape"})
    check(orders(view) == before, "the keys do nothing while the list of products is open")
    view = player.play(click("Name", "Selection"), {"key": "right"}, {"key": "space"}, {"key": "f"}, {"key": "home"}, {"key": "enter"})
    check(orders(view) == before, "the keys do nothing while the name of a city is edited")
    select_unit(player, settler)
    view = player.play({"key": "f"})
    check(own_unit(view, settler["id"])["is_on_sentry"], "F is a key of the game again")
    select_unit(player, settler)
    view = player.play({"key": "f"})
    check(not own_unit(view, settler["id"])["is_on_sentry"], "and wakes the unit up")


def use_transport(player):
    """A transport in a city takes the settler that is there and sets it down on a neighbor hex."""
    city = cities(player.view)[1]
    set_production(player, city, "Transport")
    while player.view["is_own_turn"] and not units_of_type(player.view, "Transport"):
        player.play(click("End Round", "Game"))
    transport = next(iter(units_of_type(player.view, "Transport")), None)
    settler = next((unit for unit in units_of_type(player.view, "Settler") if unit["location"] == city["location"]), None)
    check(transport is not None and settler is not None and player.view["is_own_turn"], "a transport and a settler are in the city")
    if transport is None or settler is None:
        return
    select_unit(player, transport)
    view = player.play(click("Load Settler", "Selection"))
    check(own_unit(view, settler["id"])["carrier"] == transport["id"], "Load puts the settler into the transport")
    player.screenshot("08_cargo")
    view = player.play(click("Settler", "Selection"))
    check(view["selected_unit"] == settler["id"], "a click in the list selects the carried settler")
    target = next(n["location"] for n in view["neighbors"] if n["use"] == "unload")
    view = player.play(click_hex(target, "right"))
    unloaded = own_unit(view, settler["id"])
    check(unloaded["carrier"] == 0 and unloaded["location"] == target, "a right click unloads it on a neighbor hex")


def finish_turn(player, other):
    while player.view["is_own_turn"]:
        before = player.view
        player.play(click("End Round", "Game"))
        if not is_round_over(before, player.view):
            raise RuntimeError("the round does not end")
    return other.play({"wait": {"own_turn": True}})


def close_lobby(host, client):
    """The host gives up its lobby, which the client is told."""
    port = find_free_port()
    host.play({"host": {"name": "Ann", "port": port, "player_limit": 2}}, {"wait": {"state": "lobby"}})
    client.play({"join": {"name": "Bob", "address": "127.0.0.1", "port": port}}, {"wait": {"state": "lobby"}})
    view = host.play({"wait": {"lobby_players": 2}}, click("Close Lobby", "Host Game"), {"wait": {"state": "closed", "item": {"item": "Open Lobby"}}})
    check(view["state"] == "closed", "Close Lobby closes the session and the window stays")
    view = client.play({"wait": {"state": "closed", "item": {"item": "Connect"}}})
    check(view["refusal"] == HOST_LEFT, f"the client in the lobby is told: {view['refusal']}")
    client.screenshot("13_lobby_closed")
    for player in (host, client):
        player.play(click("Back to Menu"), {"wait": {"item": {"item": "Host Game"}}})


def run(host, client, port):
    open_lobby(host, client, port)
    check_waiting_player(client)
    set_production(host, cities(host.view)[0], "Infantry")
    move_settler(host)
    end_round(host)
    check_keys_of_the_windows(host)
    capture_city(host)
    while host.view["is_own_turn"] and not units_of_type(host.view, "Infantry"):
        host.play(click("End Round", "Game"))
    check(len(units_of_type(host.view, "Infantry")) > 0, "the city has produced Infantry")
    view = finish_turn(host, client)
    check(view["turn"] == 1 and view["current_player"] == 1 and view["selected_unit"] != 0, "the turn goes to the client with a unit selected")
    client.screenshot("08_client_turn")
    set_production(client, cities(client.view)[0], "T.Boat")
    move_settler(client)
    use_transport(client)
    view = finish_turn(client, host)
    check((view["turn"], view["current_player"]) == (2, 0), "turn 2 begins with the host")
    for player in (host, client):
        player.play()
    check(all(host.view[key] == client.view[key] for key in ("turn", "round", "current_player", "winner")), "both see the same turn")
    own_ids = {unit["id"] for unit in host.view["own_units"]}
    check(not own_ids & {unit["id"] for unit in client.view["own_units"]}, "no unit has two owners")
    check(all(unit["id"] in own_ids for unit in client.view["enemy_units"]), "the enemies the client sees are units of the host")
    host.screenshot("09_turn_2")


def leave(host, client, port):
    """The host ends the game, which the client is told; nobody can come back."""
    check(any(ticket["port"] == port for ticket in rejoin_tickets(client)), "the client has a place in the running game")
    host.play(click("Leave Game", "Game"), {"screenshot": host._path("10_leave.png")}, click("Leave"), {"wait": {"item": {"item": "Host Game"}}})
    check(host.view["state"] == "closed", "Leave Game closes the session and shows the menu")
    view = client.play({"wait": {"state": "closed"}}, {"wait": {"item": "Back to Menu"}}, {"screenshot": client._path("10_host_left.png")})
    check(view["refusal"] == HOST_LEFT, f"the client is told: {view['refusal']}")
    check(not any(ticket["port"] == port for ticket in rejoin_tickets(client)), "and has no place to come back to")
    client.play(click("Back to Menu"), {"wait": {"item": {"item": "Host Game"}}})


def attack(player, target):
    """The panzers go to the hexes around the target and strike until they have no move points left. Returns whether one struck."""
    has_struck = False
    for panzer in units_of_type(player.view, "H. Panzer"):
        visited = []
        while player.view["winner"] == -1:
            unit = own_unit(player.view, panzer["id"])
            if unit is None or not unit["is_waiting"]:
                break
            select_unit(player, unit)
            visited.append(unit["location"])
            neighbors = player.view["neighbors"]
            strike = next((n["location"] for n in neighbors if n["use"] == "attack"), None)
            if strike is not None:
                player.play(click_hex(strike, "right"))
                has_struck = True
                continue
            here = distance(player.view, unit["location"], target)
            steps = [n["location"] for n in neighbors if n["location"] not in visited and distance(player.view, n["location"], target) <= here]
            if here <= 1 or not steps:
                break
            player.play(click_hex(min(steps, key=lambda location: distance(player.view, location, target)), "right"))
    return has_struck


def start_short_game(host, client):
    """Returns the port."""
    port = find_free_port()
    start_short_game_at(host, port, client, {"join": {"name": "Bob", "address": "127.0.0.1", "port": port}})
    return port


def start_short_game_at(host, port, client, *join_steps):
    host.play({"host": {"name": "Ann", "port": port, "player_limit": 2, "parameters": SHORT_GAME_PARAMETERS}}, {"wait": {"state": "lobby"}})
    client.play(*join_steps, {"wait": {"state": "lobby"}})
    host.play({"wait": {"lobby_players": 2}}, click("Start", "Host Game"), {"wait": {"own_turn": True}})
    client.play({"wait": {"own_turn": False}})


def play_short_game(host, client):
    """The host takes the only city of the client, so that both see the end of a game."""
    start_short_game(host, client)
    check(host.view["turn"] == 1 and len(cities(host.view)) == 1, "a second game starts in the same processes")
    target = cities(client.view)[0]["location"]
    set_production(host, cities(host.view)[0], "H. Panzer")
    has_attacked = False
    while host.view["winner"] == -1 and host.view["turn"] < SHORT_GAME_TURN_LIMIT:
        is_ready = has_attacked or len(units_of_type(host.view, "H. Panzer")) >= ATTACKER_COUNT
        if is_ready and attack(host, target) and not has_attacked:
            has_attacked = True
            host.screenshot("11_attack")
            client.play({"wait": {"min_new_reports": 1}})
            client.screenshot("11_attacked")
            check(any("attacked you" in report["text"] for report in client.view["reports"]), "the waiting player gets a report of the attack")
            check(client.view["new_report_count"] > 0, "the report is marked as new")
        if host.view["winner"] == -1:
            finish_turn(host, client)
            finish_turn(client, host)
    check(has_attacked, "a panzer has attacked")
    check(host.view["winner"] == 0, f"the host wins in turn {host.view['turn']}")
    view = client.play({"wait": {"game_over": True}})
    check(view["winner"] == 0 and view["players"][1]["eliminated"], "the client has lost")
    host.play({"wait": {"item": "Look at the Map"}})
    host.screenshot("12_victory")
    client.play({"wait": {"item": "Look at the Map"}})
    client.screenshot("12_defeat")
    client.play(click("Back to Menu"), {"wait": {"item": {"item": "Host Game"}}})
    check(client.quit() == 0, "the client quits from the menu")
    check(host.quit() == 0, "the host quits in the game")


def known_units(view):
    """What the host tells of the own units, without the orders, which only the process knows."""
    return [{key: value for key, value in unit.items() if key not in ("is_waiting", "is_on_sentry", "move_to")} for unit in view["own_units"]]


def rejoin_tickets(client):
    """The places in games that the programs in the working directory of the client can come back to."""
    directory = os.path.join(client.working_directory, "state", "hextiles", "rejoin")
    tickets = []
    for name in os.listdir(directory) if os.path.isdir(directory) else []:
        with open(os.path.join(directory, name), encoding="utf-8") as file:
            tickets.append(json.load(file))
    return tickets


def last_connection(player):
    """What the program fills in the next time."""
    with open(os.path.join(player.working_directory, "state", "hextiles", "connection.json"), encoding="utf-8") as file:
        return json.load(file)


def kill_client(host, client):
    client.stop()
    return host.play({"wait": {"away_players": 1}})


def rejoin(client):
    """The newest game is the first in the list."""
    return client.play(click("Join Game", "Menu"), {"wait": {"item": {"item": "Rejoin"}}}, {"screenshot": client._path("20_rejoin_list.png")},
                       click("Rejoin", "Join Game"), {"wait": {"state": "playing", "away_players": 0}}, {"wait": {"min_turn": 1}})


def play_rejoin_games(host, client, players):
    port = start_short_game(host, client)
    finish_turn(host, client)
    set_production(client, cities(client.view)[0], "Infantry")
    before = client.view
    tokens = [ticket["token"] for ticket in rejoin_tickets(client) if ticket["port"] == port]
    check(len(tokens) == 1, "the client has stored its place in the game")

    view = kill_client(host, client)
    check(view["away_players"] == [1] and view["current_player"] == 1, "the host sees that Bob is away, and waits")
    host.screenshot("20_bob_is_away")
    view = host.play(click_hex(cities(host.view)[0]["location"]), {"key": "keypad 8"})
    check(view["turn"] == before["turn"] and view["current_player"] == 1, "the game does not go on without Bob")

    client = Player("second client", client.executable, client.working_directory, "hextiles_verify_rejoin_2")
    players.append(client)
    view = rejoin(client)
    check(view["is_own_turn"] and view["player"] == 1, "a new process comes back to its own turn")
    check(known_units(view) == known_units(before), "with the units, and the production it had chosen")
    check(all(view[key] == before[key] for key in ("turn", "round", "technology", "known_hex_count", "visible_hex_count", "free_cities")),
          "and the same turn and map")
    check(host.play({"wait": {"away_players": 0}})["away_players"] == [], "the host sees that Bob is back")
    client.screenshot("21_back")
    finish_turn(client, host)
    finish_turn(host, client)
    check(client.view["turn"] == before["turn"] + 1, "the game goes on")

    client.play(click("Leave Game", "Game"), {"screenshot": client._path("22_leave.png")}, click("Leave"), {"wait": {"item": {"item": "Host Game"}}})
    host.play({"wait": {"away_players": 1}})
    view = rejoin(client)
    check(view["is_own_turn"], "a player who left comes back through the menu")

    host.play({"wait": {"away_players": 0}})
    kill_client(host, client)
    view = host.play(click("Resign Bob", "Game"), {"screenshot": host._path("23_resign_bob.png")}, click("Resign Player"), {"wait": {"game_over": True}})
    check(view["winner"] == 0 and view["players"][1]["eliminated"], "the host resigns the player who is away and has won")
    client = Player("third client", client.executable, client.working_directory, "hextiles_verify_rejoin_3")
    players.append(client)
    view = client.play(click("Join Game", "Menu"), {"wait": {"item": {"item": "Rejoin"}}}, click("Rejoin", "Join Game"), {"wait": {"game_over": True}})
    check(view["winner"] == 0 and view["own_units"] == [], "Bob comes back and sees that the game is over")
    check(not any(ticket["port"] == port for ticket in rejoin_tickets(client)), "the place in a finished game is forgotten")
    stored = last_connection(host)
    check((stored["name"], stored["host_port"]) == ("Ann", port), "the name and the port of the host are stored")
    logs = ""
    for player in players:
        with open(player.log, encoding="utf-8", errors="replace") as file:
            logs += file.read()
    check(not any(token in logs for token in tokens), "no log has the token")
    host.play(click("Back to Menu", "Game Over"), {"wait": {"item": {"item": "Host Game"}}})
    client.play(click("Back to Menu", "Game Over"), {"wait": {"item": {"item": "Host Game"}}})

    start_short_game_at(host, port, client, click("Join Game", "Menu"), {"wait": {"item": {"item": "Connect"}}},
                        {"screenshot": client._path("24_remembered.png")}, click("Connect", "Join Game"))
    check(client.view["lobby"] == ["Ann", "Bob"], "a new process joins with the name, the address and the port of the last time")
    view = client.play(click("Resign", "Game"), {"screenshot": client._path("24_resign.png")}, click("Give Up"), {"wait": {"game_over": True}})
    check(view["winner"] == 0 and view["own_units"] == [], "a player resigns on the turn of another")
    view = host.play({"wait": {"game_over": True}}, click("Back to Menu", "Game Over"), {"wait": {"item": {"item": "Host Game"}}})
    client.play(click("Back to Menu", "Game Over"), {"wait": {"item": {"item": "Host Game"}}})

    start_short_game(host, client)
    finish_turn(host, client)
    set_production(client, cities(client.view)[0], "Infantry")
    while not client.view["reports"] and client.view["turn"] < SHORT_GAME_TURN_LIMIT:
        finish_turn(client, host)
        finish_turn(host, client)
    settler = units_of_type(client.view, "Settler")[0]
    select_unit(client, settler)
    before = client.view
    host.stop()
    view = client.play({"wait": {"state": "closed", "item": {"item": "Rejoin", "window": "Disconnected"}}})
    client.screenshot("25_disconnected")
    kept = ("own_units", "enemy_units", "reports", "selected_unit", "selected_hex", "turn")
    check(len(view["reports"]) > 0 and all(view[key] == before[key] for key in kept), "the units, the selection and the reports stay after the host is gone")
    view = client.play(click("Look at the Map"), {"key": "f"}, {"key": "space"}, {"key": "end"})
    check(all(view[key] == before[key] for key in kept) and not view["is_own_turn"], "and can only be looked at")
    client.screenshot("25_look_at_the_map")
    view = client.play(click_hex(cities(view)[0]["location"]))
    check(view["selected_unit"] not in (0, before["selected_unit"]), "a click still selects the next unit of the hex")
    view = client.play(click("Rejoin", "Game"), {"wait": {"state": "closed", "item": {"item": "Rejoin", "window": "Join Game"}}})
    check("own_units" not in view and view["reports"] == [], "Rejoin clears them")
    check(view["end"] == "The host was not found", f"Rejoin without a host says: {view['end']}")
    client.screenshot("26_no_host")
    check(client.quit() == 0, "the client quits")


def play_games(host, client, players):
    port = find_free_port()
    run(host, client, port)
    leave(host, client, port)
    close_lobby(host, client)
    play_short_game(host, client)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--hextiles", default=default_hextiles(), help="executable (repository-root relative or absolute)")
    parser.add_argument("--cwd", help="working directory of the host (default: a new temporary one)")
    parser.add_argument("--client-cwd", help="working directory of the client (default: <cwd>_client)")
    parser.add_argument("--only-game", action="store_true", help="run this group")
    parser.add_argument("--only-rejoin", action="store_true", help="run this group")
    args = parser.parse_args()
    runs_all = not (args.only_game or args.only_rejoin)
    groups = []
    if runs_all or args.only_game:
        groups.append(("hextiles_verify", play_games))
    if runs_all or args.only_rejoin:
        groups.append(("hextiles_verify_rejoin", play_rejoin_games))
    executable = args.hextiles if os.path.isabs(args.hextiles) else os.path.join(REPO_ROOT, args.hextiles)
    if not os.path.isfile(executable):
        raise SystemExit(f"no hextiles at {executable}")
    host_directory = os.path.abspath(args.cwd) if args.cwd else os.path.join(tempfile.mkdtemp(prefix="hextiles_verify_"), "host")
    client_directory = os.path.abspath(args.client_cwd) if args.client_cwd else host_directory + "_client"
    for log_directory, play_group in groups:
        print(f"== {log_directory}", flush=True)
        players = []
        try:
            for name, directory in (("host", host_directory), ("client", client_directory)):
                make_working_directory(directory)
                players.append(Player(name, executable, directory, log_directory))
            play_group(*players, players)
        except (RuntimeError, subprocess.TimeoutExpired) as error:
            check(False, str(error))
        finally:
            for player in players:
                player.stop()
    print(f"{check_count - len(failures)} of {check_count} checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
