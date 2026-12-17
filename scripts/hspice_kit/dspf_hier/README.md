# netlist-db: HSPICE probes of hierarchical DSPF names

These decks ask HSPICE what `.option sim_dspf` does with DSPF names that
are paths below the scope (`*|NET XB0/mid`, `*|I (XB0/XI0/MN1:G …)`), the
form that an extraction tool such as StarRC writes for a hierarchical
design. HSPICE P-2019.06-SP1-1 ran each of them on 2026-12-06, and its
listing is `hspice.lis` next to the deck. `golden/NOTES.md`, Findings,
DSPF, has what each deck measured. The top of `src/dspf/back_annotated.h`
has the rules that netlist-db follows now, and `tests/query_dspf_test.cc`
loads the decks (`kit_deck`).

The golden case `dspf_backannot` measures the flat case (the scope `inv`
or `xi`, names with no divider).

## Run

Each folder is one case in the layout of `golden/cases/` (a `deck.sp`
and the DSPF it names, `top.dspf`, next to it).
`golden/tools/run_hspice.sh` runs one folder on the owner's Windows VM and
writes `hspice.lis` next to the deck (see the top of that script):

```
ls -d scripts/hspice_kit/dspf_hier/*/ | xargs -P 10 -n 1 golden/tools/run_hspice.sh
```

They are not golden cases: the tests read every folder of `golden/cases/`
and need its `expected.json`, which these do not have.

## The circuit

The first nine decks are the same pre-layout hierarchy: `top` calls `buf`
twice (`XB0`, `XB1`), `buf` calls `inv` twice (`XI0`, `XI1`), and `inv`
has a resistor `RA` from its input `A` to an internal net `ai`, which
drives the gates of `MN1` and `MP1`. `xtop` is the instance of `top`.
Each deck has `.option sim_dspf_rail=on` (golden `dspf_backannot`: without
it a DC-only deck expands no parasitics), `.option node` and an `.op`.

Each `top.dspf` is a StarRC-style file of `top` with two `*|NET` blocks:
the control `n1` (a net of `top` itself, which `dspf_backannot` shows is
matched) and the block that the deck asks about. Its instance section
writes each device under its path with the element letter in front
(`MXB0/XI0/MN1`).

The follow-up decks reuse it (`hier_missing_device`, `hier_pin_unknown`,
and `flat_*` with the scope `inv` and flat names), or use a smaller
`top` (`XB0` of a `cell` with `RA` and `RB` in series through `mid`)
with an `.ac` that shows which instance has the block of `XB0/mid`
(`hier_scope_*_ac`, `hier_scope_twice_names`, `hier_scope_x_dropped`,
`hier_lumpcap_*`).

## How a listing answers

The section after `Parasitic file: "top.dspf"`:

- `Nets parsed N` and `expanded N`, and `error net`, the blocks that
  were read but not expanded. A block that HSPICE does not expand is
  listed in a table "The following nets from "top.dspf" were not
  expanded", with its line and the reason
  (`netlist missing instance "TOP/XB0/XI9/MN1"`). It still counts in
  `expanded`.
- `Resistor(s) parsed / written` and `Capacitor(s) parsed / written`: the
  parasitics written into the circuit (`n1` has 2 R and 1 C).
- `New net(s)`: the nodes that the expansion added. With a subckt scope
  the counts are per instance (`flat_scope_def`).
- `.option node` is ignored in this flow (`Warning: option "NODE"
  ignored`), so there is no node table. `Total number of nodes` against
  `Number of nodes` gives the nodes that the expansion added, and the
  `.meas` of an `.ac` deck shows which instance has a block.

## The decks

"netlist-db" is what it answers now. Every deck also answers `n1` at
`xtop` with its block, as `dspf_backannot` does.

