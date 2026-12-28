# Open items: Landing on main

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/agents/landing.md`. Only the session with the landing role works on this topic.

## An agent can close

- Branches in work by the contributors: the two glTF items of `assets_io.md` (folders of `create_scope` outside the library; instances with
  several arcs or a reference to their own file), then the recap and launcher groups of `hextiles_verify.py` on Windows (the player of the
  recap needs the deterministic clock; the SIGTERM and `/proc` parts are reported as not checked there).
- The CI run (`build`) of the push that brought this file to `main`: look at its result, and mend what it finds.
- The wiki pages of the three manuals (`Hextiles-Manual`, `Hextiles-Android-Manual`, `Editor-Manual`) after a change of their text or
  pictures: the desktop page is older than its text, the Android page does not exist yet.
- The groups of `terrain_verify.py` as one run on a GPU with free memory: a 12 GB one with a desktop on it runs out at the wetness group,
  which passes alone.

## Needs the user

- The deletion of the remote branches whose commits are in `main` (`git cherry origin/main <branch>` prints no `+`).
