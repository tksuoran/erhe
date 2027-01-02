# CMake conventions and dependencies

Stability: stable

Rules for editing `CMakeLists.txt` files and for adding, bumping or patching
dependencies. The configure options themselves are tabulated in
`doc/building.md`.

## CMake

- Follow modern CMake best practices; use no deprecated CMake features.
- List every source and definition file explicitly in `CMakeLists.txt`. Never
  use `file(GLOB)` or `file(GLOB_RECURSE)` to collect source files - globbing
  does not detect added/removed files without a reconfigure.
- The `erhe_target_sources_grouped()` helper macro (in `cmake/functions.cmake`)
  organizes sources into IDE source groups.
- Each component has its own `CMakeLists.txt`.
- Configure through the `scripts/` wrappers (`doc/building.md`); plans,
  scripts and docs name the wrappers, never `cmake --preset`.
- After a change that affects compile commands (editing a `CMakeLists.txt`,
  adding/removing/renaming source files, adding an `erhe::*` library or
  include directory), refresh the clangd database on Windows
  (`doc/agents/windows.md` "clangd diagnostics vs the real build").
- Many subsystems have swappable backends selected at configure time via
  `#ifdef ERHE_<SUBSYSTEM>_LIBRARY_<VALUE>` guards (physics, raytrace, window,
  XR).
- A new test target registers with the `erhe_tests` aggregate target
  (`doc/testing.md`).
- Every compiler builds without fused multiply-adds: the root
  `CMakeLists.txt` passes `-ffp-contract=off` to GCC and Clang (clang-cl gets
  it through `/clang:`), and MSVC builds with `/fp:precise` (its default, also
  set by `cmake/JoltPhysicsCompatibility.cmake` through
  `CROSS_PLATFORM_DETERMINISTIC`), which does not contract. The defaults fuse
  where the processor has the instruction - always on arm64, on x86-64 with the
  global `-mfma` of `cmake/JoltPhysicsCompatibility.cmake` - GCC (`fast`)
  across statements and Clang (`on`) within one expression. Then
  `a + (b * c)` and the same sum with the product in a variable of its own, or
  in another node of a geometry graph, differ in the last bit, and values meant
  to be equal - welded vertices, content hashes, keys, a kit shape file and its
  code shape - differ with it.
- Geogram is also built with `-ffp-contract=off` by a rule of its own
  (`doc/erhe/geogram.md`), and with GCC `-fno-openmp`: its GCC platform alone
  turns OpenMP on, which makes the programs need `libgomp` of the system.
- MSVC (`cl` 19.50 and later) gets `/d2pattern-opt-lowered-pre-color-` on
  every target, the dependencies included (`cmake/msvc.cmake`; clang-cl uses
  `cmake/Clang.cmake` and does not get it). With `/O2` and `/arch:AVX` or
  higher, cl 19.52 compiles a compare of one integer in memory that selects
  between two floating point values, `(p[i] >= 0) ? 1.05f : 1.0f`, into
  `vpcmpgtd xmm, xmm, xmmword ptr [p + i * 4]`: a load of 16 bytes for the 4
  of the integer. The value is right, but where the bytes after it lie in a
  page that is not accessible, the load is an access violation, so a correct
  program crashes rarely, depending on where the heap put an array. The
  undocumented switch turns that peephole optimization off. cl 19.44 does not
  have the fault; versions between are not tested. `/arch:AVX2` comes from
  Jolt's public options, so it reaches `Jolt`, `erhe_physics`, the editor and
  its tests. `scripts/check_wide_loads.py <program or directory>` finds such
  loads in the disassembly of a built program or an unpacked package (it needs
  `dumpbin` on `PATH`; exit code 0 for none, 1 for a finding, 2 when it could
  not read a program). Before the switch is removed for a later compiler, the
  scan of an editor built without it has to be clean.

## Third-party licences

`cmake/third_party_licenses.json` is the one list of other people's code and
of the files below `res/`. Each dependency has a row: every CPM package,
vcpkg package and vendored directory of `src/`, and also code bundled inside
a package or copied into a source file when it has its own terms.

Adding a dependency:

1. Add its row, reading the licence file of the pinned version. `targets`
   names the CMake targets that carry the code into a program (for a
   header-only or source-only package, the erhe target that compiles it);
   `files` names the licence texts, as a path in the package, as
   `path::<first line has>::<last line has>` for a text inside a source
   file, or as `cmake:<template>` (`cmake/licenses/`).
2. Run `scripts/third_party_licenses.py`; it rewrites `License.txt`,
   `res/NOTICES.md` and the library list of `Readme.md`. Commit them with the
   table. `--check` reports whether they are up to date.

