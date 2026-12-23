#!/usr/bin/env python3
"""Reference data of the bfxr port, taken from the JavaScript of a bfxr2 clone.

Needs node on the PATH and a clone of https://github.com/increpare/bfxr2, given
by --clone or the environment variable ERHE_BFXR2_CLONE. Nothing is written to
the clone. scripts/bfxr_reference.js is the part that runs in node.

    definitions   <data>: definitions/<Synth>.json, definitions/index.json
                  (tab order), templates/ (the .bcol templates), puredata/
    cases         <golden>/cases/<Synth>.json
    files         <golden>/files/: .bfxr and .bcol texts with what the page holds
                  after opening them, silhouettes, random numbers,
                  toFixed(), PureData operators, collated template bounds
    buffer        all samples of the named cases
    load          what the page holds after opening a .bfxr or .bcol file

<data> is src/erhe/bfxr/data, compiled into erhe::bfxr; <golden> is
src/erhe/bfxr/test/golden. --check of the first three compares with the files on
disk instead of writing. --data-dir and --golden-dir redirect them.

Numbers. Golden files hold parameters and samples as hexadecimal floats in
strings; a list is one string with spaces. Selector values are integers.
Definition files hold JSON numbers in the shortest form that reads back to the
same double.

Random numbers. A seed is the 32-bit start state of mulberry32, which replaces
Math.random. SoundDSP.rng(x) is the same generator with the start state
floor(x * 4294967295). A synth's own seed parameter is in the parameters.

A case. The seed starts the stream, the steps run on a new synth (call: a
method with args, where {synth, steps} is another synth after its steps; set:
set_param; lock: set_locked_param), the stream is
started again from the same seed, and the synth renders. So a render depends on
the parameters and the seed only. generate_draws and render_draws count the
calls of Math.random in the two halves. params lists the parameters that differ
from the defaults; the case "defaults" lists all of them. samples holds 16
samples at floor((2 i + 1) length / 32), rms 32 root mean squares of the
segments from floor(i length / 32) to floor((i + 1) length / 32), as float32;
both are empty when length is 0.
disabled and hidden are the parameters for which param_is_disabled() and
param_is_hidden() are true after the steps, left out when there are none.
transition_values has, per transition parameter, the texts that
format_transition_value() gives for values from its minimum to its maximum.
A set case whose value is silent at the defaults has a step before it that makes
it heard. same_as_defaults names the set cases that equal "defaults".
all/min, all/max and all/random/<n> set every parameter (all/min and all/max have
the volume at 1; a mix starts from a preset). limit/<name> are hand-made settings
that reach a limit or branch of a synth that the others miss (c_limit_cases).

Old sounds. files/old_*.bfxr are texts of earlier versions and damaged ones, at
least one for each branch of each apply_params(). sounds.json has the parameters
the page held before and after; before, none has the value a migration sets.

Buffers. "buffer Birdr/defaults" writes one record, "buffer Birdr" one for each
case of the synth in file order, to standard output or --output. A record is:
uint32 name length, the name (ASCII, "<Synth>/<case id>"), uint32 sample count,
float32 samples; all little-endian. The case is run from its golden file, and
the command fails when the parameters it gives differ from that file.
"""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
HELPER = Path(__file__).resolve().with_suffix(".js")


def find_clone(argument: str | None) -> Path:
    value = argument or os.environ.get("ERHE_BFXR2_CLONE")
    if not value:
        sys.exit("bfxr_reference: give --clone or set ERHE_BFXR2_CLONE")
    clone = Path(value).resolve()
    if not (clone / "js" / "synths" / "SynthBase.js").is_file():
        sys.exit(f"bfxr_reference: {clone} is not a bfxr2 clone")
    return clone


def git(clone: Path, *arguments: str) -> str:
    # Without optional locks git status leaves the index of the clone untouched.
    command = ["git", "--no-optional-locks", "-C", str(clone), *arguments]
    return subprocess.run(command, check=True, stdout=subprocess.PIPE, text=True).stdout.strip()


def clone_commit(clone: Path) -> str:
    modified = git(clone, "status", "--porcelain", "--", "js", "templates", "index.html")
    return git(clone, "rev-parse", "HEAD") + ("-modified" if modified else "")


