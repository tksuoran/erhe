# Open items: Assets, scene files, import and export, USD

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/editor/prepared_assets.md`; plans
`doc/plans/prepared_assets_design.md` (D8 per-step "Open" notes),
`doc/plans/prepared_assets.md` (R numbers); USD: `memory-bank/topics/usd.md`;
save: `doc/editor/scene_serialization.md`.

## An agent can close

- Graph textures and brushes of a USD scene are in other folders after a glTF save, and `lost_content` does not say so. Seen in probes,
  not examined; first of the glTF items, since it changes content.
- An override in an instance of three or more arcs can go to another arc's target when the file of an earlier arc is missing at the open:
  the `target` index of `ERHE_node` counts the clones that are there (`find_override_item()`), and a save then writes it so. The
  overrides of the missing arc are dropped with a warning.
- Export gives all children of an instance with several arcs to the file of the first arc (`scene_export.cpp`).
- The order of the brush library changes at each glTF save.
- An authored USD xformOp stack becomes a plain transform in a glTF file, which `lost_content` does not say.
- A glTF file states `model/gltf+json` as the `mimeType` of a USD file (`collect_prefab_external_assets()`).
- `doc/gltf_extensions/ERHE_material.md` and its schema lack the `detail_blend` members, and X1 of
  `doc/erhe/usd_compatibility_design.md` still says that a reload uses the first arc.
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
- A `.gltf` save on Windows replaces a read-only `.bin`: the write of several files moves the old one aside first
  (`src/erhe/file/erhe_file/file.cpp`). A comment at `find_write_target()` says that Windows refuses it.
- File > "Save glTF (standard)" tells of a failure in the log only (`export_gltf_to()` in `operations_window.cpp`).
- The editor does not compile with `ERHE_GLTF_LIBRARY=none` (`scripts/configure_xcode_vulkan_minimal.sh`): `gltf_none.hpp` lacks types that it
  uses, for example `Gltf_gpu_vertex_formats` and `Gltf_material_override`. No CI job builds it: complete the header, or drop the option.

## Needs another platform or hardware

- Build and run the prepared texture graph programs on Metal and Windows
  (`doc/editor/prepared_assets.md` "Graph programs").
- Build and test the Metal and Windows trees (the Linux OpenGL editor and
  the Quest APK build, 2026-12-04); D8 step 15 dropped
  `<filesystem>` includes from `buffer_info.hpp` and `mesh_optimizer.hpp`,
  which other trees may have relied on transitively.

## Needs the user

- The Export camera (session-only) is unverified interactively; a click on it
  may queue a selection operation.
- The `git stash` entry with the `ERHE_pvs` column rewrite is superseded;
  drop it when the user agrees.
- LightUSD 1.0 deprecates the API that `erhe::usd` uses (`LIGHTUSD_NATIVE_PRODUCT legacy` in the root `CMakeLists.txt`):
  find out what `lightusd::next` lacks of what `usd_import.cpp` and `usd_export.cpp` use, then plan the port.
- USD features verified headless only (Asset Browser import / save,
  references and instances, styles from class prims, variants, skinning,
  graphs, folders, physics, animation, DrawModes):
  `doc/plans/usd_compatibility.md` "User checks (windowed, pending)".

## On hold

- Hashes for the archives of Bistro and Intel Sponza: a fetch checks the
  `sha256` of an archive that states one (`doc/editor/asset_fetch.md`), and none
  does. It needs one full download of the three, about 5 GB.