Configure (`cmake/third_party_licenses.cmake`) fails when a package or
vendored directory of the build has no row or a licence file is missing, and
writes `THIRD_PARTY_NOTICES_<program>.txt` for editor, power_deluxe and bfxr into
the build directory. A program contains a row when the build has the package
and one of the row's targets is in the program's link closure; assets name
their programs in the table. An asset with `"own": true` is work of erhe itself, by its author or made with an AI for it:
`res/NOTICES.md` names it, the notices and the window do not. The "Open Source Licenses" window of the editor
and of power_deluxe shows the same data (`erhe_licenses/licenses.hpp`, generated into the program).

## Packages

`erhe_install_program()` (`cmake/package.cmake`), called at the end of the `CMakeLists.txt` of `editor`, `power_deluxe` and `bfxr`, names
what a package of the program holds ([building.md](building.md) "Release packages").

- **A resource directory or file** that a program starts to read goes into its `RESOURCES`. A directory is installed whole;
  what no program reads is named in `EXCLUDE`. Add the row of new assets to `cmake/third_party_licenses.json` with the program
  in `programs`: the notices list what those say, not what is installed.
- **A configuration file** goes into `CONFIG`, by name: a developer's `config/<program>/` also has the files that
  running the program wrote.
- **A shared library** needs nothing when it is a target of the build: those in the link closure of the program are
  installed beside it, with the run path `$ORIGIN` (on macOS into `Contents/Frameworks`, named through `@rpath`), but for one
  that the linker left out since nothing of it is used (`--as-needed`, the default of the GCC of Ubuntu). On Windows the DLLs of
  the C runtime that the program needs are installed too, in a build with `ERHE_PACKAGE_BUILD`. Another imported library, one of the system or one that is opened by name at
  run time is not.
- **The texts** are `src/<program>/README.txt`, which every package has in its top directory, and, with `MANUAL`, `doc/manual.html`.
- Only a committed file gets into a package, since `scripts/package.py` takes them from the commit.
- The Android package of power_deluxe takes its files from the same call ([android.md](android.md) "Program files").

## Dependencies

- External dependencies are fetched at configure time via CPM
  (`cmake/CPM.cmake`); OpenSSL, miniupnpc and libnatpmp come from vcpkg ("vcpkg" below).
