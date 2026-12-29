#!/usr/bin/env python3
"""The checks of the release workflow and the draft release (doc/building.md "Releases").

    release_check.py tag <tag>                      the tag and CHANGELOG.md fit project(VERSION)
    release_check.py archives <directory> [...]     the directory holds the archives of a release; writes SHA256SUMS
    release_check.py draft <directory> <tag>        both, then a draft release on GitHub with gh
"""
import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

ROOT      = Path(__file__).resolve().parent.parent
PROGRAMS  = ["editor", "power_deluxe", "bfxr"]
PLATFORMS = {"linux": "linux-x86_64.tar.gz", "macos": "macos-arm64.zip", "windows": "windows-x86_64.zip"}
MARKER    = "erhe_package.txt"

# GitHub refuses a longer text of a release
MAX_NOTES = 125000

START_NOTES = """\
### Starting a download

Unpack the whole archive first, and start the program from the directory that it came in.

The programs are not signed with a certificate of a vendor.

- Windows: when SmartScreen says "Windows protected your PC", choose "More info" and "Run anyway". The editor needs a processor
  with AVX2.
- macOS: the first start is refused. Choose "Done" in that message (not "Move to Trash"), then open System Settings,
  "Privacy & Security", scroll down to "Security" and choose "Open Anyway". The button is there for about an hour after the
  refused start.
- Linux: x86-64 with AVX2, glibc 2.39 or newer (Ubuntu 24.04, Debian 13, Fedora 40).

`SHA256SUMS` has the checksum of each archive.
"""


class Release_error(Exception):
    pass


def get_version():
    text = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"^project\(\s*erhe\s+VERSION\s+(\d+\.\d+\.\d+)\s", text, re.MULTILINE)
    if not match:
        raise Release_error("CMakeLists.txt has no project(erhe VERSION <major>.<minor>.<patch>)")
    return match[1]


def get_programs_notes(version):
    """The "Programs" group of the version's section of CHANGELOG.md."""
    text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
    section = re.search(rf"^## \[{re.escape(version)}\][^\n]*\n(.*?)(?=^## |\Z)", text, re.MULTILINE | re.DOTALL)
    if not section:
        raise Release_error(f"CHANGELOG.md has no section '## [{version}]'")
    group = re.search(r"^### Programs[ \t]*\n(.*?)(?=^### |\Z)", section[1], re.MULTILINE | re.DOTALL)
    if not group or not group[1].strip():
        raise Release_error(f"the section of {version} in CHANGELOG.md has no '### Programs' group with entries")
    return group[1].strip()


def check_tag(tag):
    version = get_version()
    if tag != f"v{version}":
        raise Release_error(f"the tag is '{tag}', and a release of project(VERSION {version}) is tagged 'v{version}'. "
                            "A tag with a suffix is refused: a release candidate is a run of the workflow by hand")
    get_programs_notes(version)
    return version


def get_archive_names(platforms):
    version = get_version()
    return {f"{program}-{version}-{PLATFORMS[platform]}": program for platform in platforms for program in PROGRAMS}


def read_marker(path):
    """The version line that the package holds."""
    if path.name.endswith(".zip"):
        with zipfile.ZipFile(path) as archive:
            names = [name for name in archive.namelist() if name.split("/")[-1] == MARKER]
            texts = [archive.read(name) for name in names]
    else:
        with tarfile.open(path) as archive:
            members = [member for member in archive.getmembers() if member.isfile() and (member.name.split("/")[-1] == MARKER)]
            texts = [archive.extractfile(member).read() for member in members]
    if len(texts) != 1:
        raise Release_error(f"{path.name} holds {len(texts)} files {MARKER}, not one")
    return texts[0].decode("utf-8").strip()


