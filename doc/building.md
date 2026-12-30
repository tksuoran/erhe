# Building erhe

Stability: stable

## Dependencies

Most dependencies are fetched from their repositories using CMake CPM during the configure step.
Exceptionally, a few dependencies are directly included in `src/`.

## Platform Requirements

### Windows

-   Visual Studio 2026
-   Python 3
-   CMake
-   Optional: [ninja](https://github.com/ninja-build/ninja/releases)

### Linux

-   CMake (recent version; https://apt.kitware.com/ may help on Ubuntu)
-   Perl, make, curl, zip, unzip and tar, to build OpenSSL with vcpkg in the
    first configure (`doc/cmake_conventions.md` "vcpkg")
-   C++ compiler: clang or GCC (not older than a couple of years)
-   Python 3
-   Packages:
    -   Ubuntu: `libwayland-dev libxkbcommon-dev xorg-dev`
    -   Arch: `gcc ninja cmake git less openssh libx11 libxrandr libxi libxinerama libxcursor mesa wayland wayland-protocols python`
-   Ubuntu 24.04 and archlinux has been tested

### macOS

-   macOS 26 or newer; the programs built run on macOS 26 or newer too
    (`CMAKE_OSX_DEPLOYMENT_TARGET`, and `VCPKG_OSX_DEPLOYMENT_TARGET` in `cmake/triplets/*-osx.cmake`)
-   Xcode command line tools (provides clang and system headers)
-   CMake
-   Python 3
-   For debugging with lldb: developer mode for debuggers enabled once per
    machine with `sudo DevToolsSecurity -enable` (the user is in the
    `_developer` group, which admin users are by default). Without it every
    debugger launch or attach asks for authorization in a dialog.

## Build Steps

### Visual Studio 2026 (Windows)

From an x64 Native Tools Command Prompt:

```bat
git clone https://github.com/tksuoran/erhe
cd erhe
scripts\configure_vs2026_vulkan.bat
devenv build_vs2026_vulkan\erhe.slnx
```

In Visual Studio press F5 to build and run editor.

Vulkan is the default backend. For the OpenGL build, use
`scripts\configure_vs2026_opengl.bat` and `build_vs2026_opengl\erhe.slnx`.

### Visual Studio Code (Windows and Linux)

1.  `git clone https://github.com/tksuoran/erhe`
2.  Open the `erhe` folder in Visual Studio Code
3.  Run one of the wrapper scripts from `scripts/` from a terminal in
    the project root (e.g. `scripts\configure_vs2026_vulkan.bat` on
    Windows, `scripts/configure_xcode_metal.sh` on macOS,
    `scripts/configure_ninja_linux_vulkan.sh` on Linux). The wrappers
    encode the project's intended configure flow; do not invoke
    `cmake --preset` directly.
4.  Open the generated build directory and use the *CMake: Build*
    command, or build from a terminal:
    `cmake --build <build-dir> --target editor`.

### CLion (Windows and Linux)

Use the `scripts/` wrapper scripts to configure, then open the
resulting build directory in CLion. Do not use CLion's own preset
support directly -- the wrappers encode the project's intended
configure flow.

Note for Windows: It is much better to build with toolchains other
than mingw, which has extremely slow linking times. Most likely you
should setup Visual Studio toolchain in CLion before attempting to
build erhe on Windows.

### Linux (command line)

```bash
git clone https://github.com/tksuoran/erhe
cd erhe
scripts/configure_ninja_linux_vulkan.sh
cmake --build build_ninja_linux_vulkan --target editor
```

`editor --headless` and the GPU tests run without a display
(`doc/agents/linux.md` "Headless runs and GPU tests").

### macOS (command line)

```bash
git clone https://github.com/tksuoran/erhe
cd erhe
scripts/configure_xcode_metal.sh
cmake --build build_xcode_metal --target editor --config Debug
```

### Other programs

The other programs of `src/` are targets of the same build trees: `--target power_deluxe`
([power_deluxe.md](power_deluxe.md)), `--target bfxr` ([bfxr.md](bfxr.md)), `--target example` and
`--target hello_swap`. power_deluxe and bfxr need `ERHE_GUI_LIBRARY` `imgui`.

### Android

Android support is in early stages and barely functional. No further support is planned for the moment.

```bat
git clone https://github.com/tksuoran/erhe
cd erhe
scripts\build_android.bat
scripts\run_android.bat
```

### Meta Quest

Support for Meta Quest is work in progress.

```bat
git clone https://github.com/tksuoran/erhe
cd erhe
scripts\build_android.bat
```

The wrapper runs `android-project/gradlew`; on Linux and macOS run it
directly with `ANDROID_HOME` and `JAVA_HOME` set:
`android-project/gradlew -p android-project --no-daemon assembleQuestRelease`.
Gradle properties the build reads: `-PnativeCompileJobs=N` and
`-PnativeLinkJobs=N` cap the native compile and link jobs (CMake job
pools), and `-PcmakeExtraArgs="-D... -D..."` appends CMake cache arguments,
for example `-DFETCHCONTENT_SOURCE_DIR_ZSTD=<an existing _deps/zstd-src>`
when the zstd release download is unavailable.

Important: when launching the editor on a Quest device over adb,
run the install step first (`scripts\install_android.bat quest`)
while the user can keep their hands free. **Only after the APK is on
the device** should you prompt the user to put the headset on and
pick up the Touch controllers, then launch with
`scripts\install_android.bat quest run`. Quest's
"Controllers Required" dialog blocks the immersive app from coming
to the foreground until controllers are detected as in-hand;
launching while the headset is off the user's head wastes the
attempt and the launch must be retried.

## CMake Configuration Options

| Option | Description | Recognized values | Default |
| :--- | :--- | :--- | :--- |
| `ERHE_GRAPHICS_API` | Graphics backend | `opengl` (not on Apple platforms), `vulkan`, `metal` (macOS only), `metal4` (macOS only; Metal 4 backend in progress), `none` (compile-only; the editor exits at startup, `doc/erhe/graphics.md` "Interface and backend targets") | `vulkan` |
| `ERHE_WINDOW_LIBRARY` | Window library | `sdl`, `glfw` (deprecated), `none` (no window at all) | `sdl` |
| `ERHE_PHYSICS_LIBRARY` | Physics library | `jolt`, `box3d`, `none` | `jolt` |
| `ERHE_RAYTRACE_LIBRARY` | Raytrace library | `bvh`, `tinybvh`, `embree`, `none` | `bvh` |
| `ERHE_MALLOC_LIBRARY` | Memory allocator for C++ `new`/`delete` | `mimalloc`, `jemalloc`, `none` | `none` |
| `ERHE_VOXEL_LIBRARY` | Voxel / SDF library (`erhe::voxel`, the geometry graph SDF nodes); `openvdb` needs CMake >= 3.24 and brings oneTBB; forced `none` on Android | `openvdb`, `none` | `openvdb` |
| `ERHE_USD_LIBRARY` | USD support (`erhe::usd`, the `describe_usd_file` MCP tool) | `lightusd`, `none` | `none` |
| `ERHE_USE_DETOUR` | The editor's navigation mesh (`src/editor/navigation/`) with Recast Navigation's Detour: the mesh, its reading and writing, reachability; forced `OFF` on Android | `ON`, `OFF` | `ON` |
| `ERHE_USE_RECAST` | The editor's navigation mesh build with Recast Navigation's Recast; needs `ERHE_USE_DETOUR` (configure error otherwise); forced `OFF` on Android | `ON`, `OFF` | `ON` |
| `ERHE_PROFILE_LIBRARY` | Profiler integration | `nvtx`, `superluminal`, `tracy`, `none` | `none` |
| `ERHE_TRACY_ON_DEMAND` | Tracy records only while a profiler is connected | `ON`, `OFF` | `ON` |
| `ERHE_TRACY_CALLSTACK_DEPTH` | Callstack depth captured with every Tracy function zone; `0` records zones without callstacks | integer | `32` |
| `ERHE_NSIGHT_GRAPHICS_SDK_DIR` | Nsight Graphics SDK `include` directory; non-empty builds the editor's Nsight GPU Trace / Graphics Capture control (`doc/editor/nsight_graphics.md`, Vulkan only) | path | empty |
| `ERHE_XR_LIBRARY` | XR library | `openxr`, `none` | `none` |
| `ERHE_AUDIO_LIBRARY` | Audio library of the editor | `miniaudio`, `none` | `none` |
| `ERHE_FONT_RASTERIZATION_LIBRARY` | Font rasterization | `freetype`, `none` | `freetype` |
| `ERHE_GLTF_LIBRARY` | glTF library | `fastgltf`, `none` | `fastgltf` |
| `ERHE_GUI_LIBRARY` | GUI library | `imgui`, `none` | `imgui` |
| `ERHE_SVG_LIBRARY` | SVG loading | `plutosvg`, `none` | `plutosvg` |
| `ERHE_TEXT_LAYOUT_LIBRARY` | Text layout | `harfbuzz`, `none` | `harfbuzz` |
| `ERHE_TERMINAL_LIBRARY` | Terminal integration | `cpp-terminal`, `none` | `none` |
| `ERHE_SPIRV` | Enable SPIR-V shader compilation | `ON`, `OFF` | `OFF` |
| `ERHE_BFXR_FOOTSTEPPR` | The synth Footsteppr of bfxr, whose patches have no licence (`doc/bfxr.md` "Footsteppr"); `ERHE_BUILD_TESTS` needs it | `ON`, `OFF` | `ON` |
| `ERHE_POWER_DELUXE_LAUNCHER` | Native Linux SDL development builds register Power Deluxe (Development) in the user application menu after linking. GNOME matches the Wayland app ID to `power_deluxe-dev.desktop`. The entry uses the last linked executable and the icon in its source tree. | `ON`, `OFF` | `ON` |
| `ERHE_PACKAGE_BUILD` | Build for packages ("Release packages"): no path of the machine in the programs, and the debug information that the symbol files need | `ON`, `OFF` | `OFF` |
| `ERHE_PACKAGE_SOURCE_DIR` | Where the install rules take `res/` and `config/` from ("Release packages") | path | the repository |
| `ERHE_ANDROID_APP` | The application of an Android build, `libmain.so` (`doc/android.md` "The application"); no effect elsewhere | `editor`, `power_deluxe` | `editor` |
| `ERHE_BUILD_TESTS` | Build the `erhe_<name>_tests` gtest targets | `ON`, `OFF` | `OFF` |
| `ERHE_TESTS_PER_CASE` | Register each case of the deviceless test binaries as its own ctest test (one process per case) instead of one test per binary or shard | `ON`, `OFF` | `OFF` |
| `ERHE_GPU_TESTS_PER_PROCESS` | Register each case of the `gpu`-labelled test binaries as its own ctest test (one process per case) instead of one test per binary | `ON`, `OFF` | `OFF` |
| `ERHE_USE_ASAN` | AddressSanitizer | `ON`, `OFF` | `OFF` |
| `ERHE_USE_UBSAN` | UndefinedBehaviorSanitizer (Clang, GCC, AppleClang; ignored on MSVC) | `ON`, `OFF` | `OFF` |
| `ERHE_USE_TSAN` | ThreadSanitizer (Clang, GCC, AppleClang; exclusive with `ERHE_USE_ASAN`, ignored on MSVC) | `ON`, `OFF` | `OFF` |
| `ERHE_WARNINGS_AS_ERRORS` | Warnings as errors on every erhe target with MSVC (`/WX`); the CPM dependencies keep their own policy | `ON`, `OFF` | `ON` |
| `ERHE_STANDARD_LIBRARY_CHECKS` | The cheap checks of the C++ standard library in every configuration (see the note below) | `ON`, `OFF` | `ON` |
| `ERHE_USE_FPNG` | Build the fpng image writer (fast PNG save) | `ON`, `OFF` | `ON` |
| `ERHE_BASIS_ENCODER` | Build the Basis Universal encoder (`doc/erhe/graphics.md` "Basis Universal encoder"; Export's Basis texture items); forced `OFF` on Android | `ON`, `OFF` | `ON` |
| `ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG` | `-O2` for Geogram, meshoptimizer, `erhe_geometry`, mesh building and ray tracing shapes in Debug builds (debug info and asserts stay); turn `OFF` to step through that code. Not applied with MSVC, sanitizers or precompiled headers | `ON`, `OFF` | `ON` |
| `ERHE_USE_PRECOMPILED_HEADERS` | Precompiled headers (faster builds) | `ON`, `OFF` | `OFF` |

Defaults are the raw CMake cache defaults; the `scripts/` configure wrappers
override several of them (they pass e.g. `-DERHE_PROFILE_LIBRARY=tracy`,
`-DERHE_XR_LIBRARY=openxr`, `-DERHE_SPIRV=ON`,
`-DERHE_USE_PRECOMPILED_HEADERS=ON`). These options allow faster build times by
disabling unused features and selecting different backends.

### Notes on Specific Options

**ERHE_GRAPHICS_API** -- Each value defines `ERHE_GRAPHICS_API_<VALUE>` for every target; `metal4` also defines the Metal family define `ERHE_GRAPHICS_API_METAL` (the rule is in `doc/erhe/metal4_backend.md` "Defines").

**ERHE_BUILD_TESTS** -- Builds the gtest suites (see `doc/testing.md`). Every configure wrapper passes extra arguments through to cmake, so `scripts\configure_vs2026_opengl.bat -DERHE_BUILD_TESTS=ON` (or `bash scripts/configure_ninja_linux_vulkan.sh -DERHE_BUILD_TESTS=ON`) enables them in a regular build tree. The `erhe_tests` target then builds every test executable, and `ctest --test-dir <build_dir> -C <config>` runs them; `--label-exclude "gpu|editor"` leaves out the tests that need a graphics device or a running editor, which is what CI runs.

The wrappers place the extra arguments before their own fixed options, and the last `-D` of an option wins, so an option a wrapper sets cannot be overridden from its command line; configure such a tree with the wrapper's cmake line run by hand (`doc/agents/macos.md` "Tracy and frame-time measurement" does this for a Tracy tree).

**ERHE_USD_LIBRARY** -- `lightusd` builds `erhe::usd` on LightUSD (`doc/erhe/usd.md`) and the `describe_usd_file` MCP tool. The Windows configure wrappers and the Android build pass `lightusd`.

**ERHE_MALLOC_LIBRARY** -- Routes C++ `new`/`delete` to the allocator. `jemalloc` runs its autoconf `configure` once per build tree at configure time (`cmake/jemalloc.cmake`).

**ERHE_PHYSICS_LIBRARY** -- The main backend is `jolt`. `box3d` selects the Box3D
backend, which the editor also runs on; its deferred and unsupported features are
tabulated in `doc/erhe/physics.md`. Set to `none` to disable physics.
With `jolt` under MSVC, `cmake/JoltPhysicsCompatibility.cmake` sets the
Release compiler flags of the whole tree to Jolt's (`/GS- /Gy /O2 /Oi /Ot`)
plus `/DNDEBUG`, so every Release target compiles with `NDEBUG` defined and
the `#ifndef NDEBUG` checks - for example the whole-scene
`Scene::sanity_check()` after each node unregistration - run in Debug only.

**ERHE_RAYTRACE_LIBRARY** -- The main backend is `bvh`, used for mouse picking in 3D viewports. When set to `none`, mouse picking uses GPU ID buffer rendering instead.

**ERHE_PROFILE_LIBRARY** -- The main profiler is Tracy (the configure wrappers enable it). Superluminal and nvtx support exists but is likely stale.

**ERHE_TRACY_CALLSTACK_DEPTH** -- Every `ERHE_PROFILE_FUNCTION()` zone captures a callstack of this depth (`ZoneScopedS`). The capture costs about 0.6 us per zone, which on a frame with thousands of zones adds milliseconds and makes the Tracy run slower than the unprofiled one; a frame-time capture (`scripts/render_thread_bench.py --tracy`) wants `0`, which records plain zones (`ZoneScoped`). The default keeps the callstacks for the zone-tree and startup profiles.

**ERHE_TRACY_ON_DEMAND** -- Sets Tracy's `TRACY_ON_DEMAND`. `ON` records only while a profiler is connected, so a run without one costs nothing. `OFF` records from process start and buffers the events until a profiler connects; use it to profile startup - `py -3 scripts/tracy_startup_profile.py` starts `tracy-capture` first, then the editor, stops it after frame 12 and reports the time to frame 12, named zones (`--zone`, `--within`) and the main-thread zone tree (`--timeline <ms>`); it finds `tracy-capture` / `tracy-csvexport` through `--tracy-dir` or `ERHE_TRACY_DIR` - in a build tree that is always run with a profiler attached, because the buffer grows for as long as none is.

**ERHE_WINDOW_LIBRARY** -- Use `sdl`; `editor --headless` runs the same build without a window (`doc/agents/editor_runs.md` "Headless runs"). `none` builds without a window library, for a tree without a graphics API (`ERHE_GRAPHICS_API=none`). `glfw` is still recognized but deprecated; SDL is the window library going forward.

**ERHE_XR_LIBRARY** -- Disabling removes headset rendering from the editor.

**ERHE_SVG_LIBRARY** -- Disabling removes scene node icons in the editor.

**ERHE_GLTF_LIBRARY** -- Disabling removes glTF import and export and scene serialization.

**ERHE_AUDIO_LIBRARY** -- Currently only used by non-functional experimental code of the editor. Best left as `none`. Power Deluxe (`doc/power_deluxe.md` "Sound") and bfxr (`doc/bfxr.md`) always have their sound.

**ERHE_FONT_RASTERIZATION_LIBRARY** / **ERHE_TEXT_LAYOUT_LIBRARY** -- Disabling either removes native text rendering (ImGui content is not affected).

**ERHE_STANDARD_LIBRARY_CHECKS** -- A wrong index of a `std::vector`, `std::span` or
`std::string`, `front()` of an empty container and the like end the program at
that place, also in Release. The option sets one macro per library, for every
target of the tree, the CPM dependencies included:

| Library | Macro | Since | A failed check |
|---|---|---|---|
| libc++ | `_LIBCPP_HARDENING_MODE` = `_LIBCPP_HARDENING_MODE_FAST` | LLVM 18 | traps, without a message |
| libstdc++ | `_GLIBCXX_ASSERTIONS` | every supported version | prints file, line and condition to stderr, then `abort()` |
| MSVC STL | `_MSVC_STL_HARDENING=1` | Visual Studio 2022 17.14 | `__fastfail` |

An older library ignores its macro. None of the three changes the ABI, so a
prebuilt library without the checks links. Xcode takes the setting as
`CLANG_CXX_STANDARD_LIBRARY_HARDENING`: `fast`, and `extensive` in Debug with
either value of the option. The tree sets no `_FORTIFY_SOURCE` and no stack
protector: Apple clang and Ubuntu's GCC have both on by default. MSVC has its
own (`/GS`) on by default, and the Release flags of Jolt turn it off
(`ERHE_PHYSICS_LIBRARY` above).

**ERHE_USE_ASAN** / **ERHE_USE_UBSAN** -- Sanitizers for every target of the
tree, the CPM dependencies included (`cmake/Clang.cmake`, `GNU.cmake`,
`AppleClang.cmake`; MSVC supports AddressSanitizer only). Both add frame
pointers and debug info so the reports carry symbolized stacks in a Release
tree. With Clang on Linux `-DERHE_SANITIZER_DEBUG_INFO=-gline-tables-only`
replaces the full debug info (`-g`) by what the stacks need, for much smaller
object files; the CI sanitizer entry sets it. UBSan is the default check set with recovery on: a report is printed
and the program continues unless the `UBSAN_OPTIONS=halt_on_error=1`
runtime option is set, which is what the CI sanitizer entry does
(`doc/testing.md` "CI"). With Clang on Linux every binary links the shared
sanitizer runtime (`-shared-libsan`, run path to Clang's runtime directory),
because the static runtime Clang uses by default leaves sanitized shared
libraries such as geogram's unlinkable; configure stops with an error when
that runtime is missing (on Debian / Ubuntu it is `libclang-rt-<version>-dev`).
The Windows `*_asan.bat` wrappers below set `ERHE_USE_ASAN`. `ERHE_USE_TSAN` adds ThreadSanitizer the same way (Clang,
GCC and AppleClang; exclusive with ASan): the race gate of the editor's render thread
(`doc/editor/editor.md` "Frame phases and the render thread"); run the
editor with `TSAN_OPTIONS` naming a suppressions file for the GPU driver
and windowing libraries, which are not instrumented.

**ERHE_WARNINGS_AS_ERRORS** -- Each toolchain file applies erhe's warning
set per erhe target (`erhe_target_settings_toolchain`). With MSVC this option
adds `/WX` on the same targets; a dependency configured in the tree is never
affected. Default on; switch it off to get an MSVC tree to build while a
warning is being fixed. Clang, GCC and AppleClang report erhe's warnings
without failing the build.

## Windows Build Scripts

From an x64 Native Tools Command Prompt:

-   `scripts\configure_vs2026_vulkan.bat` -- Standard build on Windows using Visual Studio 2026 (Vulkan, the default backend)
-   `scripts\configure_vs2026_vulkan_asan.bat` -- Vulkan with AddressSanitizer
-   `scripts\configure_vs2026_opengl.bat` -- OpenGL backend
-   `scripts\configure_vs2026_opengl_asan.bat` -- OpenGL with AddressSanitizer
-   `scripts\configure_vs2026_opengl_no_tracy.bat` -- OpenGL without Tracy profiler

For command-line builds without a Visual Studio solution, the Ninja wrappers
locate VS 2026's bundled cmake/ninja and set up the MSVC environment
themselves (see `doc/agents/windows.md`):

-   `scripts\configure_ninja_win_vulkan.bat` / `scripts\build_ninja_win_vulkan.bat <target>` -- MSVC `cl`
-   `scripts\configure_ninja_win_clang.bat` / `scripts\build_ninja_win_clang.bat <target>` -- clang-cl (also regenerates `compile_commands.json` for clangd)

## macOS Build Scripts

-   `scripts/configure_xcode_metal.sh` -- Metal backend (`build_xcode_metal`)
-   `scripts/configure_xcode_metal4.sh` -- Metal 4 backend (`build_xcode_metal4`, `ERHE_GRAPHICS_API=metal4`)
-   `scripts/configure_xcode_metal4_box3d.sh` -- Metal 4 backend with Box3D physics (`build_xcode_metal4_box3d`, `ERHE_PHYSICS_LIBRARY=box3d`)
-   `scripts/configure_xcode_metal_asan.sh` -- Metal with AddressSanitizer
-   `scripts/configure_xcode_vulkan.sh` -- Vulkan backend (KosmicKrisp)
-   `scripts/configure_xcode_vulkan_asan.sh` -- Vulkan with AddressSanitizer
-   `scripts/configure_xcode_vulkan_minimal.sh` -- Vulkan with optional libraries off
-   `scripts/configure_ninja_macos_vulkan.sh` -- Vulkan backend with Ninja, a Debug build in `build_ninja_macos_vulkan/` (what CI builds)
-   `scripts/run_graphics_tests_metal.sh` -- configures, builds and runs the graphics tests serially on `build_xcode_metal`; `METAL_BACKEND=metal4` selects `build_xcode_metal4`

## Release packages

`python3 scripts/package.py` (`py -3` on Windows) makes the packages of `editor`, `power_deluxe` and `bfxr`. It needs Python 3.12 or
newer. The names below are those of Linux; "Packages of macOS" and "Packages of Windows" say what differs. It

1. refuses a working tree with uncommitted changes, unless `--allow-dirty` is given; the version of the programs then says `-dirty`;
2. puts `res/` and `config/` of the commit, from `git archive`, into `build_release_linux/package_source/`, so nothing that the
   working tree has beside or in place of the committed files gets into a package;
3. runs `scripts/configure_release_linux.sh` and builds the programs in `build_release_linux/`;
4. puts the manuals of the editor and of power_deluxe beside the resources, `doc/<program>/manual.html`: the file of `--manual`, else a new one that
   `scripts/<program>_manual.py` makes with the program just built, which draws and needs pandoc and Pillow
   ([power_deluxe.md](power_deluxe.md) "The manual", `scripts/editor_manual.py`); the install rules make it `doc/manual.html` of the package;
5. has CPack install each program and pack it as `<program>-<version>-linux-x86_64.tar.gz`, with a directory of that name in it;
6. writes `SHA256SUMS`, and for each stripped file its symbols, `<file>.debug`, which are not part of a package, and removes
   the older archives of the same programs and the symbols that no archive in the directory needs any more.

The result is in `build_release_linux/packages/`.

| Option | Does |
| --- | --- |
| `<program> ...` | Makes these packages only |
| `--no-build` | Packs what is built; refused when a program is of another commit |
| `--allow-dirty` | See 1. The resource files stay those of the commit |
| `--output <directory>` | Another directory for the result |
| `--manual <program>=<file>` | Packs this `manual.html` of `editor` or `power_deluxe`, made before from the same commit; once per program. A program with a finished file needs neither pandoc nor Pillow nor a graphics driver. For a machine that packs what another one has built the manual for |
| `--no-manual <program>` | Packs `editor` or `power_deluxe` without a manual; once per program. `package_verify.py` takes the same option for that archive |
| `--jobs <n>` | Compile jobs |

`scripts/configure_release_linux.sh` sets the options of a release: Release, Vulkan, Jolt, LightUSD, no Tracy, OpenXR, tests,
sanitizers or Footsteppr. Unlike in the other wrappers the arguments of the caller come last, so they win. The compiler is that of
`CC` and `CXX`, else the default one, which is GCC 13 on Ubuntu 24.04, as in CI. `ERHE_PACKAGE_BUILD`
keeps the paths of the build machine out of the programs (`-ffile-prefix-map`; the names of source files start at the root of the
repository or with `cpm/`, and `addr2line` puts `build_release_linux/` in front) and gives the symbol files line numbers (`-g1`). A backtrace of a user is read with
`addr2line -Cfe editor.debug <address>`, and gdb takes the file with `symbol-file`.

An unpacked package has the program, its shared libraries, `res/`, `config/<program>/`, `doc/manual.html` (editor, power_deluxe), `README.txt` (from `src/<program>/`), `LICENSE.txt`, `THIRD_PARTY_NOTICES.txt`
and `erhe_package.txt`, which marks it as a package ([erhe/file.md](erhe/file.md) "Program directories") and holds the version line.
On macOS all of it is in a bundle ("Packages of macOS").
The notices begin with where the source is: the repository, the commit of the program, and how to build the package again with a
changed library, which the licence of libdwarf (LGPL) asks for.
`cmake --install <build tree> --component <program> --prefix <directory>` lays out the same directory from any build
tree, unstripped and with the files of the working tree. Always name the component: without one the
install rules of the dependencies run too. What a package holds is written in the `CMakeLists.txt` of the program
([cmake_conventions.md](cmake_conventions.md) "Packages").

### Packages of macOS

`scripts/configure_release_macos.sh` configures `build_release_macos/` with Ninja, for Apple silicon, the Metal backend and
the other options of the Linux wrapper. The archives are `<program>-<version>-macos-arm64.zip`, each with one
`<program>.app` and `README.txt` beside it, outside the signature. Unpack one with Finder, `ditto -x -k` or `unzip`, which keep its symbolic links and execute bits.

| In `<program>.app/Contents/` | Is |
| --- | --- |
| `Info.plist` | Made from `cmake/Info.plist.in`: the identifier `io.github.tksuoran.erhe.<program>`, the version, the least macOS. SDL ends a bundle without an identifier at its start |
| `MacOS/<program>` | The program, with the one run path `@executable_path/../Frameworks` |
| `Frameworks/` | Geogram and oneTBB, which all three programs need (`erhe::renderer`). They are named through `@rpath` |
| `Resources/` | `res/`, `config/<program>/`, `doc/manual.html`, the licence texts and `erhe_package.txt` |
| `_CodeSignature/` | The ad-hoc signature, which covers every file: a changed file in the bundle makes it invalid |

The bundle is made by the install rules only; the program of the build tree is a plain file, as in the other trees. The install signs
last, after the strip and the new run paths, which break an earlier signature.

The symbols are in `build_release_macos/symbols/`, `<file>.dSYM` for each program and library. `dsymutil` reads them from the object
files, so they are made on the machine and in the tree of the build. lldb finds a `.dSYM` by its UUID, and an address of a
backtrace is read with `atos -arch arm64 -o editor.dSYM -l <load address> <address>`.

A downloaded package is not notarized, so macOS refuses its first start ("Releases" has the text for the user).

### Packages of Windows

`scripts\configure_release_windows.bat` configures `build_release_windows\` with the Visual Studio generator and the options of
the Linux wrapper; it needs no environment of MSVC. The archives are `<program>-<version>-windows-x86_64.zip`. The DLLs of the C
runtime that a program needs, from the redistributable files of Visual Studio, are beside it, and so is `tbb12.dll` of the editor.

The symbols are in `build_release_windows\symbols\`, one `.pdb` for each program and library that the build links. A program holds the
name of its `.pdb` without a directory, and `/d1trimfile` cuts the paths of the machine from `__FILE__`.

A download is not signed, so SmartScreen asks before its first start ("Releases" has the text for the user). The programs open no
console window at a double click ([erhe/log.md](erhe/log.md) "The console on Windows").

### Testing a package

`python3 scripts/package_verify.py <archive> ...` tests one or several archives where no file of the repository is in reach,
in about a minute for the three Linux ones. It unpacks each into a new temporary directory whose name has a space and
characters outside ASCII, makes it read-only, and runs the program from an empty working directory with user, home and temporary
directories of its own. It needs Pillow, numpy, on Linux `strace`, on Windows the environment of MSVC (`dumpbin`), and on macOS
Python 3.13. The scripts have to be of the commit of the package, since the licence files are compared with the repository.

`--jobs <n>` is how many runs of all archives go side by side, a quarter of the threads without it; one editor runs at a time.
With four threads, one job and software rendering the archives of power_deluxe and bfxr take about eight minutes.
On SIGINT and SIGTERM the script ends the processes that it started, removes its directory and exits with 128 plus the signal.

What a run takes from the machine: the C and C++ runtimes and the few system libraries that the script lists, the Vulkan loader
where the system looks for libraries, and the drivers and layers whose manifests are in the directories of the system. It gets no `ERHE_*`,
`LD_*`, `DYLD_*`, `VK_*` or `XDG_*_HOME` variable, so a loader that only `LD_LIBRARY_PATH` reaches (a Vulkan SDK) is not found, and the run
fails. The variables that choose a driver (`VK_DRIVER_FILES`, `VK_ICD_FILENAMES`, `VK_ADD_DRIVER_FILES`, `VK_LOADER_DRIVERS_SELECT`,
`VK_LOADER_DRIVERS_DISABLE`) are passed on and printed; the report names the device and the driver that drew.

| Checked | For |
| --- | --- |
| The binaries need only the package and the system libraries (`ldd`, `otool -L`, `dumpbin /dependents`); `--help`; `--version` and `erhe_package.txt` name the version of the archive; on macOS every run path is relative, `codesign --verify --deep --strict` accepts the bundle, and `Info.plist` names the program and its version | all |
| `LICENSE.txt` and the licence files that the table names for the assets of the program are those of the repository; `res/NOTICES.md` names every file of `res/` for the program; `THIRD_PARTY_NOTICES.txt` names the program and its source, holds what the table lists for the program, and is that of `build_release_<platform>/` when there is one | all |
| The package is as it was after the runs, and the working directory is empty | all |
| `README.txt` is in the top directory and names the program | all |
| `README.txt` is that of the repository | all |
| `doc/manual.html` is there, whole, and of the program, version and commit of the package; with `--no-manual` there is none | editor, power_deluxe |
| Ten headless frames draw a picture | power_deluxe, bfxr |
| `bfxr_verify.py --packaged --only-shell`; a sound of Footsteppr is refused, and a collection keeps its Footsteppr sounds | bfxr |
| `power_deluxe_verify.py --packaged`, the groups `game` and `invitation`; a sound on the silent device; the unit icons; each tile set; the map editor | power_deluxe |
| Without `--mcp` no port; with it `/health`, the default scene, screenshots, a scene saved and loaded, each window, the level kit shapes, the texture graph library and a Johnson solid | editor |

On Linux every run is traced, and the files of the package are compared with what the programs open, in both directions:

- a file that is looked for below the package and is not there fails, unless `scripts/package_optional.txt` names it;
- an installed file that no run opens fails, unless `scripts/package_unopened.txt` names it;
- an attempt to write below the package fails, and so does any other call on a file of it that is refused;
- a file of a clone or a build tree that the program opens fails; what the verify scripts read for themselves does not count;
- a line of `scripts/package_unopened.txt` that covers no unopened file fails.

A line of either list is a program (or `*`), a pattern of a path in the package and the reason. A removed file of a directory
that the program lists (kit shapes, texture graph groups, unit icons, tile sets) is looked for by no run, so the trace does
not tell that it is gone.

`--keep` leaves the temporary directory with the logs, traces and screenshots; `--no-trace` tests without `strace`.
`--no-device` leaves out the runs that draw (the rows "Ten headless frames" to "Without `--mcp`"), for a machine without a
graphics driver; on Linux it needs `--no-trace`.

## Releases

A release is a version of the repository, tagged `v<major>.<minor>.<patch>`, with a package of each program for each platform
on GitHub. `.github/workflows/release.yml` builds, tests and collects them and makes a draft release; a person publishes it.

The dependencies are updated first, with time left to test the other platforms (skill `erhe-dependency-update`).

1. On `main`, in one commit: set `project(erhe VERSION ...)` of the root `CMakeLists.txt` when the version changes; rename
   `## [Unreleased]` of `CHANGELOG.md` to `## [<version>] - <date>`, give the section its `### Programs` group and open an empty
   `## [Unreleased]` above it (rules: [README.md](README.md) "Changelog"). The group takes subheadings of level 4 (`####`).
2. Push the commit, and run the workflow by hand (Actions, "release", "Run workflow"). The run makes no release. Its artifact
   `release` holds the nine archives and `SHA256SUMS`. The inputs select platforms, for a run that needs only some.
3. Do the hands-on row of "Package test" ([plans/releases.md](plans/releases.md)) on the archives.
4. Tag that commit with `v<version>` and no other tag, and push the tag. The workflow runs on it and ends with the draft.
5. Download the artifacts `symbols-<platform>` of that run and keep them: a crash report of the release is read with them
   ("Release packages"), and GitHub deletes artifacts after its retention time.
6. Read the draft on the releases page and publish it.

What the workflow checks, with `scripts/release_check.py`:

- before anything is built, on a tag: the tag is `v` and `project(VERSION)`, and `CHANGELOG.md` has the section of the version
  with a `### Programs` group. A tag with a suffix, such as a release candidate, is refused: a candidate is a run by hand;
- the job "Manual" builds the editor and power_deluxe on Linux and makes `manual.html` of each once, with lavapipe drawing; the three
  package jobs give both to `package.py --manual`. A failed step of the editor's manual leaves the artifact `editor-manual-runs`,
  with the picture of the moment and the logs;
- each package job: the test of "Testing a package" on the archives that it made, on Windows and macOS with `--no-device`:
  the hosted Windows runner has no Vulkan driver, and on the hosted macOS runner every run that draws ends with an abort.
  Test the Windows and macOS archives of the run by hand with the whole script on a real machine;
- the Windows package job: `scripts/check_wide_loads.py` on the three programs, for a fault of the compiler
  ([cmake_conventions.md](cmake_conventions.md));
- before the draft: the nine archives and nothing else, each with the version and the commit of the tag in `erhe_package.txt`,
  and no release of the tag yet.

The text of the release is the `### Programs` group, how to start a download of unsigned programs, links to the manuals of the
editor and power_deluxe at the tag, and a link to `CHANGELOG.md` of the tag, which has the changes of the libraries; the whole section of a version is too long for GitHub.

When a job fails for a reason outside the sources, "Re-run failed jobs" continues the run. A change of the sources needs a
commit and the tag on it, so delete the tag of a release that was never published (`git push origin :refs/tags/v<version>`)
and tag again. The workflow replaces no release: delete the draft of the tag to have it made again.

## Future work

- [plans/releases.md](plans/releases.md)