def run_node(request: dict, output=subprocess.PIPE) -> bytes | None:
    result = subprocess.run(["node", str(HELPER), json.dumps(request)], stdout=output)
    if result.returncode != 0:
        sys.exit(f"bfxr_reference: node failed with exit code {result.returncode}")
    return result.stdout


def generate(request: dict) -> dict[str, bytes]:
    reply = json.loads(run_node(request))
    for line in reply["log"]:
        print(f"note: {line}", file=sys.stderr)
    return {name: text.encode("ascii") for name, text in reply["files"].items()}


def generate_cases(request: dict, synths: list[str]) -> dict[str, bytes]:
    names = synths or json.loads(generate({**request, "command": "definitions"})["definitions/index.json"])["synths"]
    # Mixr renders the other synths and takes longest, so it starts first.
    names = sorted(names, key=lambda name: name != "Mixr")
    files = {}
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as executor:
        for part in executor.map(lambda name: generate({**request, "synth": name}), names):
            files.update(part)
    return files


def copy_templates(clone: Path) -> dict[str, bytes]:
    files = {}
    for path in sorted((clone / "templates").glob("*/*.bcol")):
        data = path.read_bytes()
        data.decode("ascii")
        files["templates/" + path.relative_to(clone / "templates").as_posix()] = data
    return files


def write_or_check(root: Path, directories: list[str], files: dict[str, bytes], check: bool, partial: bool) -> int:
    existing = {
        path.relative_to(root).as_posix(): path
        for directory in directories
        for path in (root / directory).rglob("*")
        if path.is_file()
    }
    extra = [] if partial else sorted(set(existing) - set(files))
    if check:
        # A checkout may have converted line ends.
        differing = [
            name for name, data in files.items()
            if name not in existing or existing[name].read_bytes().replace(b"\r\n", b"\n") != data
        ]
        for name in differing + extra:
            print(f"differs: {name}")
        print(f"{len(files)} files compared, {len(differing) + len(extra)} differ")
        return 1 if differing or extra else 0
    for name in extra:
        existing[name].unlink()
    for name, data in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    print(f"{len(files)} files, {sum(len(data) for data in files.values())} bytes")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--clone", help="bfxr2 clone (default: ERHE_BFXR2_CLONE)")
    parser.add_argument("--data-dir", type=Path, default=REPO_ROOT / "src" / "erhe" / "bfxr" / "data")
    parser.add_argument("--golden-dir", type=Path, default=REPO_ROOT / "src" / "erhe" / "bfxr" / "test" / "golden")
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("definitions", "cases", "files"):
        command = commands.add_parser(name)
        command.add_argument("--check", action="store_true", help="compare with the files on disk")
        if name == "cases":
            command.add_argument("synths", nargs="*", help="synths to write (default: all)")
    command = commands.add_parser("buffer")
    command.add_argument("cases", nargs="+", help="<Synth>/<case id>, or <Synth> for all its cases")
    command.add_argument("--output", type=Path, help="file to write (default: standard output)")
    command = commands.add_parser("load")
    command.add_argument("file", type=Path)
    arguments = parser.parse_args()

    clone = find_clone(arguments.clone)
    request = {"clone": str(clone), "command": arguments.command}
    if arguments.command == "buffer":
        request.update(cases=arguments.cases, golden_dir=str(arguments.golden_dir.resolve()))
        if arguments.output is None:
            run_node(request, sys.stdout.buffer)
        else:
            with arguments.output.open("wb") as output:
                run_node(request, output)
        return 0
    if arguments.command == "load":
        request.update(file=str(arguments.file.resolve()))
        print(generate(request)["load"].decode("ascii"), end="")
        return 0

    request.update(commit=clone_commit(clone))
    if arguments.command == "definitions":
        files = {**generate(request), **copy_templates(clone)}
        return write_or_check(arguments.data_dir, ["definitions", "puredata", "templates"], files, arguments.check, False)
    if arguments.command == "cases":
        files = generate_cases(request, arguments.synths)
        return write_or_check(arguments.golden_dir, ["cases"], files, arguments.check, bool(arguments.synths))
    return write_or_check(arguments.golden_dir, ["files"], generate(request), arguments.check, False)


if __name__ == "__main__":
    sys.exit(main())
