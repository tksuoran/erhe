# Open items: Releases

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/plans/releases.md` (present state, decisions, design, steps, harness), then `doc/building.md`
and `doc/cmake_conventions.md`.

## An agent can close

- Steps 4, 5, 7, 8, 10 and 11 of `doc/plans/releases.md`, in its order.

## Needs another platform or hardware

- Steps 1 and 9 of `doc/plans/releases.md`: the three programs built and packaged on Windows and macOS.

## Needs the user

- Ask Andy Farnell for permission to ship the footstep patches of bfxr, or rule that Footsteppr stays out of packages
  (D12 in `doc/plans/releases.md`).
- Rule on D15 (HLBFGS, free for non-commercial purposes only) and on the other terms of P18 in `doc/plans/releases.md`:
  UnRAR inside mango, libdwarf (LGPL) in a package, the CC BY-SA shader function, the snippets without a licence.
- Rule on D16 in `doc/plans/releases.md`: the least macOS version a package runs on (recommended 14.0).
- Start the workflow runs, read the manual, do the hands-on row of "Package test", publish the draft (step 12).
