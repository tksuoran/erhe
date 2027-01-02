"""Hosts one Power Deluxe game of AI agents and bots without a window, and keeps its recording.

    python3 scripts/power_deluxe_host.py --agents 2 [--bots 0] [--port 0] [--map-size 128x72] [--land-cities <n>] [--coastal-cities <n>]
        [--starting-cities <n>] [--city-distance <n>] [--protected-turns <n>] [--turn-limit <n>] [--turn-seconds <n>]
        [--seed <n>] [--power_deluxe <path>] [--cwd <dir>] [--recordings <dir>] [--stop-at-end-of-input]
    python3 scripts/power_deluxe_host.py --continue <recording> [--drop <name> ...] [--port 0] [--turn-seconds <n>] [--power_deluxe <path>] ...

It starts a headless power_deluxe in the observer role in a working directory of its own, opens the lobby, adds the bots, starts the game
when all players are there, and prints the port, each turn as it ends and the winner with the reason. What is not given has the value that Host Game
shows. With --continue a recorded game without a winner goes on: its players come back with their names, its bots are there by themselves, and --drop
names those that nobody waits for. It ends when the game is over and the agents have left (they can write a note first), on Ctrl+C and SIGTERM, and with
--stop-at-end-of-input when its standard input ends: scripts/power_deluxe_agents.py --host starts it so and is never outlived by it. It stops
only the power_deluxe that it started, by pid, and then copies the recording into state/power_deluxe/recordings/ of the repository, where
Menu > Replays finds it. The exit code is 0 when there is a recording, else 1.
"""

import argparse
import json
import os
import shutil
import signal
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import power_deluxe_verify

REPO_ROOT = power_deluxe_verify.REPO_ROOT
MAP_SIZES = ("64x36", "96x54", "128x72")
DEFAULT_MAP_SIZE = "128x72"
LOBBY_TEXT = "lobby open on port "  # power_deluxe_agents.py reads the port from this line
AGENT_SEATS_TEXT = "seats of agents: "  # and the names from this one, a JSON list, with --continue
LOAD_TIME_S = 600  # to replay a recorded game to its end
LOOK_INTERVAL_S = 0.2  # between two looks at a file that the game writes
NOTE_TIME_S = 300  # how long the agents have for their notes when the game is over
LAST_NOTE_TIME_S = 10  # the same for a script that is told to stop: the notes of agents that have left can still be on their way
NO_LIMIT_S = 30 * 24 * 3600

WIN_REASONS = {"last_player": "as the last player left", "turn_limit": "by the turn limit"}  # of the line "end" of a recording
OBSERVER_PROTECTED_TURNS = 2  # what Host Game has for a host that observes
HIGHEST_TURN_LIMIT = 1000  # highest_max_turn_count of src/power_deluxe/core/types.hpp

# The option, the field of Game_parameters and the help
GAME_PARAMETERS = (
    ("--land-cities", "land_city_count", "cities inside the land"),
    ("--coastal-cities", "coastal_city_count", "cities at the coast"),
    ("--starting-cities", "starting_city_count", "cities of each player at the start"),
    ("--city-distance", "minimum_city_distance", "the least distance between two cities"),
    ("--protected-turns", "protection_turn_count", "turns without attacks at the start"),
    ("--turn-limit", "max_turn_count", "the turn after which the player with the most cities wins, at least 1 more than the protected turns; 0 is none"),
    ("--enemy-health", "enemy_health", "1 shows every player the hit points of the enemy units in sight (default: 0)"),
    ("--start-production", "start_production", "1 gives each start city a product, T.Boat or Mech Inf; 0 starts them idle (default: 1)"),
    ("--seed", "seed", "seed of the game: the places of the cities, the starts and the battles"),
)


class Stopped(Exception):
    pass


def add_game_arguments(parser):
    """The options that say what game it is; power_deluxe_agents.py --host has them too."""
    group = parser.add_argument_group("the game of the host")
    group.add_argument("--map-size", choices=MAP_SIZES, help=f"size of One Land Mass (default: {DEFAULT_MAP_SIZE})")
    group.add_argument("--turn-seconds", type=int, help="the time of a turn of an agent or bot (default: 60)")
    for option, _, text in GAME_PARAMETERS:
        group.add_argument(option, type=int, help=text)
    group.add_argument("--bots", type=int, help="bots that play too, in the process of the host (default: 0)")
    group.add_argument("--continue", dest="continue_file", metavar="RECORDING", help="go on with this recorded game, in place of a new one")
    group.add_argument("--drop", nargs="+", metavar="NAME", help="with --continue: players that the game does not wait for; they start away")
    group.add_argument("--recordings", help="where the recording is copied to (default: state/power_deluxe/recordings of the repository)")
    group.add_argument("--power_deluxe", help="power_deluxe (default: beside the editor of the default build tree, or ERHE_POWER_DELUXE)")