- **A build links no library that happens to be installed** (Homebrew, a
  distribution's development package). Where a dependency looks for an optional
  library, turn the lookup off in its `OPTIONS`, or add the library as a CPM
  package before it when erhe needs it (precedents: `freetype`, `simdutf`).
  Check with `otool -L` or `readelf -d` on the executable.
- **Dependency version pins are not sacred.** A `GIT_TAG` / `VERSION` pin
  exists only to prevent uncontrolled upstream changes from breaking the build
  while nothing in erhe changes - it is not a statement that the pinned
  version is required. If the pinned version has a bug (build break, runtime
  defect, spec non-compliance), bumping to the newest release that fixes it is
  the preferred fix over carrying a downstream patch or fork. Carry a
  downstream change only when no released upstream version fixes it yet.
- **Vulkan SDK group.** Vulkan-Headers, volk, SPIRV-Headers, SPIRV-Tools,
  glslang and SPIRV-Cross have a tag for each Vulkan SDK, and are tested
  together at it. `ERHE_VULKAN_SDK_TAG` in the root `CMakeLists.txt` names that
  tag once; a new one is the newest that all six have. A fork of one of them
  (the comment beside its pin says why) is based on the same tag where it can
  be. The installed Vulkan SDK gives the validation layers only and may be
  older or newer.
- **A new glslang or SPIRV-Tools is checked with non-semantic debug info on.**
  Many drivers lack the feature that turns it on ("SPIR-V debug info" in
  [erhe/graphics.md](erhe/graphics.md)), and a run on them proves nothing about
  it. Let `get_non_semantic_debug_info()` in `glsl_to_spirv.cpp` return `on`
  for a local build, start the editor headless with an empty `spirv_cache/`,
  and run the `spirv-val` of the tag over the `.spv` files there. A driver
  without the feature refuses the first shaders and ends the editor; the files
  are written before that.
- `scripts/dependency_versions.py` lists every pin with the newest version of
  the dependency. The skill `erhe-dependency-update`
  (`.claude/skills/erhe-dependency-update/SKILL.md`) is the procedure for a
  round of updates, which comes before each release.
- **Downstream changes live in a fork, never in a patch file.** CPM's
  `PATCHES` keyword relies on a host `patch` program, which is not portable
  (GitHub Windows CI runners have a broken Strawberry-Perl `patch.exe` 2.5.9
  that asserts on valid diffs). The fork is `tksuoran/<dep>`. The comment
  beside the pin says what each patch is for and what upstream version makes
  it unnecessary.
- **A fork is an upstream version plus our patches, pinned by tag.** For a new
  upstream version:
  - when upstream has all the patches, erhe uses upstream and the fork goes;
  - else the patches that upstream lacks are rebased onto that version, in a
    new branch `erhe-<upstream version>`, one commit per patch with its reason.
    Its head gets the tag `erhe-<date>` (with a letter when that is taken), and
    erhe pins the tag, never a commit or a branch;
  - existing branches and tags are never moved or pushed with force: older
    revisions of erhe fetch them.
- **Fork work happens in a clone of the fork, never in `.cpm_cache/`.** The
  CPM source cache is a fetch artifact: commits made there are easily lost to
  a re-fetch, and leave builds silently depending on unpushed state. Use a new
  git worktree of the clone (clone locations are in `memory-bank/local/`), and
  build erhe with `-DCPM_<NAME>_SOURCE=<worktree>` before anything is pushed.
  The session that leads the update reviews and pushes the new branch and tag;
  an agent that prepares them hands them over. The pin is committed after the
  tag is on GitHub.
- **Encoder sources are optimized in Debug.** The astc-encoder and basis_universal sources compiled into `erhe_graphics` get `-O2` in the Debug config on clang and gcc (astc-encoder at `-O0` is 60 - 100 times slower, which makes Debug editor runs unusable); MSVC keeps its Debug flags, whose `/RTC1` excludes `/O2`.
- **Heavy geometry code is optimized in Debug.** With `ERHE_OPTIMIZE_GEOMETRY_IN_DEBUG` (default `ON`, `cmake/optimize_in_debug.cmake`) the Geogram targets, Clipper2, meshoptimizer, `erhe_geometry`, the mesh-building sources of `erhe_primitive` and the `bvh` shape sources of `erhe_raytrace` get `-O2` in the Debug config; debug information stays and `NDEBUG` is not defined, so asserts stay. It is not applied with MSVC (`/RTC1`), sanitizer trees or `ERHE_USE_PRECOMPILED_HEADERS`; Xcode optimizes the whole-target ones only. A new heavy source joins with `erhe_optimize_target_in_debug()` or `erhe_optimize_sources_in_debug()`. Turn the option `OFF` to step through that code.
- Reading third-party sources: CPM fetches every dependency's sources into
  `.cpm_cache/` at configure time; read them there.
- Geogram's submodules in the CPM cache (`OpenNL`, `amgcl`, `libMeshb`,
  `rply` under `src/lib/geogram/third_party/`) can be left holding only
  `.git`; the build then fails with C1083 on `nl.h` or with unresolved
  `nl*` symbols. Run `git -C <cache dir> submodule update --init --force
  <paths>` and configure again (the sources are needed before configure).

### vcpkg

OpenSSL generates its sources with Perl and has no CMake build, so it comes
from [vcpkg](https://github.com/microsoft/vcpkg), and so do the two small C
libraries of `erhe::net` for routers, miniupnpc and libnatpmp. Every other
dependency is a CPM package.

- `vcpkg.json` lists the packages. `cmake/vcpkg.cmake` pins a vcpkg commit,
  which fixes their versions, installs them at configure time into
  `<build>/vcpkg_installed/` and defines the targets `OpenSSL::SSL`,
  `OpenSSL::Crypto`, `miniupnpc::miniupnpc` and `libnatpmp::natpmp`; the last
  two are not built for Android. vcpkg is not the toolchain file of the build.
- For Android it runs without the `CC` and `CXX` that CMake sets to the NDK
  compiler, since it also builds tools for the host, with the host's compiler.
- To take a security release, set `_vcpkg_commit` to a vcpkg commit that has
  it and `_vcpkg_sha256` to the hash of that commit's archive.
- `cmake/triplets/` says how the packages are built per platform: static
  libraries, release only (on Windows also debug, for the C runtime). A new
  platform needs a triplet.
- vcpkg itself and the built packages are in `<CPM source cache>/vcpkg/`, so
  only the first configure on a machine builds OpenSSL, in under a minute.
- The first configure needs network access, and on Linux and macOS Perl, make,
  curl, zip, unzip and tar. On Windows vcpkg fetches what it needs.

## Code generation

- `src/erhe/gl/generate_sources.py` generates the OpenGL wrapper from
  `gl.xml`; run it when updating the GL API bindings (`doc/erhe/gl.md`).
- `src/erhe/codegen/` generates C++ structs with versioned JSON serialization
  from Python definitions (`doc/erhe/codegen.md`), e.g.
  `py -3 src/erhe/codegen/generate.py <definitions_dir> <output_dir>`.
  After a codegen definition change, run the build twice: the first build
  regenerates the structs.
