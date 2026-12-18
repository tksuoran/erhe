# Open items: Hextiles

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/plans/hextiles_mvp.md` (rulings, rules, design, the steps that are left). The code is in
`src/hextiles/`: `core/` the rules and player views, `net/` the protocol and sessions, the rest the UI.

## An agent can close

- The steps of `doc/plans/hextiles_mvp.md`, in order; a step that is done is removed from the plan.
- For the Fable review after step 7: the retry of a view update after a full send queue has no test
  (`Host_session::update_view()`).
- Unit ids are one global sequence, so gaps in a player's own ids hint at how many units others made. Accepted
  for the MVP.

## Needs the user

- Play a game on two computers, after the last step.

## How a step is checked

- Targets `hextiles`, `hextiles_core_tests`, `hextiles_net_tests`; both test programs run in seconds.
- A rule question is settled by `8037.txt`, then by the manual of the Amiga release (`QuickManual`). The unit and
  terrain definitions of both are identical.
- The random game tests need every event type to occur and a winner: after a rule change they may need another seed.
- `hextiles --headless --frames 10 --screenshot <file>` shows the menu without a display.