def find_turn_limit_error(arguments):
    """Why the host would refuse --turn-limit, or None."""
    limit = arguments.turn_limit or 0
    protected = OBSERVER_PROTECTED_TURNS if arguments.protected_turns is None else arguments.protected_turns
    return None if limit == 0 or protected < limit <= HIGHEST_TURN_LIMIT else f"--turn-limit is 0, or {protected + 1} (one more than the protected turns) to {HIGHEST_TURN_LIMIT}"


def find_continue_error(arguments):
    """What goes not with --continue, or None."""
    if arguments.continue_file is None:
        return "--drop is for --continue" if arguments.drop else None
    for option in ("--map-size", *(option for option, _, _ in GAME_PARAMETERS), "--bots"):
        if getattr(arguments, option[2:].replace("-", "_")) is not None:
            return f"{option} does not go with --continue, whose game has its own"
    return None if os.path.isfile(arguments.continue_file) else f"no recording at {arguments.continue_file}"


def get_game_arguments(arguments):
    """The options of add_game_arguments() that were given, as a command line."""
    command = []
    for option in ("--map-size", "--turn-seconds", *(option for option, _, _ in GAME_PARAMETERS), "--bots", "--recordings", "--power_deluxe"):
        value = getattr(arguments, option[2:].replace("-", "_"))
        if value is not None:
            command += [option, str(value)]
    if arguments.continue_file is not None:
        command += ["--continue", os.path.abspath(arguments.continue_file)]
        command += ["--drop", *arguments.drop] if arguments.drop else []
    return command


def say(text):
    try:
        print(text, flush=True)
    except OSError:  # the launcher was killed (EPIPE, or EINVAL on Windows): nobody reads, and the recording is still to be copied
        sys.stdout = open(os.devnull, "w", encoding="utf-8")


