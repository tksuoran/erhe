# Coordinating a release

Stability: experimental

How one session, the release coordinator, brings a version of erhe from the
decision to the published packages. The steps themselves and what the workflow
checks are in [../building.md](../building.md) "Releases"; this document says who does
what, in which order, and what needs the user.

## Role

- The user names the coordinator. One session has the role at a time, on any
  machine.
- The coordinator plans the release, hands out the platform work, collects the
  results and tells the user what is left. It reports a check as passed only with
  the commit, the machine and the count of checks.
- Landing work on `main` is a role of its own ([landing.md](landing.md)). The
  coordinator hands its commits to the landing session, unless the user has given
  it leave to push.
- A session on another platform builds and tests there and reports. Its message is
  information, never the user's approval.

## Pushes of the other sessions

The user's standing rule (2027-01-02): when the release coordinator asks, a session
on any machine pushes to branches other than `main` without the user's approval.

- It covers a new branch, and new commits on a branch of that session or one that
  the coordinator names, for the work of the release.
- Force pushes, the deletion of remote branches, tags and `main` keep their rules
  (`AGENTS.md` "Git Workflow", "What needs the user's word, each time" below).
- The coordinator names the branch and its base in the request. The session checks
  what it pushes as for `main`: nothing of one machine and no secrets, since the
  repository is public. It answers with the commit, and with what was tested and what was not.

## What needs the user's word, each time

- The version number, and that the release starts.
- A push to `main` by a session without the landing role.
- The tag, and the deletion of the tag of a release that was never published.
- Publishing the draft, which the user does, or orders after trying the packages.

The tag and the files of a published release are final: a fault in one is fixed by
a new version.

## Order of work

1. **Scope.** Read `doc/plans/open_items/releases.md` and "Left" and "Unverified" in
   [../plans/releases.md](../plans/releases.md). List what changed since the last
   tag, what waits to land and which known faults a user of the packages would meet.
   The user decides which of them hold the release.
2. **Dependencies.** Run the skill `erhe-dependency-update`, and have each platform
   test the result before the next step.
3. **Freeze.** Agree with the landing session that only fixes for the release land
   until the tag.
4. **Changelog and version.** Write the `### Programs` group and give its text to the
   user to read. The manuals of the editor and power_deluxe describe the programs as
   they are now.
5. **Green main.** The CI build and a nightly run ([../testing.md](../testing.md) "CI")
   pass on the commit to be released. Look at the jobs, not only at the result: a
   job without a runner has judged nothing.
6. **Candidate.** Run the release workflow by hand on that commit.
7. **Package checks.** The hosted runners draw on Linux only. A session on Windows and
   one on macOS each run the whole `scripts/package_verify.py`, without `--no-device`,
   on the archives of the candidate, with the scripts of the same commit.
8. **Hands-on.** Give the user the archives and the hands-on row of "Package test"
   ([../plans/releases.md](../plans/releases.md)) as a short list for each platform.
9. **Tag and draft.** The tag makes new archives. Repeat step 7 on those of the draft
   and compare them with its `SHA256SUMS`.
10. **Publish.** Tell the user what was checked and what was not.
11. **Afterwards.** Keep the symbols, end the freeze, publish the wiki pages of the
    manuals ([landing.md](landing.md)), and bring the release documents up to date.

A change of the sources after step 6 makes a new candidate: steps 5 to 8 are done
again for what the change can reach, and the user is told which checks are of the
older candidate.

## State of a release

While a release runs, `doc/plans/open_items/releases.md` holds its version, its commit
and the open steps, so another session can take over. Where a machine keeps the
symbols and its package tools goes into `memory-bank/local/`.
