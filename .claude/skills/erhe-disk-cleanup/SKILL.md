---
name: erhe-disk-cleanup
description: Free disk space around the erhe repository without losing anything of value. Measures old git worktrees, build trees, CPM / shader / pipeline caches, logs, Android build output, scratch directories of agent sessions and caches in the home directory (Conan, Gradle, compiler and editor caches, crash dumps, trash), sorts them by what removing them costs, asks, and removes only what was agreed. Use when the user says the disk is full, asks to clean up, asks what takes the space or whether a directory can go, when a build or test fails with "No space left on device", or before a new build tree when little space is free.
---

# Free disk space

`python3` below is `py -3` on Windows. Nothing here is undone after it is
removed, so the order is fixed: measure, look, propose, wait for the answer,
remove, report.

## 1. Measure

```
python3 scripts/disk_survey.py                 # everything from 100 MiB
python3 scripts/disk_survey.py --no-home       # the repository, worktrees, scratch directories
python3 scripts/disk_survey.py --root <dir>    # also the children of a directory
```

It deletes nothing and takes seconds to a few minutes. A line has the size, the
days since the newest file was written, the path, and what speaks against
removing it:

| Note | Meaning |
|---|---|
| `IN USE by <program>` | A running program has it open, runs from it or names it. Leave it. |
| `LINKED from <path>` | Another checkout uses it through a link. Leave it, or remove both. |
| `HOLDS n WORKTREES` | Removing it takes checkouts along. Handle those first. |
| `HOLDS n JUNCTIONS` | Windows: directories in it are links to others, often to `res/` or `src/` of a checkout. Remove the links first (section 4). |
| `NAMED IN THE NOTES` | `memory-bank/` or `doc/plans/` refers to it. Read that place before proposing it. |
| `UNCOMMITTED FILES`, `COMMITS NOT IN origin/main` | Work that may exist nowhere else. |
| `use by programs not checked` | macOS and Windows: ask what runs, or look with `lsof +D <dir>` / the Resource Monitor. |

The script sees one moment. Another session on the machine may own a directory
that nothing has open right now: a young date (a day or two) counts as in use
until its owner or the user says otherwise.

It does not see: Docker (`docker system df`), files that are deleted and still
open (`lsof +L1`), other users' files, and snapshots of the file system.

## 2. Sort by what is lost

**A. Comes back by itself.** Propose first, largest first, with the cost.

- Build trees (`build/<tree>`, `build_*`, `android-*/app/build`, `.cxx`). Keep
  the tree that the user builds and the ones that `memory-bank/local/` names as
  in use; one whose source directory is gone can always go.
- `.cpm_cache`: comes back with the next configure, over the network. Every
  tree configured with it needs it, also in other worktrees.
- `spirv_cache/`, `pipeline_cache/`: the next start compiles again, which takes
  minutes for a debug editor. In `pipeline_cache/` only the files of old
  drivers are waste: the file of the present driver is the youngest.
- Caches of tools: remove them with the tool's own command, which knows what
  is in use: `conan cache clean "*"` (sources, builds, downloads) and
  `conan remove "*" --lru=4w` (packages not used for 4 weeks),
  `ccache --cleanup`, `pip cache purge`, `npm cache clean --force`,
  `gradle --stop` before `~/.gradle/caches`. The editor's own caches in
  `~/.cache` (VS Code cpptools, shader caches of the driver) while the program
  that owns them is closed.
- `sudo` ones (`journalctl --vacuum-size=500M`, `apt clean`, old snap
  revisions): give the user the command, do not run it.

**B. Has to be looked at.** Say what is in it before proposing it.

- `logs/`: never as a whole. It holds results that cannot be made again next to
  throwaway pictures: debug symbols and checksums of published releases,
  measurements that a plan refers to, scripts that exist nowhere else. Look
  into each entry. Safe after a look: pictures and reports that a verify script
  writes anew at each run, `logs/failed/` older than a week.
- Worktrees: look at the state (section 4).
- Scratch directories of agent sessions (`<temp>/claude*/s/<session>`): of ended
  sessions only. The agent decides what still matters, from the directory and the
  notes, not the user: for each checkout in it `git status` and
  `git rev-list --count --branches HEAD --not --remotes`, and whether the
  repository it was cloned from has those commits; the scripts, patches and
  texts that are in no commit and not under `logs/`; what the notes name, and
  whether that task is finished. Copy such scripts and patches to
  `logs/scratch_kept/<session>/` (a few MiB), propose the rest as one sum.
  Inside a scratch directory that stays, the build trees and caches are class A.
- Captures (`*.rdc`, minidumps, core dumps): evidence of a fault that may still
  be open; check `doc/plans/open_items/`.

**C. The user's own.** Report the size only, and touch it only when the user
names it: `res/` (downloaded and hand-made assets, untracked), `state/`,
`config/`, `memory-bank/local/`, saves and scenes, `Downloads`, the trash,
other repositories, stashes, SDKs and tools.

## 3. Propose and ask

Show a short table: path, size, what it is, what it costs to have it again.
Group it by class, sum each group, and say how much would be free afterwards.
Name what you recommend and what you would keep, with the reason. Then ask, and
remove only what the answer covers: a yes for "the old build trees" is no yes
for a cache beside them. What this session made itself in its own scratch
directory needs no question.

Tell the other sessions on the machine (`ListAgents`, `SendMessage`) before you
remove something that they could use. Their answer says whether they need it; it
does not replace the user's yes.

## 4. Remove

- Run the survey again right before, or look at the one path: is it still
  unused, and is it still what was agreed?
- One command for each path, written out in full. No variable, no `*`, no
  `find -delete` over a tree, no `git clean -x`: that one takes `res/`,
  `state/` and `memory-bank/local/` along. For many directories: a list file of
  exactly what was agreed, and a small script that checks each line (a full path
  of the expected form, no link, not among the ones to keep, the agreed number
  of lines) before it removes the first one.
- `git status` in a checkout writes its index, so the directory looks young and
  in use afterwards. Look at the newest file before you believe the date.
- A link: remove the link (`rm <link>`, without a slash at the end), not what it
  points to. On Windows, before a directory with junctions is removed, remove each
  junction with `cmd /c rmdir <link>` (without `/s`) and survey the path again:
  a program that follows one deletes the files of the checkout behind it.
- Worktrees: only `git worktree remove <path>`, without `--force`. It refuses
  when there are changes; then show them to the user. Ignored files do not stop
  it: copy what is worth keeping out of `logs/` and `memory-bank/local/` first.
  It also refuses a worktree with submodules: check it by hand, remove the
  directory, then `git worktree prune`, as for a directory that is gone already.
  The worktree can belong to another repository (`cat <path>/.git`).
- The branch of a removed worktree: `git cherry origin/main <branch>` first;
  lines with `+` are commits that main lacks. `git branch -d`; `-D` only with
  the user's yes for that branch, after naming those commits. Remote branches
  and stashes only at the user's word.
- Never stop a program to free its files. Ask the user to end it.
- A tree of a cache that a running build writes to: wait for the build.

## 5. Report

- `df -h` (or the first line of the survey) before and after. The numbers differ
  from the sum when a program still holds a removed file.
- What was removed, what was kept and why, and what is slow the first time now
  (a full build, a configure with downloads, a first start).
- Correct `memory-bank/local/` where it names a path that is gone.
