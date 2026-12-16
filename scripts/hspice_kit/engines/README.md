# Probes: where the two expression engines differ

The query engine evaluates expressions with `src/query/expr/`, and the
model selector with `src/eval/`. The two gave different results on the
inputs below, when the first was the Rust crate `netlist-expr` (the column
"Was" names it so; the Rust engine is deleted, and the C++ code keeps its
results). These decks asked HSPICE P-2019.06-SP1-1 which result
is right: one deck for each difference, so that a deck that HSPICE rejects
does not hide the others. Both engines now give HSPICE's result on every
deck: the column "Was" says which engine changed. The test
`engine_kit_values` (`query/tests/golden/evaluation.rs`) loads each deck in
the query tool and compares its values with the listing, and
`tests/expr_tests.cc` names the decks. `golden/NOTES.md` records the
findings ("Numbers, units and operators"; "Built-in and statistical
functions"), and `docs/ARCHITECTURE.md`, "Two parameter engines", lists the
differences that remain.

Each deck sets `.param z=0`, then for each expression `pN` a source
`vN nN 0 'pN'` and a resistor on `nN`. The `.op` voltage of `nN` is the
value of `pN`. The decks ran on 2026-12-06 and their listings are next to
them (`hspice.lis`, with no `lic:` lines).

| Deck | Expression | HSPICE | Was |
|---|---|---|---|
| `eng_div_zero` | `1/z` | 1e28 | `netlist-expr`: an error |
| `eng_zero_div_zero` | `z/z` | 0 | `netlist-expr`: an error |
| `eng_tiny_true` | `1e-30 ? 1 : 2`, `1e-27 ? 1 : 2`, `1e-30 \|\| z` | 2, 1, 0 | `netlist-expr`: 1, 1, 1 |
| `eng_lt_tol` | `1 < 1+1e-14 ? 1 : 2`, `1+1e-14 > 1 ? 1 : 2`, `1 == 1+1e-14 ? 1 : 2` | 2, 2, 1 | both agreed |
| `eng_exp_large` | `exp(100)/1e40`, `cosh(100)/1e40` | 5.5406u, 2.7703u (`exp(80)`, `cosh(80)`) | `netlist-expr`: the full values |
| `eng_exp_huge` | `exp(1000)` | 5.540e34 (`exp(80)`) | `netlist-expr`: an error |
| `eng_log_zero` | `log(z)` | -64.4724 (`log(1e-28)`) | `netlist-expr`: an error |
| `eng_db_zero` | `db(z)` | -560 | `netlist-expr`: an error |
| `eng_asin_range` | `asin(2)` | 0, with the warning `Reset value of asin(  2.00) to zero` | `netlist-expr`: an error (now 0 with a caveat) |
| `eng_acos_range` | `acos(-2)` | 0, with the same warning for `acos` | `netlist-expr`: an error (now 0 with a caveat) |
| `eng_pow_zero_neg` | `pow(z,-1)` | 0 | `netlist-expr`: an error |
| `eng_pow_zero` | `pow(z,0)`, `pow(z,2)`, `pwr(z,0)` | 0, 0, 0 | `netlist-expr`: 1, 0, 1 |
| `eng_max_three` | `max(1,2,3)`, `min(3,1,2)` | REJECTED: `Too many arguments in function call` | the model selector: 3, 1 |
| `eng_max_one` | `max(5)` | REJECTED: `Too few arguments in function call` | the model selector: 5 |