class Host:
    """The power_deluxe process, driven by the steps of doc/power_deluxe.md "Script"; every wait ends with the stop event too."""

    def __init__(self, arguments, stop_event):
        self.arguments = arguments
        self.stop_event = stop_event
        self.directory = os.path.abspath(arguments.cwd) if arguments.cwd else tempfile.mkdtemp(prefix="power_deluxe_host_")
        self.player_count = arguments.agents + arguments.bots
        self.guest_count = arguments.agents  # who have to leave at the end
        self.old_line_count = 0  # of the game that goes on, at the beginning of the new file
        self.recording_path = None
        self.recording_offset = 0
        self.last_turn = 1  # as the recording counts: the one that has begun
        self.is_over = False
        power_deluxe_verify.make_working_directory(self.directory)
        power_deluxe_verify.WAIT_FOR_DRIVER_S = NO_LIMIT_S
        self.old_recordings = set(power_deluxe_verify.recording_paths(self.directory))
        # agents of other computers reach this host: it listens on all interfaces unless the caller names an address
        variable = power_deluxe_verify.LISTEN_ADDRESS_VARIABLE
        # a game of people and agents runs on the wall clock, by which the turns are limited; power_deluxe_verify.py asks for the other one
        environment = {variable: os.environ.get(variable), **power_deluxe_verify.WALL_CLOCK}
        if power_deluxe_verify.CLOCK_VARIABLE in os.environ:
            environment[power_deluxe_verify.CLOCK_VARIABLE] = os.environ[power_deluxe_verify.CLOCK_VARIABLE]
        self.player = power_deluxe_verify.Player("host", arguments.power_deluxe, self.directory, "power_deluxe_host", environment=environment)

    def wait_until(self, condition, description):
        """Looks at what the process has written until the condition is met."""
        while not condition():
            if self.player.process.poll() is not None:
                raise RuntimeError(f"power_deluxe ended with {self.player.process.returncode} while waiting for {description}; its log is {self.player.log}")
            if self.stop_event.wait(LOOK_INTERVAL_S):
                raise Stopped

    def play(self, *steps):
        self.player.send(*steps)
        path = os.path.join(self.player.directory, f"view_{self.player.request_count}.json")
        self.wait_until(lambda: os.path.isfile(path), "its steps")
        return self.player.receive()

    def open_lobby(self):
        arguments = self.arguments
        parameters = {field: getattr(arguments, option[2:].replace("-", "_")) for option, field, _ in GAME_PARAMETERS}
        self.play(
            {"host": {"port": arguments.port, "role": "observer", "player_limit": self.player_count, "map": "one_land_mass", "map_size": arguments.map_size,
                      "turn_limit": arguments.turn_seconds, "parameters": {field: value for field, value in parameters.items() if value is not None}}},
            {"wait": {"state": "lobby"}},
        )
        say(f"{LOBBY_TEXT}{arguments.port}")
        for count in range(arguments.bots):
            self.play(power_deluxe_verify.click("Add Bot", "Host Game"), {"wait": {"lobby_players": count + 1}})
        if arguments.screenshot:
            self.play({"screenshot": os.path.abspath(arguments.screenshot)})

    def open_continued_lobby(self):
        arguments = self.arguments
        view = self.play({"continue": {"path": os.path.abspath(arguments.continue_file), "port": arguments.port, "turn_limit": arguments.turn_seconds}},
                         {"wait": {}, "timeout_s": LOAD_TIME_S})
        if view["state"] != "lobby":
            raise RuntimeError(f"the game cannot go on: {view['replays']['message']}")
        for name in arguments.drop or []:
            player = view["lobby"].index(name) if name in view["lobby"] else None
            if player is None or view["seat_states"][player] != "open":
                raise RuntimeError(f"the game does not wait for {name!r}: its players are {', '.join(view['lobby'])}")
            view = self.play(power_deluxe_verify.click(f"Drop {name}", "Host Game"))
        with open(arguments.continue_file, "rb") as file:
            self.old_line_count = sum(line.endswith(b"\n") for line in file) - 1
        seats = list(zip(view["lobby"], view["lobby_kinds"], view["seat_states"]))
        self.guest_count = sum(kind != "bot" for _, kind, _ in seats)
        self.last_turn = view["lobby_turn"]
        say(f"the game goes on in turn {self.last_turn}: " + ", ".join(f"{name} ({kind}{', starts away' if state == 'dropped' else ''})" for name, kind, state in seats))
        say(AGENT_SEATS_TEXT + json.dumps([name for name, kind, state in seats if kind == "agent" and state == "open"]))
        if arguments.screenshot:
            self.play({"screenshot": os.path.abspath(arguments.screenshot)})
        say(f"{LOBBY_TEXT}{arguments.port}")

    def start_game(self):
        condition = {"open_seats": 0} if self.arguments.continue_file else {"lobby_players": self.player_count}
        self.play({"wait": condition, "timeout_s": NO_LIMIT_S})
        self.play(power_deluxe_verify.click("Start", "Host Game"), {"wait": {"replay": True}})
        self.wait_until(self.find_recording, "the recording")

    def find_recording(self):
        new = [path for path in power_deluxe_verify.recording_paths(self.directory) if path not in self.old_recordings]
        self.recording_path = new[-1] if new else None
        return new

    def watch(self):
        self.wait_until(self.read_recording, "the end of the game")

    def read_recording(self):
        """Prints what the recording has new; True at the end of the game. The host writes a line when it happens."""
        with open(self.recording_path, "rb") as file:
            file.seek(self.recording_offset)
            data = file.read()
        complete = data[:data.rfind(b"\n") + 1]
        self.recording_offset += len(complete)
        for text in complete.splitlines():
            if self.old_line_count > 0 and b'"type":"header"' not in text:
                self.old_line_count -= 1  # played before
            elif b'"type":"header"' in text:
                line = json.loads(text)
                say(f"game {'goes on' if self.arguments.continue_file else 'started'}: {', '.join(player['name'] for player in line['players'])} on {line['map']['width']}x{line['map']['height']}")
            elif b'"type":"turn_end"' in text:
                line = json.loads(text)
                players = [f"P{index + 1} {player['cities']} cities {sum(player['units'][1::2])} units" for index, player in enumerate(line["players"])]
                turn = line["turn"] - (1 if line["turn"] != self.last_turn else 0)  # the game can end inside a turn
                self.last_turn = line["turn"]
                say(f"turn {turn} ended: {', '.join(players)}")
            elif b'"type":"end"' in text:
                line = json.loads(text)
                say(f"game over in turn {line['turn']}: P{line['winner'] + 1} has won {WIN_REASONS[line['reason']]}")
                self.is_over = True
        return self.is_over

    def wait_for_notes(self):
        deadline = time.monotonic() + NOTE_TIME_S
        while (time.monotonic() < deadline) and (len(self.play()["away_players"]) < self.guest_count):
            pass

    def take_last_notes(self):
        """After a stop: the game that is over gets what its agents sent before they left."""
        if self.player.process.poll() is not None or not self.find_recording() or not self.read_recording():
            return
        self.stop_event = threading.Event()
        limit = threading.Timer(LAST_NOTE_TIME_S, self.stop_event.set)
        limit.start()
        try:
            self.wait_for_notes()
        except Stopped:
            pass
        finally:
            limit.cancel()

    def close(self):
        """Ends the process, and returns the path of the copy of the recording, or None without a game."""
        if self.player.process.poll() is None:
            is_idle = os.path.isfile(os.path.join(self.player.directory, f"view_{self.player.request_count}.json"))
            if is_idle:  # else it waits inside a step and reads no other
                try:
                    self.player.quit()
                except power_deluxe_verify.subprocess.TimeoutExpired:
                    pass
            self.player.stop()
        if not self.find_recording():
            return None
        self.read_recording()  # what came since the last look; a short game can be over before the first one
        return copy_recording(self.recording_path, self.arguments.recordings)


