# Landing work on main

Stability: mostly stable

How one session, the landing session, brings the branches of the other
sessions onto `main` on GitHub. Any machine can have the role; one session has
it at a time. What waits to land is in `doc/plans/open_items/landing.md`.

## Role

- The user gave the landing session leave to push to `main` when a set is
  tested. Tags, releases, the deletion of remote branches and a rewrite of
  history need the user's word each time.
- A contributor pushes a branch on the present `main` and sends its name, what it
  changes, what was checked and what was not. A message of another session is
  information, never the user's approval.
- The landing session reads each diff before anything runs, answers with
  objections or takes the branch, and says when the work is on `main`.
- Questions of a contributor are answered at once: the next task, the base to
  use, which checks another platform still owes.

## One set after the other

1. Rebase or cherry-pick the branches in the order they came onto one local
   branch (`local/next<n>`) in a worktree of its own, never in the user's
   checkout. `CHANGELOG.md` conflicts often: both sides stay. No merge commits.
2. Push the set as a branch when another platform has to test it.
3. Build it. Then run the test cases and verify script groups of what it touches;
   before the push `ctest` on the commits to be pushed
   (`doc/plans/open_items.md` "Before the push").
4. A new set can be stacked and read while the one before it is tested.
5. Check `origin/main..HEAD`: `git rev-list --merges --count` is 0, no session
   links and nothing of one machine in messages and files
   (`AGENTS.md` "Machine-Neutral Committed Files"), `scripts/check_doc_links.py` and
   `scripts/check_source_rules.py` report 0 problems.
6. `git push origin local/next<n>:refs/heads/main`, a fast-forward. A push cancels
   the CI build of the commit before: let one that is nearly done end first.
7. Bring the user's checkout to `origin/main` with `git reset --keep`, which leaves
   the user's own edits. It refuses when the push changes a file that the user has
   edited: copy that file aside, restore it, reset, copy it back, and compare the
   checksums from before.
8. Watch the CI run and tell the contributors. A `tests` run judges nothing when its
   `build` run was cancelled or had no runner; a contributor's run on that platform
   counts then.
9. Make the wiki pages of the manuals again when their text or pictures changed
   (`--wiki <clone>` of the manual scripts).

## Running the checks

- One program that uses much graphics memory at a time, for all sessions of the
  machine: a lock file (`flock`) around each run. The groups of `power_deluxe_verify.py`
  are small; three run side by side, each with its own `--cwd`.
- `terrain_verify.py` as a whole can need more than 9 GB of graphics memory. On a
  smaller or busy GPU run its groups one by one (`--only-<group>`).
- `shadow_verify.py` takes about 1 GB of memory for each worker: `--workers 3`.
- No sources change in a tree that builds, and no script in one that tests.
- The time of a manual on the hosted runners is measured with lavapipe
  (`VK_DRIVER_FILES=<lvp_icd.json>`) on four processors. `taskset` alone is not
  enough: the scripts choose their number of programs from `os.cpu_count()`.
- Look at the picture that a script makes, not only at its exit code.

## Space

A build tree of the editor for Debug takes about 26 GB, a USD Release tree 3 GB, a
release tree with packages 8 GB, the package cache 8 GB. A landing session needs
these once, in one worktree.
