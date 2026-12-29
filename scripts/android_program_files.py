#!/usr/bin/env python3
"""Makes the assets of an Android package from the files that its program reads (doc/android.md "Program files").

    python3 scripts/android_program_files.py --list <file> --output <directory> --version-name <x.y.z> --version-code <n>
        [--manual <file>]

The list comes from erhe_install_program() of cmake/package.cmake. Only files that git tracks are taken, with the content
they have in the working tree. Gradle runs this for android-power_deluxe/.
"""
import argparse
import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

from third_party_licenses import COMMIT_KEY

ROOT      = Path(__file__).resolve().parent.parent
FILE_LIST = "program_files.txt" # src/erhe/file/erhe_file/android_program_files.cpp


class List_error(Exception):
    pass


def git(*arguments):
    return subprocess.run(["git", "-C", str(ROOT), *arguments], check=True, stdout=subprocess.PIPE).stdout.decode("utf-8")


def is_at_or_below(path, directory):
    return (path == directory) or path.startswith(directory + "/")


def read_list(path):
    entries = {"program": [], "include": [], "exclude": [], "notices": []}
    for line in path.read_text(encoding="utf-8").splitlines():
        if line:
            key, value = line.split(" ", 1)
            entries[key].append(value)
    return entries


def find_files(included, excluded):
    tracked = [path for path in git("ls-files", "-z", "--", *included).split("\0") if path]
    for directory in included + excluded:
        if not any(is_at_or_below(path, directory) for path in tracked):
            raise List_error(f"git tracks no file at {directory}")
    return [path for path in tracked if not any(is_at_or_below(path, directory) for directory in excluded)]


def make_contents(entries, version, manual=None):
    """The content of each file by its path in the package, which has the layout of the desktop packages."""
    program  = entries["program"][0]
    commit   = git("describe", "--tags", "--always", "--dirty").strip()
    contents = {path: (ROOT / path).read_bytes() for path in find_files(entries["include"], entries["exclude"])}
    contents["LICENSE.txt"]             = (ROOT / "src" / "erhe" / "LICENSE").read_bytes()
    contents["THIRD_PARTY_NOTICES.txt"] = Path(entries["notices"][0]).read_text(encoding="utf-8").replace(COMMIT_KEY, commit).encode("utf-8")
    contents["erhe_package.txt"]        = f"{program} {version} ({commit})\n".encode("utf-8")
    if manual:
        contents["doc/manual.html"] = manual.read_bytes()
    return contents


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--list",         type=Path, required=True)
    parser.add_argument("--output",       type=Path, required=True)
    parser.add_argument("--version-name", required=True)
    parser.add_argument("--version-code", required=True, type=int)
    parser.add_argument("--manual",       type=Path, help="the file of scripts/power_deluxe_android_manual.py")
    arguments = parser.parse_args()
    try:
        entries  = read_list(arguments.list)
        contents = make_contents(entries, arguments.version_name, arguments.manual)
    except (List_error, OSError, subprocess.CalledProcessError) as error:
        print(f"android_program_files.py: {error}", file=sys.stderr)
        return 1

    if arguments.output.exists():
        shutil.rmtree(arguments.output)
    lines = [f"{entries['program'][0]} {arguments.version_name}, version code {arguments.version_code}"]
    for path in sorted(contents):
        target = arguments.output / "program" / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(contents[path])
        lines.append(f"{hashlib.sha256(contents[path]).hexdigest()} {path}")
    (arguments.output / FILE_LIST).write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    print(f"{len(contents)} program files, {sum(len(content) for content in contents.values())} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