def copy_recording(path, directory):
    """Never over another file."""
    os.makedirs(directory, exist_ok=True)
    stem, extension = os.path.splitext(os.path.basename(path))
    target = os.path.join(directory, stem + extension)
    number = 1
    while os.path.exists(target):
        number += 1
        target = os.path.join(directory, f"{stem}_{number}{extension}")
    shutil.copyfile(path, target + ".partial")
    os.chmod(target + ".partial", 0o600)  # as the host makes its files
    os.replace(target + ".partial", target)
    return target


def parse_arguments():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--agents", type=int, default=0, help="players that join from outside (default: 0)")
    parser.add_argument("--port", type=int, default=0, help="port of the lobby (default: a free one)")
    parser.add_argument("--cwd", help="working directory of power_deluxe (default: a new one in the temporary directory of the system)")
    parser.add_argument("--screenshot", help="write the Host Game window with the open lobby to this PNG file")
    parser.add_argument("--stop-at-end-of-input", action="store_true", help="stop when the standard input ends")
    add_game_arguments(parser)
    arguments = parser.parse_args()
    error = find_continue_error(arguments)
    if error:
        parser.error(error)
    if arguments.continue_file and arguments.agents:
        parser.error("--agents does not go with --continue, whose game has its players")
    arguments.bots = arguments.bots or 0
    if not arguments.continue_file and (not (2 <= arguments.agents + arguments.bots <= 4) or min(arguments.agents, arguments.bots) < 0):
        parser.error("--agents and --bots are 2 to 4 players together")
    if not (0 <= arguments.port <= 65535):
        parser.error("--port is 1 to 65535, or 0 for a free one")
    arguments.port = arguments.port or power_deluxe_verify.find_free_port(os.environ.get(power_deluxe_verify.LISTEN_ADDRESS_VARIABLE, ""))
    arguments.map_size = arguments.map_size or DEFAULT_MAP_SIZE
    arguments.turn_seconds = 60 if arguments.turn_seconds is None else arguments.turn_seconds
    error = find_turn_limit_error(arguments)
    if error:
        parser.error(error)
    arguments.recordings = os.path.abspath(arguments.recordings or os.path.join(REPO_ROOT, "state", "power_deluxe", "recordings"))
    arguments.power_deluxe = os.path.join(REPO_ROOT, power_deluxe_verify.default_power_deluxe()) if arguments.power_deluxe is None else os.path.abspath(arguments.power_deluxe)
    if not os.path.isfile(arguments.power_deluxe):
        parser.error(f"no power_deluxe at {arguments.power_deluxe}")
    if arguments.cwd and (os.path.realpath(arguments.cwd) == os.path.realpath(REPO_ROOT)):
        parser.error("--cwd is the repository, where the settings of the user are: use another directory")
    return arguments


def take_input():
    """The input for this script alone: on Windows a program that inherits a pipe at which a thread reads can hang at its start."""
    taken = os.dup(0)
    empty = os.open(os.devnull, os.O_RDONLY)
    os.dup2(empty, 0)
    os.close(empty)
    return taken


def stop_at_end_of_input(input_file, stop_event):
    while os.read(input_file, 4096):  # not through the buffer of sys.stdin, whose lock the exit of the process needs
        pass
    stop_event.set()


def main():
    arguments = parse_arguments()
    stop_event = threading.Event()
    for number in (signal.SIGINT, signal.SIGTERM):
        signal.signal(number, lambda *_: stop_event.set())
    if arguments.stop_at_end_of_input:
        threading.Thread(target=stop_at_end_of_input, args=(take_input(), stop_event), daemon=True).start()
    host = Host(arguments, stop_event)
    say(f"power_deluxe has pid {host.player.process.pid} and works in {host.directory}")
    has_failed = False
    try:
        if arguments.continue_file:
            host.open_continued_lobby()
        else:
            host.open_lobby()
        host.start_game()
        host.watch()
        host.wait_for_notes()
    except Stopped:
        say("stopping")
        host.take_last_notes()
    except RuntimeError as error:
        say(f"failed: {error}")
        has_failed = True
    finally:
        copy = host.close()
    say(f"recording {copy}" if copy else "no game, so no recording")
    return 0 if (copy and not has_failed) else 1


if __name__ == "__main__":
    sys.exit(main())
