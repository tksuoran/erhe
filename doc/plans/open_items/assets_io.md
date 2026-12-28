# Open items: Assets, scene files, import and export, USD

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/prepared_assets.md`; plans
`doc/plans/prepared_assets_design.md` (D8 per-step "Open" notes),
`doc/plans/prepared_assets.md` (R numbers); USD: `memory-bank/topics/usd.md`;
save: `doc/editor/scene_serialization.md`.

## An agent can close

- A glTF scene into which `src/erhe/usd/test/data/skinning.usda` was imported does not save: "The glTF is either missing something
  or has invalid data" (seen on Windows; cause not looked for).
- `lock_edit` of materials, styles, brushes, physics library items, animations, sequences, skins, graphs and textures is lost in
  a glTF scene, and nothing says so; a USD file keeps it or reports it (`doc/erhe/usd.md` "Item flags").
- Physics joint settings get other names when `src/erhe/usd/test/data/physics.usda` is opened in the editor, saved as USD and
  opened again: "Physics Joints" becomes "Physics_Joints", and "Swing" a second "Hinge_settings". Seen, cause not known.
- Export cancel (`doc/editor/scene_serialization.md` "Cancelling"): not yet run
  are a cancel during the PVS bake stage, during a navigation build and during
  Bake World-Space Meshes, and a click on the status line's Cancel button;
  `scripts/prepared_asset_verify.py` has no cancel group.
- **12.** Audit follow-ups: `doc/plans/audit_2026_09_30_followups.md`.
- A template stub material from a missing container is not detected.
- The window between the open's compatibility check and the load is not
  re-checked against a concurrent Export copy.
- The same source imported twice gives duplicate uids in the scene (the
  writer resolves them).
- A soup that does not prepare always shows as missing in the status.
- The Basis encoder is scalar; its time on large PNG textures is unmeasured.
- A `.glb` save does not validate its document: `writeGltfBinary` of the fastgltf fork ignores `ValidateAsset`, so an invalid
  file is written without a word, where a `.gltf` save fails.
- A `.gltf` save on Windows replaces a read-only `.bin`: the write of several files moves the old one aside first
  (`src/erhe/file/erhe_file/file.cpp`). A comment at `find_write_target()` says that Windows refuses it.
- File > "Save glTF (standard)" tells of a failure in the log only (`export_gltf_to()` in `operations_window.cpp`).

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

## On hold

- Hashes for the archives of Bistro and Intel Sponza: a fetch checks the
  `sha256` of an archive that states one (`doc/editor/asset_fetch.md`), and none
  does. It needs one full download of the three, about 5 GB.
