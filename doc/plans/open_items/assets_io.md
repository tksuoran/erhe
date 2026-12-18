# Open items: Assets, scene files, import and export, USD

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/prepared_assets.md`; plans
`doc/plans/prepared_assets_design.md` (D8 per-step "Open" notes),
`doc/plans/prepared_assets.md` (R numbers); USD: `memory-bank/topics/usd.md`;
save: `doc/editor/scene_serialization.md`.

## An agent can close

- **10.** Background scene save follow-ups: `doc/plans/background_scene_save.md`,
  then `doc/editor/scene_serialization.md` "Saving in the background".
- **12.** Audit follow-ups: `doc/plans/audit_2026_09_30_followups.md`.
- Prefab templates and imports do not load from items.
- A template stub material from a missing container is not detected.
- Export has no cancel (`Scene_save_service` has none).
- The window between the open's compatibility check and the load is not
  re-checked against a concurrent Export copy.
- The same source imported twice gives duplicate uids in the scene (the
  writer resolves them).
- A soup that does not prepare always shows as missing in the status.
- The Basis encoder is scalar; its time on large PNG textures is unmeasured.
- Old files whose textures were named only via `ERHE_texture_ktx2` open
  without an image.
- The USD geometry graph round trip changes the node name "Mesh Box" to
  "Mesh_Box"; restore the display name so the node and link snapshots match
  (`scripts/scene_roundtrip_verify.py`, geometry graph leg).
- A USD scene save writes every library material but only the textures a
  material slot names by source file: an unused library texture is lost
  (`doc/editor/scene_serialization.md` "Library" covers glTF only).

## Needs another platform or hardware

- Build and run the prepared texture graph programs on Metal and Windows
  (`doc/editor/prepared_assets.md` "Graph programs").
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
