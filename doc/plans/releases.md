# Releases: packages of the editor, hextiles and bfxr on GitHub

Status: proposed

Extends [../building.md](../building.md) and the "CI" section of [../testing.md](../testing.md). "Steps" says
what is built. A line marked "unverified" was not checked; "Unverified" at the end says how to check it.

## Goal

A tag makes a GitHub release with packages for Windows, macOS and Linux. Each of `editor`, `hextiles` and
`bfxr` is a package that starts from the place where it was unpacked, without a clone and by a double click,
holds the resource files that program reads and no others, and carries the licence notices of what it contains.
The hextiles package has a user manual. A package is published only after it has run from a clean directory.

## Present state

### How the programs find and write files

P1. All programs find a resource root and a user root at their start (R1 - R4, [../erhe/file.md](../erhe/file.md)
"Program directories"; the editor: [../editor/config.md](../editor/config.md) "Files").
P2. So the working directory a double click gives a program does not matter.
P3. No path literal of the programs names `src/` or the build tree; the run path (P12) is the only build path
a binary uses. The `src` link that `scripts/hextiles_verify.py` puts into its working directory is not needed by a
package: the groups of the package test pass without it.
P4. Reads, by program:

| Program | Reads |
| --- | --- |
| all three | `config/<program>/` (graphics settings, log levels, window and ImGui layout); `res/fonts/SourceSansPro-Regular.otf` and `SourceCodePro-Semibold.otf` (`src/erhe/imgui/erhe_imgui/imgui_renderer.hpp:44`) |
| `bfxr` | nothing else: its presets and its licence are compiled in (`src/erhe/bfxr/erhe_bfxr/embedded_data.hpp`), the ImGui shaders are in the code |
| `hextiles` | `res/shaders/text.vert` and `text.frag`, which include nothing (`src/erhe/renderer/erhe_renderer/text_renderer.cpp:31`); of `res/hextiles/`: `shaders/tile.*` and `zoom.*`, `hextiles.png`, `mask.png`, `tilesets/`, `unit_icons/` (a directory listing, `src/hextiles/unit_icons.cpp:93`), `sounds/<name>.wav` at the first sound (`game/sound_player.cpp:206`), the four definition files, `map_new` |
| `editor` | all of `res/shaders/`, `res/fonts/` (also the two icon fonts) and of `res/editor/`: `shaders/`, `polyhedra/`, `kit_shapes/`, `kit_shape_templates/`, `texture_graph/library/`, and what the asset browser lists below `res/editor/assets/` and `scenes/`, which a package does not have; `config/editor/` with the startup script `commands.json` |

