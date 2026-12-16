# Open items across subsystems

Status: in progress

The index of the outstanding work. The items are in one file per topic under
`doc/plans/open_items/`, grouped by what a session has to read to work on
them, so a session loads this page, one topic file and that topic's documents.

## How to use it

- Pick one topic and stay in it until its context is spent; another topic is
  another session (`/clear` first). Each file names what to read first and
  keeps items that touch the same code next to each other.
- The groups of a file say who can close an item: "An agent can close" (no
  user decision, no particular machine; a build option no existing tree has,
  such as another physics, raytrace or USD library, is one configure away and
  belongs here), "Needs another platform or hardware",
  "Needs the user" (a windowed test, a ruling, a review), "On hold" (until the
  user asks).
- Before picking a new item, check how much context the session has used (the
  status line shows it; an agent that cannot see the status line reads the
  token usage of the last reply in its session transcript). Above 400,000
  tokens, do not start the item: prepare the context reset instead. Commit the
  finished work, write the state and the next step where the next session
  looks for them (the topic file, the task's document), and suggest to the
  user that the context is reset.
- Read a file's groups from the top, the items of "An agent can close" in
  order. Do not read the other topic files to choose: the table is for that.
- A new item goes into the topic whose documents it needs, beside the items of
  the same code. Where a subsystem plan holds the full item, the entry names
  that plan. An item picked up moves into its subsystem's plan or is fixed, and
  its entry is removed in the same commit.
- A numbered task keeps its number when it moves; a new one takes the next
  unused number (51).

## Work order

For the physics play and animation series, start with the first agent item in
`doc/plans/open_items/editor_ui.md`. The table lists numbered tasks only.
Each topic file also tracks unnumbered work.

| Topic file (`doc/plans/open_items/`) | Numbered tasks an agent can do | Numbered tasks that wait for the user, hardware or a request |
|---|---|---|
| `verify_scripts.md` | 42 | |
| `geometry_graph_sdf.md` | 45 | 35 |
| `level_kit.md` | 21, 25 | 15, 16, 17, 18, 20, 24, 26, 28, 43 |
| `rendering.md` | 2, 23 | 4, 9, 22, 27, 34 |
| `assets_io.md` | 10, 12 | |
| `terrain_navigation.md` | 14 | 29, 30, 31, 32, 33 |
| `texture_graph.md` | 36 | 37, 38, 40, 48 |
| `performance.md` | | 13 |
| `editor_ui.md` | | |
| `graphics_backends.md` | | 5, 6, 11, 39, 49 |
| `quest.md` | | 1, 7, 8, 19 |

The topics are in the order to work them when the user names none (user,
2026-12-14: "pick items you can work on without user interactive testing").

## Before the push

Run `ctest` and the full verify scripts on the commits to be pushed. The
physics play and animation series shares one final pass (H5 in
`doc/plans/physics_play.md` and `doc/plans/animation.md`). Count its results
for the same revisions and build options. The Timeline and physics gate
changes still need that pass.

Pre-push coverage includes `level_tools`, `terrain`, `prepared_asset`,
`character`, `foliage_wind`, `curve`, `detail_blend`, `navigation`,
`texture_graph_smoke`, `mesh_modeling`, `pvs` (without Bistro), `lod_*`,
`gi`, `shader_fp16` and `visible_entries`. Run `sdf_function_verify.py`
from a cold start.

Recheck the known failures in `texture_graph_node_verify.py`
(`doc/plans/open_items/texture_graph.md`), the nine `shadow_verify.py`
checks with `shadow_cull_mode=cull_front` and the USD texture graph
round trip (`doc/plans/open_items/assets_io.md`).
