# erhe_version

Stability: stable

## Purpose

The build's identity: the project version of the root `CMakeLists.txt`
(`project(VERSION)`) and the source tree's `git describe --tags --always --dirty`,
compiled into one translation unit that is regenerated at every build. The
first line of the log of each program starts with its version line, so every
`logs/log.txt` names the code that wrote it; the editor also logs
`get_description()` beside the dependency commits CMake captures
(`ERHE_GEOGRAM_GIT_COMMIT`, `ERHE_BVH_GIT_COMMIT`).

The version has three parts, `<major>.<minor>.<patch>`; a release is tagged
`v<major>.<minor>.<patch>` ([plans/releases.md](../plans/releases.md) D2).

## Public API

`erhe_version/version.hpp`, namespace `erhe::version`:

- `get_project_version()` - `"0.1.0"`, the `project(VERSION)` value.
- `get_git_describe()` - the `git describe` output, e.g. `414c4e285` on an
  untagged commit, `v0.1.0-12-g414c4e2-dirty` past a tag with uncommitted
  changes; `"unknown"` when the tree is not a git checkout or git is not
  found.
- `get_description()` - `"erhe <project version> (<git describe>)"`.
- `get_version_line(program)` - the version line of a program ("Version line").

## Version line

`editor --version`, `power_deluxe --version` and `bfxr --version` write one line to
standard output and exit with 0, before they enter their directories, open a
log or make a window:

    <program> <major>.<minor>.<patch> (<git describe>)

for example `bfxr 0.1.0 (v0.1.0-12-g414c4e2-dirty)`. `<program>` is `editor`,
`power_deluxe` or `bfxr`. The first two words, separated by one space, are what a
tool compares with a tag. A build that does not know the `git describe` writes
the first two words only. The same text starts the first line of the log
(`erhe::file::log_program_directories()`), and the About window of bfxr shows it.

## How it is generated

`src/erhe/version/generate_version.cmake` is a CMake script that writes
`<build>/src/erhe/version/version.cpp` from the three inputs
(`ERHE_VERSION_OUTPUT`, `ERHE_PROJECT_VERSION`, `ERHE_SOURCE_DIR`). The
library's `CMakeLists.txt` runs it once at configure time, so the file
exists when the generator runs, and the `erhe_version_stamp` custom target
runs it at every build (`BYPRODUCTS version.cpp`, `erhe_version` depends on
it). The script stages the content and copies it over the output with
`configure_file(... COPYONLY)`, which leaves the file untouched when the
content is unchanged, so a build at the same commit recompiles nothing and a
new commit recompiles one translation unit.

## Dependencies

None.