No program source names `res/hextiles/store/` (old versions and a paint file), `res/hextiles/images/`,
`res/editor/images/`, `res/editor/models/` or `res/example/` (the last is for `src/example`), nor a file of `res/editor/icons/`
(the sources of `icons.ttf`) or `res/editor/graphs/` (four files of `geometry_nodes_smoke_test.py`).
The default window layout of hextiles is `config/hextiles/window_imgui_host_imgui.ini`: no code builds one, and without
the file its windows lie on each other.
P5. Writes, all below the working directory: `logs/` (`log.txt`, `stderr.txt`, `vulkan.txt`), `spirv_cache/`,
`pipeline_cache/`, `cache/` (present calibration, shader analytics), `state/` (hextiles: `rejoin/`,
`connection.json`, `view.json`, `recordings/`, `src/hextiles/game/game.cpp:31`; the editor's per-user state),
`config/<program>/` (settings, `*.ini`, `windows.json`). The editor also writes below `res/editor/` of the user root:
saved scenes (`scenes/`), fetched assets and materials (`assets/`), group files (`graphs/`), all named in
`src/editor/assets/asset_paths.hpp`. `--headless` writes no configuration file. The MCP token is read from the home directory.
P6. Shaders are GLSL text, compiled at run time (glslang, `ERHE_SPIRV`); `spirv_cache/` and `pipeline_cache/`
fill at the first start, so a package ships neither.
P7. Hextiles network: bots run in the process of the host; an invitation is a shared key and needs no
certificate file (`doc/hextiles.md` "Invitations"); a game needs the same `protocol_version`
(`src/hextiles/net/protocol.hpp:21`) and the definitions of the host, which the host sends. Port forwarding
uses miniupnpc and libnatpmp, linked statically. `hextiles_agent`, `hextiles_sim`,
`scripts/hextiles_agents.py` and `scripts/hextiles_host.py` are for AI agent games and measurements; hextiles
starts none of them.
P8. An editor of a clone starts its MCP server at every start, on 127.0.0.1:3743 and without a token unless one is set up
(`src/editor/mcp/mcp_server.cpp`); its tools read and write files. A packaged editor starts it only with `--mcp` (D9).

### Size of the tracked resources

P9. 16 MiB in 553 files; `config/` is 1.0 MiB in 44 files, nearly all `config/editor/`.

| Directory | KiB | Directory | KiB |
| --- | --- | --- | --- |
| `res/editor/assets` (24 test scenes, one figure) | 6195 | `res/fonts` (the Material Design font is 1277, its unused `.css` 408) | 2055 |
| `res/editor/models` | 1738 | `res/shaders` | 699 |
| `res/editor/polyhedra` | 1604 | `res/hextiles` (of it `store/` 253) | 517 |
| `res/editor/kit_shapes` | 1118 | `res/editor/texture_graph` | 265 |
| `res/editor/shaders` | 157 | `res/editor/icons`, `images`, `graphs`, `kit_shape_templates` | 163 |

The sets of the packages, `res/` and `config/` together, are 0.4 MiB for bfxr, 0.6 MiB for hextiles and 4.9 MiB for the
editor. A working clone holds
far more that is untracked and ignored (`res/editor/assets/*` reaches gigabytes, `config/editor/user_state.json`,
`*.ini`), and tracked configuration files carry the user's own edits; the Android build stages tracked files
only for this reason (`android-project/app/build.gradle:164`).

### Build, libraries, CI

P10. The Linux packages are made by `scripts/package.py` ([../building.md](../building.md) "Release packages"). No bundle property,
release wrapper for Windows or macOS, or release workflow exists.
P11. The wrappers for development put their own options after the caller's, so a caller cannot turn Tracy or the tests
off (`doc/building.md` "Notes on Specific Options"): a release has wrappers of its own (R10). The Windows wrappers
set `ERHE_PROFILE_LIBRARY=tracy`, `ERHE_XR_LIBRARY=openxr`, `ERHE_USD_LIBRARY=lightusd`; Linux sets `box3d`
physics.
P12. Linux, measured with `readelf -d` and `objdump -T` on the packages, built with GCC 13 on Ubuntu 24.04:
- Built with the tree and needed beside the executable: `libgeogram.so.1.10.2` and `libtbb.so.12`, by the editor alone. The GCC
  of Ubuntu links with `--as-needed`; in a tree of clang hextiles and bfxr need both too (through `erhe::renderer`).
- From the system: `libz`, `libX11`, `libstdc++`, `libgcc_s`, `libm`, `libc`, and with clang `libatomic`. FreeType, HarfBuzz and
  fastgltf link no library that the build machine has installed (`doc/cmake_conventions.md` "Dependencies").
  Opened by name at run time: `libvulkan.so.1` (volk), the Wayland and X libraries (SDL, static), the sound
  system (miniaudio).
- OpenSSL, miniupnpc, libnatpmp and SDL are static (`cmake/triplets/`, `CMakeLists.txt`). OpenSSL holds the path of the
  build tree that vcpkg built it in, as the places of engines and provider modules, of which the programs load none.
- Floors: `GLIBC_2.38`, `GLIBCXX_3.4.32`. The run path is `$ORIGIN`.
- x86-64 code is compiled for AVX2 and FMA (`cmake/JoltPhysicsCompatibility.cmake:63`).
- Sizes in MiB:

  | | Archive | Unpacked | Executable |
  | --- | --- | --- | --- |
  | editor | 53.7 | 137.8 | 125.9 |
  | hextiles | 16.3 | 39.3 | 38.3 |
  | bfxr | 9.5 | 23.4 | 22.7 |
- `hextiles_agent` needs `libz` and the C and C++ runtimes only.
P13. Windows: the C runtime is the DLL one (`CMakeLists.txt:219`): `MSVCP140.dll`, `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`, and for the
editor `MSVCP140_ATOMIC_WAIT.dll`; the editor also needs `tbb12.dll` of `bin/` (measured with `dumpbin`), the Vulkan loader
is the one of the GPU driver. The programs are console programs (`main()`, no `WIN32_EXECUTABLE`), so a double
click opens a console window too. macOS: no bundle, Xcode signing is switched off (`CMakeLists.txt:125`), no
deployment target or architecture is set, and the Vulkan build looks for an installed Vulkan SDK
(`src/erhe/graphics/erhe_graphics/vulkan/vulkan_device_init.cpp:246`); the Metal build needs nothing installed.
Measured on macOS with `otool -L` (Metal, arm64): outside the system the programs need `libgeogram.1.10.2.dylib` and
`libtbb.12.dylib`, both through `@rpath`; the run paths are build tree paths; the least macOS is the one of the build
machine's SDK unless `CMAKE_OSX_DEPLOYMENT_TARGET` is set, which it is (D16).
P14. CI (`.github/workflows/build.yml`): on a push to `main`, a pull request or by hand; Linux
(`ubuntu-latest`, Release, OpenGL and Vulkan), macOS (`macos-latest`, Debug, Metal and Vulkan), Windows
(`windows-2025-vs2026`, Debug, OpenGL, Vulkan, headless), the lavapipe GPU tests and the Quest APK. It builds
`editor` and `erhe_tests` only: the executables `hextiles` and `bfxr` are built on no runner, and no runner
builds the Release configuration on Windows or macOS. The runners have no GPU; lavapipe gives Linux a Vulkan
device. Reusable as they are: the CPM cache step, the Linux package list, the lavapipe setup,
`scripts/ci_run_tests.py`.
P15. macOS (Metal 3, Jolt, arm64): the three programs build in Debug and Release and run; the hextiles groups `game` and
`animation` and all groups of `bfxr_verify.py` pass, the sound device opens (nobody listened).
The steps 3 to 7 are built and run there too: network and file tests, and the program directories from a clone, a package layout and
a bundle layout (made by hand). Windows (MSVC 14.52, Vulkan): the three programs build in Debug and Release, run headless in Release and
draw; `game`, `animation`, `rejoin`, `continue` and `tileset` of `hextiles_verify.py` and all of `bfxr_verify.py` pass, and so does
each deviceless test suite in Debug (nobody listened; the headless wrapper is not built; steps 3 to 5 are not built there). The map of hextiles has not run on OpenGL.
P16. Version: `project(erhe VERSION 0.1.0)`; the editor, hextiles and bfxr have `--version`, every program's first
log line has the version, and the title of hextiles and the About of bfxr show it (`doc/erhe/version.md`). No `v*`
tag exists. `CHANGELOG.md` has `[Unreleased]` only, with a `### Programs` group. The Android package
has its own `versionName "1.0"` (`android-project/app/build.gradle`).

### Licences

P17. `cmake/third_party_licenses.json` lists the dependencies, the copied code and the files below `res/`;
`License.txt`, `res/NOTICES.md` and configure's `THIRD_PARTY_NOTICES_<program>.txt` come from it
(`doc/cmake_conventions.md` "Third-party licences").
P18. Geogram is built without TetGen (GNU Affero GPL 3), Triangle (no commercial use without an arrangement),
D11, and HLBFGS (non-commercial purposes only), D15; erhe calls neither of the first two (its Delaunay is `BDEL`, `src/erhe/geometry/erhe_geometry/geometry.cpp:954`).
Terms that bind a package of the Linux Vulkan build (the table states each): Mango compiles UnRAR (its
licence forbids re-creating RAR compression and its text goes into the documentation); libdwarf, linked statically
through cpptrace, is LGPL 2.1 (the notices of a package say where the source of the build is and how to build it with a changed one); one texture graph shader
function is CC BY-SA 3.0; FreeType (FTL),
the BSD and Apache parts ask for their notices in the documentation, which the notices file is.
P19. Assets with a stated licence: the icon font (`res/fonts/MaterialDesignIcons-LICENSE.txt`), the Source fonts (`res/fonts/OFL.txt`), the texture graph library
(`res/editor/texture_graph/library/LICENSE.md`, Material Maker, MIT), `RiggedFigure` (CC BY 4.0), the OpenVDB
shader headers (`res/shaders/pnanovdb/openvdb_license.txt`), bfxr's material (`src/erhe/bfxr/LICENSE`).
P20. Origins of the assets that state none (the user, 2026-12-23, and the sources named):
- PowerBattle (`res/hextiles/hextiles.png`, `mask.png`, `sounds/*.wav`, `map_new`, the unit and terrain values):
  the user's own work, all of it, from the mid 1990s. `res/hextiles/unit_icons/*.svg`: the user's PowerBattle
  graphics, vectorized with ChatGPT.
- `res/editor/icons/*.svg` and `res/fonts/icons.ttf`, built from them by `scripts/build_icon_font.py`: 21 by the user,
  29 drawn by Claude for erhe in place of Blender's. The editor loads the font only.
- `res/editor/polyhedra/johnson.json`: made by `scripts/build_johnson_solids.py` from the Netlib polyhedron database
  (https://netlib.org/polyhedra/), which states no terms of its own; Netlib says of its contents that most have no
  restrictions and that the authors are to be asked (https://netlib.org/misc/faq.html).
- `res/editor/assets/textures/grid.png`: by the user.
- `res/fonts/materialdesignicons-webfont.ttf`: Pictogrammers, Material Design Icons 7.4.47, Apache 2.0.
- The footstep patches of bfxr (`src/erhe/bfxr/data/puredata/`): by Andy Farnell (obiwannabe). Bfxr2 took them from
  Farnell's `footsteps-poly.pd` of 2007 (https://gist.github.com/increpare/dc5d54d7484211b259de9ef9fb0d140c; `dirt.pd` is in it
  word for word but for the canvas line, the others are edited). Neither the gist, bfxr2 nor the code download of
  Farnell's book "Designing Sound" gives a licence for them.

P21. Code from others without a stated licence: the look-up of 2026-12-23 found some, and all of it is out of the packages (step 6b).
The texture graph nodes shard FBM and triangle Voronoi
came through Material Maker from two shadertoy shaders that state none (dlKyWw, ss3fW4); the user, 2026-12-24: "Replace".
Shard FBM is written anew, triangle Voronoi is removed ([../editor/texture_graph.md](../editor/texture_graph.md) "Shard FBM").

## Decisions for the user

Ruled by the user on 2026-12-23 ("Proceed as recommended"): D1 - D11, D13 and D14 are decided as recommended
below. D12, the user on the same day: PowerBattle, its icons and `grid.png` are the user's own work and are shipped;
"Do not include any test scenes for now", so of `res/editor/assets/` a package holds none, nor `res/editor/models/`.
The user, later that day: "Rebuild from netlib" (done), "Use Fable 5.2 to create replacement icons, we drop use
of blender icons" (done). Open in D12: the footstep patches.

D1. Packages. Recommended: one archive per program and platform, nine files per release, each complete in
itself. Reason: a hextiles player downloads a few tens of MB and not the editor, and "the minimum set of each"
is then a property of the archive. The other choice is one archive per platform with shared fonts and libraries.
D2. Version. Recommended: one version for the repository, tag `v<major>.<minor>.<patch>` equal to
`project(VERSION)`, first release `0.1.0`; `CHANGELOG.md` gets a "Programs" group per version with what a user
of the editor, hextiles and bfxr notices, and the release text is that version's section. Reason: the programs
are marked experimental, and the changelog rule of `doc/README.md` already renames `[Unreleased]` at a release.
D3. Where a packaged program writes. Recommended: a per-user directory, built before the first release (the
design is "Directories" below). Reason: the unpacked package then works read-only, as a macOS bundle and in a
later AppImage or installer, and a later move would strand saved games and settings. The other choice is to
write into the unpacked directory, which is one small step (the executable's directory joins the search of P1)
and fails in a read-only place and in a macOS bundle.
D4. macOS signing. Recommended for the first release: ad-hoc signature only, with the "Open Anyway" steps in the
release text; add Developer ID signing and notarization as a later step when the user has an Apple Developer
membership. Reason: yearly cost and secrets in CI for programs marked experimental. Without notarization
Gatekeeper refuses the first start of a downloaded program.
D5. Windows signing. Recommended: none at first; SmartScreen then shows "Windows protected your PC" with "Run
anyway", which the release text says. Reason as D4.
D6. Linux. Recommended: `tar.gz`, built on Ubuntu 24.04, so the floor is glibc 2.39 and libstdc++ of GCC 13
(Ubuntu 24.04, Debian 13, Fedora 40 and later), x86-64. Reason: it is what CI builds daily; an older floor
needs an older runner with a newer compiler and a bundled libstdc++. AppImage waits for D3 and a request.
D7. macOS. Recommended: Apple silicon only, the Metal backend, one `<Program>.app` per archive (`zip`). Reason:
Metal needs nothing installed (P13) and MoltenVK is not a supported driver; the hosted runner is arm64. An Intel
build is a second runner and a second triplet.
D8. Editor features. Recommended: Jolt physics on all three (the main backend), OpenXR off (one more shared
library in every package for a feature no release user has tested), USD on where step 1 shows it builds in
Release (Linux is known to), Tracy off, tests off.
D9. The editor's MCP server. Recommended: a packaged editor starts it only with `--mcp`; a clone keeps today's
behavior. Reason: P8, a listening port with file tools in a program other people download.
D10. Companions of hextiles. Recommended: the first release holds `hextiles` only; `hextiles_agent` and the
launcher scripts stay in the repository. Reason: they need Python, a signed-in `claude` command and a host
without invitation (P7), and the agent is not built on Windows yet (P15).
D11. TetGen and Triangle (P18). Both are off in every build. Reason: nothing calls them, and with
them every binary is distributed under the Affero GPL and Triangle's terms.
D12. The assets of P20 that are not the user's:
- Footstep patches, recommended: the user asks Andy Farnell for permission; until there is an answer a package is built without
  Footsteppr. Reason: without a licence there is no permission to redistribute.
D13. The manual. Recommended: Markdown source as a new document `hextiles_manual` in `doc/`, shipped as one HTML file with its
pictures inside, opened from a "Manual" item of the hextiles menu in the system's browser. Reason: one source
that the repository renders too, no viewer to write.
D14. Publishing. Recommended: the workflow makes a draft release; the user publishes it after "Package test".
Reason: two of three platforms cannot be run on a hosted runner (P14).

Ruled on 2026-12-23, later ("Proceed as recommended. erhe is opensource and non commercial."): D15 as recommended;
UnRAR inside mango, libdwarf and the CC BY-SA shader function (P18) are shipped with their notices. The footstep
patches stay open, since nobody has given a permission for them.

D15. HLBFGS (P18): done, `GEOGRAM_WITH_HLBFGS` is `OFF` for every build. Reason: its non-commercial term is no part of an
open source licence, and binds who takes erhe further. `remesh()` runs 200 Lloyd iterations in place of 5 and 30 Newton
iterations: the same evenness on a sphere and a torus with 2000 points, in about 0.24 s in place of 0.06 s.
D16. The least macOS version is 26.0 (the user, 2026-12-24), set in `CMakeLists.txt` and in both macOS vcpkg triplets.
Reason: the shaders are MSL 3.2, which needs macOS 15, and the Metal 4 backend needs 26. It can be lowered to 15 later for
a Metal 3 build. Programs built for 26 do not start on an older CI runner. Measured on macOS 27 with this target: every
binary states 26.0, and the hextiles group `game`, the bfxr group `shell` and `erhe_usd_tests` pass.

## Design

### Directories

R1. A program has a resource root, which it only reads, and a user root, which it writes.
R2. A package is marked: its resource root holds `erhe_package.txt`, which a clone never has. The resource root is the
marked root found from the executable upward, whatever the working directory is; without one it is the first directory
with `res/fonts/` and `config/<program>/` from the working directory upward, then from the executable
upward. In a macOS bundle it is `Contents/Resources`.
R3. The user root is `ERHE_USER_DIRECTORY` when set, in a clone too. Otherwise it is the resource root itself when that is
not marked, so a clone and every script write where they always did, and for a package `erhe/<program>/` below the
per-user data directory of the platform: `%LOCALAPPDATA%`, `~/Library/Application Support`, `$XDG_DATA_HOME` or
`~/.local/share`. A user root that can not be made, entered or written ends the program with 1 and a line on stderr.
R4. The program makes the user root its working directory before it opens the log, so every write of P5 lands
there unchanged. Reads below `res/` and reads of a default configuration file go through one function of
`erhe::file` that puts the resource root in front; on Android it returns the path as it is. A configuration
file is read from the user root when it is there and from the resource root otherwise. This direction is chosen
because a read that was missed fails at once and visibly, while a missed write would land in the package.
R5. The editor's own writes below `res/editor/` (P5) keep that relative path below the user root, and the asset browser lists
both roots in one tree. One relative path for both roots needs no case for a clone, and a scene moves between a clone and a
package with its references.
R6. The first log line names the version, both roots and the executable.

### Package

R7. Install rules are CMake `install()` commands with one component per program: `erhe_install_program()` (`cmake/package.cmake`)
in the `CMakeLists.txt` of the program ([../cmake_conventions.md](../cmake_conventions.md) "Packages"). A resource directory a
program reads is installed whole, with the exceptions named beside it; configuration files are named one by one.
CPack makes the archives (`ZIP` on Windows and macOS, `TGZ` on Linux), with one configuration per program, since the
name of the top directory is one for a whole configuration.
R8. Layout of `<program>-<version>-<platform>/`: the executable and its shared libraries in one directory (on
macOS `Contents/MacOS` and `Contents/Frameworks`), `erhe_package.txt` (R2), `res/`, `config/<program>/`, `LICENSE.txt`,
`THIRD_PARTY_NOTICES.txt`, and for hextiles `manual.html`. The run path is `$ORIGIN` and
`@executable_path/../Frameworks`. The libraries are the shared library targets in the link closure of the program
(`install(RUNTIME_DEPENDENCY_SET)` leaves out what the build itself makes), and on Windows those of `InstallRequiredSystemLibraries` for
the C runtime.
R9. Resource files come from a `git archive` of the built commit, never from the working tree (P9): `scripts/package.py` unpacks
it into `<build>/package_source/` and names that directory to the install rules with `ERHE_PACKAGE_SOURCE_DIR`.
R10. A release build (`ERHE_PACKAGE_BUILD`) is configured by `scripts/configure_release_<platform>` into `build_release_<platform>/`:
Release, tests, Tracy, sanitizers and OpenXR off, the backend of D6 - D8. Binaries are stripped; the symbols (`.debug`, dSYM, PDB) are a workflow artifact.
R11. A package's `THIRD_PARTY_NOTICES.txt` is the `THIRD_PARTY_NOTICES_<program>.txt` that configure writes
(P17), with the commit of the program put in at the install. `res/NOTICES.md` names every group of files below
`res/`, which the package test checks.
R12. `scripts/package.py` runs the release configure, the build of the three targets, the install per
component, CPack and `SHA256SUMS`; the workflow and a developer run the same script.

### The resource set stays true

R13. The set is derived by `scripts/package_verify.py` from what the programs open, and is checked at every
release in both directions. On Linux it runs the checks of "Package test" under `strace -f -e trace=%file` and
compares the paths below the package with the installed files:
- a path that was looked for and is not there fails the release, unless `scripts/package_optional.txt` names it
  with its reason (a file a program probes for and can do without);
- an installed file that nothing opened is listed, and fails unless it is in `scripts/package_unopened.txt`
  with its reason (a licence text, the sibling of a lazily loaded file, sample content of the editor).
R14. Lazily loaded files are covered by R7's whole directories: the trace decides which directories a program
needs, not which files of them. The checks are chosen so that each directory of P4 is opened at least once (a
sound is played with `--sound silent`, each tile set is selected, the editor opens each of its windows).
R15. Windows and macOS packages have the same resource files by construction (one set of install rules); their
own test is that the programs start and draw from a clean directory.

### Workflow

R16. `.github/workflows/release.yml` ([../building.md](../building.md) "Releases") runs on a pushed tag `v*` and by hand (then it stops before the release
and keeps the archives as artifacts). Jobs: the manual (Linux, once, an artifact for the three package jobs);
one package job per platform (`ubuntu-24.04`, `macos-latest`, `windows-2025-vs2026`) that runs
`scripts/package.py` and `scripts/package_verify.py`; a last job with `contents: write` that checks that the
tag equals `project(VERSION)` and that `CHANGELOG.md` has that version, writes `SHA256SUMS` over all archives,
and runs `gh release create --draft` with the `Programs` group of the version's section as text, since GitHub takes
at most 125000 characters. It uses the actions `build.yml` already uses and the `gh` command of the runner.

## Hextiles manual

What exists: `doc/hextiles.md` holds the rules a player needs ("Playing on two or more computers", "Playing",
"Invitations", "Players elsewhere", "Continuing a game", "Reviewing a game", "Size of the user interface")
mixed with class names and design; the rules are in `doc/plans/hextiles_mvp.md` (R1 - R15) and
`hextiles_features.md` (R16 on). The original manual of PowerBattle is outside the repository. The program has
no help, and its About item is ImGui's.

The reader plays the game, has not seen the source, and may never have played PowerBattle. The manual names no
class, file of the source or script.

Outline:
1. What the game is; what a package needs to run (system, graphics driver, the first start).
2. A first game against bots on one computer, step by step, with pictures.
3. The screen: each window in one paragraph.
4. Turns, cities and production. 5. Units: a table of all types from the definition files. 6. Moving, fuel,
   terrain and its damage, ways. 7. Fighting: attack odds, ranged shots, the battle oracle. 8. Transport,
   hiding and diving, building. 9. Winning: the turn limit, resigning.
10. Playing with others: host and join, the port and the firewall, invitations, players elsewhere, a lost
    connection, away players, messages, observing.
11. Continuing and replaying a game. 12. Settings, keys, sound. 13. The editors (map, units, terrain) in brief.
14. When something fails: where the log is, what to send with a report.

Kept true to the game:
- `scripts/hextiles_manual.py` builds the manual. It takes every picture with `hextiles --headless --script`
  (the `screenshot` step, a fixed seed, `ERHE_DETERMINISTIC_CLOCK=1`), fills the unit and terrain tables from
  `res/hextiles/*.json`, compares the key table with the program's commands, and converts the Markdown with pandoc to
  one HTML file with the pictures embedded.
- The script fails when a picture's steps fail (a renamed button stops the build) and when the text names a
  window or button that the view summary of the running program does not have.
- The release workflow builds the manual from the tagged commit; the pictures are not committed.
- `doc/hextiles.md` keeps the design and points players to the manual; a rule is stated in the manual and the
  plan that owns it, not in both documents of `doc/`.

## Package test

A package is tested where no repository exists: the archive is unpacked into a new temporary directory, the
working directory is another empty one, `ERHE_USER_DIRECTORY` names a third, and the environment has no
`ERHE_*` variable of a build tree. Waits are on the log or on a reply, never on time; `ERHE_DETERMINISTIC_CLOCK=1`.

| Check | Where |
| --- | --- |
| Every shared library resolves: `<program> --help` exits 0; `ldd`, `otool -L`, `dumpbin /dependents` name nothing outside the package and the system list of P12 / P13 | all three, on the runner |
| `--version` prints the tag | all three, on the runner |
| `bfxr --headless --frames 10 --screenshot`, then one group of `scripts/bfxr_verify.py --bfxr <packaged>` | Linux runner on lavapipe; Windows and macOS on a real machine |
| `hextiles --headless --frames 10 --screenshot`; the groups `game` and `invitation` of `scripts/hextiles_verify.py --hextiles <packaged>`; one sound with `--sound silent` | as above |
| `editor --headless --mcp`: `/health`, the default scene, `capture_screenshot`, one scene saved and loaded | as above |
| The user root holds every written file and the package directory is unchanged (a file list before and after); the same run with the package directory read-only | as above |
| R13 | Linux runner |
| A double click starts each program (GNOME Files starts no program by one, and the archive has no launcher file: there from a terminal, or the user rules on a `.desktop` file); sound is heard; a hextiles game between two platforms | the user, before publishing (D14) |

`scripts/package_verify.py` holds the automatic rows and takes the archive as its argument, so the same script
serves a runner and a real machine.

## Steps

Each step is one coder. A step is checked with its own checks only; `ctest` and the whole verify scripts run in
step 12. A step that needs Windows or macOS is built there by a session on that platform, or through a CI run
that the user starts.

1. CI builds the three programs: `build.yml` does (not run yet); fix what does not compile
   on Windows and macOS (P15). Check: the build run. This closes the first items of
   `doc/plans/open_items/bfxr.md` and `network.md` as far as building goes.
2. Done: D12. A package has no test scenes and no models (P4), and bfxr is packed without Footsteppr
   ([../bfxr.md](../bfxr.md) "Footsteppr"), which comes back with a permission: `ERHE_BFXR_FOOTSTEPPR` in the release wrapper.
3. Done on Linux: directories for hextiles, bfxr, `hextiles_agent`, `example` and `hello_swap` (R1 - R4, R6). Not
   verified: the Windows and macOS code (executable path, per-user directory, bundle) is not compiled or run.
4. Done on Linux: directories for the editor (R5) and `--mcp` (D9). Not verified: Windows, macOS and Android are not built;
   a fetch was run without a network only (its staging directory is in the user root); the USD parts are compiled, not run.
4b. Done on Linux: the fixes of the review of 3 and 4. Checked with a read-only package in a directory with a non-ASCII name and with
   `ERHE_USER_DIRECTORY` in a clone: a shipped file and the user's are one asset, and nothing is written into the package.
   To check on Windows (the manifest and the command line are not built or run there):
   - with MSVC and clang-cl, `mt.exe -inputresource:<program>.exe;#1 -out:con` shows `activeCodePage` UTF-8 and still the
     `requestedExecutionLevel` of the linker, for the four programs;
   - the package in a directory whose name is outside the ANSI code page, such as one in Japanese, starts, compiles its shaders, and opens a scene that
     `--scene` names with such a path; `hextiles --screenshot` and `bfxr --open` take one too;
   - a window on a scaled display is as sharp and as large as before;
   - the Asset Browser opens the user's files when the package or `%LOCALAPPDATA%` is reached through a junction or `subst`;
   - `erhe_asset_store_tests`, for the URI that `immutable_read_only` makes of a path with a drive letter.
5. Done on Linux: version 0.1.0 (D2), `--version`, the first log line (R6), the hextiles title and bfxr's About.
6. Done: notices (R11), `License.txt`, `res/NOTICES.md` (P17).
6b. Done on Linux: XXH32 from its specification, the BRDFs, the specular anti-aliasing kernels
   ([../erhe/scene_renderer.md](../erhe/scene_renderer.md) "Microfacet BRDFs") from their papers, a grid line coverage of our own
   ([../editor/grid.md](../editor/grid.md) "Line coverage"), the shard noise (P21); the licences of Mango's AES and fast_float are in the table. Left:
   - the shaders are not compiled with Metal or OpenGL (step 9 builds the Metal editor).
7. Done on Linux: install rules, `scripts/configure_release_linux.sh` and `scripts/package.py` (R7 - R10, R12). Left:
   - the macOS layout in `cmake/package.cmake` and the Windows branch are written, not run (step 9).
8. Done on Linux: `scripts/package_verify.py` with the trace (R13 - R15, "Package test";
   [../building.md](../building.md) "Testing a package"). Left:
   - Windowed checks run under Xvfb: the NVIDIA driver crashes with `SDL_VIDEODRIVER=offscreen`.
8b. Done on Linux: the fixes of the review of 7 and 8. Left:
   - Windows and macOS: the script is not run there. Not run: `dumpbin` and its list (P13), `taskkill`, `otool -L` and `otool -l`
     (the parser of run paths and the symbolic links of a `.zip` are checked by hand on Linux), `SO_EXCLUSIVEADDRUSE` of `find_free_port()`;
   - without `build_release_<platform>/` beside the scripts, a library that only the link closure tells is not missed in the notices.
9. Windows and macOS packaging: C runtime, bundle with `Info.plist`, ad-hoc signature, the windowed subsystem
   on Windows (P13). Check: the automatic rows of "Package test" on each platform. To do in `cmake/package.cmake`:
   - MSVC gets no `/Zi` (and `/DEBUG`), so there is no PDB, and no path trimming: the binaries name the paths of the build machine;
   - macOS: `dsymutil` makes the dSYM before CPack strips, and the ad-hoc signature comes after the strip, which breaks an earlier one;
   - macOS: `Info.plist` needs `CFBundleIdentifier`, `CFBundleExecutable` and `CFBundlePackageType`: without the first, SDL
     aborts the program at its start, headless too. The dylibs go to `Contents/Frameworks`, with run paths relative to the executable;
   - `editor_build.launch_editor()` does not pass `--mcp`, which a packaged editor needs, and then waits until its timeout;
   - `install(TARGETS ... RUNTIME)` of a `MACOSX_BUNDLE` target needs a `BUNDLE DESTINATION`;
   - `InstallRequiredSystemLibraries` (R8) is not included yet: the package test fails for a C runtime DLL that the package has not.
10. Built on Linux: [../hextiles_manual.md](../hextiles_manual.md), `scripts/hextiles_manual.py`, the menu item, `manual.html` in the package
    (D13; [../hextiles.md](../hextiles.md) "The manual"). Left:
    - the user reads it;
    - `release.yml` builds it once on Linux and gives it to the package jobs (`scripts/package.py --manual <file>`);
    - the menu item is not tried on Windows and macOS.
11. Done, not run on GitHub: `release.yml` (R16), `scripts/release_check.py`, "Releases" in `doc/building.md`, the changelog
    rule of `doc/README.md`. Left:
    - check: a run by hand gives nine archives and `SHA256SUMS` (with Linux alone selected, three, before step 9);
    - the macOS and Windows jobs wait for step 9: `scripts/configure_release_<platform>`, symbols in
      `build_release_<platform>/symbols/`, and a `package_verify.py` that passes on the hosted runner (no GPU is promised
      there, and the Windows runner has no Vulkan driver);
    - the `### Programs` group of 0.1.0 is in `CHANGELOG.md` under `[Unreleased]`: rename the section before the first tag,
      and drop from its first sentence a platform that has no package yet.
12. Final pass: `ctest` and the whole verify scripts on the commit; the hands-on row of "Package test" on the
    three platforms from the archives of a run by hand; then the first tag, and the user publishes the draft.

Order: 1 and 2 first. 3 before 4. 5, 6 and 10 touch other files and can run beside 3 and 4 in worktrees. 7
needs 2 - 6; 8 needs 7; 9 needs 7; 11 needs 8 - 10.

## Risks

- The Release configuration on Windows and macOS has not been built by CI (P14); with Jolt, MSVC Release
  defines `NDEBUG` for the whole tree. Step 1 may grow.
- Hosted Windows and macOS runners may have no usable GPU; their packages are then tested by hand only (D14).
- A step-3 read site that was missed shows only where its file is opened; R13 finds it on Linux as far as the
  checks reach, so R14's list of directories has to be kept with P4.
- An Ubuntu 24.04 build excludes older distributions (D6).
- The first start of a package compiles every shader (P6): seconds for hextiles, longer for the editor.
- An open part of D12 (the footstep patches) holds up bfxr's Footsteppr only.
- Notarization later changes the bundle (hardened runtime, entitlements for the sound device and the network).

## Harness

`doc/agents/orchestration_harness.md`. One coder at a time but for the parallel steps named under "Order"; the
orchestrator reads each diff, re-runs the step's riskiest check, commits with explicit paths and reduces the
step here to a line. Every brief says: the step's own checks only, no push, no tag, no workflow run, scripts
run in a scratch working directory.

| Step | Coder | Why |
| --- | --- | --- |
| 1 | `sonnet` for the workflow edit; `opus` for each platform's compile fixes | the fixes touch sockets, sound and file locking |
| 2 | `sonnet` | specified by the rulings |
| 3, 4 | `opus` | ownership of paths, start order, Android and clone behavior |
| 5, 6 | `sonnet` | specified to the interface |
| 6b | `opus` | shader math from papers, equal images |
| 7 | `opus` | install design across three generators |
| 8 | `sonnet` | specified by R13 and the table |
| 9 | `opus` | bundle and runtime layout decisions |
| 10 | `opus` for the text and the script | a manual for players, not for developers |
| 11 | `sonnet` | specified by R16 |

Reviews by Fable at medium effort: after step 4 (the two roots, before anything is packaged), after step 8 (the
package and its test, before the workflow), and in step 12 before the first tag. The user reads the manual
(step 10) and does the hands-on row.

## Unverified

- That USD builds on macOS (D8): step 9.
- Whether `InstallRequiredSystemLibraries` finds the C runtime DLLs of P13 (R8): step 9.
- Whether an unsigned bundle from a downloaded `zip` is run from a read-only translocated place on current
  macOS, which is one reason for D3: start one from the Downloads folder and read the roots in the log.
- Whether the hosted runners allow `strace` and have a Metal or Vulkan device (R13, "Package test"): the first
  run by hand.
- Which GCC and Clang versions an Ubuntu 22.04 runner has, should D6 ask for an older floor.
- Availability and price of Windows code signing for an individual (D5).
- The MSVC instruction set floor (P12 is measured for clang and GCC only): `dumpbin /headers` and Jolt's options.
- The licence facts of P18 and P20 are read from the files in the dependency cache and the tree, not from legal
  advice.
