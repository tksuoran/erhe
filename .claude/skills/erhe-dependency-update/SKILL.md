---
name: erhe-dependency-update
description: Update all third-party dependencies of erhe to their newest versions in one pass. Lists every pin with the newest version (scripts/dependency_versions.py), prepares the forks, raises all pins in one edit, builds once with "keep going", fixes what breaks, runs the tests once, and holds back what costs more than a small fix. Use before every release, when the user asks for newer dependencies or a security fix of one, or when a dependency has to move for another reason.
---

# Update the dependencies

`python3` below is `py -3` on Windows. Run this before every release, early
enough that the other platforms can be tested (`doc/building.md` "Releases").

The method is one pass: all pins at once, one build that shows every error, one
test run at the end. Do not build and test per library. Look at one library
alone only when a failure does not show its cause.

Read first: `doc/cmake_conventions.md` "Dependencies" and "Third-party
licences" (pins, forks, the Vulkan SDK group, licence rows) and the platform's
document in `doc/agents/`.

## 1. Inventory

```
python3 scripts/dependency_versions.py --outdated
```

It needs `gh` with a login, changes nothing and takes about half a minute; exit
code 1 means that a source did not answer. Take "newest" from it, never from
memory. `--fork-commits` lists the commits of the forks.

Read the comment beside each pin that moves: it can say why a version is held.
Take a library that nothing includes out of the repository instead of updating
it, when the user agrees.

## 2. Forks first, all in parallel

Their tags need a push before erhe can pin them, so prepare them before the
rest, by the rule in `doc/cmake_conventions.md`. For each fork that is behind:

1. For each commit, look whether upstream has it or made it unnecessary (another
   fix, an option, a hook that erhe can use). Then the fork can go.
2. New worktree and branch on the new version; cherry-pick what is left. When
   upstream moved the code to another file, apply the patch there. No session
   links in the messages.
3. Tag it, and build erhe with `-DCPM_<NAME>_SOURCE=<worktree>` for all forks
   together. Compare the time of the tests too: a patch can apply and still miss
   a new slow path.
4. Hand all of them over in one message (or review and push): worktree, branch,
   tag, patches kept and dropped with the reasons, conflicts, results.

The comments and code that belong to a fork's new version go into erhe when its
tag is on GitHub. A pushed tag is final: a later fix gets a new tag.

Dear ImGui is a fork whose files are copied into `src/imgui/`
(`scripts/update_imgui.sh`).

Before SDL's `android-project/` is synced, look at its warning: changes that
were made in erhe only have to go into the fork first (`doc/android.md`
"Updating SDL"). SDL's native code and its Java files always move together.

## 3. All pins in one edit

- Every `CPMAddPackage`, `ERHE_VULKAN_SDK_TAG`, `cmake/CPM.cmake`,
  `cmake/jemalloc.cmake` (also its source list, from `C_SRCS` of its
  `Makefile.in`) and `vcpkg.json`.
- A commit is pinned by its archive (`URL`, `URL_HASH`), or by `GIT_TAG` without
  `GIT_SHALLOW`: a shallow clone has only the newest commit of the branch, so the
  pin fails for everyone without a cached copy when the branch moves on.
  `check_source_rules.py` reports it.
- Copied code: see in `git log` of the file whether it has a change of ours, and
  whether upstream has it, before the new file replaces it.
- Read the licence file of each new version and correct its row in
  `cmake/third_party_licenses.json`; then `python3 scripts/third_party_licenses.py`.
- A new encoder or geometry library writes other bytes for the same input, and a
  cache would keep the old ones. The keys hold the versions of glslang,
  SPIRV-Tools, basis_universal, bvh and tinybvh. For astc-encoder and mango raise
  `c_bake_encode_recipe_version`; for meshoptimizer, avir, Recast and Geogram
  the code version of what they make (`src/editor/assets/item_keys.hpp`).

The Android toolchain (NDK, Gradle, its Android plugin, the validation layer) is
a step of its own, not part of this edit.

## 4. One build, then fix

Configure once and build everything with "keep going" (`-- -k 0` for Ninja), so
that all errors show in one pass. Fix them together and repeat.

A build tree has one backend of each kind. Configure these beside it, and build
the editor in each: the other graphics API of the platform, and two trees that
share out the other values of `ERHE_PHYSICS_LIBRARY`, `ERHE_RAYTRACE_LIBRARY`,
`ERHE_WINDOW_LIBRARY`, `ERHE_PROFILE_LIBRARY` and `ERHE_MALLOC_LIBRARY`.

Not every break is an error: where a field became optional or got a new default,
an old comparison compiles and means something else. Look at every use of a type
whose header changed in the lines that you fix.

**Hold back** what costs more than a small fix, such as a rewritten API or a
fault of the new version: put the old pin back, with one line beside it that
says why, and an item in `doc/plans/open_items/`. Never weaken a test.

## 5. One test pass, on the final state

- `ctest` without the `editor` label; then the `editor` label when no other
  session runs an editor (`doc/testing.md` "Running");
- one configure with `CPM_SOURCE_CACHE` set to a new empty directory, so that
  every pin is proven to be downloadable; delete the directory afterwards;
- glslang or SPIRV-Tools moved: the check with non-semantic debug info that
  `doc/cmake_conventions.md` describes;
- `python3 scripts/check_doc_links.py`, `python3 scripts/check_source_rules.py`,
  `python3 scripts/third_party_licenses.py --check`;
- a headless editor run whose picture you look at (skill
  `erhe-headless-verify`), and a windowed one when SDL moved;
- SDL moved: the APK of one flavor builds.

## 6. Commit and report

A few commits by topic. Licences, documents that name a version (`git grep` the
old one) and `CHANGELOG.md` (`doc/README.md` "Changelog") go with them.

Report a table (dependency, old, new, state), what was held back and why, what
the user has to decide or push, which erhe code changed, and what was not
tested. One machine covers one platform:

| Platform | What only it shows |
|---|---|
| Windows | MSVC and clang-cl builds, `scripts/check_wide_loads.py` |
| macOS | Metal: metal-cpp, SPIRV-Cross; Xcode's generator; Apple Clang warnings |
| Linux | GCC, jemalloc and mimalloc, oneTBB for Geogram, lavapipe `gpu` tests in CI |
| Android / Quest | the NDK compiler with CMake 3.22, OpenXR on the device, the SDL Java files |