| Deck | Question | HSPICE P-2019.06 | netlist-db |
|---|---|---|---|
| `hier_one_level` | Is `*|NET XB0/mid` (one level below the scope `top`) matched to net `mid` of `xtop.xb0`? | expanded: `expanded 2`, `error net 0`, 5 R written, 5 new nets | the same: `net_info("xtop.xb0", "mid")` has the block (`dspf_net` `XB0/mid`, `dspf_scope` `xtop`); Summary `nets_below` 1 |
| `hier_two_levels` | `*|NET XB0/XI0/ai` (two levels below) | expanded, as `hier_one_level` | the same: `net_info("xtop.xb0.xi0", "ai")` |
| `hier_scope_instance` | `hier_one_level` with the scope the instance `xtop` | expanded, as `hier_one_level` | the same |
| `hier_scope_twice` | `hier_one_level` with `top` used twice (`xtop`, `xtop2`): is the block expanded in both instances? | in one only: `Nets parsed 2`, 5 R written, 5 new nets (21 to 26 nodes). The scope `top` is the instance `xtop` (see the four decks below) | the same: the scope is an instance first, also with an `X` in front of one name, so `xtop` only; `net_info("xtop2.xb0", "mid")` has no parasitics |
| `hier_missing_instance` | A `*|I` record of `XB0/mid` whose path names an instance that is not there (`XB0/XI9/MN1`): an error, a warning, or the net expanded without that pin? | the whole net is not expanded: `"TOP/XB0/MID" 15 (top.dspf:19) netlist missing instance "TOP/XB0/XI9/MN1"`, `error net 1`, 2 of 5 R written (those of `n1`), 2 new nets | the same: the parasitics of `XB0/mid` are no R and one capacitor of the total of its `*|NET` line, with a caveat; Warning `dspf_path_instance_missing` names `XB0/XI9/MN1`, its block, and says that HSPICE does not expand it; Summary `nets_not_expanded` 1 |
| `hier_divider` | `*|DIVIDER |` and every name joined by `|` | expanded, as `hier_one_level` | the same (`XB0|mid`): the divider is read from the header |
| `hier_case` | `*|NET xb0/MID` and an `*|I` path in mixed case, for `XB0` and `mid` | expanded, as `hier_one_level` | the same: names are read in any letter case |
| `hier_device_letter` | `*|I` paths with the element letter in front (`MXB0/XI0/MN1` for `XB0/XI0/MN1`, as the instance section writes them) | the letter is not dropped: `netlist missing instance "TOP/MXB0/XI0/MN1"` (and `MP1`), the net is not expanded, `error net 1` | the same: the records are paths through an instance that is not there (`dspf_path_instance_missing`, which says what the path names without the letter), and the block is not expanded |
| `hier_net_from_above` | `*|NET IN` of the scope, whose `*|I` pin is two levels down (`XB0/XI0/RA:A`; `IN` is `A` of `xb0` and of `xb0.xi0`): is it expanded to that pin? | expanded: `error net 0`, 4 R written, 4 new nets | the same: matched at `xtop`; `net_info("xtop.xb0.xi0", "a")` gets the block of `IN` through the ports (`dspf_net` `IN`, `dspf_scope` `xtop`) |
| `hier_missing_device` | `hier_missing_instance` with a device that is not there in an instance that is (`XB0/XI0/MN9`) | not expanded, as `hier_missing_instance` (`netlist missing instance "TOP/XB0/XI0/MN9"`) | the same, with Warning `dspf_device_missing` |
| `hier_pin_unknown` | A `*|I` record whose pin is no default terminal name of its element (`XB0/XI1/RA:Q`) | expanded, with no message: `error net 0`, 5 R written | expanded too; Warning `dspf_pin_unknown` (the pin is not matched), which says that HSPICE expands the net |
| `flat_scope_def` | Flat names, the scope the subckt `inv` (4 instances): is each instance expanded? | each: `Nets parsed 8`, 20 R written, 20 new nets | the same |
| `flat_missing_device` | `flat_scope_def` with a `*|I` record of `ai` that names a device that is not there (`MN9`): does a flat scope drop the net too? | yes, in each instance: four tables (`"XTOP/XB0/XI0/AI"`, `netlist missing instance "XTOP/XB0/XI0/MN9"`, …), `error net 4`, 8 of 20 R written | the same: `ai` of each instance is not expanded, `Y` is |
| `hier_lumpcap_ac` | `XB0/mid` (total `1e-9`, its own C 3 x `1e-12`) with a `*|I` record of a missing instance: what does HSPICE write on the net? | one capacitor of the `*|NET` total: `Capacitor(s) parsed 3, written 1`, and vm(out) = 1.5892e-05 at 10 kHz, the value of 1 nF on `mid` | the same: `c_count` 1, `c_sum` `1e-9`, `r_count` 0 |
| `hier_lumpcap_ac_off` | `hier_lumpcap_ac` with `.option sim_dspf_lumpcaps=off` | no such option (`Warning: option "SIM_DSPF_LUMPCAPS" ignored`): the same answer | the option is not read |
| `hier_scope_twice_ac` | A 1 Mohm block in `XB0/mid`, the scope `top`, the instances `xtop` and `xtop2`: which one has it? | `xtop` only: vm(out) = 9.9701e-04, vm(out2) = 0.3333 (no block) | the same |
| `hier_scope_twice_ac_rev` | `hier_scope_twice_ac` with `xtop2` written first | `xtop` only, the same values | the same |
| `hier_scope_twice_names` | `hier_scope_twice_ac` with the instances `xa` and `xb` (no `xtop`) | both: 9.9701e-04 twice, 4 R written | the same: the scope is the subckt `top` |
| `hier_scope_x_dropped` | `hier_scope_twice_ac` with the instances `xa` and `xtop` | `xtop` only: vm(out) = 0.3333 for `xa`, 9.9701e-04 for `xtop` | the same |

`hier_scope_twice_ac` was first a DC deck (`hier_scope_twice_dc`, with
`.dc vin 1 1 1` and a `.print dc`): its listing stopped after the DSPF
summary twice, with no "job concluded", so it became an `.ac` deck.

Not asked here: a `*|NET` name that is a path and also a literal net of
the scope (netlist-db reads the literal net first), a definition reached
both inside and outside the scope (netlist-db gives the block only to the
instances under the scope), a scope that is both a subckt name and an
instance name as written, a scope path of more names with the `X` left
out, HSPICE's messages for a `*|NET` path that names no instance or no
net, and the parameter scope of a level that an included DSPF flattens
(netlist-db answers an error).
