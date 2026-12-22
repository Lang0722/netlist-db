# scripts

Tools that check netlist-db against references outside the code: HSPICE, an
independent Python model of the rules, and generators whose answers are known.
None of them runs in CI. They need Python 3 and, for the answers of netlist-db,
the tool `spice_models` (`cmake -S . -B build && cmake --build build -j --target spice_models`).

| Path | What it is for | README |
|---|---|---|
| `hspice_kit/` | the HSPICE comparison kit of the model selector: `make_kit.py` writes decks and netlist-db's answers, HSPICE runs them on another machine, `compare_hspice.py` compares | `hspice_kit/README.md` |
| `hspice_kit/cards/` | the HSPICE kit of the values of `.model` cards (`resolve_model`); its results are stored, and `tests/query_cards_kit_test.cc` checks its answers | `hspice_kit/cards/README.md` |
| `hspice_kit/connect/` | the HSPICE probes of `.connect` (42 decks, one folder each, with HSPICE's listings): each asks one choice that netlist-db took from the manual | `hspice_kit/connect/README.md` |
| `hspice_kit/dspf_hier/` | the HSPICE probes of DSPF names that are paths below the scope of `.option sim_dspf` (19 decks, one folder each, with its `top.dspf` and the `hspice.lis` of HSPICE P-2019.06): each asks one choice of the back-annotation of a hierarchical extraction | `hspice_kit/dspf_hier/README.md` |
| `hspice_kit/engines/` | the HSPICE decks of the arithmetic where the two expression engines that the repository had gave different results, with HSPICE's listings: the engine gives its values | `hspice_kit/engines/README.md` |
| `hspice_kit/net_rules/` | probe decks of what net a node name is (a port named `gnd`, `.connect` of a port, of ground and of `.global` names), with HSPICE's listings | `hspice_kit/net_rules/README.md` |
| `hspice_kit/odd_lines/` | probe decks of a `.lib` line with no words, a lone `.endl`, and a `+` line that starts with `=`, with HSPICE's listings and what netlist-db reads | `hspice_kit/odd_lines/README.md` |
| `hspice_kit/param_no_value/` | probe decks of a `.param` item with no value (`.param a`, `.param a=`, `a` of `.param b=2k a= c=3k`), with HSPICE's listings (it stops on each) and what netlist-db reads | `hspice_kit/param_no_value/README.md` |
| `hspice_kit/path_forms/` | probe decks of a `$name` or a `~` in the path of an `.include` or `.lib` line, and of `;`, with HSPICE's listings (it agrees with netlist-db on each) and what netlist-db reads | `hspice_kit/path_forms/README.md` |
| `hspice_kit/rounds/` | the record of the comparison rounds against HSPICE (frozen; not a test suite) | `hspice_kit/rounds/README.md` |
| `hspice_kit/unquoted_ternary/` | probe decks of conditional values without quotes (`.param x = a > b ? 1k : 2k`), with HSPICE's listings and what netlist-db reads | `hspice_kit/unquoted_ternary/README.md` |
| `verify_params/` | random decks checked against `pref.py`, a separate model of the rules (and ngspice), and hand-designed decks with known answers (`torture.py`) | `verify_params/README.md` |
| `parhier_probe.sp`, `parhier_probe.py` | a deck of numbered cases of parameter scope and binning, and the script that prints netlist-db's answer to each case and, given HSPICE's `.mt0` files, compares | the docstring of `parhier_probe.py` |
| `gen_big_netlist.py`, `check_model_usage.py` | a deck of 300 million MOSFETs (30 MB) with its model counts computed by the generator, and the check of `spice_models --summary` against those counts | the docstrings |

How they connect:

- `hspice_kit/make_kit.py` imports `verify_params/torture.py` and
  `parhier_probe.py`, reads `parhier_probe.sp`, and copies `gen_big_netlist.py`
  into the kit. Do not move these files.
- `hspice_kit/rounds/mk.py` and `per_sub.py` use `gen_big_netlist.py` and
  `check_model_usage.py` for the large decks of the rounds.
- The findings of HSPICE go to `golden/NOTES.md`, and the tests and the comments of
  the code cite the deck names of these kits (`q_*` of `make_kit.py`, `c_*` of the card kit,
  the round decks).
- Runtime caveats of the query engine (`src/query/reasons.cc`) name
  `scripts/hspice_kit` and `scripts/hspice_kit/README.md`, so those paths must stay.

Elsewhere: `golden/tools/` runs one golden case on HSPICE and turns its listing
into `expected.json` (`golden/NOTES.md`, top), and `tests/perf/gen_big.py`
and `tests/perf/gen_dspf.py` write the decks of the speed and memory gate
(`tests/perf/perf_gate.cc`).