def check_archives(directory, platforms, tag):
    """The archives of the platforms and nothing else, all of one version and commit. Writes SHA256SUMS."""
    version  = get_version()
    expected = get_archive_names(platforms)
    present  = {path.name for path in directory.iterdir()} - {"SHA256SUMS"}
    wrong = [f"missing: {name}" for name in sorted(set(expected) - present)]
    wrong += [f"not expected: {name}" for name in sorted(present - set(expected))]
    if wrong:
        raise Release_error(f"{directory} does not hold the {len(expected)} archives of {version}:\n" + "\n".join(wrong))

    commits = {}
    for name, program in sorted(expected.items()):
        line = read_marker(directory / name)
        match = re.fullmatch(rf"{program} {re.escape(version)} \((.+)\)", line)
        if not match:
            raise Release_error(f"{name} says '{line}', not '{program} {version} (<commit>)'")
        commits[name] = match[1]
    listed = "\n".join(f"{name}: {commit}" for name, commit in commits.items())
    longest = max(commits.values(), key=len) # without a tag it is a hash, which each git shortens as it likes
    if not all(longest.startswith(commit) for commit in commits.values()):
        raise Release_error(f"the archives are not of one commit:\n{listed}")
    if (tag is not None) and (set(commits.values()) != {tag}):
        raise Release_error(f"the archives are not of the tag {tag}:\n{listed}")

    lines = []
    for name in sorted(expected):
        with open(directory / name, "rb") as file:
            lines.append(f"{hashlib.file_digest(file, 'sha256').hexdigest()}  {name}\n")
    (directory / "SHA256SUMS").write_bytes("".join(lines).encode("ascii"))
    print("".join(lines), end="")


def gh(*arguments):
    result = subprocess.run(["gh", *arguments], cwd=ROOT, stdout=subprocess.PIPE, text=True)
    if result.returncode != 0:
        raise Release_error(f"gh {' '.join(arguments[:2])} ended with {result.returncode}")
    return result.stdout


def make_notes(tag, version):
    repository = os.environ.get("GITHUB_REPOSITORY", "tksuoran/erhe")
    source = f"https://github.com/{repository}/blob/{tag}/doc"
    notes = (f"{get_programs_notes(version)}\n\n{START_NOTES}\n"
             f"Manuals, here without the pictures that the downloads have: [editor]({source}/editor_manual.md), [power_deluxe]({source}/power_deluxe_manual.md).\n\n"
             f"Changes of the libraries: [CHANGELOG.md](https://github.com/{repository}/blob/{tag}/CHANGELOG.md).\n")
    if len(notes) > MAX_NOTES:
        raise Release_error(f"the text of the release has {len(notes)} characters, more than GitHub takes ({MAX_NOTES})")
    return notes


def make_draft(directory, tag):
    version = check_tag(tag)
    check_archives(directory, list(PLATFORMS), tag)
    notes = make_notes(tag, version)

    # The list has the drafts too; a release of the tag is never replaced or doubled
    releases = json.loads(gh("release", "list", "--limit", "1000", "--json", "tagName,isDraft"))
    for release in releases:
        if release["tagName"] == tag:
            if release["isDraft"]:
                raise Release_error(f"there is a draft release of {tag} already; delete it to have it made again")
            raise Release_error(f"there is a published release of {tag} already, which is not replaced")

    files = [str(directory / name) for name in sorted(get_archive_names(list(PLATFORMS)))]
    files.append(str(directory / "SHA256SUMS"))
    with tempfile.TemporaryDirectory() as temporary:
        notes_file = Path(temporary) / "release_text.txt"
        notes_file.write_text(notes, encoding="utf-8")
        print(gh("release", "create", tag, *files, "--draft", "--verify-tag", "--title", f"erhe {version}", "--notes-file", str(notes_file)), end="")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    tag_parser = commands.add_parser("tag")
    tag_parser.add_argument("tag")
    archives_parser = commands.add_parser("archives")
    archives_parser.add_argument("directory", type=Path)
    archives_parser.add_argument("--platforms", nargs="+", choices=list(PLATFORMS), default=list(PLATFORMS))
    archives_parser.add_argument("--tag", help="the commit of the archives has to be this tag")
    draft_parser = commands.add_parser("draft")
    draft_parser.add_argument("directory", type=Path)
    draft_parser.add_argument("tag")
    arguments = parser.parse_args()
    try:
        if arguments.command == "tag":
            check_tag(arguments.tag)
        elif arguments.command == "archives":
            check_archives(arguments.directory.resolve(), arguments.platforms, arguments.tag)
        else:
            make_draft(arguments.directory.resolve(), arguments.tag)
    except (Release_error, OSError, tarfile.TarError, zipfile.BadZipFile) as error:
        print(f"release_check.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
