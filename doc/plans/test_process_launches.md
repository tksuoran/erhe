# Fewer test process launches

Status: proposed

`ctest` starts one process per gtest case for the deviceless suites
(`gtest_discover_tests`, `doc/testing.md` "Suites"). On the Linux Debug clang
tree a test process costs about 0.32 s before its first case runs (a
`--gtest_list_tests` run of `editor_level_tests`, a 330 MB executable, takes
as long as a one-case run). A full `ctest` of that tree on 2026-12-12 ran
3979 tests in 1840 s; the 3850 cases under 1 s took 1161 s of it, nearly
all start-up. The work below is done before the next whole-suite test run
(`AGENTS.md` "When to run the slow test suites").

## Measurements (Linux, Debug clang tree, 2026-12-12)

- Processes per run by executable: `editor_level_tests` 1136,
  `erhe_geometry_tests` 309, `erhe_scene_tests` 215, `erhe_item_tests` 211,
  `erhe_terrain_tests` 178, `erhe_scene_renderer_tests` 167, 30 more
  deviceless executables below 160 each; `mcp_server_tests` 109 (editor
  fixtures); the GPU executables one each (`erhe_add_gpu_test()`).
- Only 14 tests took over 5 s (435 s together); `Mcp_test.*` took 156 s.
- The 0.32 s per process is the reference for judging the result: rerun the
  same tree's full `ctest` after the change and record its total here.

The verify scripts spend their time elsewhere, in editor launches and waits:
`prepared_asset_verify.py --only-graph-textures` takes 133 s for 72 checks and
starts 14 editors one after the other (windowed Debug clang tree, 2026-12-12,
commit 6449c4b75); where the time of one start goes is not measured.
`scripts/verify_timings.py` (`doc/testing.md` "Verify scripts") splits a run
into starts, waits and MCP calls; only `level_tools_verify.py` and
`curve_verify.py` have its `--timings` option.

## Work

1. One ctest test per deviceless executable: an `erhe_add_test(<target>)`
   in `cmake/functions.cmake` in the pattern of `erhe_add_gpu_test()`, used by
   every deviceless test `CMakeLists.txt` in place of `gtest_discover_tests`;
   `-DERHE_TESTS_PER_CASE=ON` registers one test per case instead (the
   `-DERHE_GPU_TESTS_PER_PROCESS=ON` counterpart), for a run whose results
   must survive a crash in one case.
2. Shards for the large executables, so `ctest -j` keeps every core busy:
   `editor_level_tests` and the next largest ones register as several ctest
   tests, each with `GTEST_TOTAL_SHARDS` and its `GTEST_SHARD_INDEX` in its
   environment; the shard count is chosen from the measured case times.
3. Per-case results: every registration passes
   `--gtest_output=xml:<results dir>/`, and `scripts/ci_test_summary.py`
   (and `scripts/ci_run_tests.py` if needed) read the gtest XML files, so CI
   still reports case by case.
4. Parallel runs: the deviceless set runs with
   `ctest -LE "gpu|editor" -j <n> --test-load <n>` (n within the machine's
   build limit), the `gpu` and `editor` labels serially with `-j1`; CI's
   invocation follows.
5. A full `ctest` in the new mode: cases that relied on a fresh process
   (global state left by an earlier case) fail there and are fixed in the
   tests, never by going back to one process per case.
6. Verify scripts: measure `prepared_asset_verify.py`,
   `texture_graph_smoke_test.py` and the other long ones with
   `verify_timings.py` first, then choose, with the user, what to change:
   fewer editor starts, shorter starts, or scripts side by side (an
   editor takes the next free MCP port by itself, but `logs/log.txt`,
   `cache/` and the config files are per working directory:
   `make_workdir()` of `prepared_asset_verify.py` makes one).
7. Docs: `doc/testing.md` "Suites", "Labels" and "Running" state the
   registration, the shards, the two invocations and the per-case opt-in;
   `AGENTS.md` "When to run the slow test suites" names the two invocations;
   this plan's line leaves `doc/plans/open_items.md`.
