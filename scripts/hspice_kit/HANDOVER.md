# Handover: the HSPICE runs that are owed

For the agent (or person) who can run HSPICE P-2019.06. The forms below
were found without access to HSPICE: the parser makes a stated choice on
each. This file says what to run and what to do with the results. When a
kit is done, delete its section here; when all are done, delete this file.
(The file was deleted on 2026-12-06, when the six kits of that day had
run; it is back for the kit below.)

## What this repository needs from a run

The reference of this code is HSPICE itself, measured (`docs/ARCHITECTURE.md`,
"Where the behavior comes from"). A rule that was not measured is a choice:
it is listed in `golden/NOTES.md`, "Choices not probed". A run turns a
choice into a finding. For each deck:

1. Run it and keep the listing next to the deck (`hspice.lis`):
   `golden/tools/run_hspice.sh <folder>` (`golden/NOTES.md`, "The golden
   cases and how to regenerate them").
2. Compare what HSPICE did with the column "netlist-db reads" of the kit's
   README.
3. **They agree:** move the bullet of that choice in `golden/NOTES.md` from
   "Choices not probed" to "Findings", under its topic, naming the deck.
4. **They differ:** change the code so that the tool gives HSPICE's answer,
   with a test that names the deck; then do step 3. One commit per finding:
   a change of behavior does not share a commit with anything else.
5. Add the column "HSPICE" to the kit's README table, and take "not yet
   run" out of the row of the kit in `scripts/README.md`.

A deck that HSPICE rejects is a result, not a failure: the error text of
the listing is the finding.

## The kits

### 1. A bare `.lib`, a lone `.endl`, and `+ =5` — `scripts/hspice_kit/odd_lines/`

5 decks (`ol_*`), all at the top of their folder (no folder of their own
to copy). Mistakes that a deck can hold, each read by a choice:

- `.lib` with no words: with an `.endl` after it, the parser skips the
  lines between with no diagnostic (`ol_lib_bare_endl`: the parameter `c`
  is lost); with none, it is a syntax error (`ol_lib_bare`). The pair says
  whether HSPICE reads the line as the start of a section.
- `.endl` with no section open is an unknown command (`ol_endl_alone`).
- `+ =5` joins the last word of the line before it: text after the end
  of a resistor line (`ol_plus_eq`), and the parameter `s=5` of an `X`
  line, whose subckt name is then the node before it (`ol_x_plus_eq`).

The README has one row per deck, and says what each listing settles.
