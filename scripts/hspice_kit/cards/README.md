# netlist-db: HSPICE kit of the card values

This kit checks `resolve_model` against HSPICE: where HSPICE evaluates the
parameters of a `.model` card. `resolve_model` evaluates each `key=value` of a
card where the card is defined: a top-level card with the top-level
parameters, a card inside a subckt (a PDK macro model, `nch_mac`) with the
parameters of that subckt's instance and of the corner. HSPICE had been
measured to do so for the limits of a bin (`q_limits_*` of `../make_kit.py`),
with one known gap. This kit asked the same for the other parameters of a card.

## Results

HSPICE P-2019.06-SP1-1 ran the 20 decks on 2026-11-08, against the answers of
netlist-db 66c0e11. Its results are in `kit/results/` (commit 6e847b5), with no
`lic:` lines. HSPICE evaluates a card where the card is defined, as
`resolve_model` does, for `vth0`, `rsh` and `is` as for the limits of a bin; the
gap of the bin limits does not occur for `vth0`. The run found one difference
(`agauss` directly in a card: HSPICE rejects the deck) and answered the one open
question (a key set twice: the last one wins). `resolve_model` follows both
since a2d8c96, the commit of the answers now in `kit/expected.json`. With these
answers, `compare_cards.py` on `kit/results/` gives 35 probes that agree, 0 that
differ and 1 that is only probed (`c_dup_key`).

`golden/NOTES.md`, section "Comparison rounds with HSPICE as the reference",
"The card kit", has one line per finding with its deck.

## Contents

| | |
|---|---|
| `kit/decks/` | 20 decks and `cards_pdk.lib` (the library of the corner decks) |
| `kit/expected.json` | each probe: the element, the card parameter, netlist-db's card, scope and value, and the value of each rule that HSPICE could follow |
| `kit/MANIFEST.tsv` | what each deck asks |
| `kit/run_cards.sh`, `kit/run_cards.ps1` | run HSPICE on all decks (bash, or PowerShell on Windows) |
| `kit/VERSION` | the netlist-db commit of the answers |
| `kit/results/` | HSPICE's results of 2026-11-08 (`NAME.lis`, `NAME.ms0`, `NAME.stdout`, and `hspice_version.txt`, which holds the header line of the listings) |
| `make_cards_kit.py` | writes `kit/` (needs the `resolve_model` example of the query crate) |
| `compare_cards.py` | compares HSPICE's results with `kit/expected.json` (Python 3 only) |

`query/tests/cards_kit.rs` checks that the answers in `kit/expected.json`
are still `resolve_model`'s. After a change of the query, make the kit again:

```
cargo build --release -p netlist-query --example resolve_model
python3 scripts/hspice_kit/cards/make_cards_kit.py scripts/hspice_kit/cards/kit
git checkout -- scripts/hspice_kit/cards/kit/results
```

`make_cards_kit.py` removes the whole of `kit/` first, `results/` too: the last
line brings HSPICE's results back. Then compare them with the new answers
(below).

## How a deck tells HSPICE's value

- `vth0` of an NMOS card (level 54): each card zeroes the other threshold
  terms (as in `../make_kit.py`), and the bodies are at the sources, so the
  threshold `LV9` of a MOSFET is its card's VTH0. The control MOSFET `mctl`
  (a card with `vth0=0.3`) gives the offset of LV9 from VTH0, which
  `compare_cards.py` takes off.
- `rsh` of an R card: each R line has `l=10u w=1u`, and the current at 1 V
  gives RSH*L/W. The control `rctl` (`rsh=100`) gives the scale.
- `is` of a diode card: the current at 0.6 V is IS*(exp(V/Vt)-1). The
  control `dctl` (`is=1e-14`) gives the scale.

Each probe lists the value that each rule would give: netlist-db's rule,
"once for the subckt, in its first instance", "the MOSFET's own instance",
and others. The rules of a probe are at least 20 mV (or a factor of 1.5)
apart, so a difference tells which rule HSPICE follows.

## Run

On the HSPICE machine, from the kit (each deck runs from inside `decks/`,
because the corner decks load `cards_pdk.lib` by a relative path):

```
./run_cards.sh                                    # bash; HSPICE=/path/to/hspice ./run_cards.sh
powershell -NoProfile -ExecutionPolicy Bypass -File run_cards.ps1   # Windows; $env:HSPICE first
```

They write `results/` (`NAME.lis`, `NAME.ms0`, `NAME.stdout`,
`hspice_version.txt`) and pack it (`hspice_card_results.tar.gz` or `.zip`).
By hand, for one deck: `cd decks` and `hspice -i NAME.sp -o ../results/NAME`.

What the run of 2026-11-08 met (`golden/NOTES.md`, "The card kit"):
`run_cards.ps1` does not parse in Windows PowerShell 5.1, and over `ssh`
`hspice.exe` wrote empty files. The decks ran by hand, with one `prlctl exec`
call per deck from inside `decks/`, as `golden/tools/run_hspice.sh` does (a loop
inside one PowerShell call broke the quoting). `hspice -v` printed nothing
there.

Before you trust a deck, check that HSPICE ran it to the end: `ctl` (the
control) must be in its `.ms0`. If a deck stops on something that is not the
question (an older HSPICE that rejects a card parameter, a path), keep its
`.lis` as it is; a corrected copy (`NAME_fix.sp`) can run next to it. Remove
the licence lines (`lic:`) from each `.lis` before you store it: the
repository does not keep them.

## Compare

```
python3 scripts/hspice_kit/cards/compare_cards.py scripts/hspice_kit/cards/kit RESULTS_DIR [--verbose]
```

For each probe it prints `agree` (HSPICE's value is netlist-db's, within 5 mV
for a `vth0` and 2% for an `rsh` or an `is`), `DIFFER` (with the rules that
HSPICE's value fits), or `probed` (a question that netlist-db does not answer:
which `vth0` HSPICE uses when a card sets it twice). For a MOSFET it also checks
the card (bin) that the `.op` table names (`card DIFFER` when it is another). A probe whose netlist-db value is
missing (a name that no level of the card defines) agrees when HSPICE stops
on the deck. `--verbose` adds HSPICE's warnings and the `vth0`, `rsh` and `is`
values of its model listing. The exit status is 1 when a probe differs.

## The questions

| deck | asks |
|---|---|
| `c_mac_global`, `c_mac_local`, `c_mac_global_top` | a card inside a subckt: evaluated for each instance, with its parameters, under both `parhier` modes, and does a top-level `.param` win under `global`? |
| `c_top_card_local`, `c_top_card_notop` | a top-level card used only by MOSFETs in subckts that define the name too (the known gap of the bin limits: the first MOSFET's own instance?), or only there |
| `c_nested_local`, `c_nested_global`, `c_dynamic_local` | a card in an outer instance (nested, or found along the instance path) read by a MOSFET whose instance defines the name too |
| `c_body_param` | a body `.param` of the macro computed from the instance's L, as in a PDK |
| `c_corner_tt`, `c_corner_ff` | a PDK library: corner sections, a wrapper subckt with binned cards (also the bin, from the `.op` table) |
| `c_func_global`, `c_temper`, `c_stat_param`, `c_stat_direct` | a `.param` function, `temper` at `.temp 50`, `agauss` through a `.param` and directly in a card |
| `c_dup_key` | a card that sets `vth0` twice: the first or the last? |
| `c_r_global`, `c_r_local`, `c_r_dynamic` | R cards (`rsh`): per instance, and the card on the instance path or the one the line's definition sees |
| `c_diode` | a diode card (`is`) per instance |
