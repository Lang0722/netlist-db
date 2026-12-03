# netlist-db: HSPICE probes of hierarchical DSPF names

These decks ask HSPICE what `.option sim_dspf` does with DSPF names that
are paths below the scope (`*|NET XB0/mid`, `*|I (XB0/XI0/MN1:G …)`), the
form that an extraction tool such as StarRC writes for a hierarchical
design. They were not run: what netlist-db answers for such names (the
module doc of `query/src/dspf.rs`) comes from the DSPF grammar of the
HSPICE User Guide (B-2008.09, "Post-Layout Back-Annotation", where every
name can be `{path divider} name`) and from choices where nothing was
measured. `golden/NOTES.md`, "Choices not probed", DSPF, lists each
choice with the deck here that settles it. When a deck has run, move its
finding to NOTES "Findings", change the code where HSPICE differs, and
take the choice off the list.

Only the flat case is measured (golden `dspf_backannot`: the scope `inv`
or `xi`, names with no divider).

## Run

Each folder is one case in the layout of `golden/cases/` (a `deck.sp`
and the DSPF it names, `top.dspf`, next to it).
`golden/tools/run_hspice.sh` runs one folder on the owner's Windows VM and
writes `hspice.lis` next to the deck (see the top of that script):

```
for d in scripts/hspice_kit/dspf_hier/hier_*/; do golden/tools/run_hspice.sh "$d"; done
```

They are not golden cases: the tests read every folder of `golden/cases/`
and need its `expected.json`, which these do not have.

## The circuit

Every deck is the same pre-layout hierarchy: `top` calls `buf` twice
(`XB0`, `XB1`), `buf` calls `inv` twice (`XI0`, `XI1`), and `inv` has a
resistor `RA` from its input `A` to an internal net `ai`, which drives
the gates of `MN1` and `MP1`. `xtop` is the instance of `top`. Each deck
has `.option sim_dspf_rail=on` (golden `dspf_backannot`: without it a
DC-only deck expands no parasitics), `.option node` and an `.op`.

Each `top.dspf` is a StarRC-style file of `top` with two `*|NET` blocks:
the control `n1` (a net of `top` itself, which `dspf_backannot` shows is
matched) and the block that the deck asks about. Its instance section
writes each device under its path with the element letter in front
(`MXB0/XI0/MN1`).

## How a listing answers

The section after `Parasitic file: "top.dspf"` (lines 59-91 of the
listing of `golden/cases/dspf_backannot`):

- `Nets parsed 2` and `expanded N`: `expanded 2` means that the block
  asked about was matched and expanded, `expanded 1` that only `n1` was.
  `error net` counts the blocks in error.
- A `no match for net <name>` warning (`dspf_backannot` without a scope)
  names a block that was not matched; any other warning or error names a
  record that HSPICE does not accept.
- `Resistor(s) parsed / written` and `Capacitor(s) parsed / written`: the
  parasitics written into the circuit (`n1` has 2 R and 1 C).
- `New net(s)`: the nodes that the expansion added.
- `.option node` prints the node table: a parasitic node of the block
  (`xtop.xb0.mid:1` or another spelling) shows where HSPICE put it, and
  the elements on it show which pin each `*|I` record reached.

## The decks

"Today" is what netlist-db answers (commit of this kit). Every deck also
answers `n1` at `xtop` with its block, as `dspf_backannot` does.

| Deck | Question | Today |
|---|---|---|
| `hier_one_level` | Is `*|NET XB0/mid` (one level below the scope `top`) matched to net `mid` of `xtop.xb0`? | matched: `net_info("xtop.xb0", "mid")` has the block (`dspf_net` `XB0/mid`, `dspf_scope` `xtop`); Summary `nets_below` 1, `unmatched_nets` 0 |
| `hier_two_levels` | `*|NET XB0/XI0/ai` (two levels below) | matched: `net_info("xtop.xb0.xi0", "ai")` |
| `hier_scope_instance` | `hier_one_level` with the scope the instance `xtop` | matched, for `xtop` only |
| `hier_scope_twice` | `hier_one_level` with `top` used twice (`xtop`, `xtop2`): is the block expanded in both instances? | both: `net_info("xtop2.xb0", "mid")` has it too |
| `hier_missing_instance` | A `*|I` record of `XB0/mid` whose path names an instance that is not there (`XB0/XI9/MN1`): an error, a warning, or the net expanded without that pin? | the block is matched; Warning `dspf_path_instance_missing` (`no XI9 in buf at xb0`); `instance_pins` 5 of 6 resolved |
| `hier_divider` | `*|DIVIDER |` and every name joined by `|` | matched (`XB0|mid`): the divider is read from the header |
| `hier_case` | `*|NET xb0/MID` and an `*|I` path in mixed case, for `XB0` and `mid` | matched: names are read in any letter case |
| `hier_device_letter` | `*|I` paths with the element letter in front (`MXB0/XI0/MN1` for `XB0/XI0/MN1`, as the instance section writes them) | resolved without the letter, with Info `dspf_device_letter`; whether HSPICE reads the letter form, or only the path form, is the question |
| `hier_net_from_above` | `*|NET IN` of the scope, whose `*|I` pin is two levels down (`XB0/XI0/RA:A`; `IN` is `A` of `xb0` and of `xb0.xi0`): is it expanded to that pin? | matched at `xtop`; `net_info("xtop.xb0.xi0", "a")` gets the block of `IN` through the ports (`dspf_net` `IN`, `dspf_scope` `xtop`) |

Not asked here: a `*|NET` name that is a path and also a literal net of
the scope (netlist-db reads the literal net first), a definition reached
both inside and outside the scope (netlist-db gives the block only to the
instances under the scope), and the parameter scope of a level that an
included DSPF flattens (netlist-db answers an error).
