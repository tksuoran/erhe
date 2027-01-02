# What to check of the work on the cut that was done after Fable ran out

Status: in progress

> Fable wrote the cut of Extrude Faces and was reviewing it when its usage limit ended it, on 2027-01-02 at 04:42. What came after was
> written and tested by Opus 5.6 alone, and nobody else has read it. This page lists that work, what was tested, and what a reader has
> to look at. Extends [extrude_cut.md](extrude_cut.md). Delete this page when every box below is ticked.

The user (2027-01-02): "We want to later check any work done after fable run out, so be clear to document what needs to be checked."

## Where the line is

| Commit | What | Written by | Read by someone else |
|---|---|---|---|
| 84b41e17a, 4761c2149 | the cut, steps 1 to 3 | Fable | Fable, without a report: the limit ended it; its raw findings were the input of dccf1bfed |
| 8e74ca1f0 | the node: checkbox, texts, warnings, demonstration | Fable | **no** |
| 4d1592910 | Geogram moved to tag `erhe-2027-01-02` | Opus | **no** |
| ccc4fbaa in Geogram (BrunoLevy/geogram#431) | heights of three doubles in the Delaunay test | Opus | merged by the author of Geogram |
| dccf1bfed | the findings of the review | Opus | **no** |
| the commit that adds this page | `extrude_cut.md` reduced, this page | Opus | **no** |

Everything up to and with 8e74ca1f0 is before the line. The trailers of all commits name Opus, which led the work; the table is
what tells who wrote what.

## 1. The findings of the review (dccf1bfed)

`git show dccf1bfed`, about 1180 lines added, nearly all in `extrude_cut.cpp`. Read `doc/erhe/geometry.md` "Extrude cut" first.

- [ ] **Put on a grid** (`put_on_grid()`). Is rounding the input the right cure for the range of Geogram's numbers, and are 30 bits
      enough? A step is at most 2^-13 of the weld distance. Checked: sizes 1e-30 to 1e30 cut.
- [ ] **The lean of 0.1 weld distances** (`c_cut_margin`, was 0.4) and the strips at its top and around the floor (`lean_walls()`,
      `find_detours()`, `add_floor_polygon()`, `add_wall_ends()`). The most intricate part. Is each swept volume closed in every case,
      such as a floor that is not planar, or a wall that stays between two that lean?
- [ ] **Floors** (`place_floors()`, `get_floor_contact()`): a floor level with a face stops short by the margin, one on a far side goes
      through. One vertex of two floors with different contacts gets the deeper one: is that right?
- [ ] **One volume in `individual`** (`join_volumes()`): faces that move to one place lose the walls between them.
- [ ] **Nested parts** (`find_nested()`) are refused only where the cut meets them (decision 12).
- [ ] **What counts as a fault** (`has_leftovers()`, decision 11). The threshold follows the height of the lowest wall. This decides
      what is refused and what is given: see the four cases of 10.7 weld distances below.
- [ ] **Vertices that go** (`remove_needless()`, `split_edges()` in `extrude_cut_rebuild.cpp`): can one go that an untouched facet needs?
- [ ] **Three older tests expect something else now**: S4 and S6 sink the face by 2.5 instead of 0.5, since a pit of 0.5 does not reach
      the other part and is cut; S5 expects each edge to have two facets, where it expected an edge of four. Is each change a
      correction of the test, and not a test bent to the code?
- [ ] **Removed after measuring**: the coder kept facets of two volumes in one plane 1/512 of the weld distance apart, against the fault
      that Geogram has repaired. Without it: no throw in 8316 plain and 25,740 random cases, 231 refused for 226.

## 2. The repair in Geogram and the new tag

- [ ] The change of `PCK::squared_length_2d()` and `incircle_2d_SOS_with_lengths()`: that three doubles are enough was measured (10,500
      random and 77,000 hard cases, 0 failures), not proven. The author of Geogram reports 35 of 208 models of his own collection that
      still fail, perhaps from underflow.
- [ ] Run on Linux with clang and GCC alone. **Windows, macOS and the Quest have not built or run the new tag**: the CI of the next push
      is the first. The path without `__float128`, which those take, was tested on Linux.
- [ ] `difference()`, union and intersection give Geogram their coordinates without a grid. 21 pairs of prisms with noise of 1e-16 came
      out right ten times each; is that enough, or should they use `put_on_grid()` too?

## 3. The node (8e74ca1f0)

- [ ] Written by Fable while its review of the steps before ran, so the review does not cover it: `cut` in the node, the text that
      names the reach, the warnings of `Extrude_cut_state`, normals through `corner_sources`, the fourth solid of
      `selection_extrude.json`.

## Known results, not repaired

Of 8316 plain cases (132 shapes and selections, 3 placements, 3 modes, 7 depths):

| | Before (8e74ca1f0, new Geogram) | Now |
|---|---|---|
| cut | 6671 | 7286 |
| throws | 37 | 0 |
| refused as unsound | 832 | 231 |
| flagged as wrong by the checker | 65 | 39 |

The 39 flagged:

- 27 "a box within a box", at depths that do not reach the inner box. The result keeps both boxes as the source has them; the checker
  counts the inner one twice. Believed to be the checker.
- 6 "two boxes united": a corner has 0 where the source has -0. Two vertices of the source are in one place with zeros of two signs,
  and the weld keeps one. Believed to be harmless.
- [ ] 4 "prism 64: a quarter of the sides", turned and moved, `region`, at the limit: **one facet is 10.7 weld distances off its plane**
  (about 1e-4 of the largest coordinate). Refused before, given now. Likely a real fault of the threshold.
- [ ] 2 "prism 64 of three rings: the middle ring", turned and moved, `region`, at the limit: 12 walls are not on a side of their facet.
  The same before.

Refused and worth a look, since the shapes are ordinary: a box less a turned bar (30 of 63), sides of a prism of 12 or more sides at the
limit, quads of a sphere in `individual`, the facets at a pole of a sphere. The node gives the faces with side faces and says so. 13
cases that cut before are refused now: 9 of "a box within a box" where the cut meets the inner box (decision 12), and 4 of the middle
ring of a prism.

Of 25,740 random cases 18,181 cut and 1636 are refused as unsound, none throws; about 70 findings of the checker are left, 53 of them
`WALL_normal`. Nobody has looked at each.

## What was run on the final code

| Check | Result |
|---|---|
| `ctest` | 342 run, 0 failed, 1 skipped (needs a USD build) |
| geometry graph smoke test, demonstrations, kit shape graphs, mesh modeling | 3003, 998, 296, 904 passed, 0 failed |
| level tools, kit shape files | 2699, 344 passed, 0 failed |
| kit shapes with the old and the new Geogram | 1838 meshes, the same to the bit |
| the same cut 8 times, in a row and on threads | 585 cases, no mesh differs |
| `extrude_faces()` without `cut` against the library before the findings | 3900 lines of results, no difference |
| turned placements (`CutSweep`) | 1824 runs, 1 gives the walls |

Measured with the old Geogram and not again: the times of `doc/erhe/geometry.md` "Extrude cut", "Cost", for the largest meshes. With the
new one a block of 400 of 6405 facets takes 0.39 s, 2500 pits in 10,005 facets 1.7 s (Debug).

## How to check

1. A reader who has not seen this page's opinions reads dccf1bfed and 8e74ca1f0 with `doc/erhe/geometry.md` "Extrude cut" and the rules of
   [extrude_cut.md](extrude_cut.md) "What a right result is", and writes its own cases.
2. It runs the plain and the random cases. Their programs (`p2`, `p1`, the checker `rv.hpp`) and every list of cases are kept on the
   machine that did the work; `memory-bank/local/context.md` there names the directory.
3. The two open rows of "Known results" come first.
