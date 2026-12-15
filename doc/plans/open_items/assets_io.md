# Open items: Assets, scene files, import and export, USD

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/prepared_assets.md`; plans
`doc/plans/prepared_assets_design.md` (D8 per-step "Open" notes),
`doc/plans/prepared_assets.md` (R numbers); USD: `memory-bank/topics/usd.md`;
save: `doc/editor/scene_serialization.md`.

## An agent can close

- `config/editor/logging.json` has no `editor.asset` entry, so `log_asset`
  drops its info and warning lines. Add it, run the asset scripts that assert
  a log without warnings, and move the container warning of
  `Asset_manager::get_or_load_container()` from `log_parsers` to `log_asset`.
- **10.** Background scene save follow-ups: `doc/plans/background_scene_save.md`,
  then `doc/editor/scene_serialization.md` "Saving in the background".
- **12.** Audit follow-ups: `doc/plans/audit_2026_09_30_followups.md`.
- The texture graph programs of a prepared asset ("Graph programs" of
  `doc/editor/prepared_assets.md`) are built and run on Linux Vulkan and the
  Quest; Metal and Windows are
  unbuilt with them.
- `scripts/prepared_asset_bistro_verify.py` compares its images with the
  editor's LOD preset (2 of 32 fail on the Mac's Medium preset, LOD on):
  turn LOD off for its images as `prepared_asset_verify.py` does.
- Prefab templates and imports do not load from items.
- A template stub material from a missing container is not detected.
- Bake World-Space Meshes does not read dependency files first.
- The viewport toolbar Mesh form combo is not driven by an automated check.
- Export has no cancel (`Scene_save_service` has none).
- The editor asset's `-wal` / `-shm` files remain after SIGTERM; a clean quit
  is unchecked.
- The window between the open's compatibility check and the load is not
  re-checked against a concurrent Export copy.
- The same source imported twice gives duplicate uids in the scene (the
  writer resolves them).
- A soup that does not prepare always shows as missing in the status.
- Graph-made meshes in the Scene item are untested.
- The Basis encoder is scalar; its time on large PNG textures is unmeasured.
- Old files whose textures were named only via `ERHE_texture_ktx2` open
  without an image.
- Existing erhe-saved scenes whose settings are all defaults open with a copy
  of the editor's export settings; verify Prepare and Export on one.
- In a tree with `-DERHE_USD_LIBRARY=lightusd` (any configure can have it): the USD refusal of Export is untested, and the USD save's
  warning for a Curve node (`doc/editor/curves.md` "USD") has not been
  compiled.
- `scripts/scene_roundtrip_verify.py` in a USD tree fails 2 of 515: the reload
  of `texture_graph.usda` lists a node named "Texture Graph" the original does
  not have (`usd-roundtrip: texture_graph round-trip diff`). The saved file holds
  no such prim and a second save is identical, so the load makes it. Seen
  2026-12-15, the first run of that section on Linux; when it began is unknown.
- A UsdLux light's sampled `inputs:exposure` is ignored without a warning, and
  sampled `inputs:intensity` keys leave out the exposure the static value folds
  in, so a light with both jumps when the clip plays (`usd_import.cpp`).
- A USD scene save writes every library material but only the textures a
  material slot names by source file: an unused library texture is lost
  (`doc/editor/scene_serialization.md` "Library" covers glTF only).

## Needs another platform or hardware

- Build and test the Metal and Windows trees (the Linux OpenGL editor and
  the Quest APK build, 2026-12-04); D8 step 15 dropped
  `<filesystem>` includes from `buffer_info.hpp` and `mesh_optimizer.hpp`,
  which other trees may have relied on transitively. `erhe::asset_store` is
  unbuilt on MSVC.
- On Windows, renaming over a prepared asset that a prepared run holds open
  fails the Export (documented, not run); deleting a prepared asset while a
  run holds it is untested.

## Needs the user

- The Export camera (session-only) is unverified interactively; a click on it
  may queue a selection operation.
- The `git stash` entry with the `ERHE_pvs` column rewrite is superseded;
  drop it when the user agrees.
- USD features verified headless only (Asset Browser import / save,
  references and instances, styles from class prims, variants, skinning,
  graphs, folders, physics, animation, DrawModes):
  `doc/plans/usd_compatibility.md` "User checks (windowed, pending)".
